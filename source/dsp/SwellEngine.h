#pragma once

#include "DspUtils.h"
#include "Envelope.h"
#include "OnsetDetector.h"
#include "SoftCompressor.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace swell
{

struct EngineParams
{
    float sensitivity = 0.5f;           // 0..1
    double attackMs = 300.0;            // 4 (off) .. 8000
    double decayMs = AttackDecayEnvelope::kMaxTimeMs; // 4 .. 8000 (off)
    Curve curve = Curve::Parabolic;
    bool continuous = false;
    bool compressorOn = true;
    float blend = 1.0f;                 // 0 = dry, 1 = wet
    float outputGain = 1.0f;            // linear
};

/**
    Mono-mode signal path. Real-time safe: no allocation or locking after prepare().

        dry in --> onset detector --> envelope --.
           |                                     v
           '--> compressor (optional) -------> VCA --> blend with dry --> output level
*/
class SwellEngine
{
public:
    static constexpr double kParamRampMs = 20.0;
    static constexpr double kDeclickMs = 1.0;

    void prepare (double sampleRate) noexcept
    {
        onset.prepare (sampleRate);
        envelope.prepare (sampleRate);
        compressor.prepare (sampleRate);
        blend.prepare (sampleRate, kParamRampMs);
        outGain.prepare (sampleRate, kParamRampMs);
        compMix.prepare (sampleRate, kParamRampMs);
        declickCoeff = onePoleCoeff (kDeclickMs, sampleRate);
        setParams (params, true);
        reset();
    }

    void reset() noexcept
    {
        onset.reset();
        envelope.reset();
        compressor.reset();
        vcaGain = 0.0f;
    }

    void setParams (const EngineParams& p, bool snap = false) noexcept
    {
        params = p;
        onset.setSensitivity (p.sensitivity);
        envelope.setAttackMs (p.attackMs);
        envelope.setDecayMs (p.decayMs);
        envelope.setCurve (p.curve);
        envelope.setContinuous (p.continuous);

        if (snap)
        {
            blend.setCurrentAndTarget (p.blend);
            outGain.setCurrentAndTarget (p.outputGain);
            compMix.setCurrentAndTarget (p.compressorOn ? 1.0f : 0.0f);
        }
        else
        {
            blend.setTarget (p.blend);
            outGain.setTarget (p.outputGain);
            compMix.setTarget (p.compressorOn ? 1.0f : 0.0f);
        }
    }

    /** Fire the envelope (manual trigger or MIDI note-on). */
    void trigger() noexcept
    {
        envelope.trigger();
        onsetCount.fetch_add (1, std::memory_order_relaxed);
    }

    /** Process numSamples starting at startSample, in place, on numChannels channels. */
    void process (float* const* channels, int numChannels, int startSample, int numSamples) noexcept
    {
        for (int i = startSample; i < startSample + numSamples; ++i)
        {
            float detector = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                detector = std::max (detector, std::abs (channels[ch][i]));

            if (onset.process (detector))
                trigger();

            const float env = envelope.process();
            vcaGain = env + declickCoeff * (vcaGain - env);

            const float compGain = compressor.processDetector (detector);
            const float cm = compMix.next();
            const float wetAmt = blend.next();
            const float level = outGain.next();

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float dry = channels[ch][i];
                const float compressed = SoftCompressor::saturate (dry * compGain);
                const float wet = (dry + cm * (compressed - dry)) * vcaGain;
                channels[ch][i] = level * (dry + wetAmt * (wet - dry));
            }
        }
    }

    const AttackDecayEnvelope& getEnvelope() const noexcept { return envelope; }
    const OnsetDetector& getOnsetDetector() const noexcept { return onset; }

    /** Number of envelope triggers so far (for UI / tests). Safe to read from any thread. */
    int getTriggerCount() const noexcept { return onsetCount.load (std::memory_order_relaxed); }

private:
    EngineParams params;
    OnsetDetector onset;
    AttackDecayEnvelope envelope;
    SoftCompressor compressor;
    LinearSmoother blend, outGain, compMix;
    float declickCoeff = 0.0f, vcaGain = 0.0f;
    std::atomic<int> onsetCount { 0 };
};

} // namespace swell
