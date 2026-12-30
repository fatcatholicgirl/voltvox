# VoltVox — lightweight vocal chop DAW (macOS 12.6.5, Intel)

![VoltVox](marketing/voltvox-hero-1400x900.png)

<p align="center"><img src="marketing/voltvox-ad-card-1200x630.png" width="720" alt="VoltVox ad card"></p>

A low-CPU DAW built for one job: recording vocals over beats and engineering them live and after the
session. Built with JUCE 8 (C++17), native CoreAudio, ~40 MB RAM and ~2 % idle CPU.

## What it does

**Recording**
- UA Volt auto-detection: on launch VoltVox picks the "Volt" device (tested with **Volt 1 Gen 2**, 48 kHz / 128 samples = 11.6 ms round trip).
  Input combo: ch 1 = XLR mic, ch 2 = 1/4" instrument/line; sample rate 44.1/48/88.2/96 k, buffer 64–1024.
- Monitor toggle (`M`) hears yourself through the vocal chain (gate → HPF → EQ → de-esser → comp → sat → delay → reverb → limiter).
- Arm `REC` (`R`), play (`Space`). Each pass is kept as a take (32-bit float WAV saved to `~/Music/VoltVox/Takes`), pick takes in the left list, delete, or load a vocal WAV/AIFF/MP3/FLAC with "Load vocal WAV…".
- Beat: "Beat…" button or drag-drop any WAV/AIFF/MP3/FLAC/M4A onto the window; loop region, click track, tempo 40–240 BPM.

**Vocal engineering**
- Built-in chain (zero-latency, ~60× realtime on this Mac): noise gate, HPF, 5-band EQ (low shelf, 3 bells, high shelf), de-esser,
  compressor with GR meter, saturator, tempo delay (ping-pong + tone), FDN reverb, master limiter, input trim.
- 6 insert slots for **VST3, VST2 and AU** plugins on the vocal bus: `+ Add plugin` (searchable list) → `UI` opens the plugin window, `Pre` loads
  `.vstpreset` / `.fxp` / `.fxb`, `Pass` bypasses, `×` removes. Plugins crashing or returning silence are tolerated (dry fallback, NaN scrub).
- `Plugins` opens the manager (search 128 plugins found here, rescan, add plugin file). Dragging a `.vst3/.vst/.component` onto the window
  installs it into `~/Library/Audio/Plug-Ins/...` and rescans it.
- `Export…` bounces the mix to 24-bit WAV (beat + processed vocal, master limiter, chop applied).

**FL-style auto chop / stutter**
- 16-step pattern grid at 1/8, 1/16 or 1/32, per-step ops: Play, Gate, Stutter, Stutter-Reverse, Reverse, Tape-Stop, Backspin,
  Pitch-Up/Down, Bitcrush. Click a step to cycle forward, right-click to cycle back. Stutter window 1/32…1/4 beat.
- 10 pattern presets (Stutter 1/8, Stutter 1/16, Gate 1/16, Tape Stop, Backspin, Reverse Swell, Pitch Bounce, Glitch Chaos, Chopped Break, Bitcrush Stutter).
- `AUTO CHOP`: spectral-flux transient detection on the vocal (or beat) → slice markers drawn on the waveform → a chop pattern is generated
  from the detected transients (6 styles: Stutter Chops, Gate Chops, Reverse Hits, Pitch Up Bounce, Tape Stop Out, Glitch Chaos).
  Target: Vocal / Beat / both. Tempo-synced to the transport.

**FL Studio `.fst` presets**
- `FST…` loads FL's `FLhd/FLdt` state files. Native FL effects are translated to the built-in chain:
  Fruity Parametric EQ 2 (7-band state decoded), Fruity Compressor, Fruity Limiter, Fruity Reeverb 2, Fruity Delay 2/3 + Delay Bank,
  Soundgoodizer, Maximus, Fruity Chorus/Flangus. Pitcher → looks for an installed Antares Auto-Tune.
- Fruity Wrapper slots are matched against your installed plugins (e.g. Auto-Tune Evo VST → **Auto-Tune Artist VST3**, state applied) and
  dropped into the next free insert slot. Uninstalled wrappers (e.g. Waves shells) are reported as "not installed".
- A dialog lists every mapping/skip; all 13 presets in `~/Desktop/vocals presets` import. Imported chains are a best-effort translation
  (FL's native DSP is approximated by the built-in blocks), so check the report and tweak.

**Session**
- `Save` / `Open` (`.vvox`): tempo, loop, position, beat + take file references, full chain settings, chop pattern and slices and insert
  plugin names/states.

**Low CPU**
- Parameter values are plain floats pushed once per block; no allocations in the audio callback; pattern engine runs ~1500× realtime;
  UI timer at 20 Hz with repaint throttling.

## Build & install

Requires Xcode command-line tools (clang 14) and CMake ≥ 3.22 (`pip3 install --user cmake`).
JUCE 8.0.4 lives in `third_party/juce`; VST2 headers in `third_party/vst2sdk-compat`.

```bash
git clone --recursive https://github.com/fatcatholicgirl/voltvox.git
cd VoltVox
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target VoltVox -j8     # -> build/VoltVox_artefacts/Release/VoltVox.app
./install.sh                                 # copies to /Applications (or ~/Applications)
```

If you cloned without `--recursive`: `git submodule update --init --recursive` (JUCE 8.0.4 lives in `third_party/juce`).

Tests (headless):

```bash
make test_vocalchain test_chop test_fst && ctest
./VoltVox_artefacts/Release/VoltVox.app/Contents/MacOS/VoltVox --selftest   # device, record, chop, bounce, FST import
./VoltVox_artefacts/Release/VoltVox.app/Contents/MacOS/VoltVox --dumpui     # UI layout dump + session round-trip
```

## Layout

```
Source/Dsp/       VocalChain (gate/EQ/de-ess/comp/sat/delay/reverb/limiter), StutterEngine (time-warp chop), Slicer (onsets)
Source/Presets/   FstPreset (FL .fst reader + parameter decoders), FstTranslator (FL → VoltVox mapping)
Source/Plugins/   PluginHost (VST3/VST2/AU hosting, scanning, insert rack, .vstpreset/.fxp loading)
Source/Engine/    AudioEngine (CoreAudio device, transport, recording, bounce)
Source/UI/        MainComponent + panels
tests/            standalone C++ tests for DSP and FST parsing
```

## Repository layout / credits
- `Source/` app code, `tests/` standalone C++ tests, `marketing/` screenshots.
- `third_party/juce` — JUCE 8.0.4 git submodule (juce-framework/JUCE).
- `third_party/vst2sdk-compat` — VST 2.4 interface headers for VST2 hosting.
- Licence: MIT (see `LICENSE`).

## Known limits
- VST2 hosting needs the SDK headers in `third_party/vst2sdk-compat` (present). Builds are x86_64 (this Mac).
- FL's native plugins (Maximus, Pitcher, Phaser) have no exact DSP equivalents here; they are approximated (Pitcher defers to Antares Auto-Tune).
- `.fst` parameter decoding is heuristic for Reeverb/Delay/Limiter/Compressor (documented in `FstPreset.cpp`).
- No MIDI/instrument tracks, no undo history, single vocal track + single beat track by design.
