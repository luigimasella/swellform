#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "dsp/Envelope.h"

#include <vector>

using swell::AttackDecayEnvelope;
using swell::Curve;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace
{
    constexpr double sr = 48000.0;

    AttackDecayEnvelope makeEnv (double attackMs, double decayMs, Curve c = Curve::Linear)
    {
        AttackDecayEnvelope env;
        env.prepare (sr);
        env.setAttackMs (attackMs);
        env.setDecayMs (decayMs);
        env.setCurve (c);
        return env;
    }

    /** Samples from trigger until the envelope enters `stage` (or maxSamples). */
    int samplesUntilStage (AttackDecayEnvelope& env, AttackDecayEnvelope::Stage stage, int maxSamples)
    {
        for (int n = 0; n < maxSamples; ++n)
        {
            env.process();
            if (env.getStage() == stage)
                return n + 1;
        }
        return -1;
    }

    double msToSamples (double ms) { return ms * 0.001 * sr; }
}

TEST_CASE ("Envelope is silent until triggered", "[envelope]")
{
    auto env = makeEnv (100.0, 100.0);
    for (int i = 0; i < 1000; ++i)
        REQUIRE (env.process() == 0.0f);
    REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Idle);
}

TEST_CASE ("Attack and decay timing is within 1 %", "[envelope][timing]")
{
    for (const double attackMs : { 10.0, 100.0, 1000.0, 5000.0 })
    {
        for (const double decayMs : { 20.0, 500.0, 3000.0 })
        {
            CAPTURE (attackMs, decayMs);
            auto env = makeEnv (attackMs, decayMs, Curve::Parabolic);
            env.trigger();

            const int attackSamples = samplesUntilStage (env, AttackDecayEnvelope::Stage::Decay, (int) msToSamples (10000.0));
            REQUIRE_THAT ((double) attackSamples, WithinRel (msToSamples (attackMs), 0.01));

            const int decaySamples = samplesUntilStage (env, AttackDecayEnvelope::Stage::Idle, (int) msToSamples (10000.0));
            REQUIRE_THAT ((double) decaySamples, WithinRel (msToSamples (decayMs), 0.01));
        }
    }
}

TEST_CASE ("Attack at minimum is off (instant)", "[envelope][off]")
{
    auto env = makeEnv (AttackDecayEnvelope::kMinTimeMs, 200.0);
    REQUIRE (env.isAttackDisabled());
    env.trigger();
    REQUIRE (env.process() == 1.0f);
    REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Decay);
}

TEST_CASE ("Decay at maximum is off (holds until next trigger)", "[envelope][off]")
{
    auto env = makeEnv (50.0, AttackDecayEnvelope::kMaxTimeMs);
    REQUIRE (env.isDecayDisabled());
    env.trigger();

    float last = 0.0f;
    for (int i = 0; i < (int) msToSamples (12000.0); ++i)
        last = env.process();

    REQUIRE (last == 1.0f);
    REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Hold);

    env.trigger(); // restarts the attack
    REQUIRE (env.process() == 0.0f);
}

TEST_CASE ("Both off: gate-like, full level on trigger and held", "[envelope][off]")
{
    auto env = makeEnv (AttackDecayEnvelope::kMinTimeMs, AttackDecayEnvelope::kMaxTimeMs);
    env.trigger();
    REQUIRE (env.process() == 1.0f);
    REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Hold);
}

TEST_CASE ("Curve shapes", "[envelope][curve]")
{
    SECTION ("static shapes")
    {
        REQUIRE_THAT (AttackDecayEnvelope::shape (0.5f, Curve::Linear), WithinAbs (0.5, 1e-6));
        REQUIRE_THAT (AttackDecayEnvelope::shape (0.5f, Curve::Parabolic), WithinAbs (0.25, 1e-6));
        REQUIRE_THAT (AttackDecayEnvelope::shape (0.5f, Curve::SCurve), WithinAbs (0.5, 1e-6));
        REQUIRE_THAT (AttackDecayEnvelope::shape (0.25f, Curve::SCurve), WithinAbs (0.15625, 1e-6));
        REQUIRE_THAT (AttackDecayEnvelope::shape (0.75f, Curve::SCurve), WithinAbs (0.84375, 1e-6));

        for (auto c : { Curve::Linear, Curve::Parabolic, Curve::SCurve })
        {
            REQUIRE (AttackDecayEnvelope::shape (0.0f, c) == 0.0f);
            REQUIRE (AttackDecayEnvelope::shape (1.0f, c) == 1.0f);
        }
    }

    SECTION ("envelope follows the shape mid-attack and mirrors it in the decay")
    {
        const double attackMs = 100.0, decayMs = 200.0;
        for (auto c : { Curve::Linear, Curve::Parabolic, Curve::SCurve })
        {
            CAPTURE ((int) c);
            auto env = makeEnv (attackMs, decayMs, c);
            env.trigger();

            const int quarterAttack = (int) msToSamples (attackMs * 0.25);
            float v = 0.0f;
            for (int i = 0; i <= quarterAttack; ++i)
                v = env.process();
            REQUIRE_THAT (v, WithinAbs (AttackDecayEnvelope::shape (0.25f, c), 1e-3));

            samplesUntilStage (env, AttackDecayEnvelope::Stage::Decay, (int) msToSamples (1000.0));

            const int quarterDecay = (int) msToSamples (decayMs * 0.25);
            for (int i = 0; i < quarterDecay; ++i)
                v = env.process();
            REQUIRE_THAT (v, WithinAbs (AttackDecayEnvelope::shape (0.75f, c), 1e-3));
        }
    }

    SECTION ("parabolic is slower than linear early in the attack")
    {
        auto lin = makeEnv (100.0, 100.0, Curve::Linear);
        auto par = makeEnv (100.0, 100.0, Curve::Parabolic);
        lin.trigger();
        par.trigger();
        for (int i = 0; i < (int) msToSamples (30.0); ++i)
        {
            lin.process();
            par.process();
        }
        REQUIRE (par.getLevel() < lin.getLevel());
    }
}

TEST_CASE ("Trigger restarts the attack from zero", "[envelope][retrigger]")
{
    for (auto c : { Curve::Linear, Curve::Parabolic, Curve::SCurve })
    {
        auto env = makeEnv (50.0, 500.0, c);
        env.trigger();

        // Into the decay
        for (int i = 0; i < (int) msToSamples (150.0); ++i)
            env.process();
        REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Decay);
        REQUIRE (env.getLevel() > 0.3f);

        env.trigger();
        REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Attack);
        REQUIRE (env.process() == 0.0f);

        // And the new attack takes the full attack time again
        const int attackSamples = samplesUntilStage (env, AttackDecayEnvelope::Stage::Decay, (int) msToSamples (1000.0));
        REQUIRE_THAT ((double) attackSamples, WithinRel (msToSamples (50.0), 0.01));
    }
}

TEST_CASE ("Retrigger mid-attack also restarts from zero", "[envelope][retrigger]")
{
    {
        auto env = makeEnv (200.0, 200.0, Curve::Linear);
        env.trigger();
        for (int i = 0; i < (int) msToSamples (100.0); ++i)
            env.process();
        REQUIRE (env.getLevel() > 0.4f);
        env.trigger();
        REQUIRE (env.process() == 0.0f);
    }
}

TEST_CASE ("Continuous envelope cycles attack/decay", "[envelope][continuous]")
{
    const double attackMs = 40.0, decayMs = 60.0; // 100 ms period
    auto env = makeEnv (attackMs, decayMs, Curve::Linear);
    env.setContinuous (true);

    // Starts on its own, without a trigger
    int attackStarts = 0;
    auto previous = env.getStage();
    std::vector<int> startPositions;
    for (int n = 0; n < (int) msToSamples (1000.0); ++n)
    {
        env.process();
        const auto stage = env.getStage();
        if (stage == AttackDecayEnvelope::Stage::Attack && previous != AttackDecayEnvelope::Stage::Attack)
        {
            ++attackStarts;
            startPositions.push_back (n);
        }
        previous = stage;
    }

    REQUIRE (attackStarts >= 9);
    REQUIRE (attackStarts <= 11);

    for (size_t i = 1; i < startPositions.size(); ++i)
        REQUIRE_THAT ((double) (startPositions[i] - startPositions[i - 1]), WithinRel (msToSamples (attackMs + decayMs), 0.01));

    SECTION ("turning continuous off lets the envelope finish and stop")
    {
        env.setContinuous (false);
        for (int n = 0; n < (int) msToSamples (200.0); ++n)
            env.process();
        REQUIRE (env.getStage() == AttackDecayEnvelope::Stage::Idle);
        REQUIRE (env.process() == 0.0f);
    }
}
