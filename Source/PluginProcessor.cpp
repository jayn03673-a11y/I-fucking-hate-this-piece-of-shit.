#include "PluginProcessor.h"
#include "PluginEditor.h"

DomeAudioProcessor::DomeAudioProcessor()
    : AudioProcessor (BusesProperties()
                           .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                           .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                           .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout DomeAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        driveParamID, "Drive", juce::NormalisableRange<float> (0.0f, 1.0f), 0.30f));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        subParamID, "Sub Blend", juce::NormalisableRange<float> (0.0f, 1.0f), 0.40f));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        toneParamID, "Tone", juce::NormalisableRange<float> (0.0f, 1.0f), 0.55f));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        widthParamID, "Width", juce::NormalisableRange<float> (0.0f, 1.0f), 0.20f));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        outputParamID, "Output", juce::NormalisableRange<float> (0.0f, 1.0f), 0.72f));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        characterParamID, "Character", juce::StringArray { "Warm", "Fold", "Slam" }, 0));

    return { params.begin(), params.end() };
}

void DomeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = (juce::uint32) samplesPerBlock;
    spec.numChannels = (juce::uint32) getTotalNumOutputChannels();

    dsp.prepare (spec);
}

void DomeAudioProcessor::releaseResources()
{
}

bool DomeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();
    const auto set = layouts.getMainOutputChannelSet();
    if (set != mono && set != stereo)
        return false;

    // Sidechain input (bus index 1) can be switched off entirely, or mono/
    // stereo when the host has it enabled and routed.
    const auto sideChainSet = layouts.getChannelSet (true, 1);
    if (! sideChainSet.isDisabled() && sideChainSet != mono && sideChainSet != stereo)
        return false;

    return true;
}

void DomeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    // Pull current parameter values each block (cheap; params are atomics)
    dsp.setDrive     (apvts.getRawParameterValue (driveParamID)->load());
    dsp.setSubBlend  (apvts.getRawParameterValue (subParamID)->load());
    dsp.setTone      (apvts.getRawParameterValue (toneParamID)->load());
    dsp.setWidth     (apvts.getRawParameterValue (widthParamID)->load());
    dsp.setOutputDb  (apvts.getRawParameterValue (outputParamID)->load());
    dsp.setCharacter ((int) apvts.getRawParameterValue (characterParamID)->load());

    // `buffer` holds all buses concatenated when the sidechain is enabled,
    // so the main in/out bus needs to be sliced out explicitly rather than
    // assumed to be the whole thing.
    auto mainBuffer = getBusBuffer (buffer, true, 0);
    auto sidechainBuffer = getBusBuffer (buffer, true, 1);
    const bool sidechainActive = sidechainBuffer.getNumChannels() > 0
                                    && sidechainBuffer.getNumSamples() >= mainBuffer.getNumSamples();

    juce::dsp::AudioBlock<float> block (mainBuffer);
    dsp.process (block, sidechainActive ? &sidechainBuffer : nullptr);

    // Feed the waveform display with the post-processing (altered) signal,
    // channel 0 only - realtime-safe, no allocation, no GUI code touched.
    {
        const int numSamplesToPush = mainBuffer.getNumSamples();
        auto* channelData = mainBuffer.getReadPointer (0);

        int start1, size1, start2, size2;
        visualiserFifo.prepareToWrite (numSamplesToPush, start1, size1, start2, size2);

        if (size1 > 0)
            juce::FloatVectorOperations::copy (visualiserFifoBuffer.data() + start1, channelData, size1);
        if (size2 > 0)
            juce::FloatVectorOperations::copy (visualiserFifoBuffer.data() + start2, channelData + size1, size2);

        visualiserFifo.finishedWrite (size1 + size2);
    }
}

juce::AudioProcessorEditor* DomeAudioProcessor::createEditor()
{
    return new DomeAudioProcessorEditor (*this);
}

void DomeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void DomeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

// This creates the actual plugin instance for the various formats JUCE builds
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DomeAudioProcessor();
}
