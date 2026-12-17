#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "dsp/SoftCompressor.h"
#include "dsp/SwellEngine.h"

#include <cmath>
#include <vector>

using namespace swell;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = 6.283185307179586;

    struct StereoBuffer
    {
        explicit StereoBuffer (int n) : left ((size_t) n), right ((size_t) n) {}
        std::vector<float> left, right;
        float* ptrs[2] {};
        float* const* channels()
        {
            ptrs[0] = left.data();
            ptrs[1] = right.data();
            return ptrs;
        }
        int size() const { return (int) left.size(); }
    };

    StereoBuffer sine (int n, float amp, double freq = 220.0)
    {
        StereoBuffer b (n);
        for (int i = 0; i < n; ++i)
            b.left[(size_t) i] = b.right[(size_t) i] = amp * (float) std::sin (twoPi * freq * i / sr);
        return b;
    }

    float peak (const std::vector<float>& v, int from, int to)
    {
        float p = 0.0f;
        for (int i = from; i < to; ++i)
            p = std::max (p, std::abs (v[(size_t) i]));
        return p;
    }
}

TEST_CASE ("Blend 0 % passes the dry signal at the output level", "[engine]")
{
    SwellEngine engine;
    EngineParams p;
    p.blend = 0.0f;
    p.outputGain = 0.5f;
    engine.prepare (sr);
    engine.setParams (p, true);

    auto buf = sine (4800, 0.25f);
    const auto original = buf.left;
    engine.process (buf.channels(), 2, 0, buf.size());

    for (int i = 0; i < buf.size(); ++i)
        REQUIRE_THAT (buf.left[(size_t) i], WithinAbs (0.5f * original[(size_t) i], 1e-6));
}

TEST_CASE ("Wet signal is silent before a trigger and swells after it", "[engine]")
{
    SwellEngine engine;
    EngineParams p;
    p.sensitivity = 0.0f;        // threshold -12 dBFS: the quiet test tone will not self-trigger
    p.attackMs = 100.0;
    p.decayMs = AttackDecayEnvelope::kMaxTimeMs;
    p.curve = Curve::Linear;
    p.compressorOn = false;
    p.blend = 1.0f;
    engine.prepare (sr);
    engine.setParams (p, true);

    auto buf = sine (48000, 0.1f);
    engine.process (buf.channels(), 2, 0, 4800);
    REQUIRE (peak (buf.left, 0, 4800) < 1e-6f);
    REQUIRE (engine.getTriggerCount() == 0);

    engine.trigger();
    engine.process (buf.channels(), 2, 4800, buf.size() - 4800);

    // Half-way through the 100 ms linear attack: about half level
    REQUIRE_THAT (peak (buf.left, 4800 + 2300, 4800 + 2500), WithinAbs (0.05, 0.005));
    // Well after the attack with decay off: full level, held
    REQUIRE_THAT (peak (buf.left, 30000, 48000), WithinAbs (0.1, 0.002));
    REQUIRE_THAT (peak (buf.right, 30000, 48000), WithinAbs (0.1, 0.002));
}

TEST_CASE ("A pluck in the input triggers the envelope", "[engine]")
{
    SwellEngine engine;
    EngineParams p;
    p.sensitivity = 0.5f;
    engine.prepare (sr);
    engine.setParams (p, true);

    StereoBuffer buf (24000);
    for (int i = 4800; i < buf.size(); ++i)
    {
        const double t = (i - 4800) / sr;
        buf.left[(size_t) i] = buf.right[(size_t) i] = (float) (0.5 * std::exp (-t / 0.2) * std::sin (twoPi * 196.0 * t));
    }

    engine.process (buf.channels(), 2, 0, buf.size());
    REQUIRE (engine.getTriggerCount() == 1);
}

TEST_CASE ("Volume at -inf mutes the output", "[engine]")
{
    SwellEngine engine;
    EngineParams p;
    p.outputGain = 0.0f;
    p.blend = 0.0f;
    engine.prepare (sr);
    engine.setParams (p, true);

    auto buf = sine (4800, 0.5f);
    engine.process (buf.channels(), 2, 0, buf.size());
    REQUIRE (peak (buf.left, 0, buf.size()) == 0.0f);
}

TEST_CASE ("Mono processing works", "[engine]")
{
    SwellEngine engine;
    EngineParams p;
    p.attackMs = AttackDecayEnvelope::kMinTimeMs;
    p.compressorOn = false;
    engine.prepare (sr);
    engine.setParams (p, true);
    engine.trigger();

    auto buf = sine (4800, 0.2f);
    engine.process (buf.channels(), 1, 0, buf.size());
    REQUIRE_THAT (peak (buf.left, 2400, 4800), WithinAbs (0.2, 0.002));
}

TEST_CASE ("Compressor gain computer", "[compressor]")
{
    // Below the knee: no gain change
    REQUIRE (SoftCompressor::computeGainReductionDb (-60.0f) == 0.0f);
    // Well above: slope of 1/ratio
    const float over = 20.0f;
    REQUIRE_THAT (SoftCompressor::computeGainReductionDb (SoftCompressor::kThresholdDb + over),
                  WithinAbs (over * (1.0f / SoftCompressor::kRatio - 1.0f), 1e-4));
    // Monotonic and continuous through the knee
    float last = 1.0f;
    for (float db = -60.0f; db <= 0.0f; db += 0.25f)
    {
        const float gr = SoftCompressor::computeGainReductionDb (db);
        REQUIRE (gr <= 0.0f);
        REQUIRE (gr <= last + 1e-6f);
        last = gr;
    }
}

TEST_CASE ("Compressor evens out loud and quiet input", "[compressor]")
{
    auto settledGain = [] (float amp)
    {
        SoftCompressor c;
        c.prepare (sr);
        float g = 1.0f;
        for (int i = 0; i < 48000; ++i)
            g = c.processDetector (amp * (float) std::sin (twoPi * 220.0 * i / sr));
        return g;
    };

    const float loud = settledGain (0.5f);   // ~ -6 dBFS
    const float quiet = settledGain (0.01f); // -40 dBFS
    REQUIRE (loud < quiet);
    // Output level difference is smaller than the 34 dB input difference
    const float outDiffDb = 20.0f * std::log10 ((0.5f * loud) / (0.01f * quiet));
    REQUIRE (outDiffDb < 25.0f);
}
