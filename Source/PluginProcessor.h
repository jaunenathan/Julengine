#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <memory>

#include "PitchEngine.h"

class JulengineProcessor : public juce::AudioProcessor
{
public:
    JulengineProcessor();
    ~JulengineProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "julengine"; }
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

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static uint16_t scaleMask (int scaleIndex);
    static const juce::StringArray& scaleNames();
    static const juce::StringArray& keyNames();

    juce::AudioProcessorValueTreeState apvts;

    // Written by the audio thread, read by the UI.
    std::atomic<float> detectedHz { 0.0f };   // 0 = no voice detected
    std::atomic<float> currentShift { 0.0f }; // applied correction, in semitones
    std::atomic<float> inputLevelDb { -100.0f };

    // Plays the embedded sound clip (called by the UI when a knob reaches its maximum).
    void triggerOvenis() { ovenisRequest.store (true); }

private:
    void loadOvenis();
    void mixOvenis (juce::AudioBuffer<float>& buffer, int numCh, int numSamples);

    juce::AudioBuffer<float> ovenis;  // decoded once at startup
    double ovenisRate = 44100.0;
    double ovenisPos = -1.0;          // < 0: not playing
    std::atomic<bool> ovenisRequest { false };
    void selectVoice (int voice);

    std::array<std::unique_ptr<jul::PitchCorrector>, 4> engines;
    int activeVoice = -1;
    double fs = 48000.0;

    juce::AudioBuffer<float> dryDelay; // delays the dry signal to line up with the processed one
    int dryWrite = 0;
    int dryDelaySamples = 0;
    std::vector<float> mono, wet;
    float levelSmooth = 0.0f;

    std::atomic<float>* pKey = nullptr;
    std::atomic<float>* pScale = nullptr;
    std::atomic<float>* pRetune = nullptr;
    std::atomic<float>* pTranspose = nullptr;
    std::atomic<float>* pVoice = nullptr;
    std::atomic<float>* pMix = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JulengineProcessor)
};
