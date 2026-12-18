---
name: testing
description: Pick, build and run the right NAMBerry verification — offline DSP modes, migrations, presets, MIDI, pitch engines and UI snapshots. Use before reporting any change as done.
---

# Testing

Reference: [`docs/testing.md`](../docs/testing.md).

## Build the tools

```bash
# If you configured build-standalone/
cmake --build build-standalone --target \
  NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"
```

Binary paths:

```
build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot
```

or the same under `build/` if you used the CI/direct tree.

## Minimum run

```bash
TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
"$TEST"
```

The no-argument smoke test uses the dry/effect chain without a NAM model. It is
not enough on its own for DSP or UI changes.

## Final acceptance gate

Before reporting a change as complete, run the complete local CI replica from
the repository root:

```bash
./scripts/ci-docker.sh
```

This uses the repository `Dockerfile` to build every target, run all offline
modes and the forced Stretch pass, render the UI snapshots, and verify release
packaging. Targeted modes below are useful during development but do not replace
this full-suite gate. If Docker is unavailable, state explicitly that the gate
was not run.

## Choose modes by change

| Changed | Run |
|---|---|
| Any DSP / signal chain | smoke, `--dry-center`, plus the section mode |
| Bypass logic | `--tab-bypass`, section-specific mode, `--dry-center` |
| Pitch | `--detector`, `--pitch`, `--pitch-low`, `--pitch-robust`, `--pitch-blocks`, `--tone-match`, `--detected-stage` |
| Delay | `--delay-feedback`, `--delay-reset`, `--delay-ping-pong`, `--delay-character` |
| Chorus/flanger/phaser | `--chorus-ensemble`, `--modulation` |
| Reverb | `--reverb-dry` |
| Reverb IR | `--reverb-ir`, `--reverb-ir-state` |
| Room | `--room` |
| Wah/boost | `--wah-boost` |
| IR loader | `--ir-level`, `--ir-state` |
| Post EQ | `--post-eq`, `--post-eq-state`, `--spectrum` |
| Acoustic sim | `--acoustic-sim`, `--acoustic-auto-off` |
| Compressor | `--compressor` |
| Feedbacker | `--feedbacker` |
| Impersonator | `--impersonator` |
| Tuner | `--reference`, `--detector` |
| MIDI | `--midi` |
| Parameters/state | `--fx-state`, `--ir-state`, `--post-eq-state`, `--reverb-ir-state`, `--preset` |
| Presets | `--preset` |
| Editor/UI | UI snapshot |
| Build/CMake | build all targets |

Full list in [`docs/testing.md`](../docs/testing.md#offline-dsp-tests).

## Pitch engine

The engine depends on whether `librubberband` is installed. Force one:

```bash
NAMBERRY_PITCH_ENGINE=stretch "$TEST" --pitch-robust
NAMBERRY_PITCH_ENGINE=rubberband "$TEST" --pitch-robust
```

CI runs the Stretch pass explicitly. If you change pitch behavior, run both if
Rubber Band is available.

## Settings isolation

Always point the per-user settings at a scratch file:

```bash
export NAMBERRY_SETTINGS_FILE=/tmp/opencode/namberry-test.settings
```

`--midi` does this internally. Do not let a test overwrite
`~/.config/NAMBerry/NAMBerry.settings`.

## UI snapshot

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  ./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot \
  /tmp/opencode/namberry-ui
```

Then inspect:

```
pre-fx.png
envelope-phase.png
boost.png
amp.png
ir.png
post-eq.png
post-fx.png
browser.png
browser-ir.png
```

The exit code catches interaction failures, but you still need to look at the
PNGs for clipping, overlap and contrast.

## CI mode list

`.github/workflows/build.yml` runs:

```
reference reverb-dry reverb-ir reverb-ir-state
delay-feedback delay-reset delay-ping-pong delay-character
room chorus-ensemble modulation fx-state preset compressor
feedbacker
impersonator acoustic-sim acoustic-auto-off tone-match
ir-level ir-state post-eq post-eq-state spectrum dry-center
detector detected-stage pitch pitch-low pitch-robust pitch-blocks
```

If you add a mode that should gate releases, add it there too.

## Adding a test

1. Add a flag branch to `tests/offline_render.cpp`.
2. Make it deterministic: no wall-clock timing, no unseeded randomness.
3. Print `PASS` / `FAIL`; return nonzero on failure.
4. Use `/tmp/opencode` for scratch files.
5. Add it to `docs/testing.md` and, if release-gating, CI.
6. Do not commit fixtures. Skip gracefully if a local model/IR is required.

## Red flags

- Only compiling, never running tests.
- Ignoring one failing mode because another passes.
- Running UI tests without Xvfb and assuming the failure is real.
- Letting a test write the real settings file.
- Depending on a specific pitch engine without forcing it.
- A “fix” that only updates the test to match wrong behavior.
- Committing a model, IR or PNG.

## Related

- [Bug hunting](bug-hunting.md)
- [Feature implementation](feature-implementation.md)
- [Build and environment](build-environment.md)
