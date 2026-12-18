---
name: feature-implementation
description: End-to-end checklist for adding a NAMBerry DSP module, effect, parameter, control or workflow. Use when implementing a new feature rather than fixing a defect.
---

# Feature implementation

A NAMBerry feature crosses five layers. Do them in this order; do not start with
the UI.

```
1. DSP module
2. Parameter layout + caching
3. Processor wiring + group bypass
4. Editor control
5. State migration + tests + docs
```

## 0. Preflight

```bash
git status
```

Read:

- `AGENTS.md`
- `docs/signal-chain.md`
- `docs/architecture.md`
- the closest existing module and its test
- `docs/parameters.md`
- the relevant tab in `src/PluginEditor.cpp`

If the feature is substantial, write a short plan in `docs/plans/` or update an
existing plan. Do not implement against the old root `spec.md`; it moved to
`docs/plans/product-spec.md` and is historical.

## 1. DSP module

Create `include/namberry/MyModule.h`:

```cpp
#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>

namespace namberry {

class MyModule
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void setSomeParameter (float value);
    void setBypass (bool bypassed) { bypassed_ = bypassed; }
    bool isBypassed() const { return bypassed_; }
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

private:
    bool bypassed_ = false;
};

} // namespace namberry
```

Rules:

- Allocate in `prepare()`, never in `processBlock()`.
- Handle sample-rate changes in `prepare()`; clamp below Nyquist.
- Clear state in `reset()`.
- Smooth gain/mode changes.
- Keep output finite and bounded.
- Put file-local helpers in an anonymous namespace in the `.cpp`.

Create `src/my_module.cpp` and register it:

```cmake
target_sources(NAMBerry PRIVATE
    ...
    src/my_module.cpp
)
```

## 2. Parameters

Add parameters in `createParameterLayout()` in
`src/PluginProcessor.cpp`:

```cpp
params.push_back (std::make_unique<juce::AudioParameterFloat> (
    "myParam", "My Param",
    juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
    juce::AudioParameterFloatAttributes().withLabel ("%")));
```

- Unique stable ID, sensible range/default/unit.
- Bool defaults: decide whether the stage starts active or bypassed. Match the
  product convention: most pedals start bypassed (`...Bypass` = true); core
  stages (gate, pre-EQ, amp, IR) start active.
- If the parameter is read every block, cache the raw pointer in a
  `Cached...Params` struct in `PluginProcessor.h`. Never build an ID string on
  audio.

## 3. Processor wiring

In `PluginProcessor.h`:

- add `std::unique_ptr<MyModule> myModule_;`,
- add the cached raw pointers.

In `PluginProcessor.cpp`:

- construct the module,
- `prepare()` in `prepareToPlay()`, `reset()` where appropriate,
- insert its `processBlock()` at the correct point,
- apply the correct group bypass:
  - Pre FX: `preFxBypass`
  - Envelope/Phase: `envelopePhaseBypass`
  - Boost: `boostTabBypass`
  - Post FX: `postFxBypass`
  - otherwise its own bypass.

Read [Signal chain](signal-chain.md) before choosing the insertion point.

## 4. UI

- Standard knob/switch: APVTS `SliderAttachment` / `ButtonAttachment`.
- Custom graph/control: poll raw values on the editor timer; update cached
  visuals; call `beginChangeGesture()` / `endChangeGesture()` around writes.
- Give test-relevant components a stable `setName()`.
- Honour Performance mode for timers/animations/FFT.
- Follow the palette constants and hardware visual language in
  [docs/ui.md](../docs/ui.md).

If layout geometry changes, update the coordinates in
`tests/ui_snapshot.cpp`.

## 5. State migration

If the feature changes or replaces saved state:

1. Increment the state version.
2. Add a migration function that seeds new children with values preserving the
   old sound.
3. Remove obsolete children.
4. Register it in `setStateInformation()` in version order.
5. Add a migration test.

Example pattern:

```cpp
void migrateMyFeatureState (juce::ValueTree& state)
{
    addParameterIfMissing (state, "myParam", 0.0f);
    state.setProperty ("fxVersion", kMyFeatureStateVersion, nullptr);
}
```

Never reuse an old ID for a new meaning. Never remove a parameter without
removing its saved child.

## 6. Tests

Add a deterministic mode in `tests/offline_render.cpp`:

- bypass passthrough,
- normal operation,
- extreme parameter values,
- sample-rate changes if relevant,
- odd block sizes if relevant,
- state round-trip if it has parameters.

Add the mode to the CI list in `.github/workflows/build.yml` if it should gate
releases.

If the UI changed, extend `tests/ui_snapshot.cpp`.

## 7. Documentation

Update, at minimum:

- `docs/user-guide.md` — control and workflow,
- `docs/parameters.md` — IDs, ranges, defaults, migration,
- `docs/signal-chain.md` — if the order or bypass changed,
- `docs/dsp-modules.md` — behavior,
- `docs/testing.md` — new test mode,
- `docs/build-and-release.md` — new state version, if applicable.

`README.md` changes only if the quick start, feature highlights or document
index changed.

## 8. Build and verify

```bash
cmake --build build-standalone --target \
  NAMBerry_Standalone NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"

TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest
"$TEST"
"$TEST" --<new-mode>
"$TEST" --fx-state        # if state changed
```

If the editor changed:

```bash
xvfb-run -a -s "-screen 0 1280x800x24" \
  ./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot \
  /tmp/opencode/namberry-ui
```

Then `./build.sh` for both release formats. Before reporting the feature as
complete, run `./scripts/ci-docker.sh` as the final acceptance gate; it uses the
repository Dockerfile to build all targets and run the full test, snapshot and
packaging pipeline. If Docker is unavailable, report that the full gate was not
run rather than claiming full verification.

## 9. Report

- what changed and where,
- new parameters/state version,
- tests run and result,
- docs updated,
- remaining risk.

Do not commit.
