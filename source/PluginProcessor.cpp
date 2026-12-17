#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr float kMinTimeMs = static_cast<float> (swell::AttackDecayEnvelope::kMinTimeMs);
    constexpr float kMaxTimeMs = static_cast<float> (swell::AttackDecayEnvelope::kMaxTimeMs);
    constexpr float kMinVolumeDb = -60.0f; // treated as -inf
    constexpr float kMaxVolumeDb = 13.0f;

    /** Logarithmic 4 ms .. 8 s range. */
    juce::NormalisableRange<float> makeTimeRange()
    {
        return { kMinTimeMs, kMaxTimeMs,
                 [] (float start, float end, float norm) { return start * std::pow (end / start, norm); },
                 [] (float start, float end, float value) { return std::log (value / start) / std::log (end / start); },
                 [] (float start, float end, float value) { return juce::jlimit (start, end, value); } };
    }

    juce::String formatTime (float ms)
    {
        return ms < 1000.0f ? juce::String (ms, ms < 100.0f ? 1 : 0) + " ms"
                            : juce::String (ms / 1000.0f, 2) + " s";
    }

    float parseTime (const juce::String& text)
    {
        const auto t = text.trim().toLowerCase();
        const auto value = t.getFloatValue();
        if (t.endsWith ("ms"))
            return value;
        if (t.endsWith ("s"))
            return value * 1000.0f;
        return value;
    }
}

SwellformProcessor::SwellformProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SwellformState", createParameterLayout())
{
    sensParam       = apvts.getRawParameterValue (ParamIDs::sensitivity);
    attackParam     = apvts.getRawParameterValue (ParamIDs::attack);
    decayParam      = apvts.getRawParameterValue (ParamIDs::decay);
    curveParam      = apvts.getRawParameterValue (ParamIDs::curve);
    continuousParam = apvts.getRawParameterValue (ParamIDs::continuous);
    compressorParam = apvts.getRawParameterValue (ParamIDs::compressor);
    blendParam      = apvts.getRawParameterValue (ParamIDs::blend);
    volumeParam     = apvts.getRawParameterValue (ParamIDs::volume);
    polyParam       = apvts.getRawParameterValue (ParamIDs::poly);
    lookaheadParam  = apvts.getRawParameterValue (ParamIDs::lookahead);
    triggerParam    = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (ParamIDs::trigger));
    jassert (triggerParam != nullptr);

    startTimerHz (30);
}

SwellformProcessor::~SwellformProcessor()
{
    stopTimer();
}

juce::AudioProcessorValueTreeState::ParameterLayout SwellformProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    const auto percent = AudioParameterFloatAttributes()
                             .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; });

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::sensitivity, 1 }, "Sens",
                                                       NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, percent));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::attack, 1 }, "Attack", makeTimeRange(), 300.0f,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= kMinTimeMs * 1.0001f ? String ("Off") : formatTime (v); })
            .withValueFromStringFunction ([] (const String& s) { return s.trim().equalsIgnoreCase ("off") ? kMinTimeMs : parseTime (s); })));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::decay, 1 }, "Decay", makeTimeRange(), kMaxTimeMs,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v >= kMaxTimeMs * 0.9999f ? String ("Off (hold)") : formatTime (v); })
            .withValueFromStringFunction ([] (const String& s) { return s.trim().startsWithIgnoreCase ("off") ? kMaxTimeMs : parseTime (s); })));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::curve, 1 }, "Curve",
                                                        StringArray { "Linear", "Parabolic", "S-Curve" }, 1));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::continuous, 1 }, "Continuous Envelope", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::compressor, 1 }, "Compressor", true));

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::blend, 1 }, "Blend",
                                                       NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, percent));

    NormalisableRange<float> volumeRange (kMinVolumeDb, kMaxVolumeDb, 0.1f);
    volumeRange.setSkewForCentre (-12.0f);
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::volume, 1 }, "Volume", volumeRange, 0.0f,
        AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= kMinVolumeDb ? String ("-inf dB") : String (v, 1) + " dB"; })));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::trigger, 1 }, "Trigger", false));

    // Added after the step-1 parameters so existing parameter indices stay the same for hosts.
    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::poly, 1 }, "Poly", false,
        AudioParameterBoolAttributes().withStringFromValueFunction ([] (bool on, int) { return on ? String ("Poly") : String ("Mono"); })));

    // Audio-path delay (Mono mode; Poly always uses 10 ms) so the envelope can close
    // before the pick transient arrives. Reported to the host as latency, so it is not automatable.
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::lookahead, 1 }, "Lookahead",
        NormalisableRange<float> (0.0f, (float) swell::SwellEngine::kMaxLookaheadMs, 0.1f), 5.0f,
        AudioParameterFloatAttributes()
            .withAutomatable (false)
            .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " ms"; })));

    return layout;
}

void SwellformProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate);
    engine.setParams (readParams(), true);

    const int lookahead = lookaheadSamplesForCurrentRate();
    engine.setLookaheadSamples (lookahead);
    requestedLookahead.store (lookahead);
    reportedLookahead = lookahead;
    setLatencySamples (lookahead);
    lastTriggerState = triggerParam->get();
}

bool SwellformProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

swell::EngineParams SwellformProcessor::readParams() const
{
    swell::EngineParams p;
    p.sensitivity  = sensParam->load() * 0.01f;
    p.attackMs     = attackParam->load();
    p.decayMs      = decayParam->load();
    p.curve        = static_cast<swell::Curve> (juce::jlimit (0, 2, static_cast<int> (curveParam->load())));
    p.continuous   = continuousParam->load() > 0.5f;
    p.compressorOn = compressorParam->load() > 0.5f;
    p.blend        = blendParam->load() * 0.01f;
    p.poly         = polyParam->load() > 0.5f;

    const float volDb = volumeParam->load();
    p.outputGain = volDb <= kMinVolumeDb ? 0.0f : juce::Decibels::decibelsToGain (volDb);
    return p;
}

void SwellformProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    engine.setParams (readParams());

    if (const int lookahead = requestedLookahead.load(); lookahead != engine.getLookaheadSamples())
        engine.setLookaheadSamples (lookahead);

    // Manual trigger: fire on the rising edge; the message-thread timer resets the button.
    const bool triggerNow = triggerParam->get();
    if (triggerNow && ! lastTriggerState)
    {
        engine.trigger();
        triggerConsumed.store (true);
    }
    lastTriggerState = triggerNow;

    if (uiTriggerRequest.exchange (false))
        engine.trigger();

    const int numChannels = juce::jmin (numIn, numOut);
    auto* const* channels = buffer.getArrayOfWritePointers();
    const int numSamples = buffer.getNumSamples();

    // Sample-accurate MIDI note-on triggering. In Poly mode a note only restarts its own bands.
    int position = 0;
    for (const auto metadata : midi)
    {
        const auto message = metadata.getMessage();
        if (! message.isNoteOn())
            continue;

        const int eventPos = juce::jlimit (0, numSamples, metadata.samplePosition);
        if (eventPos > position)
        {
            engine.process (channels, numChannels, position, eventPos - position);
            updateDisplayLevel();
            position = eventPos;
        }
        engine.triggerNote (message.getNoteNumber());
    }

    if (position < numSamples)
        engine.process (channels, numChannels, position, numSamples - position);
    updateDisplayLevel();
}

void SwellformProcessor::updateDisplayLevel() noexcept
{
    const float level = engine.getEnvelope().getLevel();
    if (level > envelopeDisplayLevel.load (std::memory_order_relaxed))
        envelopeDisplayLevel.store (level, std::memory_order_relaxed);
}

int SwellformProcessor::lookaheadSamplesForCurrentRate() const
{
    const double sr = getSampleRate();
    if (sr <= 0.0)
        return 0;
    // Mono uses the Lookahead setting; Poly's band filters respond more slowly, so it
    // always uses the maximum. The host is told about the change in latency.
    const bool polyOn = polyParam->load() > 0.5f;
    const double ms = polyOn ? swell::SwellEngine::kMaxLookaheadMs : (double) lookaheadParam->load();
    return juce::roundToInt (ms * 0.001 * sr);
}

void SwellformProcessor::applyLookaheadIfChanged()
{
    const int lookahead = lookaheadSamplesForCurrentRate();
    if (lookahead == reportedLookahead || getSampleRate() <= 0.0)
        return;
    reportedLookahead = lookahead;
    requestedLookahead.store (lookahead);
    setLatencySamples (lookahead); // notifies the host so it re-compensates
}

void SwellformProcessor::timerCallback()
{
    applyLookaheadIfChanged();

    if (triggerConsumed.exchange (false) && triggerParam->get())
        triggerParam->setValueNotifyingHost (0.0f);
}

juce::AudioProcessorEditor* SwellformProcessor::createEditor()
{
    return new SwellformEditor (*this);
}

void SwellformProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SwellformProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SwellformProcessor();
}
