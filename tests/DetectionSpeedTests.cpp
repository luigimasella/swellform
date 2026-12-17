// Tests for fast pick detection and the lookahead that hides the pick transient.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "dsp/OnsetDetector.h"
#include "dsp/SwellEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace swell;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = 6.283185307179586;
    constexpr int kLookahead = 240; // 5 ms at 48 kHz

    struct Noise
    {
        uint32_t state = 12345u;
        float next (float amplitude)
        {
            state = state * 1664525u + 1013904223u;
            return amplitude * (static_cast<float> (state >> 8) / 8388608.0f - 1.0f);
        }
    };

    struct Note
    {
        double startSec, amplitude, freqHz, decayTauSec;
    };

    /**
        Each note lasts until the next one starts (re-picking a string).
        sharp: a sine with a 0.2 ms attack ramp and exponential decay.
        guitar: six harmonics, a fast-decaying pick transient on top of the sustain,
                a 1 ms burst of pick noise, and a -60 dBFS noise floor.
    */
    std::vector<float> render (const std::vector<Note>& notes, double lengthSec, bool guitar)
    {
        const int n = static_cast<int> (lengthSec * sr);
        std::vector<float> out ((size_t) n, 0.0f);
        Noise noise;

        for (size_t k = 0; k < notes.size(); ++k)
        {
            const auto& note = notes[k];
            const double end = k + 1 < notes.size() ? notes[k + 1].startSec : lengthSec;
            const int s0 = static_cast<int> (note.startSec * sr);
            const int s1 = std::min (n, static_cast<int> (end * sr));

            for (int i = s0; i < s1; ++i)
            {
                const double t = (i - s0) / sr;
                const double ramp = std::min (1.0, t / (guitar ? 0.0003 : 0.0002));

                if (guitar)
                {
                    const double env = 0.5 * std::exp (-t / 0.03) + 0.5 * std::exp (-t / note.decayTauSec);
                    double v = 0.0;
                    for (int h = 1; h <= 6; ++h)
                        v += std::sin (twoPi * note.freqHz * h * t + h) / h;
                    v /= 1.6;
                    if (t < 0.001)
                        v += noise.next (1.0f) * (1.0 - t / 0.001);
                    out[(size_t) i] += static_cast<float> (note.amplitude * ramp * env * v);
                }
                else
                {
                    out[(size_t) i] += static_cast<float> (note.amplitude * ramp * std::exp (-t / note.decayTauSec)
                                                           * std::sin (twoPi * note.freqHz * t));
                }
            }
        }

        for (auto& s : out)
            s += noise.next (0.001f);

        return out;
    }

    std::vector<int> detect (const std::vector<float>& signal, float sens)
    {
        OnsetDetector det;
        det.prepare (sr);
        det.setSensitivity (sens);
        std::vector<int> hits;
        for (size_t i = 0; i < signal.size(); ++i)
            if (det.process (signal[i]))
                hits.push_back ((int) i);
        return hits;
    }

    double latencyMs (int hit, const Note& note) { return (hit - (int) (note.startSec * sr)) * 1000.0 / sr; }

    float peak (const std::vector<float>& v, int from, int to)
    {
        float p = 0.0f;
        for (int i = std::max (0, from); i < std::min ((int) v.size(), to); ++i)
            p = std::max (p, std::abs (v[(size_t) i]));
        return p;
    }

    /** Runs a mono signal through the engine; returns the output. */
    std::vector<float> runEngine (const std::vector<float>& input, int lookahead, EngineParams p)
    {
        SwellEngine engine;
        engine.prepare (sr);
        engine.setParams (p, true);
        engine.setLookaheadSamples (lookahead);

        std::vector<float> buf = input;
        float* chans[1] = { buf.data() };
        for (int pos = 0; pos < (int) buf.size(); pos += 512)
            engine.process (chans, 1, pos, std::min (512, (int) buf.size() - pos));
        return buf;
    }

    EngineParams swellParams()
    {
        EngineParams p;
        p.sensitivity = 0.5f;
        p.attackMs = 300.0;
        p.decayMs = AttackDecayEnvelope::kMaxTimeMs; // hold: the previous note is at full level when the next is picked
        p.curve = Curve::Parabolic;
        p.compressorOn = true;
        p.blend = 1.0f;
        return p;
    }

    /** Peak output in the first 5 ms after the new pick reaches the output, relative to the pick's input peak. */
    double leakDb (const std::vector<float>& in, const std::vector<float>& out, double pickSec, int lookahead)
    {
        const int s = (int) (pickSec * sr);
        const int window = (int) (0.005 * sr);
        return 20.0 * std::log10 (std::max (1.0e-9f, peak (out, s + lookahead, s + lookahead + window))
                                  / peak (in, s, s + window));
    }
}

TEST_CASE ("Sharp picks are detected within 1.5 ms, also over a ringing note", "[detection][speed]")
{
    const std::vector<Note> notes { { 0.1, 0.5, 196.0, 0.4 }, { 0.4, 0.5, 196.0, 0.4 }, { 0.7, 0.5, 220.0, 0.4 } };
    const auto hits = detect (render (notes, 1.0, false), 0.5f);

    REQUIRE (hits.size() == notes.size());
    for (size_t k = 0; k < notes.size(); ++k)
    {
        CAPTURE (k);
        REQUIRE (latencyMs (hits[k], notes[k]) >= 0.0);
        REQUIRE (latencyMs (hits[k], notes[k]) < 1.5);
    }
}

TEST_CASE ("Fast alternate picking re-triggers on every pick", "[detection][speed]")
{
    // Ten picks 100 ms apart (16th notes at 150 bpm) on a sustaining guitar-like note.
    for (const double freq : { 82.4, 196.0, 330.0 })
    {
        CAPTURE (freq);
        std::vector<Note> notes;
        for (int k = 0; k < 10; ++k)
            notes.push_back ({ 0.1 + 0.1 * k, 0.4, freq, 0.5 });

        const auto hits = detect (render (notes, 1.3, true), 0.5f);
        REQUIRE (hits.size() == notes.size());
        for (size_t k = 0; k < notes.size(); ++k)
        {
            CAPTURE (k);
            REQUIRE (latencyMs (hits[k], notes[k]) >= 0.0);
            // Mostly < 1 ms; the worst case here is ~3.8 ms (pick lands near a waveform zero),
            // which the 5 ms lookahead still covers together with the 1 ms reset ramp.
            REQUIRE (latencyMs (hits[k], notes[k]) < 4.5);
        }
    }
}

TEST_CASE ("A steady tone triggers only once at any SENS", "[detection]")
{
    for (const double freq : { 82.4, 440.0, 2000.0 })
    {
        std::vector<float> signal ((size_t) (2.0 * sr));
        for (size_t i = 0; i < signal.size(); ++i)
            signal[i] = 0.5f * (float) std::sin (twoPi * freq * (double) i / sr);

        for (const float sens : { 0.0f, 0.5f, 1.0f })
        {
            CAPTURE (freq, sens);
            REQUIRE (detect (signal, sens).size() == 1);
        }
    }
}

TEST_CASE ("With lookahead, a pick over a held note does not leak through", "[detection][lookahead]")
{
    for (const bool guitar : { false, true })
    {
        for (const double freq : { 82.4, 196.0, 330.0 })
        {
            CAPTURE (guitar, freq);
            const std::vector<Note> notes { { 0.1, 0.5, freq, 0.4 }, { 0.6, 0.5, freq, 0.4 } };
            const auto in = render (notes, 1.0, guitar);
            const auto out = runEngine (in, kLookahead, swellParams());

            // The second pick arrives while the envelope is held fully open.
            REQUIRE (leakDb (in, out, 0.6, kLookahead) < -40.0);
            // And it still swells in afterwards.
            REQUIRE (peak (out, (int) (0.95 * sr), (int) (1.0 * sr)) > 0.05f);
        }
    }
}

TEST_CASE ("Without lookahead the pick transient leaks (why the lookahead exists)", "[detection][lookahead]")
{
    const std::vector<Note> notes { { 0.1, 0.5, 196.0, 0.4 }, { 0.6, 0.5, 196.0, 0.4 } };
    const auto in = render (notes, 1.0, false);
    const auto out = runEngine (in, 0, swellParams());
    REQUIRE (leakDb (in, out, 0.6, 0) > -20.0);
}

TEST_CASE ("Lookahead delays the whole output by exactly the lookahead", "[lookahead]")
{
    EngineParams p;
    p.blend = 0.0f; // dry only
    std::vector<float> in (4800);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = 0.3f * (float) std::sin (twoPi * 220.0 * (double) i / sr);

    const auto out = runEngine (in, kLookahead, p);
    for (int i = 0; i < kLookahead; ++i)
        REQUIRE (out[(size_t) i] == 0.0f);
    for (int i = kLookahead; i < (int) in.size(); ++i)
        REQUIRE_THAT (out[(size_t) i], Catch::Matchers::WithinAbs (in[(size_t) (i - kLookahead)], 1e-6));
}

TEST_CASE ("Manual triggers are delayed along with the audio", "[lookahead]")
{
    EngineParams p;
    p.sensitivity = 0.0f; // threshold -12 dBFS: the 0.1 test level never self-triggers
    p.attackMs = AttackDecayEnvelope::kMinTimeMs;
    p.compressorOn = false;

    SwellEngine engine;
    engine.prepare (sr);
    engine.setParams (p, true);
    engine.setLookaheadSamples (kLookahead);

    std::vector<float> buf (4000, 0.1f);
    float* chans[1] = { buf.data() };
    engine.process (chans, 1, 0, 1000); // pre-roll: idle envelope, silent output
    REQUIRE (peak (buf, 0, 1000) == 0.0f);

    engine.trigger();
    engine.process (chans, 1, 1000, 3000);
    REQUIRE (peak (buf, 1000, 1000 + kLookahead - 1) == 0.0f);                         // not yet
    REQUIRE_THAT (buf[(size_t) (1000 + kLookahead + 100)], Catch::Matchers::WithinAbs (0.1, 1e-4)); // open
}

TEST_CASE ("A retrigger closes the VCA within 1 ms", "[lookahead]")
{
    EngineParams p = swellParams();
    p.sensitivity = 0.0f;
    p.compressorOn = false;

    SwellEngine engine;
    engine.prepare (sr);
    engine.setParams (p, true);

    std::vector<float> buf (48000, 0.1f);
    float* chans[1] = { buf.data() };
    engine.trigger();
    engine.process (chans, 1, 0, 24000); // 500 ms: attack done, holding open
    REQUIRE_THAT (buf[23999], Catch::Matchers::WithinAbs (0.1, 1e-4));

    engine.trigger();
    engine.process (chans, 1, 24000, 48);
    REQUIRE (std::abs (buf[24047]) < 0.1f * 0.01f); // below -40 dB after 1 ms
}
