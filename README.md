<p align="center">
  <img src="src/logoNameColored.png" alt="NAMberry logo" width="420">
</p>

<p align="center">
  <a href="https://github.com/EliPoli64/namberry/releases/latest"><img src="https://img.shields.io/badge/download-latest%20release-2ea44f" alt="Download the latest release"></a>
  <a href="https://github.com/EliPoli64/namberry/actions/workflows/build.yml"><img src="https://github.com/EliPoli64/namberry/actions/workflows/build.yml/badge.svg?branch=master" alt="Build, test and release"></a>
  <img src="https://img.shields.io/badge/version-0.1.0-blue" alt="Version 0.1.0">
  <img src="https://img.shields.io/badge/license-MIT-blue" alt="License: MIT">
  <img src="https://img.shields.io/badge/formats-VST3%20%7C%20Standalone-9cf" alt="Formats: VST3 and Standalone">
  <img src="https://img.shields.io/badge/platform-Linux%20x86__64-lightgrey" alt="Platform: Linux x86_64">
</p>

<p align="center">
  <b>Two NAM captures, two IRs, and the whole pedalboard in one stereo plugin.</b><br>
  amp · pedal/preamp · cabinet · EQ · modulation · delay · reverb · capo · tuner
</p>

# NAMBerry

NAMBerry is an all-in-one NAM-based guitar rig in a single stereo plugin. It
combines an amp capture, a second pedal/preamp capture, two blendable cabinet
IRs, and a complete effects chain — dynamics, wah/envelope filtering, a 3-band
pre-EQ, an 8-band graphical post-EQ, clean boost, modulation, delay, room,
reverb, and a low-latency capo/drop-tune stage.

The goal is simple: stop assembling a rig from a stack of separate plugins. Load
two captures, two cabinets, and the whole chain in one VST3 or standalone app,
with fast model browsing and a hardware-inspired editor.

> The pedal is not a generic waveshaper. It is a **second NAM model**, loaded
> independently from the amp.

**Current version:** `0.1.0`. Prebuilt Linux, Windows and macOS Standalone and
VST3 builds are on the
[latest release](https://github.com/EliPoli64/namberry/releases/latest).

---

## Quick start

### Use a prebuilt release

1. Download the archive for your platform from the
   [latest release](https://github.com/EliPoli64/namberry/releases/latest):
   `NAMberry-linux-standalone.zip` / `NAMberry-linux-vst3.zip`,
   `NAMberry-windows-standalone.zip` / `NAMberry-windows-vst3.zip`, or
   `NAMberry-macos-standalone.zip` / `NAMberry-macos-vst3.zip`.
2. **Standalone:** unzip and run `NAMberry` (`NAMberry.exe` on Windows,
   `NAMberry.app` on macOS).
3. **VST3:** copy `NAMberry.vst3` into your plugin folder
   (`~/.vst3/` on Linux, `~/Library/Audio/Plug-Ins/VST3/` on macOS,
   `C:\Program Files\Common Files\VST3\` on Windows), then rescan plugins in
   your DAW.

The macOS builds are ad-hoc signed but not notarised: right-click
`NAMberry.app` → Open on first launch. The Windows builds are unsigned, so
SmartScreen may warn.

Details and platform paths: [docs/installation.md](docs/installation.md).

### Build from source

Requirements: CMake 3.22+, a C++20 compiler, Git, and the JUCE and DSP
dependencies cloned locally.

```bash
# 1. Clone the repository
git clone https://github.com/EliPoli64/namberry.git
cd namberry

# 2. Fetch the dependencies (JUCE/ and deps/ are git-ignored)
git clone --depth 1 --branch 8.0.6 \
  https://github.com/juce-framework/JUCE.git JUCE
git clone --depth 1 --recurse-submodules \
  https://github.com/mikeoliphant/NeuralAudio.git deps/NeuralAudio
git clone --depth 1 \
  https://github.com/signalsmith-audio/signalsmith-stretch.git deps/signalsmith-stretch
git clone --depth 1 \
  https://github.com/signalsmith-audio/linear.git deps/signalsmith-linear

# 3. Build both formats (Release)
./build.sh
```

Artifacts:

| Target | Path |
|---|---|
| Standalone | `build-standalone/NAMBerry_artefacts/Release/Standalone/NAMberry` |
| VST3 | `build-vst3/NAMBerry_artefacts/Release/VST3/NAMberry.vst3` |

Linux package lists, macOS/Windows notes, CMake presets, troubleshooting, and
the optional Rubber Band runtime are covered in
[docs/installation.md](docs/installation.md).

---

## Feature highlights

- **Two NAM captures** — one amp, one pedal/preamp, each with its own controls.
- **Two IRs, one Blend knob** — unity-summing crossfade, per-slot polarity, and
  section bypass.
- **Complete chain** — tuner, pickup shaper, pitch, gate, acoustic sim,
  wah/auto-wah/envelope filter, feedbacker, phaser, compressor, pedal, pre-EQ,
  clean boost, amp, post-EQ, IR, post FX, reverb IR, room, master.
- **Envelope feedbacker** — hold the momentary Hold switch to freeze the current
  note into a pitch-latched, easing feedback; release it to stop.
- **Studio-style pitch** — ~10 ms time-domain splice in Low Latency mode,
  Rubber Band or Signalsmith Stretch in Quality mode, capo and drop tune from
  −12 to +12 semitones.
- **8-band graphical post-EQ** — draggable nodes, per-band curve types, HPF/LPF
  handles, and a live spectrum.
- **MIDI learn** — map any hardware CC to any parameter; mappings are stored per
  user.
- **Presets** — save parameters and the current amp, pedal and IR paths in one
  file.
- **Fast file browsing** — tap-to-list folder popups, arrows, drag-and-drop, and
  separate last-used folders for every loader.
- **Stereo-correct** — mono NAM models are summed once and copied to both
  channels; the dry path stays centred.

---

## Signal chain

```
Input
  → Input Gain
  → Tuner (detection only)
  → Impersonator (pickup shaper)
  → Pitch (capo / drop tune)
  → Noise Gate
  → Acoustic Sim
  → Wah / Auto-Wah / Envelope Filter
  → Feedbacker
  → Phaser
  → Compressor
  → NAM Pedal / Preamp
  → Pre-Amp EQ
  → Clean Boost
  → NAM Amp
  → Post-Amp EQ
  → IR Loader (2 IRs + Blend, per-slot polarity)
  → Post FX (Chorus / Flanger / Delay / Reverb)
  → Reverb IR (two stereo IR slots, L/R Mix, tail Cutoff)
  → Room
  → Master Output
```

The full order, bypass rules and per-stage invariants are in
[docs/signal-chain.md](docs/signal-chain.md).

---

## Documentation

Everything beyond this quick start lives in [`docs/`](docs/README.md).

| Document | What it covers |
|---|---|
| [docs/installation.md](docs/installation.md) | Download, build, install, first run, troubleshooting |
| [docs/user-guide.md](docs/user-guide.md) | Complete controls and workflow manual |
| [docs/signal-chain.md](docs/signal-chain.md) | Signal flow, tabs, bypass and routing rules |
| [docs/architecture.md](docs/architecture.md) | Source map, class structure, threading model |
| [docs/dsp-modules.md](docs/dsp-modules.md) | Per-module DSP implementation reference |
| [docs/parameters.md](docs/parameters.md) | Parameter IDs, ranges, defaults, state versions |
| [docs/ui.md](docs/ui.md) | Editor layout, interaction model, UI conventions |
| [docs/testing.md](docs/testing.md) | Offline tests, UI snapshots, CI test matrix |
| [docs/build-and-release.md](docs/build-and-release.md) | CI, release packaging, platform build notes |
| [docs/development.md](docs/development.md) | Coding style, feature checklist, debugging |
| [docs/plans/](docs/plans/) | Historical plans and product/UI/FX design records |
| [skills/](skills/README.md) | Task-focused guides for AI coding agents |

Agent-facing project rules live in [AGENTS.md](AGENTS.md).

---

## Tests

Build the test tools, then run the smoke test and the modes relevant to your
change:

```bash
cmake --build build-standalone --target NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"

./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot /tmp/namberry-ui
```

The full mode list, expected output, and headless/Xvfb setup are in
[docs/testing.md](docs/testing.md).

To reproduce the GitHub Actions Linux job (build, every offline mode, the
Stretch pitch pass, UI snapshots and release packaging) before pushing:

```bash
./scripts/ci-docker.sh
```

It needs Docker or Podman; the first run builds the image. `--keep` keeps the
log and artefacts, `--purge` removes the image and build cache. See
[docs/testing.md](docs/testing.md#reproduce-the-linux-ci-job-locally).

---

## Licence

NAMBerry is released under the **MIT licence** (see [LICENSE](LICENSE)). JUCE,
NeuralAudio, Rubber Band, and Signalsmith keep their own licensing terms. See
[docs/licensing.md](docs/licensing.md) before distributing binaries.
