#pragma once

#include "DspUtils.h"
#include "Envelope.h"
#include "OnsetDetector.h"
#include "PolyEnvelopeBank.h"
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
    bool poly = false;                  // false = Mono (one envelope), true = Poly (one per note)
    bool compressorOn = true;
    float blend = 1.0f;                 // 0 = dry, 1 = wet
    float outputGain = 1.0f;            // linear
};

/**
    Full signal path. Real-time safe: no allocation or locking after prepare().

    Mono:
        dry in --> onset detector --> envelope --.
           |                                     v
           '--> compressor (optional) -------> VCA --> blend with dry --> output level

    Poly:
        dry in --> compressor (optional) --> PolyEnvelopeBank --> blend with dry --> output level
                   (band split; each band detects its own onsets and runs its own envelope)

    Switching modes crossfades the two wet paths over kParamRampMs.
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
        polyMix.prepare (sampleRate, kParamRampMs);
        poly.prepare (sampleRate);
        declickCoeff = onePoleCoeff (kDeclickMs, sampleRate);
        setParams (params, true);
        reset();
    }

    void reset() noexcept
    {
        onset.reset();
        envelope.reset();
        compressor.reset();
        poly.reset();
        polyRunning = false;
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

        poly.setSensitivity (p.sensitivity);
        poly.setAttackMs (p.attackMs);
        poly.setDecayMs (p.decayMs);
        poly.setContinuous (p.continuous);

        if (snap)
        {
            blend.setCurrentAndTarget (p.blend);
            outGain.setCurrentAndTarget (p.outputGain);
            compMix.setCurrentAndTarget (p.compressorOn ? 1.0f : 0.0f);
            polyMix.setCurrentAndTarget (p.poly ? 1.0f : 0.0f);
        }
        else
        {
            blend.setTarget (p.blend);
            outGain.setTarget (p.outputGain);
            compMix.setTarget (p.compressorOn ? 1.0f : 0.0f);
            polyMix.setTarget (p.poly ? 1.0f : 0.0f);
        }
    }

    /** Fire the envelope (manual trigger). In Poly mode this restarts every band. */
    void trigger() noexcept
    {
        envelope.trigger();
        poly.triggerAll();
        onsetCount.fetch_add (1, std::memory_order_relaxed);
    }

    /** MIDI note-on. Mono: restarts the envelope. Poly: restarts only the bands of that note. */
    void triggerNote (int midiNote) noexcept
    {
        envelope.trigger();
        poly.triggerNote (midiNote);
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
            {
                envelope.trigger();
                poly.notifyOnset(); // lets bands that are still rising fire together
                if (! params.poly) // like the hardware's pluck LED, Mono-mode detections only
                    onsetCount.fetch_add (1, std::memory_order_relaxed);
            }

            const float env = envelope.process();
            vcaGain = env + declickCoeff * (vcaGain - env);

            const float compGain = compressor.processDetector (detector);
            const float cm = compMix.next();
            const float wetAmt = blend.next();
            const float level = outGain.next();
            const float pm = polyMix.next();

            // Run the band bank only while Poly is (fading) in; start it fresh each time.
            const bool polyNeeded = pm > 0.0f || polyMix.getTarget() > 0.0f;
            if (polyNeeded && ! polyRunning)
                poly.reset (true);
            polyRunning = polyNeeded;

            // Engine channels are mono or stereo (the plugin only allows those layouts).
            const int nch = std::min (numChannels, PolyEnvelopeBank::kMaxChannels);
            float pre[PolyEnvelopeBank::kMaxChannels] {};
            float polyWet[PolyEnvelopeBank::kMaxChannels] {};

            for (int ch = 0; ch < nch; ++ch)
            {
                const float dry = channels[ch][i];
                const float compressed = SoftCompressor::saturate (dry * compGain);
                pre[ch] = dry + cm * (compressed - dry);
            }

            if (polyRunning)
                poly.processFrame (pre, polyWet, nch);

            for (int ch = 0; ch < nch; ++ch)
            {
                const float dry = channels[ch][i];
                const float monoWet = pre[ch] * vcaGain;
                const float wet = monoWet + pm * (polyWet[ch] - monoWet);
                channels[ch][i] = level * (dry + wetAmt * (wet - dry));
            }
        }
    }

    const AttackDecayEnvelope& getEnvelope() const noexcept { return envelope; }
    const OnsetDetector& getOnsetDetector() const noexcept { return onset; }
    const PolyEnvelopeBank& getPolyBank() const noexcept { return poly; }

    /** Number of envelope triggers so far (for UI / tests). Safe to read from any thread. */
    int getTriggerCount() const noexcept { return onsetCount.load (std::memory_order_relaxed); }

private:
    EngineParams params;
    OnsetDetector onset;
    AttackDecayEnvelope envelope;
    SoftCompressor compressor;
    PolyEnvelopeBank poly;
    LinearSmoother blend, outGain, compMix, polyMix;
    bool polyRunning = false;
    float declickCoeff = 0.0f, vcaGain = 0.0f;
    std::atomic<int> onsetCount { 0 };
};

} // namespace swell
