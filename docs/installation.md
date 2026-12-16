# Installation

This guide covers three ways to get NAMBerry:

1. [Use a prebuilt release](#use-a-prebuilt-release) — fastest, Linux, Windows and macOS.
2. [Build from source](#build-from-source) — Linux, macOS or Windows.
3. [Install the plugin](#install-the-vst3) and [run it for the first time](#first-run).

If a build fails, jump to [Troubleshooting](#troubleshooting).

---

## System requirements

| Requirement | Detail |
|---|---|
| OS | Linux x86_64 is the primary, CI-published target. macOS and Windows build from source and are tested in CI. |
| Format | VST3 or Standalone. No AU/AAX/CLAP build is configured. |
| Audio | Stereo in / stereo out. A working audio device and MIDI input (optional, for MIDI learn). |
| Build tools | CMake 3.22+, a C++20 compiler, Git. |
| Disk | Several GB for the dependencies and build trees. |

NAMBerry does **not** ship NAM models or IR files. Bring your own `.nam`
captures and WAV/AIFF cabinet IRs.

---

## Use a prebuilt release

The [latest release](https://github.com/EliPoli64/namberry/releases/latest) is a
rolling build for Linux, Windows and macOS produced by CI. The stable tag is
`latest`; the `beta` tag tracks the non-mainline branch.

| Asset | What to do |
|---|---|
| `NAMberry-linux-standalone.zip` | Unzip, then run `NAMberry`. If needed: `chmod +x NAMberry`. |
| `NAMberry-linux-vst3.zip` | Unzip and copy `NAMberry.vst3` into `~/.vst3/`. |
| `NAMberry-windows-standalone.zip` | Unzip and run `NAMberry.exe`. |
| `NAMberry-windows-vst3.zip` | Unzip and copy `NAMberry.vst3` into `C:\Program Files\Common Files\VST3\`. |
| `NAMberry-macos-standalone.zip` | Unzip and open `NAMberry.app`. Right-click → Open on first launch (the build is ad-hoc signed, not notarised). |
| `NAMberry-macos-vst3.zip` | Unzip and copy `NAMberry.vst3` into `~/Library/Audio/Plug-Ins/VST3/`. |
| `SHA256SUMS.txt` | Verify the downloads: `sha256sum -c SHA256SUMS.txt`. |

The macOS archives contain a Universal Binary 2 (`arm64` and `x86_64`) build. The
Windows build is unsigned, so SmartScreen may warn on first run.

The release archive includes this documentation under `docs/`.

### Runtime dependency: Rubber Band (optional)

Quality mode sounds best with the Rubber Band runtime library installed:

```bash
# Debian / Ubuntu
sudo apt install librubberband2

# Fedora
sudo dnf install rubberband

# macOS (Homebrew)
brew install rubberband
```

NAMBerry loads the library dynamically at runtime. Low Latency mode always uses
the built-in splice engine, so it works without Rubber Band. If the library is
missing, Quality mode falls back to the built-in Signalsmith Stretch engine:
everything still works, but low-note pitch accuracy is lower. You do **not** need
Rubber Band to build or run the plugin.

---

## Build from source

### 1. Clone the repository

```bash
git clone https://github.com/EliPoli64/namberry.git
cd namberry
```

`JUCE/`, `deps/`, build trees, and the root `NAMberry` binary are git-ignored.
They must exist locally but are never committed.

### 2. Clone the dependencies

These exact commands match CI and the documented JUCE version:

```bash
git clone --depth 1 --branch 8.0.6 \
  https://github.com/juce-framework/JUCE.git JUCE

git clone --depth 1 --recurse-submodules \
  https://github.com/mikeoliphant/NeuralAudio.git deps/NeuralAudio

git clone --depth 1 \
  https://github.com/signalsmith-audio/signalsmith-stretch.git deps/signalsmith-stretch

git clone --depth 1 \
  https://github.com/signalsmith-audio/linear.git deps/signalsmith-linear
```

If `deps/NeuralAudio` is missing, CMake configures a stub and the plugin builds
without NAM inference — useful for UI work, useless for guitar. The other three
dependencies are required.

### 3. Install the platform toolchain

#### Linux

Fedora:

```bash
sudo dnf install cmake gcc-c++ git pkg-config \
  alsa-lib-devel freetype-devel fontconfig-devel \
  libX11-devel libXext-devel libXrandr-devel libXinerama-devel \
  libXcursor-devel libXcomposite-devel libXrender-devel \
  libXfixes-devel libXau-devel libXdmcp-devel libxcb-devel
```

Debian / Ubuntu:

```bash
sudo apt install build-essential cmake git pkg-config \
  libasound2-dev libfreetype6-dev libfontconfig1-dev \
  libx11-dev libxext-dev libxrandr-dev libxinerama-dev \
  libxcursor-dev libxcomposite-dev libxrender-dev \
  libxfixes-dev libxau-dev libxdmcp-dev libxcb1-dev
```

For the UI snapshot test, also install `xvfb`:

```bash
sudo apt install xvfb        # Debian / Ubuntu
sudo dnf install xorg-x11-server-Xvfb   # Fedora
```

#### macOS

Install the Xcode command-line tools:

```bash
xcode-select --install
```

CMake and Git are available through Homebrew if they are not already installed.

#### Windows

Install **Visual Studio 2022** with the Desktop C++ workload, CMake, and Git.
Use the Visual Studio generator (or adjust the preset); the checked-in presets
assume Unix Makefiles.

### 4. Build

#### Recommended: helper scripts

```bash
# Both formats, Release. Also copies the standalone to ./NAMberry.
./build.sh

# Individually
./scripts/build-standalone.sh
./scripts/build-vst3.sh

# Wipe a build directory first
./scripts/build-standalone.sh --clean
./scripts/build-vst3.sh --clean
```

#### CMake presets

```bash
cmake --preset standalone
cmake --build --preset standalone

cmake --preset vst3
cmake --build --preset vst3

# Debug build of both targets
cmake --preset debug
cmake --build --preset debug
```

#### Direct CMake

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target NAMBerry_Standalone NAMBerry_VST3 -j"$(nproc)"
```

The `build/` tree is also where CI and the test targets live. Use whichever tree
you configured when running tests — see [Testing](testing.md).

### 5. Find the artifacts

| Target | Path |
|---|---|
| Standalone | `build-standalone/NAMBerry_artefacts/Release/Standalone/NAMberry` |
| VST3 | `build-vst3/NAMBerry_artefacts/Release/VST3/NAMberry.vst3` |
| Standalone (direct CMake) | `build/NAMBerry_artefacts/Release/Standalone/NAMberry` |
| VST3 (direct CMake) | `build/NAMBerry_artefacts/Release/VST3/NAMberry.vst3` |

`scripts/build-standalone.sh` also copies the fresh binary to
`./NAMberry` at the repository root.

> **Running app gotcha:** Linux returns `Text file busy` if you overwrite the
> root binary while it is running. Close the app, or replace it atomically:
>
> ```bash
> cp build-standalone/NAMBerry_artefacts/Release/Standalone/NAMberry NAMberry.new
> mv -f NAMberry.new NAMberry
> ```

### 6. Optional: local sysroot workaround

On a machine without the Linux `-devel` packages, the helper scripts detect a
local `/tmp/sysroot` and wire up `CPATH`, `LIBRARY_PATH`,
`PKG_CONFIG_SYSROOT_DIR`, and `PKG_CONFIG_PATH` automatically. If you configure
CMake directly on such a machine, export them yourself:

```bash
export CPATH=/tmp/sysroot/usr/include:/tmp/sysroot/usr/include/freetype2
export LIBRARY_PATH=/tmp/sysroot/usr/lib64
export PKG_CONFIG_SYSROOT_DIR=/tmp/sysroot
export PKG_CONFIG_PATH=/tmp/pc:/tmp/sysroot/usr/lib64/pkgconfig:/tmp/sysroot/usr/share/pkgconfig
```

Do **not** add the sysroot to `LD_LIBRARY_PATH`. It is needed only for
compile/link/pkg-config; loading a foreign runtime at build time can crash build
tools.

---

## Install the VST3

Copy the bundle into the platform VST3 folder, then rescan plugins in your DAW:

| OS | Destination |
|---|---|
| Linux | `~/.vst3/` |
| macOS | `~/Library/Audio/Plug-Ins/VST3/` |
| Windows | `C:\Program Files\Common Files\VST3\` |

```bash
# Linux example
mkdir -p ~/.vst3
cp -r build-vst3/NAMBerry_artefacts/Release/VST3/NAMberry.vst3 ~/.vst3/
```

Some DAWs cache plugins aggressively. If NAMBerry does not appear, rescan or
clear the plugin cache in the DAW.

---

## First run

### Standalone

1. Launch the `NAMberry` binary.
2. The standalone opens at a 128-sample buffer by default (the nearest size the
   device supports if 128 is unavailable), which suits live playing. Open the
   audio settings to change the device, sample rate or buffer size; your choice
   is saved for the next launch.
3. The editor opens on the **Amp** tab. Load an amp `.nam` model from the model
   display (tap the screen or use **LOAD**).
4. Optionally load a pedal model on **Boost → PEDAL**, and cabinet IRs on the
   **IR** tab.
5. Play. Start with the Input Gain at 0 dB and the Master at a comfortable
   level.

### Plugin

1. Insert NAMBerry on a **stereo** track. The plugin rejects non-stereo layouts.
2. Load models and IRs the same way as the standalone.
3. If you use a hardware controller, map it with MIDI learn — see the
   [user guide](user-guide.md#midi-control).

### Where settings live

NAMBerry stores file paths, last-used folders and MIDI mappings per user, not in
the DAW project:

| OS | Settings file |
|---|---|
| Linux | `~/.config/NAMBerry/NAMBerry.settings` |
| macOS / Windows | `NAMBerry/NAMBerry.settings` under the standard application-data directory |

Presets default to the `NAMBerry/Presets` folder under the same application-data
directory. The [user guide](user-guide.md#presets) explains preset contents.

---

## Troubleshooting

### `Could not find JUCE` or CMake errors about `JUCE/`

Clone JUCE into `JUCE/` at the repository root, using branch `8.0.6`. A
system-wide JUCE install is also accepted through `find_package(JUCE CONFIG)`,
but the repository path is what CI uses.

### `NeuralAudio not found` warning

`deps/NeuralAudio` is missing. Re-run the clone command with
`--recurse-submodules`; the model loader needs its submodules.

### Missing X11 / ALSA / Freetype headers on Linux

Install the `-devel` packages from [Linux](#linux) above. The `pkg-config`
errors name the missing package.

### `Text file busy` when rebuilding the standalone

The root `./NAMberry` binary is running. Close it, or use the atomic replace
shown in [Find the artifacts](#5-find-the-artifacts).

### CMake 4.x rejects a `source_group` call

`CMakeLists.txt` contains a no-op `source_group` shim because NeuralAudio still
uses an old argument form. Do not remove it unless NeuralAudio is updated.

### The plugin builds but has no sound

- Confirm an amp model is loaded. Bypassing the amp, or having no model, leaves
  the dry signal.
- Check the **Input Gain**, **Master**, and the section bypasses (right-click a
  tab icon).
- In the standalone, confirm the audio device and buffer size are valid.
- NAMBerry is stereo-only; a mono track may be rejected or upmixed by the host.

### Pitch shifting sounds rough or flat on low notes

Try **Quality** mode and install the Rubber Band runtime library. Low Latency
uses a ~23 ms splice engine whose window covers a whole period down to 55 Hz, so
standard, Drop D and Drop A / 7-string low B stay in tune. Material below 55 Hz
(8-string F#) and dense chords are still more accurate in Quality mode.
See [Runtime dependency: Rubber Band](#runtime-dependency-rubber-band-optional).

### Headless UI snapshot fails to open a display

Run it under Xvfb with a 24-bit screen:

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  build/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot /tmp/namberry-ui
```

### Where to look next

- Behavior and controls: [User guide](user-guide.md)
- Build/CI internals: [Build and release](build-and-release.md)
- Tests: [Testing](testing.md)
- Codebase conventions: [Development](development.md)
