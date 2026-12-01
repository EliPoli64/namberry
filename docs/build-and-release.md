# Build and release

Day-to-day build instructions are in [Installation](installation.md). This page
covers the CI workflow, release packaging and platform-specific build notes for
maintainers.

---

## Build targets

`CMakeLists.txt` defines:

| Target | Type | Output |
|---|---|---|
| `NAMBerry_Standalone` | JUCE standalone app | `.../Standalone/NAMberry` |
| `NAMBerry_VST3` | VST3 bundle | `.../VST3/NAMberry.vst3` |
| `NAMBerryOfflineTest` | console app | `.../NAMBerryOfflineTest` |
| `NAMBerryUiSnapshot` | console app | `.../NAMBerryUiSnapshot` |

`juce_add_plugin` is configured with `FORMATS VST3 Standalone`. AU and AAX are
not built.

Helper scripts:

```bash
./build.sh                     # both formats, Release
./scripts/build-standalone.sh  # standalone only; copies to ./NAMberry
./scripts/build-vst3.sh        # VST3 only
```

Presets:

```bash
cmake --preset standalone
cmake --build --preset standalone
cmake --preset vst3
cmake --build --preset vst3
cmake --preset debug
cmake --build --preset debug
```

The helper scripts and presets use **Unix Makefiles**. On Windows, configure
with the Visual Studio generator or adjust the preset.

---

## CI workflow

`.github/workflows/build.yml` runs on every branch push and on
`workflow_dispatch`.

To run the Linux job before pushing, use the container replica:

```bash
./scripts/ci-docker.sh
```

It builds `Dockerfile` (Ubuntu 24.04 plus the workflow's packages and pinned
dependencies), replays `build-linux` step for step, verifies the artefacts,
then removes the container. `--keep` preserves the log and artefacts, `--shell`
opens the image, and `--purge` removes the image, cache volume and leftovers.
See [Testing](testing.md#reproduce-the-linux-ci-job-locally).

### `build-linux`

Runs on `ubuntu-latest` with a 60-minute timeout:

1. Checkout.
2. Install build dependencies, `zip` and `xvfb`.
3. Clone or restore cached JUCE 8.0.6.
4. Clone `deps/NeuralAudio` (recursive), `signalsmith-stretch`,
   `signalsmith-linear`.
5. `cmake -B build -DCMAKE_BUILD_TYPE=Release`.
6. Build Standalone, VST3, offline test and UI snapshot.
7. Run the smoke test and deterministic offline modes.
8. Rerun pitch modes with `NAMBERRY_PITCH_ENGINE=stretch`.
9. Fail if any `src/*.svg` contains `<text>`.
10. Run the UI snapshot under `xvfb-run -a -s "-screen 0 1280x800x24"`.
11. Upload snapshots and release assets.
12. Publish the Linux release.

### `build-portability`

Matrix over `windows-latest` and `macos-latest`, `fail-fast: false`:

- checkout, cache JUCE, clone the same dependencies,
- configure and build Standalone, VST3 and the offline test,
- run the same offline mode list and the Stretch pitch pass.

This job does not gate the Linux release; failures are visible in the run.

---

## Release channels

| Branch | Release tag | `make_latest` | Prerelease |
|---|---|---|---|
| `master` or `main` | `latest` | true | false |
| Any other branch (e.g. `dev`) | `beta` | false | true |

Both releases are rebuilt **in place**, so download URLs stay stable.

Assets:

- `NAMberry-linux-standalone.zip` — standalone binary plus `README.md`,
  `LICENSE` and `docs/`,
- `NAMberry-linux-vst3.zip` — `NAMberry.vst3` bundle,
- `SHA256SUMS.txt` — checksums.

The packaging step unpacks the standalone to a folder, copies the docs, zips it,
then hashes both archives. Keep README links relative so they still work inside
the archive.

Pull requests are covered by their branch push; there is no separate PR
workflow.

---

## Version numbers

The project version appears in:

- `CMakeLists.txt` → `project(NAMBerry VERSION 0.1.0 ...)` and
  `juce_add_plugin(... VERSION "0.1.0" ...)`,
- `README.md` badges and “Current version” line,
- this documentation where it matters.

Bump all of them together. The state `fxVersion` is separate from the product
version; do not confuse them.

---

## Platform notes

### Linux

- Build with GCC or Clang.
- Install the `-devel` packages listed in
  [Installation](installation.md#linux).
- Static linking of `libstdc++`/`libgcc` may be needed for redistribution
  (`-static-libstdc++ -static-libgcc`). CI currently ships a normal dynamic
  build.
- The helper scripts detect `/tmp/sysroot` for machines without the `-devel`
  packages. Do not put the sysroot on `LD_LIBRARY_PATH`.

### macOS

- Xcode command-line tools are required.
- Code signing and notarisation are required for distribution; configure them
  in `juce_add_plugin` properties. CI does not sign.
- VST3 destination: `~/Library/Audio/Plug-Ins/VST3/`.

### Windows

- Visual Studio 2022 with the Desktop C++ workload.
- Use the Visual Studio generator (the checked-in presets assume Makefiles).
- Ensure the NAM library and the plugin agree on the runtime library
  (`/MT` vs `/MD`) if you change static CRT settings.
- VST3 destination: `C:\Program Files\Common Files\VST3\`.

---

## CMake details worth knowing

- JUCE is loaded from `JUCE/` when present, otherwise via
  `find_package(JUCE CONFIG)`.
- NeuralAudio is loaded from `deps/NeuralAudio`. If missing, a stub target is
  used and the plugin builds without NAM inference.
- A no-op `source_group` macro works around NeuralAudio's pre-1.8 CMake call
  that CMake 4.x rejects. Do not remove it unless NeuralAudio is updated.
- Eigen alignment is forced with `EIGEN_MAX_ALIGN_BYTES=0` and
  `EIGEN_DONT_VECTORIZE`.
- `JUCE_WEB_BROWSER=0` and `JUCE_USE_CURL=0` keep the build lean.
- Embedded assets (`src/logoNameWhite.svg`, `src/logoNameColored.svg`,
  `src/icon.svg`, the two TTFs) are built into `NAMBerryBinaryData`.
- `NAMBerryOfflineTest` is compiled with `JUCE_MODAL_LOOPS_PERMITTED=1` so it
  can pump the message loop for the acoustic-sim `AsyncUpdater`.

---

## Pre-release checklist

1. `git status` is clean apart from intended changes.
2. `./build.sh` succeeds.
3. Both test tools build.
4. Smoke test plus every relevant offline mode pass.
5. UI snapshot passes and the PNGs look right.
6. `git diff --check` is clean.
7. Docs are updated:
   - `README.md` for the quick start,
   - `docs/user-guide.md` for controls,
   - `docs/signal-chain.md` for routing,
   - `docs/parameters.md` for parameters/state,
   - `docs/testing.md` for test modes,
   - `docs/dsp-modules.md` for DSP behavior.
8. Version numbers agree.
9. Commit only when the user explicitly asks.

Known baseline warnings that are acceptable:

- hidden `AudioProcessor::processBlock(double...)`,
- `RackUnit` missing in `SectionPanel::titleHeight` switch,
- float `==`/`!=` comparison in `SectionPanel::timerCallback`,
- sign-conversion in `tabPanels_.push_back`.

Do not introduce new warnings.
