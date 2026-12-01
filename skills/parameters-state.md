---
name: parameters-state
description: Add, remove or migrate NAMBerry parameters and saved state without breaking DAW sessions or presets. Use when touching createParameterLayout, get/setStateInformation, presets or settings.
---

# Parameters and state

Reference: [`docs/parameters.md`](../docs/parameters.md).

## Hard rules

- Parameter IDs are stable API. Never rename or reuse one casually.
- Any incompatible state change increments the state version and adds a
  migration.
- Remove obsolete `PARAM` children so a later save cannot keep two
  representations.
- Model/IR paths and MIDI mappings live only in `PropertiesFile`, never in DAW
  state or presets.
- Use raw atomics in `processBlock()` and cache pointers for hot sections.

## Where things live

| Concern | Location |
|---|---|
| Parameter layout | `src/PluginProcessor.cpp` → `createParameterLayout()` |
| State save | `getStateInformation()` |
| State load + migrations | `setStateInformation()` |
| Presets | `savePreset()` / `loadPreset()` |
| Settings | `settings_` (`PropertiesFile`) |
| Cached hot params | `PluginProcessor.h` structs |
| Migration tests | `tests/offline_render.cpp` |

## Adding a parameter

1. Add to `createParameterLayout()`:

   ```cpp
   params.push_back (std::make_unique<juce::AudioParameterFloat> (
       "myParam", "My Param",
       juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
   ```

2. Wire it into `processBlock()` or the module.
3. Cache the raw pointer if read per block.
4. Add the UI attachment/control.
5. A purely additive parameter with a safe default still needs a migration when
   old saved states would otherwise not contain it. Follow the existing pattern:
   bump the state version and use `addParameterIfMissing` with a value that
   preserves the old sound. Old sessions must not lose the parameter.
6. Add a test and update `docs/parameters.md`.

### Choosing a default that preserves old sessions

- New effect: start bypassed.
- Neutral gain/trim: 0 dB.
- Neutral mix: the documented sensible default.
- New structural control: the value that reproduces the old behavior.

## Removing or renaming a parameter

1. Increment the state version.
2. Write a migration that maps the old child to the new representation.
3. Remove the old child.
4. Update every read/write, the UI, tests and docs.
5. Add a migration test.

Never map two different meanings onto the same ID.

## Migration pattern

```cpp
constexpr int kMyFeatureStateVersion = 17;

void migrateMyFeatureState (juce::ValueTree& state)
{
    addParameterIfMissing (state, "myNewParam", 0.0f);

    if (auto child = findParameterState (state, "myOldParam"); child.isValid())
        state.removeChild (child, nullptr);

    state.setProperty ("fxVersion", kMyFeatureStateVersion, nullptr);
}
```

Register it in `setStateInformation()` **in order**:

```cpp
if (version < kMyFeatureStateVersion)
    migrateMyFeatureState (state);
```

Use the existing helpers `findParameterState`, `parameterValue`,
`addParameterIfMissing`, `setParameterValue`.

## Current versions

```cpp
kPostFxStateVersion = 3
kIrStateVersion = 4
kPostEqStateVersion = 6
kReverbIrLevelStateVersion = 12
kChorusStereoStateVersion = 13
kDelayToneStateVersion = 14
kWahBoostStateVersion = 15
kTabBypassStateVersion = 16
kFxStateVersion = 16
```

`docs/parameters.md` has the full migration history. Keep it updated.

## Presets

`.namberrypreset` XML:

```xml
<NAMBERRYPRESET version="1">
  <PARAMETERS .../>
  <FILES amp="..." pedal="..." ir0="..." ir1="..."
         reverbIrLeft="..." reverbIrRight="..." />
</NAMBERRYPRESET>
```

- Apply parameters first, then load files that still exist.
- Missing files warn; do not discard parameter state.
- A v9 preset with one `reverbIr` path loads into the left slot.
- Preset tests: `--preset`.

## Settings keys

Paths and mappings only:

```
ampModelPath, pedalModelPath, irSlot0Path, irSlot1Path,
reverbIrLeftPath, reverbIrRightPath,
lastAmpDirectory, lastPedalDirectory, lastIrDirectory,
lastReverbIrLeftDirectory, lastReverbIrRightDirectory,
lastPresetDirectory, midiMappings
```

Legacy `lastNamDirectory` and `reverbIrPath` are read as fallbacks.

## Testing state

```bash
TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest

"$TEST" --fx-state
"$TEST" --ir-state
"$TEST" --post-eq-state
"$TEST" --reverb-ir-state
"$TEST" --preset
"$TEST" --midi
```

For a new migration, add a mode that:

1. builds a state at the previous version,
2. calls `setStateInformation`,
3. asserts the new children exist with the expected values,
4. asserts obsolete children are gone,
5. round-trips the state.

Always run tests with `NAMBERRY_SETTINGS_FILE` pointed at `/tmp/opencode`.

## Red flags

- A new parameter has no migration and old projects lose it.
- An old child remains after migration.
- A preset stores model paths in DAW state.
- MIDI mappings end up in a preset.
- A migration runs out of order.
- The state version is bumped without a test.
- A test writes the real user settings file.

## Related

- [Feature implementation](feature-implementation.md)
- [Testing](testing.md)
- [Bug hunting](bug-hunting.md)
