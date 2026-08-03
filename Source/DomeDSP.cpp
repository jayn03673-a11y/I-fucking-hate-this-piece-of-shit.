#include "DomeDSP.h"

void DomeDSP::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate = spec.sampleRate;
    numChannels = (int) spec.numChannels;

    // Invalidate the updateCurve()/updateToneFilter() dirty-check cache
    // *before* anything below calls them. prepare() can run more than
    // once (sample-rate changes, host re-activation), and without this
    // reset a second prepare() with unchanged knob values would see
    // "nothing changed" and skip re-applying the cutoff/curve entirely.
    lastCurveDrive = -1.0f;
    lastCurveSubBlend = -1.0f;
    lastCurveCharacter = -1;
    lastToneUser = -1.0f;
    lastToneSubBlend = -1.0f;

    subBandFilter.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    subBandFilter.setCutoffFrequency (150.0f);
    subBandFilter.prepare (spec);

    subOsc.prepare (spec);
    subGain.prepare (spec);
    subGain.setRampDurationSeconds (0.02);

    toneFilter.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    updateToneFilter();
    toneFilter.prepare (spec);

    widthDelay.prepare (spec);
    widthDelay.setMaximumDelayInSamples ((int) (0.02 * sampleRate));

    outputGain.prepare (spec);
    outputGain.setRampDurationSeconds (0.02);
    outputGain.setGainDecibels (paramToDb (0.72f));

    subFreqSmoothed.reset (sampleRate, 0.05);

    envAttackCoeff  = std::exp (-1.0f / (float) (sampleRate * (envAttackMs  * 0.001)));
    envReleaseCoeff = std::exp (-1.0f / (float) (sampleRate * (envReleaseMs * 0.001)));
    subEnvelopeBuffer.assign ((size_t) spec.maximumBlockSize, 0.0f);

    // Pre-allocate once here rather than inside process() - see the
    // comments on these members in the header.
    trackerScratch.setSize (1, (int) spec.maximumBlockSize);
    subScratch.setSize ((int) numChannels, (int) spec.maximumBlockSize);

    updateCurve();
    reset();
}

void DomeDSP::reset()
{
    subBandFilter.reset();
    subOsc.reset();
    toneFilter.reset();
    widthDelay.reset();
    prevSample = 0.0f;
    samplesSinceZeroCrossing = 0.0;
    trackedFreq = 55.0f;
    envState = 0.0f;
    subGateOpen = false;
}

void DomeDSP::updateCurve()
{
    // setDrive()/setSubBlend()/setCharacter() are called unconditionally
    // every processBlock(), whether or not the host actually moved
    // anything, and setSubBlend() alone used to trigger this twice per
    // block (once directly, once via updateToneFilter() indirection
    // elsewhere). Rebuilding a 1024-entry sin/tanh table is not free, so
    // skip it when nothing relevant changed. Fold mode (characterMode==1)
    // is exempt - its per-block instability drift means it's meant to
    // rebuild every call, and process() relies on that.
    if (characterMode != 1
        && characterMode == lastCurveCharacter
        && drive == lastCurveDrive
        && subBlend == lastCurveSubBlend)
        return;

    lastCurveDrive = drive;
    lastCurveSubBlend = subBlend;
    lastCurveCharacter = characterMode;

    // Sub Blend leans Fold/Slam harder as it's turned up, on top of
    // whatever Drive is already doing - Warm is deliberately left out of
    // this so it stays smooth and predictable regardless of Sub Blend.
    const float pushedDrive = juce::jlimit (0.0f, 1.0f, drive + subBlend * 0.35f);

    switch (characterMode)
    {
        // FOLD: sine-based wavefolder. At low Drive this is just a gentle
        // S-curve; past a certain point the sine argument runs past its
        // +-pi/2 turning points and starts folding back on itself, which is
        // what gives wavefolders their complex, clangy, semi-inharmonic
        // overtones (classic Buchla/West Coast synthesis technique). Bounded
        // to [-1, 1] automatically since it's just sin(), so there's no risk
        // of blowing up regardless of drive amount. Now also carries a slow
        // drifting instability on the fold amount, advanced once per block
        // in process(), so the harmonic content wanders over a few seconds
        // instead of sitting on one fixed curve - reads as unstable/
        // irregular rather than just "more distorted".
        case 1:
        {
            const float baseFold = 1.0f + pushedDrive * 9.0f; // pushed harder than before
            const float instability = 0.35f * std::sin (foldLfoPhase);
            const float foldAmount = juce::jmax (0.2f, baseFold * (1.0f + instability));
            for (int i = 0; i < curveSize; ++i)
            {
                const float x = (float) i / (float) (curveSize - 1) * 2.0f - 1.0f;
                curveTable[(size_t) i] = std::sin (x * foldAmount * juce::MathConstants<float>::halfPi);
            }
            break;
        }

        // SLAM: hard clip, pushed much harder than before - narrower
        // minimum threshold and steeper pre-gain for a genuinely brutal,
        // square-wave-like clip at high settings.
        case 2:
        {
            const float threshold = juce::jmax (0.04f, 1.0f - pushedDrive * 0.95f);
            const float preGain = 1.0f + pushedDrive * 14.0f;
            for (int i = 0; i < curveSize; ++i)
            {
                const float x = (float) i / (float) (curveSize - 1) * 2.0f - 1.0f;
                curveTable[(size_t) i] = juce::jlimit (-threshold, threshold, x * preGain) / threshold;
            }
            break;
        }

        // WARM (default): unchanged, and deliberately not affected by Sub
        // Blend's push - the original asymmetric tanh soft-clip:
        //   curve[i] = tanh(k*x)/tanh(k) * 0.9 + 0.06 * sin(x * pi)
        default:
        {
            driveK = drive * 60.0f + 1.0f;
            const float norm = std::tanh (driveK);
            for (int i = 0; i < curveSize; ++i)
            {
                const float x = (float) i / (float) (curveSize - 1) * 2.0f - 1.0f;
                curveTable[(size_t) i] = std::tanh (driveK * x) / norm * 0.9f
                                          + 0.06f * std::sin (x * juce::MathConstants<float>::pi);
            }
            break;
        }
    }
}

void DomeDSP::updateToneFilter()
{
    if (toneUser == lastToneUser && subBlend == lastToneSubBlend)
        return;

    lastToneUser = toneUser;
    lastToneSubBlend = subBlend;

    // Sub Blend nudges Tone's cutoff brighter as it's turned up - opening
    // the filter to let more of the (now harsher) saturated content
    // through, so the whole processed signal leans more aggressive.
    const float effectiveTone = juce::jlimit (0.0f, 1.0f, toneUser + subBlend * 0.3f);
    toneFilter.setCutoffFrequency (paramToFreq (effectiveTone));
}

float DomeDSP::saturate (float x) const
{
    // Look up into the precomputed curve (x expected roughly in [-1, 1];
    // clamp defensively since upstream gain-staging can push it wider).
    const float xClamped = juce::jlimit (-1.0f, 1.0f, x);
    const float pos = (xClamped + 1.0f) * 0.5f * (float) (curveSize - 1);
    const int i0 = (int) pos;
    const int i1 = juce::jmin (i0 + 1, curveSize - 1);
    const float frac = pos - (float) i0;
    return curveTable[(size_t) i0] + frac * (curveTable[(size_t) i1] - curveTable[(size_t) i0]);
}

void DomeDSP::process (juce::dsp::AudioBlock<float>& block, const juce::AudioBuffer<float>* sidechainBuffer)
{
    const auto numSamples = block.getNumSamples();
    const auto chans = block.getNumChannels();

    const bool useSidechain = sidechainBuffer != nullptr;

    // Advance Fold mode's instability drift once per block (see
    // updateCurve()) - only rebuilds the curve table when Fold is actually
    // selected, so Warm/Slam aren't paying for this.
    if (characterMode == 1)
    {
        foldLfoPhase += juce::MathConstants<float>::twoPi * foldLfoFreqHz * (float) numSamples / (float) sampleRate;
        if (foldLfoPhase > juce::MathConstants<float>::twoPi)
            foldLfoPhase -= juce::MathConstants<float>::twoPi;
        updateCurve();
    }

    // --- 1. Pitch-track the low band to drive the sub-oscillator ------
    // CAVEAT (please read): true polyphonic pitch tracking is a hard
    // problem and out of scope for this first pass. This uses a naive
    // zero-crossing detector on a low-passed copy of channel 0, which
    // works reasonably well on monophonic bass/808 material (the
    // intended use case) but WILL misbehave on chords, noisy signals, or
    // full mixes. If that's a problem in practice, the more robust
    // (and simpler to reason about) alternative is to drop the pitch
    // tracker entirely and just run the input through a fixed sub-octave
    // ring-modulator/octave-divider circuit instead - happy to swap this
    // in if the tracker proves unreliable on your material once you can
    // actually test it.
    bool gateJustOpened = false;
    {
        // Copy channel 0 into a scratch buffer and run it through the
        // low-pass tracker filter so zero-crossing detection sees the
        // fundamental, not high-frequency content riding on top of it.
        // Sourced from the sidechain input when the host has one routed
        // in (e.g. a kick track), so the sub triggers/tunes off that
        // instead of the main input - falls back to the main input
        // directly otherwise.
        // Reused buffer, sized in prepare() - never allocated here. Only
        // the first `numSamples` of it are touched even though it may be
        // sized for a larger maximum block.
        if (useSidechain)
            trackerScratch.copyFrom (0, 0, sidechainBuffer->getReadPointer (0), (int) numSamples);
        else
            trackerScratch.copyFrom (0, 0, block.getChannelPointer (0), (int) numSamples);
        juce::dsp::AudioBlock<float> trackerBlock (trackerScratch);
        trackerBlock = trackerBlock.getSubBlock (0, numSamples);
        juce::dsp::ProcessContextReplacing<float> trackerCtx (trackerBlock);
        subBandFilter.process (trackerCtx);

        auto* chData = trackerScratch.getReadPointer (0);
        for (size_t n = 0; n < numSamples; ++n)
        {
            const float s = chData[n];

            // Trigger envelope: gates the sub to the presence of low-band
            // energy in the same signal the pitch tracker already looks
            // at, so it only opens for bass-register content (a hi-hat
            // transient, for instance, is already filtered out by this
            // point). Fast attack snaps it on with each new hit; slower
            // release lets it tail off naturally rather than droning on
            // through silence or cutting off abruptly.
            const float rectified = std::abs (s);
            const float envCoeff = (rectified > envState) ? envAttackCoeff : envReleaseCoeff;
            envState = envCoeff * envState + (1.0f - envCoeff) * rectified;
            if (envState < 0.0008f) // floor out the tail so it reaches true silence
                envState = 0.0f;

            if (! subGateOpen && envState > 0.0f)
            {
                subGateOpen = true;
                gateJustOpened = true;
            }
            else if (subGateOpen && envState <= 0.0f)
            {
                subGateOpen = false;
            }

            subEnvelopeBuffer[(size_t) n] = envState;

            samplesSinceZeroCrossing += 1.0;
            if (prevSample < 0.0f && s >= 0.0f && samplesSinceZeroCrossing > 8.0)
            {
                const double periodSamples = samplesSinceZeroCrossing;
                const float freqHz = (float) (sampleRate / periodSamples);
                if (freqHz > 20.0f && freqHz < 400.0f) // plausible bass fundamental range
                    trackedFreq = freqHz;
                samplesSinceZeroCrossing = 0.0;
            }
            prevSample = s;
        }
        subFreqSmoothed.setTargetValue (trackedFreq * 0.5f); // one octave down
    }

    // Restart the sub-oscillator's phase whenever the gate opens on a new
    // hit, so each trigger starts clean from zero rather than picking up
    // mid-cycle from wherever the (silent) oscillator happened to be.
    if (gateJustOpened)
        subOsc.reset();

    // --- 2. Generate sub-oscillator signal into a reused scratch buffer -
    // (sized for the full channel count / max block size in prepare();
    // never allocated here - see the header comment on subScratch)
    subScratch.clear (0, (int) numSamples);
    {
        juce::dsp::AudioBlock<float> subBlock (subScratch);
        subBlock = subBlock.getSubBlock (0, numSamples);
        for (size_t n = 0; n < numSamples; ++n)
        {
            subOsc.setFrequency (subFreqSmoothed.getNextValue(), true);
            const float raw = subOsc.processSample (0.0f);

            // Sub grit: as Sub Blend increases, the sub tone itself leans
            // from a clean sine into a sine-wavefolded, more inharmonic
            // texture - not just louder, but thicker and more "engine"-
            // like. An original curve, independent of the CHARACTER
            // selector, so Sub Blend's behaviour stays predictable on its
            // own regardless of which character mode is active elsewhere.
            const float foldAmount = 1.0f + subBlend * 6.0f;
            const float gritty = std::sin (raw * foldAmount * juce::MathConstants<float>::halfPi);
            const float shaped = raw + subBlend * (gritty - raw);

            const float sample = shaped * subEnvelopeBuffer[(size_t) n];
            for (size_t ch = 0; ch < chans; ++ch)
                subBlock.getChannelPointer (ch)[n] = sample;
        }
        juce::dsp::ProcessContextReplacing<float> subCtx (subBlock);
        subGain.setGainLinear (subBlend);
        subGain.process (subCtx);
    }

    // --- 3. Sum input + sub, then saturate -----------------------------
    for (size_t ch = 0; ch < chans; ++ch)
    {
        auto* dst = block.getChannelPointer (ch);
        auto* subSrc = subScratch.getReadPointer ((int) juce::jmin (ch, (size_t) subScratch.getNumChannels() - 1));
        for (size_t n = 0; n < numSamples; ++n)
        {
            const float summed = dst[n] + subSrc[n];
            dst[n] = saturate (summed);
        }
    }

    // --- 4. Tone filter (post-saturation low-pass) ---------------------
    {
        juce::dsp::ProcessContextReplacing<float> ctx (block);
        toneFilter.process (ctx);
    }

    // --- 5. Width: short delay blended into the opposite channel -------
    // (mirrors the Web Audio version's simple delay-based widener;
    // intentionally subtle since sub content usually wants to stay
    // close to mono or it can get flabby/inconsistent on club systems)
    if (chans >= 2)
    {
        const float delayMs = width * 12.0f; // matches 0-0.012s range in JS version
        const float delaySamples = (float) (delayMs * 0.001 * sampleRate);

        auto* left  = block.getChannelPointer (0);
        auto* right = block.getChannelPointer (1);

        for (size_t n = 0; n < numSamples; ++n)
        {
            widthDelay.pushSample (0, left[n]);
            const float delayed = widthDelay.popSample (0, delaySamples);
            right[n] = 0.5f * right[n] + 0.5f * delayed + 0.5f * left[n] * (1.0f - width);
        }
    }

    // --- 6. Output gain --------------------------------------------------
    {
        juce::dsp::ProcessContextReplacing<float> ctx (block);
        outputGain.process (ctx);
    }
}
