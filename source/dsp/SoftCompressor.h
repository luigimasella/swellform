#pragma once

#include "DspUtils.h"

#include <cmath>

namespace swell
{

/**
    Gentle, OTA-flavoured input compressor.

    Feed-forward, soft-knee gain computer working in dB, with a peak detector and
    program-style attack/release, followed by a mild tanh stage (the transfer curve
    of an OTA's differential input). Fixed settings: it is an "on/off" voicing
    control, like the input compressor on the hardware it is inspired by.
*/
class SoftCompressor
{
public:
    static constexpr float kThresholdDb = -28.0f;
    static constexpr float kRatio       = 3.0f;
    static constexpr float kKneeDb      = 12.0f;
    static constexpr double kAttackMs   = 3.0;
    static constexpr double kReleaseMs  = 150.0;

    void prepare (double sampleRate) noexcept
    {
        attackCoeff  = onePoleCoeff (kAttackMs, sampleRate);
        releaseCoeff = onePoleCoeff (kReleaseMs, sampleRate);
        reset();
    }

    void reset() noexcept { gainReductionDb = 0.0f; }

    /** Static gain computer: gain change in dB (<= 0) for an input level in dB. */
    static float computeGainReductionDb (float inputDb) noexcept
    {
        const float over = inputDb - kThresholdDb;
        const float slope = 1.0f / kRatio - 1.0f;

        if (2.0f * over < -kKneeDb)
            return 0.0f;

        if (2.0f * over > kKneeDb)
            return slope * over;

        const float k = over + kKneeDb * 0.5f;
        return slope * k * k / (2.0f * kKneeDb);
    }

    static float makeupGainDb() noexcept { return 0.5f * -kThresholdDb * (1.0f - 1.0f / kRatio); }

    /** Feed the (channel-linked) detector sample; returns the linear gain to apply this sample. */
    float processDetector (float detectorSample) noexcept
    {
        const float targetDb = computeGainReductionDb (gainToDb (std::abs (detectorSample)));
        const float coeff = targetDb < gainReductionDb ? attackCoeff : releaseCoeff;
        gainReductionDb = targetDb + coeff * (gainReductionDb - targetDb);
        return dbToGain (gainReductionDb + makeupGainDb());
    }

    static float saturate (float x) noexcept { return std::tanh (x); }

    float getGainReductionDb() const noexcept { return gainReductionDb; }

private:
    float attackCoeff = 0.0f, releaseCoeff = 0.0f;
    float gainReductionDb = 0.0f;
};

} // namespace swell
