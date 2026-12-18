# Architecture

NAMBerry is a C++20 JUCE 8 audio plugin with two targets: **VST3** and
**Standalone**. It is deliberately a single plugin binary, not a framework or a
modular host. This document explains how the code is organized, which thread
owns what, and where to make changes.

For the audio order itself, see [Signal chain](signal-chain.md). For per-module
DSP details, see [DSP modules](dsp-modules.md).

## Repository map

```
CMakeLists.txt              targets, sources, dependencies, test tools
CMakePresets.json           standalone / vst3 / debug presets
build.sh                    build both formats
scripts/                    per-format build helpers

src/
  PluginProcessor.*         processor: APVTS, chain, state, presets, files
  PluginEditor.*            JUCE editor: tabs, hardware UI, custom controls
  main.cpp                  custom standalone app (128-sample default buffer)

  nam_model_loader.cpp      NAM inference wrapper (amp + pedal)
  impersonator.cpp          pickup-shaping EQ pedal
  pitch_shifter.cpp         splice / Rubber Band / Signalsmith streaming engines
  digital_capo.cpp          semitone pitch stage
  drop_tuner.cpp            detection-only tuner
  noise_gate.cpp
  acoustic_sim.cpp          modal acoustic body model
  compressor.cpp
  multi_band_eq.cpp         three-band Pre-EQ
  clean_boost.cpp           transparent post-pre-EQ gain
  wah_effects.cpp           manual/MIDI wah, auto-wah, envelope filter
  feedbacker.cpp            momentary hold feedback/sustain loop
  post_amp_eq.cpp           eight-band Post-EQ
  signal_spectrum.cpp       lock-free pre/post-EQ spectrum taps
  ir_loader.cpp             two cabinet IRs + Blend + polarity
  reverb_ir_loader.cpp      two parallel stereo reverb IRs
  modulation_effects.cpp    shared LFO, flanger, phaser
  chorus_ensemble.cpp       three-voice stereo chorus
  post_effects.cpp          chorus/flanger/delay/reverb wrapper
  room_sim.cpp              short dark stereo ambience
  midi_control_map.cpp      MIDI CC -> parameter mappings
  directory_browser.cpp     legacy browser (compiled, not reachable in UI)

include/namberry/           public module headers (#pragma once)
tests/offline_render.cpp    DSP, state, detection, persistence tests
tests/ui_snapshot.cpp       headless PNG snapshots + UI interaction checks
```

`JUCE/`, `deps/`, build trees and the root `NAMberry` binary are ignored and
must exist locally. They are never committed.

## Main classes

### `NAMBerryProcessor`

`src/PluginProcessor.{h,cpp}` owns everything that makes sound.

- `juce::AudioProcessorValueTreeState apvts_` — all parameters.
- One `std::unique_ptr` per DSP module, allocated in the constructor and
  prepared in `prepareToPlay()`.
- `juce::PropertiesFile settings_` — per-user folders, file paths, MIDI
  mappings.
- `MidiControlMap midiControlMap_` — MIDI CC bindings.
- Cached raw parameter pointers for hot paths:
  `postEqParams_`, `postFxParams_`, `wahParams_`, `boostParams_`,
  `performanceModeParam_`.
- Acoustic-sim auto-off bookkeeping (`acousticSimEngaged_`,
  `acousticSimSavedEq_`).
- Pending/applied latency atomics.

It also owns preset save/load, model/IR loading entry points, directory
getters/setters and the async update path.

### `NAMBerryEditor`

`src/PluginEditor.{h,cpp}` is a large JUCE-native editor. It contains:

- the seven-tab layout and tab bypass handling,
- `HardwareLookAndFeel`,
- `SectionPanel`, pedal/amp/rack visual units,
- APVTS slider/button attachments,
- custom graphical controls (Post EQ, tuner, filename screens),
- MIDI learn menus and mapping badges,
- a ~30 Hz timer that polls raw values and updates custom visuals,
- drag-and-drop targets and the folder popup (`FilePopup`).

Private UI helpers live in an anonymous namespace in `PluginEditor.cpp`. See
[UI](ui.md) for the interaction model and stable component names.

### DSP modules

Every module is in namespace `namberry`, has a header in `include/namberry/`,
and normally exposes:

```cpp
void prepare (const juce::dsp::ProcessSpec& spec);
void reset();
void setSomething (...);
void setBypass (bool);
bool isBypassed() const;
void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
```

Some modules take an audio buffer only. The signatures vary, but the lifecycle
does not: allocate in `prepare()`, clear state in `reset()`, process audio in
`processBlock()`.

## Threads

| Thread | Owns | Must not do |
|---|---|---|
| Audio | `processBlock()`, DSP module state, MIDI CC writes, parameter atomics | allocate, free, lock, log, read files, call message-loop or `setLatencySamples()` |
| Message | editor, APVTS parameter writes, presets, file I/O, IR prepared swaps, `AsyncUpdater` callbacks | touch live DSP state without synchronization |
| Background | asynchronous file chooser / IR/convolution loading where JUCE provides it | assume message-thread ordering |

### Cross-thread patterns already in the code

- **Raw atomics in the audio path.**
  `apvts_.getRawParameterValue("id")->load()`. Never call
  `getParameter(...)->getValue()` from audio.
- **Cached pointers.** The Post EQ, Post FX, wah and boost sections cache raw
  pointers once, so `processBlock()` does not build `juce::String` IDs. Follow
  that pattern for any new hot section.
- **`AsyncUpdater`.** The processor implements `juce::AsyncUpdater` for
  work the audio thread detects but must run on the message thread:
  - acoustic-sim parameter flips,
  - Reverb IR cutoff file reload,
  - `setLatencySamples()`.
- **`std::atomic` for simple flags.** e.g. `pendingLatencySamples_`,
  `acousticSimEngaged_`.
- **Lock-free spectrum FIFOs.** Separate `SignalSpectrum::pushBlock()` taps
  copy pre- and post-EQ samples on audio; the editor runs both FFTs and owns the
  bins.
- **MIDI learn handoff.** The audio thread parks a binding; the map commits it
  on the message thread and re-validates the armed target.

## Real-time rules

The non-negotiable ones:

1. No allocation, free, lock, file I/O or logging in `processBlock()` or any DSP
   `processBlock()`.
2. No `setLatencySamples()`, `triggerAsyncUpdate()` loops, or message-loop calls
   from audio.
3. All buffers, filters, delay lines and coefficient storage are allocated in
   `prepare()`.
4. Sample-rate changes are handled in `prepare()`. Clamp frequencies below
   Nyquist.
5. `juce::ScopedNoDenormals` guards the processor boundary.
6. Smooth audible gain/mode changes with `juce::SmoothedValue` or a short
   crossfade. Do not hard-switch.
7. Every output must be finite and bounded. Tests stress extremes, odd block
   sizes and sample-rate changes.

## Parameter and state model

- Parameters are created in `createParameterLayout()` in
  `src/PluginProcessor.cpp`. IDs are stable API.
- `getStateInformation()` writes the APVTS plus an `fxVersion`.
- `setStateInformation()` runs migrations in order from the stored version.
- Model/IR paths and MIDI mappings live only in `PropertiesFile`, never in DAW
  state.
- Presets are `.namberrypreset` XML with parameter state plus a `FILES`
  section.

See [Parameters and state](parameters.md) for IDs, ranges, defaults, version
history and migration rules.

## How a feature flows through the code

A typical feature touches five layers:

```
DSP module (src/*.cpp + include/namberry/*.h)
  -> parameter layout (createParameterLayout)
  -> chain wiring (processBlock + processor member)
  -> editor attachment / custom control (PluginEditor)
  -> state migration + test (PluginProcessor migration + tests/offline_render)
  -> documentation (docs/)
```

The detailed checklist is in [Development](development.md) and the agent
playbook is in [skills/feature-implementation.md](../skills/feature-implementation.md).

## Adding a DSP module

1. Create `include/namberry/MyModule.h` with `#pragma once`, namespace
   `namberry`, and a class that owns its buffers.
2. Create `src/my_module.cpp`; keep helpers in an anonymous namespace.
3. Register the source in `CMakeLists.txt` under `target_sources(NAMBerry ...)`.
4. Add `std::unique_ptr<MyModule> myModule_;` to `PluginProcessor.h`.
5. Allocate it in the constructor (or `prepareToPlay()` if it needs the sample
   rate), call `prepare()` and `reset()` at the right times.
6. Read cached raw parameters in `processBlock()` and insert the call at the
   correct point in the chain.
7. Apply the correct group bypass.
8. Add a parameter migration if parameters changed.
9. Add a deterministic offline test and, if the UI changed, update the UI
   snapshot.
10. Update [signal-chain.md](signal-chain.md), [parameters.md](parameters.md),
    [user-guide.md](user-guide.md) and, for DSP detail,
    [dsp-modules.md](dsp-modules.md).

## File loading and persistence

- `NAMBerryProcessor::loadNamModel`, `loadNamPedalModel`, `loadIr`,
  `loadReverbIr` are the public loading entry points used by the editor and
  drag-and-drop.
- IR convolution uses JUCE's asynchronous `Convolution` load path. Do not read
  or prepare IR files on the audio thread.
- Reverb IR Cutoff is special: the audio thread stores the new seconds value,
  then the message thread rereads the file, cosine-fades the tail and hands the
  new buffer to `Convolution`.
- Last-used folders are separate for amp, pedal, cabinet IRs and each reverb IR
  slot.
- `restoreSavedFiles()` runs at startup and tolerates missing files.

## Test tools

`NAMBerryOfflineTest` is a console app with a mode flag per test.
`NAMBerryUiSnapshot` renders every tab headlessly and drives interactions. Both
link against the plugin target, so they can construct the real processor and
editor. See [Testing](testing.md).

## Platform notes

- The build is CMake 3.22+, C++20, JUCE 8.0.6.
- `JUCE/` and `deps/` are local checkouts. CMake expects JUCE at `JUCE/` (or a
  system `JUCEConfig.cmake`) and NeuralAudio at `deps/NeuralAudio`.
- Eigen alignment macros are applied: `EIGEN_MAX_ALIGN_BYTES=0` and
  `EIGEN_DONT_VECTORIZE`.
- The helper scripts detect a local `/tmp/sysroot` for machines without the
  Linux `-devel` packages.
- The plugin is stereo-only; `isBusesLayoutSupported()` rejects other layouts.
