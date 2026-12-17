# Swellform

*Working title.* An audio plugin (VST3, AU, Standalone) inspired by a classic
envelope pedal: it listens for each note you pick and re-shapes its volume with an
attack/decay envelope, giving reverse-tape-style swells, auto-volume swells,
gated stabs and tremolo.

It is an original implementation and is not affiliated with, or endorsed by, any
pedal manufacturer.

## Status

Core DSP for the Mono and Poly modes, with JUCE's generic parameter editor as the UI.

| Parameter | Range | Notes |
| --- | --- | --- |
| Sens | 0–100 % | Onset threshold, -12 dBFS (0 %) to -60 dBFS (100 %). Higher = triggers more easily. |
| Attack | 4 ms – 8 s (log) | Minimum = **Off** (instant). |
| Decay | 4 ms – 8 s (log) | Maximum = **Off (hold)**: holds until the next note. |
| Curve | Linear / Parabolic / S-Curve | Default Parabolic. Decay is the mirror image of the attack. |
| Continuous Envelope | on/off | Restarts the attack when the decay ends (tremolo). Runs on its own while on. |
| Compressor | on/off | Gentle OTA-style input compressor on the wet path. Default on. |
| Blend | 0–100 % | Dry/wet, default 100 % wet. |
| Volume | -inf to +13 dB | Default 0 dB. |
| Trigger | button | Fires the envelope by hand. MIDI note-on also fires it (sample-accurate). |
| Poly | Mono / Poly | Poly gives each note its own envelope (see below). Default Mono. |
| Lookahead | 0–10 ms | Default 5 ms. Delays the audio so the envelope closes *before* the pick reaches the output (no pick "blip" before a swell). Applies in Mono; Poly always uses 10 ms. Reported to the host as latency (and updated when you switch modes), so Reaper compensates. Not automatable. |

Every new note restarts the attack from zero. Detection always runs on the dry, undelayed input; the onset detector reacts within ~1 ms of a sharp pick, and the VCA closes within 1 ms of a trigger.

### Poly mode

Each note you play gets its own envelope, independent of notes already ringing.
The signal (after the compressor) is analysed by about 80 filter bands, one per
semitone from D1 (36.7 Hz) to 1 kHz, widening to quarter-octave bands by 4 kHz.
Each band detects its own onsets and runs its own attack/decay envelope, so a new
note restarts only the bands of its fundamental and harmonics. A band that has gone
silent (40 dB below the detection threshold) waits at the start of its envelope
(closed when there is an attack, open when Attack is Off), so a note landing in a
silent band is shaped from its very first sample. A band that is still sounding,
however quietly, only restarts around a pluck: when the spectrum as a whole jumps,
several bands rise together, or the broadband detector fires. Vibrato, partials
beating inside one band and a fading tail therefore never cut a held note. The gains are applied
with two zero-latency notch-filter cascades, so there is no added latency, the
output is exactly the input when every envelope is fully open, and exactly silent
when every envelope is closed.

Behaviour that follows the hardware this is inspired by:

- Works best with just one portion of the envelope: Decay at Off for per-note swells,
  or Attack at Off for per-note fades. With both in use, bubbling, waterfall-like
  sounds are normal, and more so with SENS high.
- SENS works over a narrower range (-36 to -66 dB per band) and only matters when
  both Attack and Decay are in use; otherwise a fixed mid sensitivity is used.
- The Curve setting is Mono-only; Poly uses the parabolic curve.
- Continuous Envelope sounds more like cascading filters than tremolo.
- MIDI note-on restarts only the bands of that note (fundamental and 11 harmonics);
  the Trigger button restarts all bands.

Switching between Mono and Poly crossfades over 20 ms. Poly costs roughly 3–5 % of
one CPU core at 48 kHz stereo; the filter bank only runs while Poly is on.

## Layout

```
source/dsp/        Plain C++ DSP, no JUCE dependency (unit-tested)
  Envelope.h         attack/decay envelope generator
  OnsetDetector.h    pluck detector (envelope follower + hysteresis + hold-off)
  SoftCompressor.h   input compressor
  PolyEnvelopeBank.h Poly mode: per-band onset detection and envelopes
  SwellEngine.h      the full signal path
source/PluginProcessor.*   JUCE plugin wrapper and parameters
tests/             Catch2 tests
```

## Building

Requires CMake 3.25+ and a C++20 compiler: Visual Studio 2022 (Desktop development
with C++) on Windows, Xcode on macOS. JUCE and Catch2 are downloaded by CMake.

```
cmake -S . -B build -A x64            # Windows
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

macOS universal binary:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
```

Plugins end up in `build/Swellform_artefacts/Release/` (`VST3/Swellform.vst3`,
`AU/Swellform.component` on macOS, `Standalone/`). Nothing is copied into system
plugin folders automatically.

GitHub Actions (`.github/workflows/build.yml`) builds Windows and macOS, runs the
tests, validates the AU with `auval`, and uploads the plugins as build artifacts.

Note: the plugin accepts MIDI (note-on = trigger), so on macOS its AU type is
`aumf` (music effect), not `aufx`. Hosts such as Logic list it under
"Audio Units > MIDI-controlled Effects".

## Licensing

- **JUCE 8** is dual-licensed (AGPLv3 or the commercial JUCE licence). This project
  is developed under the free **JUCE Starter** licence, which allows closed-source
  commercial release while revenue stays under JUCE's Starter limit. Check the
  current terms at <https://juce.com/get-juce/> before selling, and move to an Indie
  or Pro licence if needed.
- The VST3 SDK (bundled with JUCE) has its own licence; review it before distribution.
- Placeholder company name and plugin/manufacturer codes (`Swfa` / `Swf1`) must be
  replaced with your own unique codes before any public release.
