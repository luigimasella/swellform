#include <catch2/catch_test_macros.hpp>

#include "dsp/OnsetDetector.h"

#include <cmath>
#include <cstdint>
#include <vector>

using swell::OnsetDetector;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = 6.283185307179586;

    struct Note
    {
        double startSec;
        double amplitude;
        double freqHz;
        double decayTauSec;
    };

    /** Small deterministic noise source (-60 dBFS-ish) so the "silence" is not digital zero. */
    struct Noise
    {
        uint32_t state = 12345u;
        float next (float amplitude)
        {
            state = state * 1664525u + 1013904223u;
            return amplitude * (static_cast<float> (state >> 8) / 8388608.0f - 1.0f);
        }
    };

    /**
        Plucked-string-like signal: each note has a 2 ms attack ramp and an exponential
        decay, and lasts until the next note starts (like re-picking a string).
    */
    std::vector<float> renderPlucks (const std::vector<Note>& notes, double lengthSec, float noiseAmp = 0.001f)
    {
        const int n = static_cast<int> (lengthSec * sr);
        std::vector<float> out (static_cast<size_t> (n), 0.0f);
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
                const double ramp = std::min (1.0, t / 0.002);
                out[(size_t) i] += static_cast<float> (note.amplitude * ramp * std::exp (-t / note.decayTauSec)
                                                       * std::sin (twoPi * note.freqHz * t));
            }
        }

        for (auto& s : out)
            s += noise.next (noiseAmp);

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
                hits.push_back (static_cast<int> (i));
        return hits;
    }

    void requireHitsNear (const std::vector<int>& hits, const std::vector<Note>& notes, double toleranceMs)
    {
        REQUIRE (hits.size() == notes.size());
        for (size_t k = 0; k < notes.size(); ++k)
        {
            const double onset = notes[k].startSec * sr;
            CAPTURE (k, hits[k], onset);
            REQUIRE (hits[k] >= static_cast<int> (onset));
            REQUIRE (hits[k] - onset <= toleranceMs * 0.001 * sr);
        }
    }
}

TEST_CASE ("Threshold follows SENS", "[onset]")
{
    REQUIRE (OnsetDetector::thresholdDbForSensitivity (0.0f) == OnsetDetector::kMaxThresholdDb);
    REQUIRE (OnsetDetector::thresholdDbForSensitivity (1.0f) == OnsetDetector::kMinThresholdDb);
    REQUIRE (OnsetDetector::thresholdDbForSensitivity (0.25f) > OnsetDetector::thresholdDbForSensitivity (0.75f));
}

TEST_CASE ("Detects separated plucks", "[onset]")
{
    const std::vector<Note> notes { { 0.10, 0.5, 196.0, 0.10 },
                                    { 0.60, 0.4, 246.9, 0.10 },
                                    { 1.10, 0.6, 82.4, 0.10 },
                                    { 1.60, 0.3, 329.6, 0.10 } };
    const auto signal = renderPlucks (notes, 2.2);
    requireHitsNear (detect (signal, 0.5f), notes, 10.0);
}

TEST_CASE ("Detects legato plucks over a still-ringing note", "[onset]")
{
    // Long decay: the previous note is still well above the threshold when the next arrives.
    const std::vector<Note> notes { { 0.10, 0.5, 196.0, 0.4 },
                                    { 0.60, 0.5, 220.0, 0.4 },
                                    { 1.10, 0.5, 246.9, 0.4 },
                                    { 1.60, 0.5, 261.6, 0.4 } };
    const auto signal = renderPlucks (notes, 2.2);
    requireHitsNear (detect (signal, 0.5f), notes, 15.0);
}

TEST_CASE ("A steady tone triggers only once", "[onset]")
{
    for (const double freq : { 82.4, 440.0, 2000.0 })
    {
        CAPTURE (freq);
        std::vector<float> signal ((size_t) (2.0 * sr));
        for (size_t i = 0; i < signal.size(); ++i)
            signal[i] = 0.5f * (float) std::sin (twoPi * freq * (double) i / sr);
        REQUIRE (detect (signal, 0.5f).size() == 1);
    }
}

TEST_CASE ("SENS sets how easily it triggers", "[onset]")
{
    // Quiet plucks at about -30 dBFS
    const std::vector<Note> notes { { 0.10, 0.03, 196.0, 0.10 },
                                    { 0.60, 0.03, 220.0, 0.10 },
                                    { 1.10, 0.03, 246.9, 0.10 } };
    const auto signal = renderPlucks (notes, 1.6, 0.0001f);

    REQUIRE (detect (signal, 0.0f).empty());       // threshold -12 dBFS
    requireHitsNear (detect (signal, 1.0f), notes, 10.0); // threshold -60 dBFS
}

TEST_CASE ("Hysteresis: a level wobbling around the threshold triggers once", "[onset]")
{
    const float sens = 0.5f;
    const double thrDb = OnsetDetector::thresholdDbForSensitivity (sens);

    std::vector<float> signal ((size_t) (3.0 * sr));
    for (size_t i = 0; i < signal.size(); ++i)
    {
        const double t = (double) i / sr;
        const double levelDb = thrDb + 1.5 * std::sin (twoPi * 2.0 * t); // +/- 1.5 dB around threshold
        signal[i] = (float) (std::pow (10.0, levelDb / 20.0) * std::sin (twoPi * 330.0 * t));
    }

    REQUIRE (detect (signal, sens).size() == 1);
}

TEST_CASE ("Hold-off: a double pluck 15 ms apart fires once", "[onset]")
{
    const std::vector<Note> notes { { 0.100, 0.5, 196.0, 0.10 },
                                    { 0.115, 0.5, 196.0, 0.10 } };
    const auto signal = renderPlucks (notes, 0.5);
    REQUIRE (detect (signal, 0.5f).size() == 1);
}
