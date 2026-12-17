#pragma once

#include <algorithm>

namespace swell
{

enum class Curve : int
{
    Linear = 0,
    Parabolic = 1,
    SCurve = 2
};

/**
    Attack/decay envelope generator.

    - trigger() restarts the attack from zero.
    - Attack at kMinTimeMs means "attack off": the level jumps straight to 1.
    - Decay at kMaxTimeMs means "decay off": the level holds at 1 until the next trigger.
    - The decay is the time-mirror of the attack curve (decay(t) = attack(1 - t)).
    - Continuous mode restarts the attack whenever the decay finishes (and starts
      cycling on its own when the envelope is idle), giving a tremolo.
*/
class AttackDecayEnvelope
{
public:
    static constexpr double kMinTimeMs = 4.0;
    static constexpr double kMaxTimeMs = 8000.0;

    enum class Stage
    {
        Idle,
        Attack,
        Decay,
        Hold
    };

    void prepare (double newSampleRate) noexcept
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        updateIncrements();
        reset();
    }

    void reset() noexcept
    {
        stage = Stage::Idle;
        phase = 0.0;
        level = 0.0f;
    }

    void setAttackMs (double ms) noexcept
    {
        attackMs = std::clamp (ms, kMinTimeMs, kMaxTimeMs);
        updateIncrements();
    }

    void setDecayMs (double ms) noexcept
    {
        decayMs = std::clamp (ms, kMinTimeMs, kMaxTimeMs);
        updateIncrements();
        if (stage == Stage::Hold && ! isDecayDisabled())
            startDecay();
        else if (stage == Stage::Decay && isDecayDisabled())
            stage = Stage::Hold;
    }

    void setCurve (Curve c) noexcept { curve = c; }
    void setContinuous (bool shouldCycle) noexcept { continuous = shouldCycle; }

    bool isAttackDisabled() const noexcept { return attackMs <= kMinTimeMs * 1.0001; }
    bool isDecayDisabled() const noexcept { return decayMs >= kMaxTimeMs * 0.9999; }

    void trigger() noexcept { startAttack(); }

    /** Returns the envelope level for the current sample, then advances one sample. */
    float process() noexcept
    {
        if (stage == Stage::Idle && continuous)
            startAttack();

        float out = 0.0f;

        switch (stage)
        {
            case Stage::Idle:
                out = 0.0f;
                break;

            case Stage::Hold:
                out = 1.0f;
                break;

            case Stage::Attack:
                out = shape (static_cast<float> (phase), curve);
                phase += attackIncrement;
                if (phase >= 1.0)
                    startDecay();
                break;

            case Stage::Decay:
                out = shape (static_cast<float> (1.0 - phase), curve);
                phase += decayIncrement;
                if (phase >= 1.0)
                {
                    stage = Stage::Idle;
                    phase = 0.0;
                }
                break;
        }

        level = out;
        return out;
    }

    Stage getStage() const noexcept { return stage; }
    float getLevel() const noexcept { return level; }

    /** Rising curve 0 -> 1 for t in [0, 1]. */
    static float shape (float t, Curve c) noexcept
    {
        t = std::clamp (t, 0.0f, 1.0f);
        switch (c)
        {
            case Curve::Linear:    return t;
            case Curve::Parabolic: return t * t;
            case Curve::SCurve:    return t * t * (3.0f - 2.0f * t);
        }
        return t;
    }

private:
    void updateIncrements() noexcept
    {
        attackIncrement = 1.0 / (attackMs * 0.001 * sampleRate);
        decayIncrement = 1.0 / (decayMs * 0.001 * sampleRate);
    }

    void startAttack() noexcept
    {
        phase = 0.0;
        if (isAttackDisabled())
            startDecay();
        else
            stage = Stage::Attack;
    }

    void startDecay() noexcept
    {
        phase = 0.0;
        stage = isDecayDisabled() ? Stage::Hold : Stage::Decay;
    }

    double sampleRate = 44100.0;
    double attackMs = 300.0, decayMs = kMaxTimeMs;
    double attackIncrement = 0.0, decayIncrement = 0.0;
    Curve curve = Curve::Parabolic;
    bool continuous = false;

    Stage stage = Stage::Idle;
    double phase = 0.0;
    float level = 0.0f;
};

} // namespace swell
