#pragma once

#include "DspUtils.h"
#include "Envelope.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace swell
{

/**
    Poly mode: a separate attack/decay envelope for every note.

    The (already compressed) signal is analysed by a bank of constant-Q
    band-pass filters, one per semitone below 1 kHz, widening smoothly to
    quarter-octave bands by 4 kHz, with band centres on equal-tempered notes
    (A = 440 Hz). Each band has its own onset detector and its own
    AttackDecayEnvelope, so a new note only restarts the envelopes of the bands
    that hold its fundamental and harmonics, while notes that are already
    ringing keep their own envelopes. Harmonics of different notes that share a
    band interact, which gives the "bubbling" character of this kind of effect.

    Applying the band gains, with no added latency:
      - "cut" path: a cascade of notches, stage k removing (1 - g_k) of its band.
        Exactly the input when every gain is 1, and very selective when only a
        few bands are closed.
      - "pass" path: the input minus a cascade of notches removing g_k of each
        band, i.e. only the open bands. Exactly silent when every gain is 0, and
        very selective when only a few bands are open.
    The output crossfades between them by the energy-weighted average band gain,
    so whichever situation dominates gets the path that handles it cleanly.

    Detection and envelopes run at a control rate (every kControlInterval
    samples); band gains are interpolated per sample. Real-time safe: no
    allocation or locking after prepare().
*/
class PolyEnvelopeBank
{
public:
    static constexpr int kMaxBands = 96;
    static constexpr int kMaxChannels = 2;
    static constexpr int kControlInterval = 16;

    // Detection: SENS works over a narrower range than in Mono mode.
    static constexpr float kMaxThresholdDb = -36.0f;   // SENS 0 %
    static constexpr float kMinThresholdDb = -66.0f;   // SENS 100 %
    static constexpr float kFixedSensitivity = 0.5f;   // used when Attack or Decay is off
    static constexpr float kRiseRatio = 1.5f;          // +3.5 dB within the band's rise window fires
    static constexpr float kRiseRearmRatio = 1.1f;
    static constexpr float kSilenceRearmDb = -9.0f;    // below threshold - 9 dB: band may fire again from below
    static constexpr float kParkDb = -40.0f;           // below threshold - 40 dB: band is silent, park it
    static constexpr int kHistorySlots = 64;           // fast-envelope history, one slot per ~1 ms
    static constexpr int kCoincidentBands = 5;         // rising bands needed at once to count as a pluck
    static constexpr float kTotalRiseRatio = 1.4f;     // or the whole spectrum rising by ~3 dB
    static constexpr int kTotalRiseLagSlots = 15;      // ... within ~15 ms
    static constexpr double kOnsetWindowMs = 60.0;     // after a pluck, rising bands may fire for this long

    /** Bandwidth x spacing products (Q * 2 * log-spacing). Larger = narrower bands, more ringing. */
    static constexpr double kDetectQSpacing = 1.0;
    static constexpr double kNotchQSpacing = 3.0;

    void prepare (double newSampleRate) noexcept
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        designBands();

        const double controlRate = sampleRate / kControlInterval;
        for (int k = 0; k < numBands; ++k)
        {
            auto& b = bands[(size_t) k];
            const double periodMs = 1000.0 / b.freq;
            const double ringMs = 1000.0 * b.q / (3.141592653589793 * b.freq); // band-pass time constant

            fastAttack[(size_t) k]  = onePoleCoeff (1.0, sampleRate);
            fastRelease[(size_t) k] = onePoleCoeff (std::max (30.0, 4.0 * periodMs), sampleRate);
            // Compare the envelope with its value one rise-time ago (the band-pass needs ~ringMs to respond)
            b.riseLagSlots = std::clamp ((int) std::lround (ringMs + 8.0), 10, kHistorySlots - 1);
            b.holdOffTicks = std::max (1, (int) std::lround (std::max (50.0, 4.0 * periodMs) * 0.001 * controlRate));

            b.env.prepare (controlRate);
        }

        declickCoeff = onePoleCoeff (1.0, controlRate);
        historyStepTicks = std::max (1, (int) std::lround (controlRate * 0.001));
        onsetWindowTicks = std::max (1, (int) std::lround (kOnsetWindowMs * 0.001 * controlRate));
        applyEnvelopeSettings();
        reset();
    }

    /** Clears all state. keepPendingTriggers keeps triggers requested since the last tick. */
    void reset (bool keepPendingTriggers = false) noexcept
    {
        for (int k = 0; k < numBands; ++k)
        {
            for (int ch = 0; ch < kMaxChannels; ++ch)
                cutZ1[(size_t) ch][(size_t) k] = cutZ2[(size_t) ch][(size_t) k]
                    = passZ1[(size_t) ch][(size_t) k] = passZ2[(size_t) ch][(size_t) k] = 0.0f;
            dz1[(size_t) k] = dz2[(size_t) k] = 0.0f;

            fastEnv[(size_t) k] = 0.0f;
            gain[(size_t) k] = gainInc[(size_t) k] = 0.0f;

            auto& b = bands[(size_t) k];
            b.history.fill (0.0f);
            b.parked = true;
            b.armed = b.riseArmed = true;
            b.holdOff = 0;
            b.env.reset();
            b.smoothedGain = 0.0f;
            if (! keepPendingTriggers)
                b.pendingTrigger = false;
        }

        openness = opennessInc = 0.0f;
        tick = 0;
        historyTick = 0;
        historyPos = 0;
        onsetWindow = 0;
        totalHistory.fill (0.0f);
        if (! keepPendingTriggers)
            pendingTriggerAll = false;
    }

    void setSensitivity (float sens) noexcept
    {
        userSensitivity = std::clamp (sens, 0.0f, 1.0f);
        updateThreshold();
    }

    void setAttackMs (double ms) noexcept
    {
        attackMs = ms;
        applyEnvelopeSettings();
    }

    void setDecayMs (double ms) noexcept
    {
        decayMs = ms;
        applyEnvelopeSettings();
    }

    void setContinuous (bool c) noexcept
    {
        continuous = c;
        for (int k = 0; k < numBands; ++k)
            bands[(size_t) k].env.setContinuous (c);
    }

    /** Restart every band's envelope (manual trigger). Takes effect at the next control tick. */
    void triggerAll() noexcept { pendingTriggerAll = true; }

    /** A broadband pluck was detected elsewhere (e.g. the Mono detector): let rising bands fire. */
    void notifyOnset() noexcept { pendingOnsetHint = true; }

    /** Restart the bands that hold a MIDI note's fundamental and first harmonics. */
    void triggerNote (int midiNote) noexcept
    {
        const double f0 = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
        for (int h = 1; h <= kNoteHarmonics; ++h)
        {
            const int k = nearestBand (f0 * h);
            if (k >= 0)
                bands[(size_t) k].pendingTrigger = true;
        }
    }

    /** Process one sample frame. in and out may alias. numChannels is 1 or 2.
        detectIn, if given, is what the detectors listen to (e.g. the input before a
        lookahead delay); otherwise they listen to in. */
    void processFrame (const float* in, float* out, int numChannels, const float* detectIn = nullptr) noexcept
    {
        if (tick == 0)
            controlUpdate();
        tick = (tick + 1) % kControlInterval;

        numChannels = std::clamp (numChannels, 1, kMaxChannels);
        const int n = numBands;

        for (int k = 0; k < n; ++k)
            gain[(size_t) k] += gainInc[(size_t) k];
        openness += opennessInc;

        // Detection bank on the channel sum (parallel, vectorisable)
        const float* det = detectIn != nullptr ? detectIn : in;
        float mid = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
            mid += det[ch];
        mid /= (float) numChannels;

        for (int k = 0; k < n; ++k)
        {
            const float y = b0[(size_t) k] * mid + dz1[(size_t) k];
            dz1[(size_t) k] = dz2[(size_t) k] - a1[(size_t) k] * y;
            dz2[(size_t) k] = -b0[(size_t) k] * mid - a2[(size_t) k] * y;

            const float r = std::abs (y);
            const float c = r > fastEnv[(size_t) k] ? fastAttack[(size_t) k] : fastRelease[(size_t) k];
            fastEnv[(size_t) k] = r + c * (fastEnv[(size_t) k] - r);
        }

        // Synthesis: two notch cascades per channel (see class comment)
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float x = in[ch];
            float cut = x, rest = x;
            float* c1 = cutZ1[(size_t) ch].data();
            float* c2 = cutZ2[(size_t) ch].data();
            float* p1 = passZ1[(size_t) ch].data();
            float* p2 = passZ2[(size_t) ch].data();

            for (int k = 0; k < n; ++k)
            {
                const float sb0 = nb0[(size_t) k], sa1 = na1[(size_t) k], sa2 = na2[(size_t) k];
                const float g = gain[(size_t) k];

                const float yc = sb0 * cut + c1[k];
                c1[k] = c2[k] - sa1 * yc;
                c2[k] = -sb0 * cut - sa2 * yc;
                cut -= (1.0f - g) * yc;

                const float yp = sb0 * rest + p1[k];
                p1[k] = p2[k] - sa1 * yp;
                p2[k] = -sb0 * rest - sa2 * yp;
                rest -= g * yp;
            }

            const float pass = x - rest;
            out[ch] = pass + openness * (cut - pass);
        }
    }

    int getNumBands() const noexcept { return numBands; }
    float getBandFrequency (int k) const noexcept { return (float) bands[(size_t) k].freq; }
    float getBandGain (int k) const noexcept { return gain[(size_t) k]; }
    float getThreshold() const noexcept { return threshold; }

    /** Number of band onsets detected so far (for tests and UI activity). */
    int getOnsetCount() const noexcept { return onsetCount; }

    int nearestBand (double freq) const noexcept
    {
        if (numBands == 0 || freq <= 0.0 || freq > bands[(size_t) numBands - 1].freq * 1.1)
            return -1;
        int best = 0;
        double bestDist = 1e9;
        for (int k = 0; k < numBands; ++k)
        {
            const double d = std::abs (std::log (freq / bands[(size_t) k].freq));
            if (d < bestDist)
            {
                bestDist = d;
                best = k;
            }
        }
        return best;
    }

private:
    static constexpr int kNoteHarmonics = 12;

    struct Band
    {
        double freq = 1000.0, q = 1.0;
        float smoothedGain = 0.0f;
        std::array<float, kHistorySlots> history {};
        int riseLagSlots = 10;
        bool armed = true, riseArmed = true, pendingTrigger = false;
        bool parked = true; // quiet band waiting for a note, held at its ready level
        bool risingNow = false, fromSilence = false;
        int holdOff = 0, holdOffTicks = 1;
        AttackDecayEnvelope env;
    };

    void designBands() noexcept
    {
        const double lowest = 440.0 * std::pow (2.0, (26 - 69) / 12.0); // D1, 36.7 Hz
        const double semitone = std::log (2.0) / 12.0;
        const double quarterOct = std::log (2.0) / 4.0;
        const double highest = std::min (18500.0, 0.42 * sampleRate);

        double centres[kMaxBands + 1];
        int count = 0;
        double f = lowest;
        while (f <= highest && count < kMaxBands)
        {
            centres[count++] = f;
            const double t = std::clamp (std::log (f / 1000.0) / std::log (4.0), 0.0, 1.0);
            f *= std::exp (semitone + (quarterOct - semitone) * t);
        }
        numBands = count;

        for (int k = 0; k < numBands; ++k)
        {
            const double lo = k > 0 ? std::log (centres[k] / centres[k - 1]) : std::log (centres[1] / centres[0]);
            const double hi = k < numBands - 1 ? std::log (centres[k + 1] / centres[k]) : lo;
            const double spacing = 0.5 * (lo + hi);
            auto& b = bands[(size_t) k];
            b.freq = centres[k];
            b.q = kDetectQSpacing / (2.0 * spacing);

            setBandPass (b0[(size_t) k], a1[(size_t) k], a2[(size_t) k], b.freq, b.q);
            setBandPass (nb0[(size_t) k], na1[(size_t) k], na2[(size_t) k], b.freq, kNotchQSpacing / (2.0 * spacing));
        }
    }

    /** RBJ constant 0 dB peak band-pass (b1 = 0, b2 = -b0), bandwidth set in octaves to allow for warping. */
    void setBandPass (float& outB0, float& outA1, float& outA2, double freq, double q) const noexcept
    {
        const double w = 2.0 * 3.141592653589793 * freq / sampleRate;
        const double bwOct = 1.0 / (q * std::log (2.0));
        const double alpha = std::sin (w) * std::sinh (std::log (2.0) / 2.0 * bwOct * w / std::sin (w));
        const double a0 = 1.0 + alpha;
        outB0 = (float) (alpha / a0);
        outA1 = (float) (-2.0 * std::cos (w) / a0);
        outA2 = (float) ((1.0 - alpha) / a0);
    }

    void applyEnvelopeSettings() noexcept
    {
        for (int k = 0; k < numBands; ++k)
        {
            auto& e = bands[(size_t) k].env;
            e.setAttackMs (attackMs);
            e.setDecayMs (decayMs);
            e.setCurve (Curve::Parabolic); // Poly mode uses one fixed curve
            e.setContinuous (continuous);
        }
        updateThreshold();
    }

    void updateThreshold() noexcept
    {
        // Like the hardware, SENS only matters when both Attack and Decay are in use.
        const bool bothActive = attackMs > AttackDecayEnvelope::kMinTimeMs * 1.0001
                                && decayMs < AttackDecayEnvelope::kMaxTimeMs * 0.9999;
        const float sens = bothActive ? userSensitivity : kFixedSensitivity;
        const float db = kMaxThresholdDb + sens * (kMinThresholdDb - kMaxThresholdDb);
        threshold = dbToGain (db);
        silenceRearm = dbToGain (db + kSilenceRearmDb);
        parkLevel = dbToGain (db + kParkDb);
    }

    /** Gain a quiet band waits at: closed if there is an attack to swell, open if the attack is off. */
    float readyLevel() const noexcept
    {
        return attackMs <= AttackDecayEnvelope::kMinTimeMs * 1.0001 ? 1.0f : 0.0f;
    }

    void controlUpdate() noexcept
    {
        const bool all = pendingTriggerAll;
        pendingTriggerAll = false;

        // Advance the ~1 ms history clock
        bool writeHistory = false;
        if (++historyTick >= historyStepTicks)
        {
            historyTick = 0;
            historyPos = (historyPos + 1) % kHistorySlots;
            writeHistory = true;
        }

        const float ready = readyLevel();
        float weighted = 0.0f, energy = 0.0f, gainSum = 0.0f;

        // Pass 1: detection. A band that is still sounding only restarts around a pluck:
        // when the spectrum as a whole jumps, several bands rise together, or the
        // broadband detector has just fired. Vibrato, beating partials and a tail
        // dipping in and out of the threshold do none of these, so a held note keeps
        // its envelope. A silent (parked) band restarts as soon as it crosses the threshold.
        int rising = 0;
        float total = 0.0f;
        for (int k = 0; k < numBands; ++k)
        {
            auto& b = bands[(size_t) k];
            const float fast = fastEnv[(size_t) k];
            total += fast;

            if (writeHistory)
                b.history[(size_t) historyPos] = fast;
            const float before = b.history[(size_t) ((historyPos - b.riseLagSlots + kHistorySlots) % kHistorySlots)];

            if (b.holdOff > 0)
                --b.holdOff;

            if (fast < silenceRearm)
                b.armed = true;

            // Nothing left in this band: park it so the next note starts from the
            // beginning of its envelope straight away, before any detection is needed.
            if (fast < parkLevel && ! b.parked && ! continuous && b.holdOff == 0)
            {
                b.parked = true;
                b.env.reset();
            }

            const float rise = fast / std::max (before, 1.0e-9f);
            if (rise < kRiseRearmRatio)
                b.riseArmed = true;

            const bool canFire = b.holdOff == 0 && fast > threshold;
            b.risingNow = canFire && b.riseArmed && rise > kRiseRatio;
            b.fromSilence = canFire && b.armed;
            rising += b.risingNow ? 1 : 0;
        }

        if (writeHistory)
            totalHistory[(size_t) historyPos] = total;
        const float totalBefore = totalHistory[(size_t) ((historyPos - kTotalRiseLagSlots + kHistorySlots) % kHistorySlots)];
        const bool spectrumJump = total > kTotalRiseRatio * totalBefore && total > threshold;

        if (spectrumJump || rising >= kCoincidentBands || pendingOnsetHint)
            onsetWindow = onsetWindowTicks;
        pendingOnsetHint = false;
        const bool windowOpen = onsetWindow > 0;
        if (onsetWindow > 0)
            --onsetWindow;

        // Pass 2: envelopes and gains
        for (int k = 0; k < numBands; ++k)
        {
            auto& b = bands[(size_t) k];
            const float fast = fastEnv[(size_t) k];

            bool fire = all || b.pendingTrigger;
            b.pendingTrigger = false;

            const bool silentStart = b.parked && b.fromSilence;
            const bool pluck = windowOpen && (b.risingNow || b.fromSilence);
            if (! fire && (silentStart || pluck))
            {
                fire = true;
                ++onsetCount;
            }

            if (fire)
            {
                b.armed = b.riseArmed = false;
                b.parked = false;
                b.holdOff = b.holdOffTicks;
                b.env.trigger();
            }

            float envLevel = 0.0f;
            if (b.parked && ! continuous)
                envLevel = ready;
            else
                envLevel = b.env.process();

            // ~1 ms declick on top of the per-sample linear interpolation
            b.smoothedGain = envLevel + declickCoeff * (b.smoothedGain - envLevel);
            const float target = b.smoothedGain;
            gainInc[(size_t) k] = (target - gain[(size_t) k]) * (1.0f / kControlInterval);

            weighted += target * fast;
            energy += fast;
            gainSum += target;
        }

        const float openTarget = energy > 1.0e-6f ? weighted / energy
                                                  : (numBands > 0 ? gainSum / (float) numBands : 0.0f);
        opennessInc = (openTarget - openness) * (1.0f / kControlInterval);
    }

    double sampleRate = 44100.0;
    int numBands = 0;

    alignas (32) std::array<float, kMaxBands> b0 {}, a1 {}, a2 {};
    alignas (32) std::array<float, kMaxBands> dz1 {}, dz2 {};
    alignas (32) std::array<float, kMaxBands> nb0 {}, na1 {}, na2 {};
    std::array<std::array<float, kMaxBands>, kMaxChannels> cutZ1 {}, cutZ2 {}, passZ1 {}, passZ2 {};
    alignas (32) std::array<float, kMaxBands> gain {}, gainInc {};
    alignas (32) std::array<float, kMaxBands> fastEnv {}, fastAttack {}, fastRelease {};
    std::array<Band, kMaxBands> bands {};

    float openness = 0.0f, opennessInc = 0.0f, declickCoeff = 0.0f;
    float threshold = 0.0f, silenceRearm = 0.0f, parkLevel = 0.0f, userSensitivity = 0.5f;
    std::array<float, kHistorySlots> totalHistory {};
    double attackMs = 300.0, decayMs = AttackDecayEnvelope::kMaxTimeMs;
    bool continuous = false, pendingTriggerAll = false;
    int tick = 0, onsetCount = 0, historyTick = 0, historyPos = 0, historyStepTicks = 3;
    int onsetWindow = 0, onsetWindowTicks = 1;
    bool pendingOnsetHint = false;
};

} // namespace swell
