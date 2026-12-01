---
name: bug-hunting
description: Systematic workflow for NAMBerry bugs — silent audio, crackles, wrong bypass, bad state, crashes, UI regressions. Use when reproducing and fixing a defect rather than adding a feature.
---

# Bug hunting

## 1. Reproduce before editing

Write down the smallest reproduction:

- format (Standalone or VST3),
- sample rate and block size,
- loaded model/IR (if any),
- parameter values, including **every bypass** that could gate the stage,
- expected vs actual.

Prefer a deterministic offline reproduction over clicking around the editor:

```bash
TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
"$TEST"
"$TEST" --dry-center
```

If a model/IR is required, use a temporary file under `/tmp/opencode`.

## 2. Classify the bug

| Class | First checks |
|---|---|
| Silent / dry only | model loaded? group bypass? individual bypass? master/input gain? |
| Distorted / crackling | feedback runaway, denormals, non-finite output, buffer bounds |
| Wrong routing | `processBlock()` order, group bypass logic |
| State wrong after load | migration order, obsolete children, version |
| Preset wrong | `NAMBerryProcessor::savePreset` / `loadPreset`, `FILES` keys |
| UI wrong | attachments, timer polling, layout geometry, snapshot |
| Crash | null component, SVG font, lifetime, audio-thread allocation |
| Intermittent | threading, `AsyncUpdater`, real-time violation |

## 3. Check the bypass chain first

Most “broken effect” reports are a bypass problem. For a given stage, check:

1. the group bypass (`preFxBypass`, `envelopePhaseBypass`, `boostTabBypass`,
   `postFxBypass`),
2. the stage's own bypass parameter,
3. the module's `setBypass()` call in `processBlock()`,
4. whether the module resets or passes dry.

Read [Signal chain](../docs/signal-chain.md#tabs-and-bypass) for the exact
gating rules. Do not “fix” a group bypass by changing the child parameters — the
Envelope/Phase and Boost tabs intentionally preserve child states.

## 4. Bisect the signal chain

In `src/PluginProcessor.cpp` → `processBlock()`:

- temporarily force all stages bypassed, confirm dry passthrough,
- re-enable stages one at a time,
- compare against the known stage order,
- check whether the issue is pre- or post-NAM by loading no model.

Do not leave debug prints or temporary gain boosts in the patch.

## 5. Check real-time safety

If the bug is crackling, dropouts or a crash under load, inspect the audio path
for:

- allocation/free in `processBlock()`,
- `juce::String` construction,
- locks, logging, file I/O,
- `setLatencySamples()` or other message-thread calls,
- unbounded feedback or uninitialized buffers,
- denormals (is `ScopedNoDenormals` present at the boundary?).

See [Audio real-time safety](audio-realtime-safety.md).

## 6. Check state and settings

- State: `getStateInformation()` / `setStateInformation()` in
  `PluginProcessor.cpp`.
- Migrations run in version order; a missing child makes a parameter vanish.
- Settings: paths and MIDI mappings live in `PropertiesFile`, not DAW state.
- Tests must set `NAMBERRY_SETTINGS_FILE` to a scratch path.

If you touch state, add a migration test (`--fx-state`, `--ir-state`,
`--post-eq-state`, `--reverb-ir-state`).

## 7. Check the UI layer

- Standard controls use APVTS attachments; custom controls must poll raw values
  on the editor timer.
- Host automation can move a parameter without a mouse event.
- If geometry changed, `tests/ui_snapshot.cpp` coordinates are stale.
- If a component name changed, the snapshot cannot find it.

Run:

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  ./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot \
  /tmp/opencode/namberry-ui
```

Inspect the PNGs, not just the exit code.

## 8. Common NAMBerry-specific traps

- **Acoustic Sim auto-off** flips six bypass parameters on the message thread.
  A fix must preserve the “restore only what the sim switched off, unless the
  user changed it” rule. A loaded preset is ground truth.
- **Pitch latency** must go through the `AsyncUpdater`. Calling
  `setLatencySamples()` from audio can break the host stream.
- **Dry path centring** is required while pitch shifting. A stereo dry signal
  indicates the mono-sum/delay path was skipped.
- **Delay mode change / bypass** must clear both delay lines.
- **Reverb IR Cutoff** rereads the file on the message thread; never do it on
  audio.
- **IR Blend** must be unity-sum; one loaded IR plays at unity.
- **Post EQ response** has a shared calculation for audio and graph. Change both
  together.
- **Spectrum tap** must stay lock-free and be skipped in Performance mode.
- **Settings clobbering** in tests: always set `NAMBERRY_SETTINGS_FILE`.

## 9. Add a regression test

Pick the smallest existing mode or add a new flag in
`tests/offline_render.cpp`:

- deterministic input, no wall-clock timing,
- assert the invariant, not an incidental value,
- print `PASS` / `FAIL`,
- return nonzero on failure.

For UI bugs, extend `tests/ui_snapshot.cpp` with an interaction check.

## 10. Verify and report

```bash
cmake --build build-standalone --target \
  NAMBerry_Standalone NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"

TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
"$TEST"
"$TEST" --<relevant-mode>

git diff --check
```

Report:

- root cause,
- files changed,
- test(s) run and result,
- remaining risk or follow-up.

Do not commit unless asked.
