# Swellform

*Working title.* An audio plugin (VST3, AU, Standalone) inspired by a classic
envelope pedal: it listens for each note you pick and re-shapes its volume with an
attack/decay envelope, giving reverse-tape-style swells, auto-volume swells,
gated stabs and tremolo.

It is an original implementation and is not affiliated with, or endorsed by, any
pedal manufacturer.

## Status

Step 1: core DSP for the Mono mode, with JUCE's generic parameter editor as the UI.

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

Every new note restarts the attack from zero. Detection always runs on the dry input.

## Layout

```
source/dsp/        Plain C++ DSP, no JUCE dependency (unit-tested)
  Envelope.h         attack/decay envelope generator
  OnsetDetector.h    pluck detector (envelope follower + hysteresis + hold-off)
  SoftCompressor.h   input compressor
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
