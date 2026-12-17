#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "dsp/PolyEnvelopeBank.h"
#include "dsp/SwellEngine.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <random>
#include <vector>

using namespace swell;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double twoPi = 6.283185307179586;

    double midiToHz (int note) { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }

    /** Plucked harmonic tone starting at startSec, added into buf. */
    void addPluck (std::vector<float>& buf, double startSec, int midiNote, float amp, double decaySec = 2.0)
    {
        const double f0 = midiToHz (midiNote);
        const auto start = (size_t) (startSec * sr);
        for (size_t i = start; i < buf.size(); ++i)
        {
            const double t = (double) (i - start) / sr;
            double v = 0.0;
            for (int h = 1; h <= 4; ++h)
                v += std::sin (twoPi * f0 * h * t) / h;
            buf[i] += (float) (amp * std::exp (-t / decaySec) * v);
        }
    }

    /** Amplitude of one frequency in a Hann-windowed segment. */
    double toneLevel (const std::vector<float>& buf, double centreSec, double freq, int window = 8192)
    {
        const int start = (int) (centreSec * sr) - window / 2;
        std::complex<double> acc {};
        double wsum = 0.0;
        for (int n = 0; n < window; ++n)
        {
            const double w = 0.5 - 0.5 * std::cos (twoPi * n / (window - 1));
            const double ph = twoPi * freq * (start + n) / sr;
            acc += w * (double) buf[(size_t) (start + n)] * std::complex<double> (std::cos (ph), -std::sin (ph));
            wsum += w;
        }
        return 2.0 * std::abs (acc) / wsum;
    }

    /** Karplus-Strong plucked string, a closer stand-in for a guitar than a sum of sines. */
    void addString (std::vector<float>& buf, double startSec, int midiNote, float amp, double feedback, std::mt19937& rng)
    {
        const int period = (int) std::lround (sr / midiToHz (midiNote));
        std::vector<float> line ((size_t) period);
        std::uniform_real_distribution<float> burst (-1.0f, 1.0f);
        for (auto& v : line)
            v = burst (rng);
        float prev = 0.0f;
        size_t k = 0;
        for (size_t i = (size_t) (startSec * sr); i < buf.size(); ++i, ++k)
        {
            const size_t j = k % (size_t) period;
            const float y = line[j];
            line[j] = (float) feedback * 0.5f * (y + prev);
            prev = y;
            buf[i] += amp * y;
        }
    }

    double db (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1e-9)); }

    std::vector<float> runEngine (const std::vector<float>& input, const EngineParams& p,
                                  const std::vector<std::pair<size_t, int>>& midiNotes = {})
    {
        SwellEngine engine;
        engine.prepare (sr);
        engine.setParams (p, true);

        std::vector<float> buf = input;
        float* chans[1] = { buf.data() };
        size_t pos = 0;
        for (const auto& [at, note] : midiNotes)
        {
            engine.process (chans, 1, (int) pos, (int) (at - pos));
            engine.triggerNote (note);
            pos = at;
        }
        engine.process (chans, 1, (int) pos, (int) (buf.size() - pos));
        return buf;
    }

    EngineParams polyParams (double attackMs, double decayMs)
    {
        EngineParams p;
        p.poly = true;
        p.attackMs = attackMs;
        p.decayMs = decayMs;
        p.compressorOn = false;
        p.blend = 1.0f;
        return p;
    }
}

TEST_CASE ("Poly bank covers the audio range", "[poly]")
{
    PolyEnvelopeBank bank;
    bank.prepare (sr);
    REQUIRE (bank.getNumBands() > 60);
    REQUIRE (bank.getNumBands() <= PolyEnvelopeBank::kMaxBands);
    REQUIRE (bank.getBandFrequency (0) < 41.0f);                       // low E of a bass
    REQUIRE (bank.getBandFrequency (bank.getNumBands() - 1) > 12000.0f);

    // Semitone resolution in the guitar range
    REQUIRE (bank.nearestBand (midiToHz (45)) != bank.nearestBand (midiToHz (46)));
    REQUIRE (bank.nearestBand (midiToHz (64)) != bank.nearestBand (midiToHz (65)));

    // Works at other rates
    PolyEnvelopeBank low;
    low.prepare (22050.0);
    REQUIRE (low.getBandFrequency (low.getNumBands() - 1) < 0.45f * 22050.0f);
}

TEST_CASE ("Poly bank is transparent when every envelope is fully open", "[poly]")
{
    PolyEnvelopeBank bank;
    bank.prepare (sr);
    bank.setAttackMs (AttackDecayEnvelope::kMinTimeMs);  // off: jump to full
    bank.setDecayMs (AttackDecayEnvelope::kMaxTimeMs);   // off: hold
    bank.triggerAll();

    std::mt19937 rng (1);
    std::normal_distribution<float> noise (0.0f, 0.1f);

    float maxErr = 0.0f;
    for (int i = 0; i < 48000; ++i)
    {
        float in[2] = { noise (rng), noise (rng) };
        float out[2] {};
        bank.processFrame (in, out, 2);
        if (i > 2400)
            maxErr = std::max ({ maxErr, std::abs (out[0] - in[0]), std::abs (out[1] - in[1]) });
    }
    REQUIRE (maxErr < 1.0e-3f);
}

TEST_CASE ("Poly bank is silent before any note", "[poly]")
{
    PolyEnvelopeBank bank;
    bank.prepare (sr);
    float peak = 0.0f;
    for (int i = 0; i < 4800; ++i)
    {
        float in[1] = { 1.0e-5f * (float) std::sin (twoPi * 220.0 * i / sr) }; // far below threshold
        float out[1] {};
        bank.processFrame (in, out, 1);
        peak = std::max (peak, std::abs (out[0]));
    }
    REQUIRE (peak < 1.0e-7f);
}

TEST_CASE ("Poly mode swells a new note without touching the one already ringing", "[poly]")
{
    std::vector<float> in ((size_t) (2.5 * sr), 0.0f);
    addPluck (in, 0.1, 45, 0.3f);   // A2 sustains
    addPluck (in, 1.2, 49, 0.3f);   // C#3 arrives later

    const double fA = midiToHz (45), fB = midiToHz (49);
    const auto poly = runEngine (in, polyParams (400.0, AttackDecayEnvelope::kMaxTimeMs));

    // Before C#3: A2 has swelled to full
    REQUIRE (std::abs (db (toneLevel (poly, 1.05, fA) / toneLevel (in, 1.05, fA))) < 2.0);

    // Just after C#3 is plucked: A2 keeps its level, C#3 is still near silent
    REQUIRE (std::abs (db (toneLevel (poly, 1.3, fA) / toneLevel (in, 1.3, fA))) < 3.0);
    REQUIRE (db (toneLevel (poly, 1.3, fB) / toneLevel (in, 1.3, fB)) < -10.0);

    // Later: C#3 has swelled in too
    REQUIRE (std::abs (db (toneLevel (poly, 2.2, fB) / toneLevel (in, 2.2, fB))) < 2.5);

    // Mono mode, for contrast, restarts the whole signal: A2 drops when C#3 arrives
    EngineParams mono = polyParams (400.0, AttackDecayEnvelope::kMaxTimeMs);
    mono.poly = false;
    const auto monoOut = runEngine (in, mono);
    REQUIRE (db (toneLevel (monoOut, 1.3, fA) / toneLevel (in, 1.3, fA)) < -10.0);
}

TEST_CASE ("Poly decay-only gives each note its own fade-out", "[poly]")
{
    std::vector<float> in ((size_t) (2.0 * sr), 0.0f);
    addPluck (in, 0.1, 45, 0.3f, 10.0);
    addPluck (in, 1.0, 52, 0.3f, 10.0);

    const double fA = midiToHz (45), fE = midiToHz (52);
    const auto out = runEngine (in, polyParams (AttackDecayEnvelope::kMinTimeMs, 300.0));

    // A2 has faded by the time E3 arrives; E3 is at full level right after its pluck
    REQUIRE (db (toneLevel (out, 0.9, fA, 4096) / toneLevel (in, 0.9, fA, 4096)) < -20.0);
    REQUIRE (db (toneLevel (out, 1.06, fE, 4096) / toneLevel (in, 1.06, fE, 4096)) > -6.0);
}

TEST_CASE ("Poly MIDI note-on restarts only that note's bands", "[poly]")
{
    // Two sustained tones at a constant level: no onsets after the start
    std::vector<float> in ((size_t) (2.0 * sr), 0.0f);
    addPluck (in, 0.0, 45, 0.3f, 1.0e6);
    addPluck (in, 0.0, 49, 0.3f, 1.0e6);

    const auto out = runEngine (in, polyParams (300.0, AttackDecayEnvelope::kMaxTimeMs),
                                { { (size_t) (1.2 * sr), 49 } });

    const double fA = midiToHz (45), fB = midiToHz (49);
    REQUIRE (std::abs (db (toneLevel (out, 1.1, fB) / toneLevel (in, 1.1, fB))) < 2.0);
    REQUIRE (std::abs (db (toneLevel (out, 1.3, fA) / toneLevel (in, 1.3, fA))) < 2.0);
    REQUIRE (db (toneLevel (out, 1.3, fB) / toneLevel (in, 1.3, fB)) < -8.0);
}

TEST_CASE ("Switching between Mono and Poly is click-free", "[poly]")
{
    SwellEngine engine;
    EngineParams p = polyParams (AttackDecayEnvelope::kMinTimeMs, AttackDecayEnvelope::kMaxTimeMs);
    p.poly = false;
    engine.prepare (sr);
    engine.setParams (p, true);

    std::vector<float> buf ((size_t) sr);
    for (size_t i = 0; i < buf.size(); ++i)
        buf[i] = 0.3f * (float) std::sin (twoPi * 220.0 * (double) i / sr);
    float* chans[1] = { buf.data() };

    engine.trigger();
    engine.process (chans, 1, 0, 24000);
    p.poly = true;
    engine.setParams (p);
    engine.trigger();
    engine.process (chans, 1, 24000, 24000);

    float maxStep = 0.0f;
    for (size_t i = 23000; i < 26000; ++i)
        maxStep = std::max (maxStep, std::abs (buf[i] - buf[i - 1]));
    // A 220 Hz sine at 0.3 changes by at most ~0.0087 per sample
    REQUIRE (maxStep < 0.02f);
}

TEST_CASE ("Poly keeps catching new notes while earlier ones ring", "[poly]")
{
    // Regression: bands that had opened stayed open, so after a few notes nothing swelled.
    std::mt19937 rng (3);
    const std::vector<int> notes { 40, 45, 50, 55, 59, 64, 52, 57, 62, 67, 47, 43, 40, 45, 50, 55, 59, 64 };
    std::vector<double> onsets;
    std::vector<float> in ((size_t) (8.0 * sr), 0.0f);
    for (size_t n = 0; n < notes.size(); ++n)
    {
        onsets.push_back (0.2 + 0.4 * (double) n);
        addString (in, onsets.back(), notes[n], 0.25f, 0.99, rng);
    }

    PolyEnvelopeBank bank;
    bank.prepare (sr);
    bank.setAttackMs (300.0);
    bank.setDecayMs (AttackDecayEnvelope::kMaxTimeMs);

    std::vector<bool> caught (notes.size(), false);
    for (size_t i = 0; i < in.size(); ++i)
    {
        float x[1] = { in[i] }, y[1] {};
        bank.processFrame (x, y, 1);
        for (size_t n = 0; n < notes.size(); ++n)
        {
            const auto start = (size_t) (onsets[n] * sr);
            if (i >= start && i < start + (size_t) (0.04 * sr)
                && bank.getBandGain (bank.nearestBand (midiToHz (notes[n]))) < 0.5f)
                caught[n] = true;
        }
    }

    // Each note's fundamental band is closed within 40 ms of its pluck, for nearly every note
    // (a note whose fundamental is already a loud harmonic of a ringing note can be missed).
    const auto count = std::count (caught.begin(), caught.end(), true);
    REQUIRE (count >= (long) notes.size() - 2);
}

TEST_CASE ("Poly does not retrigger on a sustained chord", "[poly]")
{
    std::mt19937 rng (5);
    std::vector<float> in ((size_t) (4.0 * sr), 0.0f);
    for (int note : { 40, 47, 52, 56, 59, 64 })
        addString (in, 0.1, note, 0.2f, 0.9995, rng);

    PolyEnvelopeBank bank;
    bank.prepare (sr);
    bank.setAttackMs (300.0);
    bank.setDecayMs (AttackDecayEnvelope::kMaxTimeMs);

    int afterStrum = 0;
    for (size_t i = 0; i < in.size(); ++i)
    {
        float x[1] = { in[i] }, y[1] {};
        bank.processFrame (x, y, 1);
        if (i == (size_t) (0.6 * sr))
            afterStrum = bank.getOnsetCount();
    }
    REQUIRE (bank.getOnsetCount() - afterStrum <= 2);
}

TEST_CASE ("Poly decay-only lets a new note's attack through at once", "[poly]")
{
    PolyEnvelopeBank bank;
    bank.prepare (sr);
    bank.setAttackMs (AttackDecayEnvelope::kMinTimeMs);
    bank.setDecayMs (300.0);

    // Quiet bands wait fully open, so nothing has to be detected before the pick is heard
    for (int i = 0; i < 4800; ++i)
    {
        float x[1] = { 0.0f }, y[1] {};
        bank.processFrame (x, y, 1);
    }
    REQUIRE (bank.getBandGain (bank.nearestBand (midiToHz (52))) > 0.99f);
}

namespace
{
    /** Harmonic tone, optional vibrato (Hz, cents) starting at vibStartSec, exponential decay. */
    std::vector<float> sustainedTone (double seconds, int midiNote, float amp, double decaySec,
                                      double vibHz = 0.0, double vibCents = 0.0, double vibStartSec = 0.0)
    {
        std::vector<float> buf ((size_t) (seconds * sr), 0.0f);
        const double f0 = midiToHz (midiNote);
        double phase = 0.0;
        for (size_t i = (size_t) (0.1 * sr); i < buf.size(); ++i)
        {
            const double t = (double) i / sr;
            const double cents = t > vibStartSec ? vibCents * std::sin (twoPi * vibHz * (t - vibStartSec)) : 0.0;
            phase += twoPi * f0 * std::pow (2.0, cents / 1200.0) / sr;
            double v = 0.0;
            for (int h = 1; h <= 6; ++h)
                v += std::sin (h * phase) / h;
            buf[i] = (float) (amp * std::exp (-(t - 0.1) / decaySec) * v);
        }
        return buf;
    }

    double rmsDb (const std::vector<float>& v, double fromSec, double toSec)
    {
        double e = 0.0;
        const auto a = (size_t) (fromSec * sr), b = (size_t) (toSec * sr);
        for (size_t i = a; i < b; ++i)
            e += (double) v[i] * v[i];
        return 10.0 * std::log10 (e / (double) (b - a) + 1e-30);
    }
}

TEST_CASE ("Poly holds a sustained note through vibrato", "[poly]")
{
    const auto in = sustainedTone (5.0, 45, 0.25f, 1.0e6, 5.5, 40.0, 1.0);
    const auto out = runEngine (in, polyParams (150.0, AttackDecayEnvelope::kMaxTimeMs));

    // Once swelled in, the note keeps its level (no bands closing and re-swelling)
    for (double t = 1.0; t < 4.8; t += 0.25)
        REQUIRE (std::abs (rmsDb (out, t, t + 0.2) - rmsDb (in, t, t + 0.2)) < 1.5);
}

TEST_CASE ("Poly lets a quiet decaying tail ring out", "[poly]")
{
    // Decays ~ 70 dB over 8 s, down to the level of a guitar tail before an amp sim
    const auto in = sustainedTone (8.0, 45, 0.2f, 1.0);
    const auto out = runEngine (in, polyParams (150.0, AttackDecayEnvelope::kMaxTimeMs));

    for (double t = 1.0; t < 7.5; t += 0.5)
        REQUIRE (std::abs (rmsDb (out, t, t + 0.2) - rmsDb (in, t, t + 0.2)) < 1.5);
}
