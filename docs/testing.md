# Testing

NAMBerry has two console test tools:

- `NAMBerryOfflineTest` — DSP, state migration, detection and persistence
  checks.
- `NAMBerryUiSnapshot` — headless PNG snapshots plus UI interaction checks.

Both link against the real plugin target, so they construct the real processor
and editor. There is no separate test framework; each mode prints `PASS`/`FAIL`
and returns a nonzero exit code on failure.

**Do not ignore a failing mode because another mode passes.**

---

## Build the tools

If you use the helper scripts, configure `build-standalone/` first:

```bash
./scripts/build-standalone.sh
cmake --build build-standalone --target \
  NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"
```

Or with the direct `build/` tree that CI uses:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target \
  NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"
```

Binaries:

```bash
# build-standalone tree
./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot

# build tree
./build/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
./build/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot
```

---

## Offline DSP tests

Set `TEST` to the binary path, then run the smoke test and the modes relevant
to your change:

```bash
TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest

"$TEST"                 # no-argument dry/effect-chain smoke test
"$TEST" --reference
"$TEST" --reverb-dry
"$TEST" --reverb-tone
"$TEST" --reverb-shimmer
"$TEST" --reverb-ir
"$TEST" --reverb-ir-state
"$TEST" --delay-feedback
"$TEST" --delay-reset
"$TEST" --delay-ping-pong
"$TEST" --delay-character
"$TEST" --chorus-ensemble
"$TEST" --room
"$TEST" --modulation
"$TEST" --wah-boost
"$TEST" --tab-bypass
"$TEST" --fx-state
"$TEST" --preset
"$TEST" --compressor
"$TEST" --feedbacker
"$TEST" --impersonator
"$TEST" --acoustic-sim
"$TEST" --acoustic-auto-off
"$TEST" --tone-match
"$TEST" --midi
"$TEST" --ir-level
"$TEST" --ir-state
"$TEST" --post-eq
"$TEST" --post-eq-state
"$TEST" --spectrum
"$TEST" --dry-center
"$TEST" --detector
"$TEST" --detected-stage
"$TEST" --pitch
"$TEST" --pitch-low
"$TEST" --pitch-robust
"$TEST" --pitch-blocks
"$TEST" --pitch-chords
```

Fixture/diagnostic modes:

```bash
"$TEST" --persist    # hardcoded local model/IR paths; prints SKIP and exits 0 if missing
"$TEST" --dirs       # creates /tmp/opencode directories and prints them
```

Full chain with a model:

```bash
"$TEST" /path/to/model.nam
```

The no-argument smoke test uses the dry/effect chain without a NAM model.

### What each mode covers

| Mode | Coverage |
|---|---|
| *(none)* | Dry/effect-chain smoke test |
| `--reference` | 432/440 Hz tuner reference behavior |
| `--reverb-dry` | Reverb does not boost the dry signal |
| `--reverb-tone` | Tone darkens/brightens only the wet tail and leaves the dry path untouched |
| `--reverb-shimmer` | Shimmer adds octave-up wet energy, preserves the exact dry path at 0 % Mix, and stays finite |
| `--reverb-ir` | Passthrough with no IR/bypass/0 % Mix; 100 % removes dry; independent slot Mix; local Master; Cutoff trims a late tap; per-slot metadata; oversized blocks |
| `--reverb-ir-state` | v12 migration to slot Mix/Cutoff/Level and state round-trip |
| `--delay-feedback` | One repeat at 0, long tail at 10 |
| `--delay-reset` | Delay tail discarded on bypass |
| `--delay-ping-pong` | Alternating L/R echoes, feedback repeats, centred Mono |
| `--delay-character` | Tone tilt and Fuzz harmonics without runaway level |
| `--chorus-ensemble` | Centred at 0 % depth, stereo-decorrelated at full depth, 100 % removes dry, bounded wet level, Stereo switch folds to mono |
| `--room` | Passthrough, short-delay timing, low-feedback decay, stereo decorrelation, dark audible wet, odd blocks, sample-rate robustness, stale-tail clearing |
| `--modulation` | Finite chorus/flanger/four-stage phaser, bypass |
| `--wah-boost` | Manual wah sweep, auto-wah, envelope filter, +6 dB clean boost, IR polarity inversion |
| `--tab-bypass` | Envelope/Phase and Boost group bypasses mute their groups (including the Boost-tab compressor), preserve child bypasses, and are independent of `preFxBypass` |
| `--fx-state` | Old post-FX ranges/defaults, v13–v22 migrations, v23 Shimmer default-off migration and enabled-state round-trip |
| `--preset` | Preset save/load including amp, cabinet IR and both reverb IR paths |
| `--compressor` | Gain reduction, automatic makeup, bypass |
| `--feedbacker` | Pitch latching/freezing, held bloom and ease-in, release-to-off, bounded output, automatic engage on stop and re-duck on restart, BYP disabling automatic sustain, HOLD staying audible while bypassed, HOLD opening while playing, HOLD refusing to start in silence, the Response macro speeding up automatic engagement, and zero Bloom snapping the loop gain on instantly |
| `--impersonator` | Both pickup-direction curves, Level, bypass |
| `--acoustic-sim` | Bypass passthrough, Body/Top/Piezo curves, Level, all modes, click-free changes |
| `--acoustic-auto-off` | Force-bypass/restore of distortion, EQ, IR and boost; respects manual changes; preset is ground truth |
| `--tone-match` | Quality-mode Tone Match keeps the source brighter than a natural detune |
| `--midi` | Learn/bind/apply, 0–127 scaling, bool thresholds, one-to-one remapping, unmap, learn cancel, settings persistence, serialization |
| `--ir-level` | Unity across Blend (0, 0.25, 0.5, 1) and dry passthrough with no IR |
| `--ir-state` | Legacy four-slot IR → `irBlend` migration |
| `--post-eq` | 8-band boost/cut, per-band types, disabled-band/pass exclusion, HPF/LPF slopes, bypass passthrough, shared response |
| `--post-eq-state` | v5 three-band → eight-band, v6 curve-type, v21 band-enable and v22 pass-filter migrations |
| `--spectrum` | 1 kHz taps before/after Post EQ land in the right bin; a boosted EQ output measures above the input, then the meter decays |
| `--dry-center` | Both channels identical when fully dry |
| `--detector` | Pitch detection across 82.41–440 Hz |
| `--detected-stage` | Detector → Low Latency pitch stage |
| `--pitch` | Pitch accuracy and dry/bypass behavior |
| `--pitch-low` | Low-note tracking from guitar low E and Drop D down to Drop A / 7-string low B and the 41 Hz window floor |
| `--pitch-robust` | Sample-rate and randomized host-block robustness in both quality modes |
| `--pitch-blocks` | Low Latency splice at 128, 192, 256 and 512-sample host blocks |
| `--pitch-chords` | C major triad plus low power chords: shifted notes dominate, no partial collapses; repeated pluck-like attacks stay finite and bounded |
| `--persist` | Restore selected amp, pedal and IR paths; skips if local fixtures are missing |
| `--dirs` | Set the amp, pedal and IR root directories |
| `<model.nam>` | Full processor with a NAM model |

---

## Pitch engine selection

Low Latency always uses the built-in splice engine, so its numbers are the same
on every machine. Quality picks Rubber Band when its runtime library is installed
and the Signalsmith Stretch fallback otherwise, so Quality numbers depend on the
host. Force the Quality engine with `NAMBERRY_PITCH_ENGINE`:

```bash
# Always exercise the Quality fallback that ships without Rubber Band
NAMBERRY_PITCH_ENGINE=stretch "$TEST" --pitch-robust

# Force the optional runtime engine (falls back to Stretch when missing)
NAMBERRY_PITCH_ENGINE=rubberband "$TEST" --pitch-robust
```

The pitch modes print `engine=Splice`, `engine=RubberBand` or `engine=Stretch`.
CI runs the pitch modes a second time with the Stretch fallback forced.

`--pitch-low` exercises steady tones down to the Low Latency engine's 41 Hz
window floor. `--pitch-chords` exercises the splice engine with a C major triad
and low power chords shifted by a whole tone. Each splice uses a bounded
normalized waveform-correlation search, phase tracking as a stabilizing term,
and extra weight for detected transient samples. The chord cases choose
intervals that do not map one shifted note onto another original note, so each
note can be scored separately. They expect the shifted chord to dominate overall
and each note's shifted energy to exceed its leftover original energy. The same
mode also runs repeated pluck-like chord attacks through the transient-weighted
path and checks finite, bounded output. The composite-waveform shifter is not a
full note-separation system; dense chords and notes below the 41 Hz window floor
are still cleaner in Quality mode.

---

## Settings isolation

Tests that construct `NAMBerryProcessor` write to the per-user settings file by
default. Set `NAMBERRY_SETTINGS_FILE` to a scratch path first:

```bash
export NAMBERRY_SETTINGS_FILE=/tmp/opencode/namberry-test.settings
```

The `--midi` mode already does this internally. Do not “fix” a test by committing fixtures; use a temporary file
under `/tmp/opencode`, or report the skip.

---

## UI snapshots

Run under a 24-bit virtual screen when headless:

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  ./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot \
  /tmp/opencode/namberry-ui
```

Writes:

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

The run also performs interaction checks:

- verifies the editor opens on the Amp tab,
- verifies no tab overflows the default viewport,
- clicks the IR polarity toggle,
- opens the amp and IR folder popups,
- exercises the Post EQ drag, wheel-Q, double-click band and HPF off/on, slope
  focused-band Boost/Q knobs and the curve-type switch,
- right-clicks the grouped Envelope/Phase and Boost tabs to verify child
  bypasses are preserved.

If you change layout geometry or component names, update
`tests/ui_snapshot.cpp` and rerun.

---

## CI

`.github/workflows/build.yml` runs on every branch push and on
`workflow_dispatch`.

### Linux job (`ubuntu-latest`)

1. Installs the build packages, `zip` and `xvfb`.
2. Clones JUCE 8.0.6 and the three `deps/` modules.
3. Configures `build/` with `-DCMAKE_BUILD_TYPE=Release`.
4. Builds Standalone, VST3, offline test and UI snapshot.
5. Runs the smoke test and the deterministic mode list.
6. Reruns the pitch modes with `NAMBERRY_PITCH_ENGINE=stretch`.
7. Rejects SVG `<text>` in `src/*.svg`.
8. Runs the UI snapshot under Xvfb and uploads the PNGs.
9. Packages and uploads the Linux release assets (see
   [Build and release](build-and-release.md)).

### Portability matrix (`windows-latest`, `macos-latest`)

Builds Standalone, VST3 and the offline test, then runs the same offline DSP
mode list and the Stretch pitch pass. On macOS the build is a Universal Binary 2
and the bundles are ad-hoc signed; both platforms package release archives and
upload `release-assets-*` artifacts. The releases wait for this job, so a
failure on either platform blocks publishing.

### When adding a test

1. Add a new mode to `tests/offline_render.cpp` with a unique flag.
2. Make it deterministic. Avoid wall-clock timing and unseeded randomness.
3. Use `/tmp/opencode` for scratch files.
4. Add the mode to the CI list if it should gate releases.
5. Document it in this file and in the [development](development.md) checklist.

---

## Reproduce the Linux CI job locally

`scripts/ci-docker.sh` is the final local acceptance gate before reporting a
change complete. It runs the `build-linux` job in a container built from the
repository `Dockerfile`, so a push is not the first place the full pipeline
runs. The image pins Ubuntu 24.04 (the current `ubuntu-latest`), installs the
same packages and bakes in the same JUCE 8.0.6 / `deps/` checkouts. The
repository is mounted read-only; sources are staged into a throwaway workspace,
so a run never touches the working tree or its build directories.

```bash
./scripts/ci-docker.sh            # run, verify, then remove the container and artefacts
./scripts/ci-docker.sh --keep     # keep the log, dist/ and ui-snapshots/ for inspection
./scripts/ci-docker.sh --shell    # drop into the CI image for debugging
./scripts/ci-docker.sh --fresh    # discard the build cache and rebuild the image
./scripts/ci-docker.sh --purge    # remove the image, cache volume, containers and artefacts
```

The run is the workflow, step for step: configure `build/`, build Standalone,
VST3, offline test and UI snapshot, run the smoke test plus the 32 offline
modes, rerun the pitch modes with `NAMBERRY_PITCH_ENGINE=stretch`, reject SVG
`<text>`, render the UI snapshots under Xvfb, and build the release archives.

The container executes `scripts/ci-docker-run.sh` **from this working tree**, not
the copy baked into the image, so a mode-list edit takes effect on the next run
without rebuilding anything. The image itself is rebuilt automatically when the
`Dockerfile` no longer matches the fingerprint recorded at build time, so a
cached image cannot quietly test an environment the repository no longer
describes.

In addition to the workflow's checks, the driver asserts:

- the container exited 0 and its manifest reports `CI_RESULT=PASS`;
- the standalone binary, VST3 bundle, offline test and snapshot tool exist;
- the expected 9 snapshots are non-empty;
- both release archives contain the expected binary and `SHA256SUMS.txt`
  verifies;
- the number of offline and stretch modes the container actually executed equals
  the number listed in this working tree, so a silently skipped mode fails the
  gate instead of reporting success;
- the container reports the same `HEAD` the run started from (if you commit
  during a run, it warns and asks you to rerun).

The offline mode lists in the workflow and in `scripts/ci-docker-run.sh` are
compared before the build starts, so a CI change cannot silently drift from the
local replica; the executed-mode check above catches the same class of drift
after the run.

The first image build needs network access. After that the dependencies are
inside the image. The CMake build tree lives in the `namberry-ci-build-cache`
Docker volume and is reused between runs; `--fresh` (or `--purge`) removes it.
Successful runs delete their container and artefacts; failed runs keep both and
print the log path and `docker logs`/`docker cp` commands.

Override the engine or names with `CONTAINER_ENGINE`, `NAMERRY_CI_IMAGE`,
`NAMERRY_CI_TAG`, `NAMERRY_CI_CACHE_VOLUME` or `NAMERRY_CI_TMP`. `podman` works
as the engine.
