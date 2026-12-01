---
name: codebase-navigation
description: Find the right NAMBerry file quickly — processor vs editor vs DSP module, parameters, state, tests and docs. Use when starting work in the repository or when a bug could live in several layers.
---

# Codebase navigation

## First question: which layer?

| Symptom or task | Start here |
|---|---|
| No sound, wrong routing, bypass | `src/PluginProcessor.cpp` → `processBlock()` |
| A parameter does nothing | `src/PluginProcessor.cpp` → `createParameterLayout()` and `processBlock()` |
| Knob/UI does not move | `src/PluginEditor.cpp` and `tests/ui_snapshot.cpp` |
| DSP sounds wrong | the module in `src/*.cpp` + `include/namberry/*.h` |
| State/preset/migration | `PluginProcessor.cpp` state functions + `tests/offline_render.cpp` |
| Build/CMake | `CMakeLists.txt`, `CMakePresets.json`, `scripts/` |
| Docs | `README.md`, `docs/`, `AGENTS.md` |

## Map

```
src/PluginProcessor.h/.cpp     orchestration, APVTS, state, presets, files
src/PluginEditor.h/.cpp        all UI, tabs, custom controls
src/<module>.cpp               DSP implementation
include/namberry/<Module>.h    public module interface
tests/offline_render.cpp       DSP/state test modes
tests/ui_snapshot.cpp          headless UI render + interactions
CMakeLists.txt                 source registration and test targets
```

Useful searches:

```bash
# Where is a parameter created or read?
rg -n '"ampGain"' src include

# Where does a module run in the chain?
rg -n 'namModel_->processBlock|irLoader_->processBlock' src/PluginProcessor.cpp

# Where is a UI component named for tests?
rg -n 'setName \(' src/PluginEditor.cpp

# Where is a state migration?
rg -n 'migrate|fxVersion' src/PluginProcessor.cpp
```

Use `rg` (`ripgrep`) when available; it respects `.gitignore` and skips
`JUCE/`, `deps/` and build trees.

## Read order for a change

1. `AGENTS.md` — rules.
2. `docs/signal-chain.md` — where the stage belongs.
3. `docs/architecture.md` — ownership and threads.
4. The module header and `.cpp`.
5. The wiring in `PluginProcessor.cpp`.
6. The UI tab in `PluginEditor.cpp` (if user-facing).
7. Relevant test modes in `tests/offline_render.cpp`.
8. `docs/parameters.md` / `docs/user-guide.md`.

## Do not

- Do not explore `JUCE/` or `deps/` as project code. They are third-party.
- Do not assume `spec.md` / `ui-spec.md` / `fx-spec.md` exist at the root; they
  moved to `docs/plans/` and are historical.
- Do not edit a build tree or the root `NAMberry` binary.
- Do not trust a filename alone: check `CMakeLists.txt` to confirm a source is
  compiled.

## Related

- [Architecture](../docs/architecture.md)
- [Signal chain](../docs/signal-chain.md)
- [Development](../docs/development.md)
