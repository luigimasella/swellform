#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "dsp/SwellEngine.h"

#include <atomic>

namespace ParamIDs
{
    inline constexpr auto sensitivity = "sens";
    inline constexpr auto attack      = "attack";
    inline constexpr auto decay       = "decay";
    inline constexpr auto curve       = "curve";
    inline constexpr auto continuous  = "continuous";
    inline constexpr auto compressor  = "compressor";
    inline constexpr auto blend       = "blend";
    inline constexpr auto volume      = "volume";
    inline constexpr auto trigger     = "trigger";
    inline constexpr auto poly        = "poly";
    inline constexpr auto lookahead   = "lookahead";
}

class SwellformProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    SwellformProcessor();
    ~SwellformProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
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

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    //== Editor helpers (lock-free, callable from the message thread) ==========
    /** Fire the envelope from the UI footswitch (picked up at the next audio block). */
    void requestTrigger() noexcept { uiTriggerRequest.store (true); }
    /** Total number of envelope triggers so far (plucks, MIDI, manual). */
    int getTriggerCount() const noexcept { return engine.getTriggerCount(); }
    /** Highest envelope level since the last call, for the scope. */
    float popEnvelopeDisplayLevel() noexcept { return envelopeDisplayLevel.exchange (0.0f); }

    juce::AudioProcessorValueTreeState apvts;

private:
    void timerCallback() override;
    swell::EngineParams readParams() const;

    swell::SwellEngine engine;

    std::atomic<float>* sensParam = nullptr;
    std::atomic<float>* attackParam = nullptr;
    std::atomic<float>* decayParam = nullptr;
    std::atomic<float>* curveParam = nullptr;
    std::atomic<float>* continuousParam = nullptr;
    std::atomic<float>* compressorParam = nullptr;
    std::atomic<float>* blendParam = nullptr;
    std::atomic<float>* volumeParam = nullptr;
    std::atomic<float>* polyParam = nullptr;
    std::atomic<float>* lookaheadParam = nullptr;
    juce::AudioParameterBool* triggerParam = nullptr;

    bool lastTriggerState = false;
    std::atomic<bool> triggerConsumed { false };
    std::atomic<bool> uiTriggerRequest { false };
    std::atomic<float> envelopeDisplayLevel { 0.0f };

    void updateDisplayLevel() noexcept;

    // Lookahead / latency. The message thread (timer) owns setLatencySamples; the
    // audio thread picks the new delay up from requestedLookahead.
    int lookaheadSamplesForCurrentRate() const;
    void applyLookaheadIfChanged();
    std::atomic<int> requestedLookahead { 0 };
    int reportedLookahead = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwellformProcessor)
};
