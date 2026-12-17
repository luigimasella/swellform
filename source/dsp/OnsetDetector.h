#pragma once

#include "DspUtils.h"

#include <cmath>

namespace swell
{

/**
    Pluck / onset detector.

    A full-wave rectified peak follower ("fast" envelope) is compared with a
    threshold set by SENS. Two ways to fire:

      1. Armed path: once the fast envelope has fallen below the re-arm level
         (threshold - hysteresis), the next crossing of the threshold fires.
      2. Rise path: while a note is still sounding (legato playing), a sudden jump
         of the fast envelope above a slower, smoothed copy of itself fires.

    A short hold-off stops one pluck from firing twice.
*/
class OnsetDetector
{
public:
    static constexpr float kMaxThresholdDb = -12.0f;   // SENS 0 %   (hardest to trigger)
    static constexpr float kMinThresholdDb = -60.0f;   // SENS 100 % (easiest to trigger)
    static constexpr float kHysteresisDb   = 6.0f;
    static constexpr float kRiseRatio      = 1.6f;     // ~ +4 dB jump over the slow envelope
    static constexpr float kRiseRearmRatio = 1.2f;
    static constexpr double kHoldOffMs     = 40.0;

    void prepare (double sampleRate) noexcept
    {
        fastAttack  = onePoleCoeff (0.5, sampleRate);
        fastRelease = onePoleCoeff (30.0, sampleRate);
        slowAttack  = onePoleCoeff (25.0, sampleRate);
        slowRelease = onePoleCoeff (250.0, sampleRate);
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
    }

    static float thresholdDbForSensitivity (float sens) noexcept
    {
        sens = std::clamp (sens, 0.0f, 1.0f);
        return kMaxThresholdDb + sens * (kMinThresholdDb - kMaxThresholdDb);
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

        if (fastEnv < slowEnv * kRiseRearmRatio)
            riseArmed = true;

        if (holdOff > 0 || fastEnv <= threshold)
            return false;

        const bool armedHit = armed;
        const bool riseHit  = riseArmed && fastEnv > slowEnv * kRiseRatio;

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
    bool armed = true, riseArmed = true;
    int holdOff = 0, holdOffSamples = 0;
};

} // namespace swell
