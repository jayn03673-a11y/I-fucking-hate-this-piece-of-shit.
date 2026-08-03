#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "DomeDSP.h"

class DomeAudioProcessor : public juce::AudioProcessor
{
public:
    DomeAudioProcessor();
    ~DomeAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "DOME"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // Feeds the editor's waveform display. The audio thread only ever
    // writes to this (via AbstractFifo's lock-free write side); the editor
    // reads it on a UI timer, so there's no locking and no GUI code is
    // ever touched from the audio thread.
    static constexpr int visualiserFifoSize = 4096;
    juce::AbstractFifo visualiserFifo { visualiserFifoSize };
    std::array<float, visualiserFifoSize> visualiserFifoBuffer {};

    // Parameter IDs - shared with the editor for attaching sliders
    static constexpr auto driveParamID     = "drive";
    static constexpr auto subParamID       = "sub";
    static constexpr auto toneParamID      = "tone";
    static constexpr auto widthParamID     = "width";
    static constexpr auto outputParamID    = "output";
    static constexpr auto characterParamID = "character";

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    DomeDSP dsp;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DomeAudioProcessor)
};
