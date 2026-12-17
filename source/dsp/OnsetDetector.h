#pragma once

#include "DspUtils.h"

#include <cmath>

namespace swell
{

/**
    Pluck / onset detector.

    A near-instant full-wave peak follower ("fast": 0.1 ms attack, 30 ms release)
    is compared with a threshold set by SENS and with a slower running level
    ("slow": the fast envelope smoothed with a 60 ms attack and 30 ms release, so
    it sits at the current note's level but lags behind sudden jumps).

    Two ways to fire:

      1. Armed path: once the fast envelope has fallen below the re-arm level
         (threshold - hysteresis), the next crossing of the threshold fires.
      2. Rise path: while a note is still sounding (legato, alternate picking),
         a jump of the fast envelope above the slow level by the rise ratio fires.
         The ratio is scaled by SENS (1.8x at 0 %, 1.3x at 100 %).

    Typical detection latency is well under 1 ms for a sharp pick; low notes whose
    waveform takes a quarter period to peak can take a few ms, which the engine's
    lookahead covers. A short hold-off stops one pluck from firing twice.
*/
class OnsetDetector
{
public:
    static constexpr float kMaxThresholdDb = -12.0f;   // SENS 0 %   (hardest to trigger)
    static constexpr float kMinThresholdDb = -60.0f;   // SENS 100 % (easiest to trigger)
    static constexpr float kHysteresisDb   = 6.0f;
    static constexpr float kMaxRiseRatio   = 1.8f;     // SENS 0 %   (~ +5 dB)
    static constexpr float kMinRiseRatio   = 1.3f;     // SENS 100 % (~ +2.3 dB)
    static constexpr float kRearmFraction  = 0.4f;     // rise path re-arms below 1 + 0.4 * (ratio - 1)
    static constexpr double kHoldOffMs     = 20.0;

    void prepare (double sampleRate) noexcept
    {
        fastAttack  = onePoleCoeff (0.1, sampleRate);
        fastRelease = onePoleCoeff (30.0, sampleRate);
        slowAttack  = onePoleCoeff (60.0, sampleRate);
        slowRelease = onePoleCoeff (30.0, sampleRate);
        holdOffSamples = static_cast<int> (kHoldOffMs * 0.001 * sampleRate);
        reset();
    }

    void reset() noexcept
    {
        fastEnv = slowEnv = 0.0f;
        armed = true;
        riseArmed = true;
        holdOff = 0;
    }

    /** sens in [0, 1]; higher = triggers more easily. */
    void setSensitivity (float sens) noexcept
    {
        threshold = dbToGain (thresholdDbForSensitivity (sens));
        rearmLevel = threshold * dbToGain (-kHysteresisDb);
        riseRatio = riseRatioForSensitivity (sens);
        riseRearmRatio = 1.0f + kRearmFraction * (riseRatio - 1.0f);
    }

    static float thresholdDbForSensitivity (float sens) noexcept
    {
        sens = std::clamp (sens, 0.0f, 1.0f);
        return kMaxThresholdDb + sens * (kMinThresholdDb - kMaxThresholdDb);
    }

    static float riseRatioForSensitivity (float sens) noexcept
    {
        sens = std::clamp (sens, 0.0f, 1.0f);
        return kMaxRiseRatio + sens * (kMinRiseRatio - kMaxRiseRatio);
    }

    /** Feed one sample of the dry input. Returns true on the sample where an onset fires. */
    bool process (float x) noexcept
    {
        const float rect = std::abs (x);

        fastEnv = rect + (rect > fastEnv ? fastAttack : fastRelease) * (fastEnv - rect);
        slowEnv = fastEnv + (fastEnv > slowEnv ? slowAttack : slowRelease) * (slowEnv - fastEnv);

        if (holdOff > 0)
            --holdOff;

        if (fastEnv < rearmLevel)
            armed = true;

        if (fastEnv < slowEnv * riseRearmRatio)
            riseArmed = true;

        if (holdOff > 0 || fastEnv <= threshold)
            return false;

        const bool armedHit = armed;
        const bool riseHit  = riseArmed && fastEnv > slowEnv * riseRatio;

        if (! (armedHit || riseHit))
            return false;

        armed = false;
        riseArmed = false;
        holdOff = holdOffSamples;
        return true;
    }

    float getEnvelope() const noexcept { return fastEnv; }
    float getThreshold() const noexcept { return threshold; }

private:
    float fastAttack = 0.0f, fastRelease = 0.0f, slowAttack = 0.0f, slowRelease = 0.0f;
    float fastEnv = 0.0f, slowEnv = 0.0f;
    float threshold = dbToGain (-36.0f), rearmLevel = dbToGain (-42.0f);
    float riseRatio = 1.55f, riseRearmRatio = 1.22f;
    bool armed = true, riseArmed = true;
    int holdOff = 0, holdOffSamples = 0;
};

} // namespace swell
