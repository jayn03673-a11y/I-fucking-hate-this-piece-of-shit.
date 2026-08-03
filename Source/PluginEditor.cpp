#include "PluginEditor.h"
#include "BinaryData.h"

// ---------------------------------------------------------------------
// Look and feel: near-black chassis, hellish red accents.
// ---------------------------------------------------------------------
namespace DomeColours
{
    const juce::Colour chassis   { 0xff0f0505 };
    const juce::Colour panel     { 0xff2a0e0e };
    const juce::Colour metal     { 0xff402626 };
    const juce::Colour ember     { 0xffaa1414 };
    const juce::Colour emberHi   { 0xffff2b2b };
    const juce::Colour cold      { 0xffa8797a };
    const juce::Colour ivory     { 0xfff0e0d8 };
}

DomeLookAndFeel::DomeLookAndFeel()
{
    setColour (juce::Slider::textBoxTextColourId, DomeColours::ivory);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, DomeColours::ivory);
}

void DomeLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                         float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                                         juce::Slider&)
{
    auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (6.0f);
    auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) / 2.0f;
    auto centre = bounds.getCentre();
    auto angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    // knob body
    g.setColour (DomeColours::metal);
    g.fillEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
    g.setColour (juce::Colours::black);
    g.drawEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f, 1.0f);

    // indicator line
    juce::Path indicator;
    const float indicatorLength = radius * 0.75f;
    indicator.addRoundedRectangle (-1.5f, -indicatorLength, 3.0f, indicatorLength * 0.5f, 1.5f);
    const auto indicatorTransform = juce::AffineTransform::rotation (angle).translated (centre);

    // Glow behind the line only - nothing else about the knob changes.
    // Several widened, near-transparent copies of the same shape stacked
    // behind the crisp one approximate a soft neon bloom (JUCE's Graphics
    // has no real blur), so the pointer itself reads as lit rather than
    // just a flat coloured bar.
    for (int layer = 4; layer >= 1; --layer)
    {
        const float widen = (float) layer * 1.6f;
        juce::Path glow;
        glow.addRoundedRectangle (-1.5f - widen, -indicatorLength - widen * 0.5f,
                                   3.0f + widen * 2.0f, indicatorLength * 0.5f + widen,
                                   1.5f + widen);
        g.setColour (DomeColours::emberHi.withAlpha (0.05f * (float) layer));
        g.fillPath (glow, indicatorTransform);
    }

    g.setColour (DomeColours::emberHi);
    g.fillPath (indicator, indicatorTransform);
}

// ---------------------------------------------------------------------
// Editor
// ---------------------------------------------------------------------
DomeAudioProcessorEditor::DomeAudioProcessorEditor (DomeAudioProcessor& p)
    : AudioProcessorEditor (&p), processorRef (p)
{
    setLookAndFeel (&lookAndFeel);

    // NOTE: BinaryData's generated symbol name is derived from the
    // resource file's name - this expects the new artwork added to the
    // project as "dome_background.jpg" (see Resources/ and the build
    // instructions). Rename here too if you add it under a different name.
    backgroundImage = juce::ImageCache::getFromMemory (BinaryData::dome_background_jpg,
                                                         BinaryData::dome_background_jpgSize);

    setupKnob (driveKnob,  "DRIVE",     DomeAudioProcessor::driveParamID,  processorRef.apvts);
    setupKnob (subKnob,    "SUB BLEND", DomeAudioProcessor::subParamID,    processorRef.apvts);
    setupKnob (toneKnob,   "TONE",      DomeAudioProcessor::toneParamID,   processorRef.apvts);
    setupKnob (widthKnob,  "WIDTH",     DomeAudioProcessor::widthParamID,  processorRef.apvts);
    setupKnob (outputKnob, "OUTPUT",    DomeAudioProcessor::outputParamID, processorRef.apvts);

    // ~0.7s visible window at typical sample rates (256 columns x 128
    // samples/column). Purely a visual aid, not a precision meter, so this
    // doesn't need to track the actual project sample rate.
    waveformScope.setBufferSize (256);
    waveformScope.setSamplesPerBlock (128);
    waveformScope.setGlowColour (DomeColours::emberHi);
    addAndMakeVisible (waveformScope);

    characterSelector.addItem ("WARM", 1);
    characterSelector.addItem ("FOLD", 2);
    characterSelector.addItem ("SLAM", 3);
    characterSelector.setColour (juce::ComboBox::backgroundColourId, DomeColours::metal);
    characterSelector.setColour (juce::ComboBox::textColourId, DomeColours::ivory);
    characterSelector.setColour (juce::ComboBox::outlineColourId, juce::Colours::black);
    characterSelector.setColour (juce::ComboBox::arrowColourId, DomeColours::emberHi);
    addAndMakeVisible (characterSelector);
    characterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processorRef.apvts, DomeAudioProcessor::characterParamID, characterSelector);

    setSize (560, 350);
    startTimerHz (30);
}

DomeAudioProcessorEditor::~DomeAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void DomeAudioProcessorEditor::timerCallback()
{
    auto& fifo = processorRef.visualiserFifo;
    const int numReady = fifo.getNumReady();
    if (numReady <= 0)
        return;

    int start1, size1, start2, size2;
    fifo.prepareToRead (numReady, start1, size1, start2, size2);

    juce::AudioBuffer<float> temp (1, numReady);
    auto* dest = temp.getWritePointer (0);

    if (size1 > 0)
        juce::FloatVectorOperations::copy (dest, processorRef.visualiserFifoBuffer.data() + start1, size1);
    if (size2 > 0)
        juce::FloatVectorOperations::copy (dest + size1, processorRef.visualiserFifoBuffer.data() + start2, size2);

    fifo.finishedRead (size1 + size2);

    waveformScope.pushBuffer (temp);
    repaint(); // keeps the Drive/Sub Blend glow in sync with live values
}

void DomeAudioProcessorEditor::setupKnob (KnobWithLabel& k, const juce::String& labelText,
                                           const juce::String& paramID, juce::AudioProcessorValueTreeState& apvts)
{
    k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 18);
    k.slider.setColour (juce::Slider::rotarySliderFillColourId, DomeColours::ember);
    addAndMakeVisible (k.slider);

    k.label.setText (labelText, juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (juce::Font (11.0f, juce::Font::bold));
    addAndMakeVisible (k.label);

    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, paramID, k.slider);
}

void DomeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (DomeColours::chassis);

    g.setColour (DomeColours::panel);
    g.fillRoundedRectangle (getLocalBounds().reduced (8).toFloat(), 6.0f);

    // Your redesigned background artwork, stretched to fill the window.
    if (backgroundImage.isValid())
        g.drawImage (backgroundImage, getLocalBounds().toFloat());

    // Reactive glow behind Drive and Sub Blend - drawn here (not in the
    // LookAndFeel) so it isn't clipped to the knob's own small bounds.
    // Layered translucent circles approximate a soft bloom, since JUCE's
    // Graphics has no built-in blur for paths. Intensity and radius scale
    // with each knob's current value, so it visibly lights up as you turn
    // it up rather than being purely decorative.
    auto drawKnobGlow = [&] (juce::Component& knob, float value01)
    {
        const auto centre = knob.getBounds().toFloat().getCentre();
        const float baseRadius = juce::jmin (knob.getWidth(), knob.getHeight()) * 0.5f;
        const float glowRadius = baseRadius * (1.4f + value01 * 1.1f);
        constexpr int layers = 7;
        for (int i = layers; i >= 1; --i)
        {
            const float t = (float) i / (float) layers;
            const float layerRadius = baseRadius + (glowRadius - baseRadius) * t;
            const float layerAlpha = (0.12f + value01 * 0.5f) * (1.0f - t) * (1.0f - t);
            g.setColour (DomeColours::emberHi.withAlpha (layerAlpha));
            g.fillEllipse (centre.x - layerRadius, centre.y - layerRadius, layerRadius * 2.0f, layerRadius * 2.0f);
        }
    };

    drawKnobGlow (driveKnob.slider,
                   (float) processorRef.apvts.getRawParameterValue (DomeAudioProcessor::driveParamID)->load());
    drawKnobGlow (subKnob.slider,
                   (float) processorRef.apvts.getRawParameterValue (DomeAudioProcessor::subParamID)->load());

    g.setColour (DomeColours::ivory);
    g.setFont (juce::Font (24.0f, juce::Font::bold).withExtraKerningFactor (0.08f));
    g.drawText ("DOME", getLocalBounds().removeFromTop (50).withTrimmedLeft (24), juce::Justification::centredLeft);

    g.setColour (DomeColours::cold);
    g.setFont (juce::Font (10.0f));
    g.drawText ("SUB SATURATION MODULE", getLocalBounds().removeFromTop (50).withTrimmedLeft (24).withTrimmedTop (28),
                juce::Justification::centredLeft);
}

void DomeAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (24);
    area.removeFromTop (44); // header space

    waveformScope.setBounds (area.removeFromTop (80));
    area.removeFromTop (14); // gap before the character/knob controls

    const int knobWidth = area.getWidth() / 5;

    // Character mode selector sits directly above the Drive knob, since
    // Drive controls its intensity - the two read as one paired control.
    auto controlStrip = area.removeFromTop (28);
    characterSelector.setBounds (controlStrip.removeFromLeft (knobWidth).reduced (6, 2));
    area.removeFromTop (8); // gap before the knob row

    auto layoutKnob = [&] (KnobWithLabel& k, juce::Rectangle<int> slot)
    {
        k.label.setBounds (slot.removeFromTop (16));
        k.slider.setBounds (slot.reduced (6));
    };

    layoutKnob (driveKnob,  area.removeFromLeft (knobWidth));
    layoutKnob (subKnob,    area.removeFromLeft (knobWidth));
    layoutKnob (toneKnob,   area.removeFromLeft (knobWidth));
    layoutKnob (widthKnob,  area.removeFromLeft (knobWidth));
    layoutKnob (outputKnob, area.removeFromLeft (knobWidth));
}
