#pragma once

#include <algorithm>
#include <cmath>

namespace swell
{

inline float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

inline float gainToDb (float gain, float floorDb = -120.0f) noexcept
{
    return gain > 0.0f ? std::max (floorDb, 20.0f * std::log10 (gain)) : floorDb;
}

/** Coefficient for a one-pole smoother: y = x + c * (y - x). timeMs is the time constant. */
inline float onePoleCoeff (double timeMs, double sampleRate) noexcept
{
    if (timeMs <= 0.0 || sampleRate <= 0.0)
        return 0.0f;
    return static_cast<float> (std::exp (-1.0 / (timeMs * 0.001 * sampleRate)));
}

/** Linear ramp smoother for user parameters. Allocation-free. */
class LinearSmoother
{
public:
    void prepare (double sampleRate, double rampMs) noexcept
    {
        steps = std::max (1, static_cast<int> (sampleRate * rampMs * 0.001));
        remaining = 0;
        current = target;
    }

    void setCurrentAndTarget (float v) noexcept
    {
        current = target = v;
        remaining = 0;
    }

    void setTarget (float v) noexcept
    {
        if (v == target)
            return;
        target = v;
        remaining = steps;
        increment = (target - current) / static_cast<float> (steps);
    }

    float next() noexcept
    {
        if (remaining > 0)
        {
            current += increment;
            if (--remaining == 0)
                current = target;
        }
        return current;
    }

    float getCurrent() const noexcept { return current; }
    float getTarget() const noexcept { return target; }

private:
    float current = 0.0f, target = 0.0f, increment = 0.0f;
    int steps = 1, remaining = 0;
};

} // namespace swell
