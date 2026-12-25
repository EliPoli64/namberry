# Development

This page is the working guide for changing NAMBerry. The binding project rules
are in [AGENTS.md](../AGENTS.md); this page explains how to apply them.

- New to the codebase? Read [Architecture](architecture.md) first.
- Changing audio? Read [Signal chain](signal-chain.md) and
  [DSP modules](dsp-modules.md).
- Changing controls or state? Read [Parameters](parameters.md).

---

## Before you start

```bash
git status
```

Do not overwrite unrelated user work. If the tree already has changes, read them
and work with them.

Scratch files go under `/tmp/opencode`, never in the repository. Do not commit
build trees, models, IRs, screenshots or binaries.

---

## Non-negotiable rules

1. **Do not commit unless the user explicitly asks.** Leave changes in the
   working tree.
2. **Do not edit `JUCE/` or `deps/`.** They are ignored third-party checkouts.
3. **Never break the audio thread.** No allocation, free, locks, file I/O,
   logging, `setLatencySamples()` or message-loop calls in `processBlock()` or
   DSP `processBlock()`.
4. **Never casually change parameter IDs or state layout.** Add a migration for
   every incompatible state change.
5. **Keep the existing DSP architecture and conventions** unless the task
   requires a redesign.
6. **Build and test before reporting success.** A compile is not enough for DSP
   or UI changes.
7. **Update documentation** when behavior, parameters, controls or build steps
   change.

---

## Coding style

- C++20, JUCE style. Four spaces, no tabs. Braces on the next line for
  functions/classes.
- Namespace `namberry` for project code. No `using namespace`.
- `PascalCase` classes; `camelCase` methods/variables; members end with `_`;
  compile-time constants start with `k`.
- Prefer `juce::jlimit`, `juce::jmax`, `juce::approximatelyEqual`,
  `std::array`, `std::unique_ptr`, RAII.
- Use `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR` for owning UI components.
- Match JUCE spelling (`juce::FontOptions`, `juce::Colour`).
- Do not add a formatter config or reformat unrelated files.
- Comments should explain intent/invariants/real-time constraints, not narrate
  obvious code.

Known baseline warnings are acceptable; do not add new ones:

- hidden `AudioProcessor::processBlock(double...)`,
- `RackUnit` missing in `SectionPanel::titleHeight` switch,
- float `==`/`!=` in `SectionPanel::timerCallback`,
- sign-conversion in `tabPanels_.push_back`.

---

## Changing a DSP module

1. Read the existing module, its header, the chain wiring, the relevant tests
   and the docs.
2. Keep buffers allocated in `prepare()`. Handle sample-rate changes there and
   clamp frequencies below Nyquist.
3. Clear state in `reset()` when bypass should discard a tail.
4. Smooth gain/mode changes. Never hard-switch audible parameters.
5. Read parameters from cached raw atomics. Do not call
   `getParameter()->getValue()` or build parameter-ID strings on audio.
6. Ensure output is finite and bounded at extremes.
7. Add/update a deterministic offline test.
8. Update [DSP modules](dsp-modules.md), [Signal chain](signal-chain.md) if the
   order changed, and [User guide](user-guide.md) if controls changed.

### Common traps

- **NAMs are mono and stateful.** Sum to mono, run one model, copy out.
- **Pitch stage must stay centred.** Sum input channels to mono for one stateful
  shifter, copy the shifted result to all outputs, and mono-sum/delay the dry
  path while shifting.
- **Latency belongs on the message thread.** Store a pending value and
  `triggerAsyncUpdate()`.
- **Bypass must be exact where tests require it.** No hidden gain or tail.
- **Delay mode switches must clear state.** Old feedback must not reappear.
- **IR Blend must stay unity-sum.** One loaded IR plays at unity.

---

## Adding a parameter

1. Add it to `createParameterLayout()` with a unique stable ID, sensible range,
   default and unit label.
2. Wire it into `processBlock()` or the relevant module.
3. Add the UI control / APVTS attachment.
4. Add a state migration if it replaces or changes existing state. Increment the
   state version and remove obsolete children.
5. Add or update tests, including a migration test if applicable.
6. Update:
   - [Parameters](parameters.md),
   - [User guide](user-guide.md),
   - [DSP modules](dsp-modules.md) if behavior is non-obvious.
7. Run the migration and UI tests.

### Removing or renaming a parameter

- Increment the state version.
- Migrate old children to the new representation.
- Remove obsolete `PARAM` children so a later save cannot retain two
  representations.
- Add a migration test.

Never reuse an old ID for a different meaning.

---

## Adding a UI control

1. Add the parameter first.
2. Use `SliderAttachment` / `ButtonAttachment` for standard controls.
3. For custom controls, poll raw values on the editor timer and update cached
   state; host automation must move the visual.
4. Wrap custom mouse/keyboard parameter writes with
   `beginChangeGesture()` / `endChangeGesture()`.
5. Give test-relevant components a stable `setName()`.
6. If panel geometry changes, update `tests/ui_snapshot.cpp` coordinates.
7. Run the snapshot under Xvfb and inspect the PNGs.
8. Update [UI](ui.md) and the [user guide](user-guide.md).

### SVG rule

Embedded SVGs must be path-only. Do not use `<text>`; a missing system font can
crash JUCE's SVG parser. Convert lettering to paths or use an embedded TTF.

### Performance mode

Any new animation, spectrum or decorative timer must stop when the
`reducedMotion` (“Performance”) parameter is on.

---

## Adding a feature

A feature normally flows through five layers:

```
DSP module -> parameters -> chain wiring -> editor -> state/test -> docs
```

Checklist:

- [ ] Read the module, chain, UI tab, tests and docs.
- [ ] Write or update a plan if the feature is substantial.
- [ ] Implement DSP first.
- [ ] Add parameters and caching.
- [ ] Wire the chain and group bypass.
- [ ] Register sources in `CMakeLists.txt`.
- [ ] Add the processor member, `prepare()`/`reset()`.
- [ ] Add a migration + migration test if state changed.
- [ ] Add/update offline tests.
- [ ] Add the UI and update the snapshot test.
- [ ] Build Standalone, VST3 and test tools.
- [ ] Run the smoke test, relevant modes and the UI snapshot.
- [ ] Update `README.md` only if the quick start changed; update `docs/`
      for all behavior.
- [ ] Report what changed, what passed and remaining risks. Do not commit.

The agent-oriented version is
[skills/feature-implementation.md](../skills/feature-implementation.md).

---

## Build commands used during development

```bash
# Fast loop: standalone + tests in the configured tree
cmake --build build-standalone --target \
  NAMBerry_Standalone NAMBerryOfflineTest NAMBerryUiSnapshot -j"$(nproc)"

# Release artifacts
./build.sh
```

Run tests from the tree you built. See [Testing](testing.md) for the full mode
list.

---

## Debugging

### Audio problems

- Reproduce with the offline test before launching the app.
- Check bypasses first: the tab group bypass, the individual pedal, and the
  stage's own bypass.
- Confirm a model/IR is actually loaded.
- Test at 44.1, 48 and 96 kHz and with odd block sizes.
- Look for denormals and unbounded feedback; both show up as non-finite output.

### Crash or assert in the editor

- Run the headless snapshot tool; it often reproduces layout/paint issues.
- Check for a missing typeface from an SVG `<text>` element.
- Check for a null child component after a tab rebuild.

### State/migration problems

- Load a saved state fixture and inspect the `PARAM` children.
- Verify migrations run in the expected order and remove old children.
- Use a scratch settings file:

  ```bash
  NAMBERRY_SETTINGS_FILE=/tmp/opencode/namberry-test.settings ./NAMBerry
  ```

### Build problems

See [Installation → Troubleshooting](installation.md#troubleshooting), then
[skills/build-environment.md](../skills/build-environment.md).

---

## Documentation ownership

| File | Owns |
|---|---|
| `README.md` | Short project overview, quick start, links |
| `docs/installation.md` | Download, build, install, troubleshooting |
| `docs/user-guide.md` | User-facing controls and workflow |
| `docs/signal-chain.md` | Processing order, tabs, bypass, routing invariants |
| `docs/architecture.md` | Source map, threads, lifetime, module conventions |
| `docs/dsp-modules.md` | Per-module DSP behavior |
| `docs/parameters.md` | IDs, ranges, defaults, state versions, settings keys |
| `docs/ui.md` | Editor layout, interaction, stable names, asset rules |
| `docs/testing.md` | Test modes, snapshots, CI matrix |
| `docs/build-and-release.md` | CI, releases, packaging, platform notes |
| `docs/development.md` | This file: workflow and checklists |
| `docs/licensing.md` | Licence and third-party terms |
| `docs/plans/` | Historical design records; not implementation guides |
| `skills/` | Task-focused agent playbooks |

If behavior changes, update the user-facing document **and** the developer
reference in the same change.

---

## Before reporting done

```bash
git diff --check
git diff
```

Confirm:

- the build succeeded,
- the smoke test and relevant modes passed,
- the UI snapshot passed if the editor changed,
- docs are updated,
- no unrelated files changed,
- nothing was committed.
