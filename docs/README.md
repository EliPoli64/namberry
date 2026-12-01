# NAMBerry documentation

This folder is the reference documentation for NAMBerry. The root
[`README.md`](../README.md) is intentionally short: it tells you what NAMBerry
is and how to get it running. Everything else lives here.

New here? Read in this order:

1. [Installation](installation.md) — get a binary or build from source.
2. [User guide](user-guide.md) — load models and play.
3. [Signal chain](signal-chain.md) — understand what processes the guitar.

## Design goals

NAM captures sound excellent, but the surrounding workflow is usually
fragmented: one plugin for the amp, another for the pedal, another for IRs,
separate gate/compressor/EQ plugins, separate modulation/delay/reverb plugins,
manual file browsing for every model, and no simple capo/drop-tune stage.

NAMBerry packages all of that into one plugin:

- two NAM captures — one amp, one pedal/preamp,
- two IRs with one unity-summing Blend knob and per-slot polarity,
- a pickup shaper, pitch stage, gate, acoustic sim, wah/envelope pedals,
  feedbacker and compressor before the amp,
- a 3-band pre-EQ, clean boost and 8-band graphical post-EQ around the amp,
- chorus, flanger, delay, reverb, a two-slot convolution reverb IR pedal and a
  short Room ambience after the cabinet,
- fast file browsing, persistent choices, presets and MIDI learn,
- a hardware-inspired editor that follows the signal flow.

The pedal is a second NAM model, not a generic waveshaper. NAM models are mono
and stateful, so they are summed once and copied to both output channels; the
dry path stays centred.

## Guides

| Document | Audience | Contents |
|---|---|---|
| [Installation](installation.md) | Users, builders | Download, dependencies, Linux/macOS/Windows build, install VST3, first run, troubleshooting |
| [User guide](user-guide.md) | Users | Every control and workflow: loaders, tuner, all pedals, MIDI, presets, settings |
| [Signal chain](signal-chain.md) | Users, developers | Exact processing order, tabs, bypass rules, latency and dry-path invariants |
| [UI](ui.md) | Users, developers | Editor layout, hardware visual language, Post EQ/MIDI interaction, UI conventions |
| [Parameters](parameters.md) | Users, developers | Parameter IDs, ranges, defaults, state layout, migration history |
| [Testing](testing.md) | Developers | Offline DSP test modes, UI snapshots, pitch-engine selection, CI matrix |
| [Build and release](build-and-release.md) | Maintainers | CI workflow, release tagging, packaging, platform/static-linking notes |

## Developer references

| Document | Contents |
|---|---|
| [Architecture](architecture.md) | Source map, processor/editor structure, threads, lifetime, real-time rules, adding a module |
| [DSP modules](dsp-modules.md) | Implementation details for every signal-chain stage |
| [Development](development.md) | Coding style, feature/parameter checklists, debugging, known warnings |
| [Licensing](licensing.md) | Project licence, third-party terms, redistribution checklist |

## Historical plans

These records explain how the design evolved. They are **not** implementation
guides; use the documents above for current behavior.

| Document | Status |
|---|---|
| [Product / implementation plan](plans/product-spec.md) | Original product and DSP plan, now largely implemented |
| [Qt/QML UI exploration](plans/qt-qml-ui-exploration.md) | Historical; the shipped editor is JUCE-native |
| [Modulation FX plan](plans/fx-spec.md) | Original chorus/flanger/phaser parameter plan |

## Agent skills

The [`skills/`](../skills/README.md) folder contains task-focused playbooks for
AI coding agents: bug hunting, feature implementation, signal-chain work,
real-time safety, state migrations, UI work, testing, and builds.

## Conventions

- Documents use relative links so they work in the repository and in a release
  archive.
- Code paths are written relative to the repository root.
- Parameter IDs are stable API. Never invent or rename one in a document without
  changing `createParameterLayout()` and adding a state migration.
- If behavior changes, update the user-facing document **and** the developer
  reference in the same change.
