# Agent skills

Task-focused playbooks for AI coding agents working on NAMBerry. Each file is a
short, opinionated workflow with the exact files, commands and traps for one
kind of task.

The binding project rules live in [`AGENTS.md`](../AGENTS.md). If a skill and
`AGENTS.md` disagree, `AGENTS.md` wins — and the skill should be fixed.

## Packs

| Skill | Use when |
|---|---|
| [Codebase navigation](codebase-navigation.md) | You are new to the repo or need to find the right file fast |
| [Bug hunting](bug-hunting.md) | Something is broken, crackling, silent, crashing, or state is wrong |
| [Feature implementation](feature-implementation.md) | Adding a module, parameter, effect, control or workflow |
| [Signal chain](signal-chain.md) | Changing processing order, bypass groups or routing |
| [Audio real-time safety](audio-realtime-safety.md) | Touching `processBlock()`, DSP state, latency or threading |
| [Parameters and state](parameters-state.md) | Adding/removing parameters, migrations, presets, settings |
| [UI development](ui-development.md) | Editing `PluginEditor`, custom controls, snapshots, assets |
| [Testing](testing.md) | Choosing, building or running verification |
| [Build and environment](build-environment.md) | CMake, JUCE/deps, platform, CI failures |

## Global preflight

Before any change:

```bash
git status                 # do not overwrite unrelated work
git diff --check           # catch whitespace errors early
```

Rules that apply to every skill:

- Do not commit unless the user explicitly asks.
- Do not edit `JUCE/` or `deps/`.
- Never break the audio thread: no allocation, locks, file I/O, logging,
  `setLatencySamples()` or message-loop calls in `processBlock()`.
- Do not change parameter IDs or state layout without a migration.
- Build, run the smoke test, run relevant modes, and run the UI snapshot if the
  editor changed.
- Update `docs/` when behavior, parameters, controls or build steps change.
- Scratch files go under `/tmp/opencode`.
- Report what changed, what passed, and remaining risks. Do not commit.

## Suggested reading order

```
AGENTS.md
  -> docs/architecture.md
  -> docs/signal-chain.md
  -> docs/parameters.md
  -> the skill for the task
  -> the files the skill names
```

For a quick repository tour, start with
[docs/architecture.md](../docs/architecture.md#repository-map).
