#pragma once
#include <juce_dsp/juce_dsp.h>
#include <vector>

/**
    DomeDSP
    -------
    Direct port of the DOME Web Audio signal chain:

      input --> [Sub-Oscillator Blend] --> [Saturation Waveshaper]
             --> [Tone Filter (LP)]     --> [Width (stereo)] --> [Output Gain]

    Note on the sub-oscillator: unlike the browser demo (which generated a
    sub tone from a MIDI test note), an audio-effect plugin has no note
    information by default - it only sees an audio stream. So here, "Sub
    Blend" tracks the fundamental of the incoming signal via a simple
    envelope-followed sine at ideally one octave down, driven by a pitch
    tracker on the low band. This is a reasonable approximation, not a
    perfect pitch-tracked sub - see the comment in processBlock for the
    honest caveat and a simpler fallback approach if tracking proves
    unreliable on your material.

    Trigger behaviour: the sub-oscillator is gated by a fast-attack/
    slow-release envelope follower running on the same low-passed signal
    used for pitch tracking. This means it only sounds while there's
    actual low-band energy present in the input - it snaps on with each
    new hit and tails off naturally afterwards, rather than droning
    continuously in the background regardless of what's playing. The
    oscillator's phase is also reset on each new trigger so every hit
    starts clean instead of picking up wherever it happened to be.

    Sub Blend does double duty: besides the sub-oscillator's level, it
    also crossfades the sub tone from a clean sine into a sine-wavefolded,
    grittier texture as it's turned up - so higher settings aren't just
    louder, they're thicker and more aggressive.

    Sidechain: if the host has the plugin's sidechain input bus enabled
    and routed, the pitch tracker and trigger envelope read from the
    sidechain signal instead of the main input - e.g. sidechain a kick
    track in to trigger and tune the sub precisely off the kick, while the
    main input (your bass/808) still gets the sub summed into it as usual.
    Falls back to tracking the main input directly whenever no sidechain
    is connected, so existing use is unaffected.
*/
class DomeDSP
{
public:
    DomeDSP() = default;

    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();

    // Parameter setters (0-1 normalised, matching the on-screen knobs)
    // Sub Blend does triple duty: level, grit crossfade on the sub tone
    // itself (see below), and now also pushes Drive/Fold/Slam and Tone to
    // read more aggressively as it's turned up - Warm is intentionally
    // exempt so it stays smooth regardless of Sub Blend.
    void setDrive (float v01)  { drive  = v01; updateCurve(); }
    void setSubBlend (float v01) { subBlend = v01; updateCurve(); updateToneFilter(); }
    void setTone (float v01)  { toneUser = v01; updateToneFilter(); }
    void setWidth (float v01) { width = v01; }
    void setOutputDb (float v01) { outputGain.setGainDecibels (paramToDb (v01)); }

    // Distortion character: which of the 3 curve shapes saturate() uses.
    // 0 = Warm (smooth harmonic saturation, unaffected by Sub Blend's
    // push), 1 = Fold (sine wavefolder with a slow drifting instability -
    // metallic/inharmonic/unstable), 2 = Slam (hard clip, pushed hard).
    // Drive still controls intensity within whichever mode is selected.
    void setCharacter (int modeIndex) { characterMode = modeIndex; updateCurve(); }

    void process (juce::dsp::AudioBlock<float>& block, const juce::AudioBuffer<float>* sidechainBuffer = nullptr);

    static float paramToFreq (float t01) { return 200.0f * std::pow (40.0f, t01); }
    static float paramToDb   (float t01) { return -24.0f + t01 * 30.0f; }

private:
    void updateCurve();
    void updateToneFilter();
    float saturate (float x) const;

    double sampleRate = 44100.0;
    int numChannels = 2;

    // Parameters
    float drive = 0.30f;
    float subBlend = 0.40f;
    float width = 0.20f;
    float toneUser = 0.55f; // raw Tone knob value, before Sub Blend's push
    int characterMode = 0; // 0 = Warm, 1 = Fold, 2 = Slam

    // Curve-table rebuild is not free (curveSize sin/tanh calls), and the
    // processor calls setDrive()/setSubBlend()/setCharacter() every single
    // block regardless of whether the host actually moved anything. These
    // remember the last values updateCurve()/updateToneFilter() actually
    // ran with, so a block with unchanged params skips the rebuild instead
    // of doing it twice (once from setDrive, once from setSubBlend) on
    // every block for the plugin's entire lifetime. Fold mode's per-block
    // drift bypasses this intentionally (see process()).
    float lastCurveDrive = -1.0f;
    float lastCurveSubBlend = -1.0f;
    int lastCurveCharacter = -1;
    float lastToneUser = -1.0f;
    float lastToneSubBlend = -1.0f;

    // Fold mode's instability: a slow drift on the fold amount so its
    // harmonic content isn't static - advanced once per block in process().
    static constexpr float foldLfoFreqHz = 0.4f;
    float foldLfoPhase = 0.0f;

    // Saturation: precomputed tanh-based curve, same shape as the JS version
    static constexpr int curveSize = 1024;
    std::array<float, curveSize> curveTable {};
    float driveK = 1.0f;

    // Sub-oscillator path: simple one-pole low band extraction +
    // zero-crossing octave-down square/sine approximation.
    juce::dsp::LinkwitzRileyFilter<float> subBandFilter; // isolates low content to track
    juce::dsp::Oscillator<float> subOsc { [] (float x) { return std::sin (x); } };
    juce::LinearSmoothedValue<float> subFreqSmoothed { 55.0f };
    juce::dsp::Gain<float> subGain;

    double lastZeroCrossingTime = 0.0;
    double samplesSinceZeroCrossing = 0.0;
    float prevSample = 0.0f;
    float trackedFreq = 55.0f;

    // Trigger envelope: gates the sub-oscillator to the presence of
    // low-band energy instead of letting it run continuously. Fixed
    // attack/release times for now (fast on, slower tail-off) - could be
    // exposed as knobs later if fixed timing proves too rigid.
    static constexpr float envAttackMs = 3.0f;
    static constexpr float envReleaseMs = 120.0f;
    float envAttackCoeff = 0.0f;
    float envReleaseCoeff = 0.0f;
    float envState = 0.0f;
    bool subGateOpen = false;
    std::vector<float> subEnvelopeBuffer;

    // Scratch buffers reused every block instead of being heap-allocated
    // inside process() - sized once in prepare(). Audio-thread allocation
    // is a real-time-safety hazard (the allocator can block on a lock or
    // trigger a page fault), so nothing in process() should new/resize
    // memory once the plugin is running.
    juce::AudioBuffer<float> trackerScratch;
    juce::AudioBuffer<float> subScratch;

    // Tone + width + output
    juce::dsp::LinkwitzRileyFilter<float> toneFilter;
    juce::dsp::DelayLine<float> widthDelay { 4096 };
    juce::dsp::Gain<float> outputGain;
};
