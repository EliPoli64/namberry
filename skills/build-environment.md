---
name: build-environment
description: Diagnose NAMBerry CMake/JUCE/deps build failures, Linux sysroot issues, CMake 4.x quirks, running-binary overwrites and headless UI problems. Use when configure, compile, link or packaging fails.
---

# Build and environment

Reference: [`docs/installation.md`](../docs/installation.md) and
[`docs/build-and-release.md`](../docs/build-and-release.md).

## First commands

```bash
git status
cmake --version
g++ --version
ls JUCE/CMakeLists.txt deps/NeuralAudio/CMakeLists.txt \
   deps/signalsmith-stretch/CMakeLists.txt \
   deps/signalsmith-linear/CMakeLists.txt
```

## Configure and build

```bash
# Helper scripts (configure build-standalone/ or build-vst3/)
./scripts/build-standalone.sh
./scripts/build-vst3.sh
./build.sh

# Presets
cmake --preset standalone && cmake --build --preset standalone
cmake --preset vst3 && cmake --build --preset vst3

# Direct / CI tree
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target \
  NAMBerry_Standalone NAMBerry_VST3 NAMBerryOfflineTest NAMBerryUiSnapshot \
  -j"$(nproc)"
```

## Common failures

### `Could not find JUCE`

Clone JUCE 8.0.6 into `JUCE/`:

```bash
git clone --depth 1 --branch 8.0.6 \
  https://github.com/juce-framework/juce.git JUCE
```

(Use the exact URL from `docs/installation.md`.) A system JUCE via
`find_package(JUCE CONFIG)` also works but is not the CI path.

### `NeuralAudio not found`

`deps/NeuralAudio` is missing. Clone with submodules:

```bash
git clone --depth 1 --recurse-submodules \
  https://github.com/mikeoliphant/NeuralAudio.git deps/NeuralAudio
```

Without it CMake builds a stub and the plugin has no NAM inference.

### Missing ALSA / X11 / Freetype / Fontconfig

Install the Linux `-devel` packages. The `pkg-config` error names the missing
package. See [Installation → Linux](../docs/installation.md#linux).

### CMake 4.x `source_group given unknown argument`

`CMakeLists.txt` contains a no-op `source_group` macro to work around
NeuralAudio's pre-1.8 CMake call. Do not remove it unless NeuralAudio is fixed.
Do not call `source_group()` in NAMBerry CMake code while the shim is active.

### `/tmp/sysroot` issues

The helper scripts auto-detect `/tmp/sysroot`. If you configure directly,
export:

```bash
export CPATH=/tmp/sysroot/usr/include:/tmp/sysroot/usr/include/freetype2
export LIBRARY_PATH=/tmp/sysroot/usr/lib64
export PKG_CONFIG_SYSROOT_DIR=/tmp/sysroot
export PKG_CONFIG_PATH=/tmp/pc:/tmp/sysroot/usr/lib64/pkgconfig:/tmp/sysroot/usr/share/pkgconfig
```

Never add it to `LD_LIBRARY_PATH`. The sysroot is a local machine workaround,
not part of the repository.

### `Text file busy` when building the standalone

The root `./NAMberry` is running. Close it, or replace atomically:

```bash
cp build-standalone/NAMBerry_artefacts/Release/Standalone/NAMberry NAMberry.new
mv -f NAMberry.new NAMberry
```

### Linker errors about Eigen / alignment

The build defines `EIGEN_MAX_ALIGN_BYTES=0` and `EIGEN_DONT_VECTORIZE`. If you
change them, expect alignment crashes with NeuralAudio.

### Windows generator mismatch

The checked-in presets assume Unix Makefiles. On Windows configure with the
Visual Studio generator instead, or edit the preset.

### Headless UI snapshot cannot open a display

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  build/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot /tmp/opencode/namberry-ui
```

Use 24-bit color. A 16-bit screen can make the snapshot fail or look wrong.

### SVG crash in `paint()`

An embedded SVG uses `<text>`. JUCE builds a font from `font-family`; a missing
system font can dereference a null typeface. Convert text to paths or use an
embedded TTF. CI rejects `<text` in `src/*.svg`.

## Build trees

| Tree | Used by |
|---|---|
| `build/` | CI, direct CMake, default test paths |
| `build-standalone/` | `scripts/build-standalone.sh`, `cmake --preset standalone` |
| `build-vst3/` | `scripts/build-vst3.sh`, `cmake --preset vst3` |
| `build-debug/` | `cmake --preset debug` |

Use the tree you actually configured. Do not mix artifact paths from another
tree.

## Artifacts

```
<tree>/NAMBerry_artefacts/Release/Standalone/NAMberry
<tree>/NAMBerry_artefacts/Release/VST3/NAMberry.vst3
<tree>/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
<tree>/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot
```

## When in doubt

```bash
rm -rf build-standalone        # or use --clean
./scripts/build-standalone.sh
```

Do not delete `JUCE/` or `deps/` to “fix” a build; re-clone them and retry.

## Report

State the exact configure/build command, the failing target, the error, and
whether it reproduces on a clean tree.
