#pragma once

#include "DspUtils.h"
#include "Envelope.h"
#include "OnsetDetector.h"
#include "PolyEnvelopeBank.h"
#include "SoftCompressor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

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

    Lookahead: the onset detector and compressor side-chain see the undelayed
    input, while the audio path (dry and wet) is delayed by the lookahead, so the
    envelope has already reset to zero when the pick transient reaches the VCA.
    Manual and MIDI triggers are delayed by the same amount so they stay aligned
    with the (latency-compensated) audio. Poly's band bank runs on the delayed
    audio and does its own detection there.
*/
class SwellEngine
{
public:
    static constexpr double kParamRampMs = 20.0;
    static constexpr double kDeclickMs = 1.0;       // VCA slew: full scale in 1 ms
    static constexpr double kMaxLookaheadMs = 10.0;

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
        vcaSlewStep = static_cast<float> (1.0 / (kDeclickMs * 0.001 * sampleRate));

        // Allocation happens here only (prepare is not called on the audio thread).
        const auto capacity = static_cast<size_t> (std::ceil (kMaxLookaheadMs * 0.001 * sampleRate)) + 2;
        for (auto& line : delayLines)
            line.assign (capacity, 0.0f);
        lookaheadSamples = std::min (lookaheadSamples, static_cast<int> (capacity) - 2);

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
        for (auto& line : delayLines)
            std::fill (line.begin(), line.end(), 0.0f);
        writePos = 0;
        numPending = 0;
    }

    /** Audio-path delay in samples (0 .. kMaxLookaheadMs). Call prepare() first. */
    void setLookaheadSamples (int samples) noexcept
    {
        const int capacity = static_cast<int> (delayLines[0].size());
        lookaheadSamples = capacity > 2 ? std::clamp (samples, 0, capacity - 2) : 0;
    }

    int getLookaheadSamples() const noexcept { return lookaheadSamples; }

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
        schedule (kAllNotes);
        onsetCount.fetch_add (1, std::memory_order_relaxed);
    }

    /** MIDI note-on. Mono: restarts the envelope. Poly: restarts only the bands of that note. */
    void triggerNote (int midiNote) noexcept
    {
        schedule (midiNote);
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

            // Undelayed input feeds the detectors; the audio path uses the delayed copy.
            const int nch = std::min (numChannels, PolyEnvelopeBank::kMaxChannels);
            float in[PolyEnvelopeBank::kMaxChannels] {};
            const int capacity = static_cast<int> (delayLines[0].size());
            if (capacity > 0)
            {
                int readPos = writePos - lookaheadSamples;
                if (readPos < 0)
                    readPos += capacity;
                for (int ch = 0; ch < nch; ++ch)
                {
                    auto& line = delayLines[(size_t) ch];
                    line[(size_t) writePos] = channels[ch][i];
                    in[ch] = line[(size_t) readPos];
                }
                writePos = writePos + 1 < capacity ? writePos + 1 : 0;
            }
            else
            {
                for (int ch = 0; ch < nch; ++ch)
                    in[ch] = channels[ch][i];
            }

            runPendingTriggers();

            if (onset.process (detector))
            {
                envelope.trigger();
                poly.notifyOnset(); // lets bands that are still rising fire together
                if (! params.poly) // like the hardware's pluck LED, Mono-mode detections only
                    onsetCount.fetch_add (1, std::memory_order_relaxed);
            }

            const float env = envelope.process();
            vcaGain += std::clamp (env - vcaGain, -vcaSlewStep, vcaSlewStep);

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
            float pre[PolyEnvelopeBank::kMaxChannels] {};
            float polyWet[PolyEnvelopeBank::kMaxChannels] {};

            for (int ch = 0; ch < nch; ++ch)
            {
                const float dry = in[ch];
                const float compressed = SoftCompressor::saturate (dry * compGain);
                pre[ch] = dry + cm * (compressed - dry);
            }

            if (polyRunning)
            {
                // Poly's band detectors listen to the undelayed (compressed) input, so with
                // lookahead their envelopes also close before the pick reaches the output.
                float detectPre[PolyEnvelopeBank::kMaxChannels] {};
                for (int ch = 0; ch < nch; ++ch)
                {
                    const float now = channels[ch][i];
                    detectPre[ch] = now + cm * (SoftCompressor::saturate (now * compGain) - now);
                }
                poly.processFrame (pre, polyWet, nch, detectPre);
            }

            for (int ch = 0; ch < nch; ++ch)
            {
                const float dry = in[ch];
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
    float vcaSlewStep = 1.0f, vcaGain = 0.0f;

    // Lookahead delay (audio path only)
    std::array<std::vector<float>, PolyEnvelopeBank::kMaxChannels> delayLines;
    int writePos = 0, lookaheadSamples = 0;

    // Manual / MIDI triggers waiting for the delayed audio to catch up
    static constexpr int kAllNotes = -1;
    static constexpr int kMaxPending = 32;
    struct PendingTrigger { int samplesLeft; int note; };
    std::array<PendingTrigger, kMaxPending> pending {};
    int numPending = 0;

    void fire (int note) noexcept
    {
        envelope.trigger();
        if (note == kAllNotes)
            poly.triggerAll();
        else
            poly.triggerNote (note);
    }

    void schedule (int note) noexcept
    {
        if (lookaheadSamples <= 0)
        {
            fire (note);
            return;
        }
        if (numPending < kMaxPending)
            pending[(size_t) numPending++] = { lookaheadSamples, note };
        else
            fire (note); // queue full (absurd MIDI density): fire now rather than drop
    }

    void runPendingTriggers() noexcept
    {
        for (int k = 0; k < numPending;)
        {
            if (--pending[(size_t) k].samplesLeft <= 0)
            {
                fire (pending[(size_t) k].note);
                pending[(size_t) k] = pending[(size_t) --numPending];
            }
            else
            {
                ++k;
            }
        }
    }
    std::atomic<int> onsetCount { 0 };
};

} // namespace swell
