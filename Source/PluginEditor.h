#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

class DomeLookAndFeel : public juce::LookAndFeel_V4
{
public:
    DomeLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                            float sliderPosProportional, float rotaryStartAngle,
                            float rotaryEndAngle, juce::Slider&) override;
};

/**
    CrackedGlassScope
    -----------------
    A scrolling waveform display that paints *only* the glowing waveform
    trace and nothing else - no background fill. It's meant to sit directly
    over the cracked-glass panel already present in the plugin's own
    background artwork, so the trace reads as light coming through the
    crack rather than a separate meter box bolted on top of the design.

    Deliberately API-compatible with the juce::AudioVisualiserComponent
    calls it replaces (setBufferSize / setSamplesPerBlock / pushBuffer) so
    the editor's timer callback didn't need to change.
*/
class CrackedGlassScope : public juce::Component
{
public:
    CrackedGlassScope() { setBufferSize (numSlots); setOpaque (false); }

    void setBufferSize (int newNumSlots)
    {
        numSlots = juce::jmax (2, newNumSlots);
        minBuffer.assign ((size_t) numSlots, 0.0f);
        maxBuffer.assign ((size_t) numSlots, 0.0f);
    }

    void setSamplesPerBlock (int newSamplesPerBlock) noexcept
    {
        samplesPerBlock = juce::jmax (1, newSamplesPerBlock);
    }

    void setGlowColour (juce::Colour newColour) noexcept { glowColour = newColour; }

    // Same shape as AudioVisualiserComponent::pushBuffer - accepts a
    // (mono) buffer of raw samples and folds them into the scrolling
    // min/max envelope shown by paint().
    void pushBuffer (const juce::AudioBuffer<float>& buffer)
    {
        pushSamples (buffer.getReadPointer (0), buffer.getNumSamples());
    }

    void pushSamples (const float* data, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float s = data[i];
            currentMin = juce::jmin (currentMin, s);
            currentMax = juce::jmax (currentMax, s);

            if (++subSampleCount >= samplesPerBlock)
            {
                pushSlot (currentMin, currentMax);
                currentMin = 1.0f;
                currentMax = -1.0f;
                subSampleCount = 0;
            }
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        if (numSlots < 2)
            return;

        const auto bounds = getLocalBounds().toFloat();
        const float midY = bounds.getCentreY();
        const float halfH = juce::jmax (1.0f, bounds.getHeight() * 0.5f - 2.0f);
        const float xStep = bounds.getWidth() / (float) (numSlots - 1);

        // Min/max envelope, drawn as a single filled shape (out along the
        // top edge, back along the bottom edge) - the classic thick
        // waveform silhouette rather than a single thin plotted line.
        juce::Path envelope;
        for (int i = 0; i < numSlots; ++i)
        {
            const float x = bounds.getX() + xStep * (float) i;
            const float y = midY - maxBuffer[(size_t) i] * halfH;
            if (i == 0)
                envelope.startNewSubPath (x, y);
            else
                envelope.lineTo (x, y);
        }
        for (int i = numSlots - 1; i >= 0; --i)
        {
            const float x = bounds.getX() + xStep * (float) i;
            const float y = midY - minBuffer[(size_t) i] * halfH;
            envelope.lineTo (x, y);
        }
        envelope.closeSubPath();

        // Glow: widened, near-transparent copies stacked behind the crisp
        // shape - same trick as the knob indicator, since Graphics has no
        // built-in blur. This is what makes it read as light glowing up
        // through the crack rather than a flat plotted trace.
        for (int layer = 5; layer >= 1; --layer)
        {
            g.setColour (glowColour.withAlpha (0.09f * (float) layer));
            g.strokePath (envelope, juce::PathStrokeType (2.0f + (float) layer * 3.0f));
        }

        g.setColour (glowColour.withAlpha (0.8f));
        g.fillPath (envelope);

        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.strokePath (envelope, juce::PathStrokeType (1.0f));
    }

private:
    void pushSlot (float mn, float mx)
    {
        for (int i = 0; i < numSlots - 1; ++i)
        {
            minBuffer[(size_t) i] = minBuffer[(size_t) i + 1];
            maxBuffer[(size_t) i] = maxBuffer[(size_t) i + 1];
        }
        minBuffer[(size_t) (numSlots - 1)] = mn;
        maxBuffer[(size_t) (numSlots - 1)] = mx;
    }

    int numSlots = 256;
    int samplesPerBlock = 128;
    int subSampleCount = 0;
    float currentMin = 1.0f;
    float currentMax = -1.0f;
    std::vector<float> minBuffer, maxBuffer;
    juce::Colour glowColour { juce::Colours::red };
};

class DomeAudioProcessorEditor : public juce::AudioProcessorEditor,
                                  private juce::Timer
{
public:
    explicit DomeAudioProcessorEditor (DomeAudioProcessor&);
    ~DomeAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    DomeAudioProcessor& processorRef;
    DomeLookAndFeel lookAndFeel;

    // User-supplied redesign artwork (embedded PNG), drawn as a background
    // layer behind the functional (vector-drawn) knobs/scope/text, which
    // stay on top so they remain interactive and can animate with real
    // parameter values - a flat image can't rotate a knob on its own.
    juce::Image backgroundImage;

    // Scrolling waveform of the plugin's output, so you can see the signal
    // as it's being altered rather than just hearing it. Drained from the
    // processor's lock-free FIFO on this UI timer - never touched from the
    // audio thread. Paints only the glowing trace itself (see
    // CrackedGlassScope above) so it reads as coming through the cracked
    // glass panel in the background artwork underneath it.
    CrackedGlassScope waveformScope;

    // Distortion character mode - paired visually above the Drive knob,
    // since Drive controls its intensity.
    juce::ComboBox characterSelector;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> characterAttachment;

    struct KnobWithLabel
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    KnobWithLabel driveKnob, subKnob, toneKnob, widthKnob, outputKnob;

    void setupKnob (KnobWithLabel& k, const juce::String& labelText,
                     const juce::String& paramID, juce::AudioProcessorValueTreeState& apvts);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DomeAudioProcessorEditor)
};
