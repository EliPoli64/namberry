# Parameters and state

Parameter IDs are **stable API**. DAW sessions, automation lanes and presets
refer to them by string. Treat a rename or removal as a breaking state change
that requires an incremented state version and a migration.

- Layout: `createParameterLayout()` in `src/PluginProcessor.cpp`
- Writes in the audio path: cached raw atomics, e.g.
  `apvts_.getRawParameterValue("id")->load()`
- State: `getStateInformation()` / `setStateInformation()` in the same file

For user-facing descriptions, see the [user guide](user-guide.md).

---

## Global

| ID | Type | Range | Default | Notes |
|---|---|---|---|---|
| `inputGain` | float | −24…+24 dB | 0 | First stage, before the tuner |
| `masterOutput` | float | −60…+6 dB | 0 | Applied with a fixed +6 dB trim |
| `tuningReference` | float | 400…480 Hz | 440 | Tuner display only |
| `reducedMotion` | bool | — | off | “Performance” mode; historic ID |

## Section bypasses

| ID | Default | Gates |
|---|---|---|
| `preFxBypass` | off | Impersonator, Pitch, Gate, Acoustic Sim |
| `envelopePhaseBypass` | off | Wah, Auto-Wah, Envelope Filter, Feedbacker, Phaser |
| `boostTabBypass` | off | Compressor, NAM Pedal, Pre-EQ, Clean Boost |
| `postFxBypass` | off | PostEffects and Reverb IR |

`ampBypass`, `irBypass`, `postEqBypass` are the per-tab bypasses for the
remaining sections.

---

## Impersonator

| ID | Type | Range | Default |
|---|---|---|---|
| `impersonatorToNeck` | bool | — | on (Bridge → Neck) |
| `impersonatorLevel` | float | −12…+12 dB | 0 |
| `impersonatorBypass` | bool | — | on (bypassed) |

## Pitch

| ID | Type | Range | Default |
|---|---|---|---|
| `capoFret` | int | −12…+12 | 0 |
| `capoTone` | float | 0…100 % | 100 |
| `capoMix` | float | 0…100 % | 100 |
| `capoQuality` | bool | — | off (Low Latency) |
| `capoBypass` | bool | — | off (active) |

`capoQuality` selects the engine: off uses the ~29 ms transient-aware,
correlation-matched splice engine; on uses the phase-vocoder Quality engine
(Rubber Band when available, Stretch otherwise). `capoTone` is formant matching
for the Quality engine only; the splice engine ignores it. Latency is reported
to the host only while pitch shifting is active.

## Noise gate

| ID | Type | Range | Default |
|---|---|---|---|
| `gateThreshold` | float | −100…0 dB | −60 |
| `gateAttack` | float | 0.1…1000 ms | 1 |
| `gateRelease` | float | 0.1…2000 ms | 20 |
| `gateBypass` | bool | — | off (active) |

## Compressor

| ID | Type | Range | Default |
|---|---|---|---|
| `compThreshold` | float | −60…0 dB | −24 |
| `compRatio` | float | 1…20 | 8 |
| `compAttack` | float | 0.1…1000 ms | 5 |
| `compRelease` | float | 0.1…1000 ms | 120 |
| `compMakeup` | float | −60…+60 dB | 0 |
| `compTight` | bool | — | off |
| `compBypass` | bool | — | off (active) |

## Acoustic Sim

| ID | Type | Range | Default |
|---|---|---|---|
| `acousticSimMode` | choice | Standard / Jumbo / Enhanced / Piezo | Standard |
| `acousticSimTop` | float | 0…100 % | 60 |
| `acousticSimBody` | float | 0…100 % | 65 |
| `acousticSimPiezo` | float | 0…100 % | 20 |
| `acousticSimLevel` | float | −12…+12 dB | 0 |
| `acousticSimBypass` | bool | — | on (bypassed) |

## NAM pedal / preamp

| ID | Type | Range | Default |
|---|---|---|---|
| `pedalGain` | float | −12…+12 dB | 0 |
| `pedalOutput` | float | −12…+12 dB | 0 |
| `pedalBass` | float | −12…+12 dB | 0 |
| `pedalMid` | float | −12…+12 dB | 0 |
| `pedalTreble` | float | −12…+12 dB | 0 |
| `pedalBypass` | bool | — | on (bypassed) |

## Pre-Amp EQ

| ID | Type | Range | Default |
|---|---|---|---|
| `preEqBypass` | bool | — | off (active) |
| `preEqVolume` | float | −12…+12 dB | 0 | legacy, not shown in UI |
| `preEqFreq0` | float | 20…200 Hz | 200 | low shelf |
| `preEqGain0` | float | −24…+24 dB | 0 |
| `preEqQ0` | float | 0.1…10 | 1 |
| `preEqFreq1` | float | 200…4000 Hz | 1000 | mid peak |
| `preEqGain1` | float | −24…+24 dB | 0 |
| `preEqQ1` | float | 0.1…10 | 1 |
| `preEqFreq2` | float | 4000…20000 Hz | 4000 | high shelf |
| `preEqGain2` | float | −24…+24 dB | 0 |
| `preEqQ2` | float | 0.1…10 | 1 |

## Post-Amp EQ

For each band `N` = `0`…`7`:

| ID pattern | Type | Range | Default |
|---|---|---|---|
| `postEqBandNFreq` | float | 20…20000 Hz | see below |
| `postEqBandNGain` | float | −24…+24 dB | 0 |
| `postEqBandNQ` | float | 0.1…10 | see below |
| `postEqBandNType` | choice | 0 Low Pass, 1 High Pass, 2 Band | see below |
| `postEqBandNOn` | bool | — | on |

| Band | Frequency | Q | Type |
|---|---|---|---|
| 0 | 63 Hz | 0.707 | Low Pass (low shelf) |
| 1 | 125 Hz | 1.0 | Band |
| 2 | 250 Hz | 1.0 | Band |
| 3 | 500 Hz | 1.0 | Band |
| 4 | 1000 Hz | 1.0 | Band |
| 5 | 2000 Hz | 1.0 | Band |
| 6 | 4000 Hz | 1.0 | Band |
| 7 | 8000 Hz | 0.707 | High Pass (high shelf) |

`postEqBandNOn` enables a band. Turning a band off keeps its frequency, gain, Q
and type intact but removes it from both the audio path and the response curve.
The editor toggles it by double-clicking the node, which stays at its current
vertical position. Version 21 adds these parameters; older sessions start with
every band enabled.

Global Post EQ parameters:

| ID | Type | Range | Default |
|---|---|---|---|
| `postEqBypass` | bool | — | off (active) |
| `postEqHpfOn` | bool | — | off |
| `postEqHpfFreq` | float | 20…2000 Hz | 20 |
| `postEqHpfQ` | float | 0.1…10 | 0.707 |
| `postEqHpfSlope` | choice | 0 12, 1 24, 2 48 dB/oct | 1 (24) |
| `postEqLpfOn` | bool | — | off |
| `postEqLpfFreq` | float | 2000…20000 Hz | 20000 |
| `postEqLpfQ` | float | 0.1…10 | 0.707 |
| `postEqLpfSlope` | choice | 0 12, 1 24, 2 48 dB/oct | 1 (24) |

The HPF and LPF start disabled. Enabling one applies the cutoff at the handle
line; the slope choice cascades one to four biquad sections (12/24/48 dB/oct).
Double-clicking a filter handle toggles it without moving the cutoff. Disabled
filters are excluded from both the response curve and the audio. Version 22
added the switches and slope; older sessions keep the old 20 Hz / 20 kHz
settings with both filters off.

## NAM amp

| ID | Type | Range | Default |
|---|---|---|---|
| `ampGain` | float | −12…+12 dB | 0 |
| `ampBass` | float | −12…+12 dB | 0 |
| `ampMid` | float | −12…+12 dB | 0 |
| `ampTreble` | float | −12…+12 dB | 0 |
| `ampPresence` | float | 0…1 | 0.5 |
| `ampDepth` | float | 0…1 | 0.5 |
| `ampOutput` | float | −12…+12 dB | 0 |
| `ampBypass` | bool | — | off (active) |

## IR loader

| ID | Type | Range | Default |
|---|---|---|---|
| `irBlend` | float | 0…1 (shown 0–100 %) | 0 |
| `irInvert0` | bool | — | off |
| `irInvert1` | bool | — | off |
| `irBypass` | bool | — | off (active) |

## Clean boost

| ID | Type | Range | Default |
|---|---|---|---|
| `boostLevel` | float | −12…+12 dB | 0 |
| `boostBypass` | bool | — | off (active) |

## Wah / Auto-Wah / Envelope Filter

| ID | Type | Range | Default |
|---|---|---|---|
| `wahPosition` | float | 0…100 % | 50 |
| `wahQ` | float | 0.5…10 | 2.5 |
| `wahMix` | float | 0…100 % | 100 |
| `wahBypass` | bool | — | on (bypassed) |
| `autoWahRate` | float | 0.05…8 Hz | 0.5 |
| `autoWahDepth` | float | 0…100 % | 70 |
| `autoWahFreq` | float | 100…2000 Hz | 700 |
| `autoWahQ` | float | 0.5…10 | 2.5 |
| `autoWahMix` | float | 0…100 % | 100 |
| `autoWahWave` | bool | — | off (sine) |
| `autoWahBypass` | bool | — | on (bypassed) |
| `envFilterSensitivity` | float | 0…100 % | 50 |
| `envFilterDepth` | float | 0…100 % | 70 |
| `envFilterFreq` | float | 100…1000 Hz | 300 |
| `envFilterQ` | float | 0.5…10 | 2.5 |
| `envFilterAttack` | float | 1…100 ms | 5 |
| `envFilterRelease` | float | 20…1000 ms | 250 |
| `envFilterMode` | bool | — | on (up) |
| `envFilterMix` | float | 0…100 % | 100 |
| `envFilterBypass` | bool | — | on (bypassed) |

`envFilterSensitivity` drives the input envelope into the cutoff excursion. The
top of the range is boosted: 100 % reaches roughly 4× the old envelope gain, so
quiet playing can still sweep the filter fully open.

## Feedbacker

Automatic sustain when you stop playing, plus a momentary instant-hold override.

| ID | Type | Range | Default |
|---|---|---|---|
| `feedbackerSensitivity` | float | 0…100 % | 50 |
| `feedbackerSustain` | float | 1.0…1.5 | 1.15 |
| `feedbackerDuck` | float | 0…1 | 0.35 |
| `feedbackerHold` | float | 0…500 ms | 120 |
| `feedbackerBloom` | float | 0…3000 ms | 900 |
| `feedbackerResponse` | float | 0…100 % | 50 |
| `feedbackerDrive` | float | 1…12 | 4 |
| `feedbackerTone` | float | 500…10000 Hz | 3000 |
| `feedbackerMix` | float | 0…100 % | 60 |
| `feedbackerHoldNote` | bool | — | off |
| `feedbackerBypass` | bool | — | on (bypassed) |

`feedbackerBypass` disables automatic sustain only. When it is false (active),
the pedal is bypassed while the playing detector says you are playing and blooms
when the detector releases. When it is true, automatic sustain is off; the HOLD
button still works.
`feedbackerHoldNote` is the momentary HOLD switch. It is sensitivity-gated at
the start: while a note is present (or the loop is already running) it latches
the circuit and opens instantly to `feedbackerSustain`, even if you keep
playing. Releasing a latched HOLD stops the sustain.
`feedbackerSustain` is the engaged loop gain (>1 self-sustains).
`feedbackerDuck` is the resting loop gain while the pedal is auto-bypassed.
`feedbackerBloom` is the loop-gain rise time. At 0 ms the gain jumps straight
to the target with no ramp; higher values ease it in.
`feedbackerSensitivity` raises or lowers the envelope thresholds used by
automatic engage, the HOLD start gate and the pitch tracker. It does not scale
the already-latched hold bloom.
`feedbackerResponse` is a macro speed control for the automatic path. It scales
the detector hold, the loop-gain bloom and the automatic wet fade together:
50 % leaves the historical timing unchanged, higher values make the pedal snap
on almost instantly, and lower values stretch the engage into a slow swell. The
`feedbackerHold` and `feedbackerBloom` values remain the base times that
`feedbackerResponse` scales.

## Phaser

Four-stage Phase 90-style all-pass phaser. No feedback and no stage selector.

| ID | Type | Range | Default |
|---|---|---|---|
| `phaserRate` | float | 0.05…8 Hz | 0.8 |
| `phaserDepth` | float | 0…100 % | 100 |
| `phaserMix` | float | 0…100 % | 50 |
| `phaserBypass` | bool | — | on (bypassed) |

`phaserMix` is a clash-driven add rather than a plain crossfade. The dry signal
stays at unity in the numerator; the all-pass signal is added with a gain of
`Mix × clash`, where `clash` rises from 0 (in phase) to 1 (180° clash) from a
smoothed dry/wet correlation. The sum is level-compensated by
`1 / (1 + Mix × clash)`. At 100 % the anti-phase point nulls fully, and the
in-phase regions stay at the dry level instead of becoming a bare all-pass
signal. The parameter ID, range and default are unchanged.
`phaserFeedback` and `phaserStages` were removed in state version 17.

## Chorus

| ID | Type | Range | Default |
|---|---|---|---|
| `chorusRate` | float | 0.1…5 Hz | 0.8 |
| `chorusDepth` | float | 0…100 % | 20 |
| `chorusFeedback` | float | 0…70 % | 15 |
| `chorusDelay` | float | 5…30 ms | 15 |
| `chorusMix` | float | 0…100 % | 50 |
| `chorusStereo` | bool | — | on |
| `chorusBypass` | bool | — | on (bypassed) |

## Flanger

| ID | Type | Range | Default |
|---|---|---|---|
| `flangerRate` | float | 0.05…10 Hz | 0.4 |
| `flangerDepth` | float | 0…100 % | 60 |
| `flangerManual` | float | 0.5…10 ms | 2 |
| `flangerFeedback` | float | −95…+95 % | 40 |
| `flangerMix` | float | 0…50 % | 50 |
| `flangerBypass` | bool | — | on (bypassed) |

## Delay

| ID | Type | Range | Default |
|---|---|---|---|
| `delayMix` | float | 0…1 | 0.25 |
| `delayTimeMs` | float | 10…2000 ms | 200 |
| `delayFeedback` | float | 0…10 | 4 |
| `delayTone` | float | −100…+100 % | 0 |
| `delayFuzz` | float | 0…100 % | 0 |
| `delayPingPong` | bool | — | on |
| `delayBypass` | bool | — | on (bypassed) |

## Reverb

| ID | Type | Range | Default |
|---|---|---|---|
| `reverbMix` | float | 0…1 | 0.2 |
| `reverbDecay` | float | 0…1 | 0.5 |
| `reverbWidth` | float | 0…1 | 0.7 |
| `reverbTone` | float | −100…+100 % | 0 |
| `reverbShimmer` | bool | — | off |
| `reverbBypass` | bool | — | on (bypassed) |

## Reverb IR

| ID | Type | Range | Default |
|---|---|---|---|
| `reverbIrLeftMix` | float | 0…1 (shown %) | 0.25 |
| `reverbIrRightMix` | float | 0…1 (shown %) | 0.25 |
| `reverbIrLeftCutoff` | float | 0.05…3 s | 3 |
| `reverbIrRightCutoff` | float | 0.05…3 s | 3 |
| `reverbIrLevel` | float | −24…+12 dB | 0 |
| `reverbIrLeftInvert` | bool | — | off |
| `reverbIrRightInvert` | bool | — | off |
| `reverbIrBypass` | bool | — | on (bypassed) |

## Room

| ID | Type | Range | Default |
|---|---|---|---|
| `roomAmount` | float | 0…100 % | 0 |

---

## State versions

`getStateInformation()` writes an `fxVersion` property.
`setStateInformation()` runs migrations in order from the stored version.

```cpp
constexpr int kPostFxStateVersion = 3;
constexpr int kIrStateVersion = 4;
constexpr int kPostEqStateVersion = 6;
constexpr int kReverbIrLevelStateVersion = 12;
constexpr int kChorusStereoStateVersion = 13;
constexpr int kDelayToneStateVersion = 14;
constexpr int kWahBoostStateVersion = 15;
constexpr int kTabBypassStateVersion = 16;
constexpr int kPhase90StateVersion = 17;
constexpr int kFeedbackerStateVersion = 18;
constexpr int kReverbToneStateVersion = 19;
constexpr int kFeedbackerResponseStateVersion = 20;
constexpr int kPostEqBandEnableStateVersion = 21;
constexpr int kPostEqPassFilterStateVersion = 22;
constexpr int kReverbShimmerStateVersion = 23;
constexpr int kFxStateVersion = kReverbShimmerStateVersion;
```

### Migration history

| Version | Change |
|---|---|
| 3 | Narrowed the chorus/flanger mix controls from 0–100 to 0–50 and rescaled values |
| 4 | Replaced the four-slot IR mixer (`irMix*`, `irPan*`, `irPhase*`) with `irBlend` |
| 5 | Replaced the three-band post-EQ with the eight-band layout |
| 6 | Added per-band post-EQ curve types, seeded with legacy shapes |
| 7 | Replaced the short FDN room with a mid/side stereo imager |
| 8 | Brought back a single `roomAmount`; removed `imageWidth`, `imageMix`, `roomSize`, `roomBlend`, `roomBypass`; added `delayPingPong` on by default |
| 9 | Added `reverbIrBypass` (on) and a single `reverbIrMix` (0.25) |
| 10 | Split `reverbIrMix` into `reverbIrLeftMix` / `reverbIrRightMix` |
| 11 | Added per-slot `reverbIrLeftCutoff` / `reverbIrRightCutoff`, default 3 s |
| 12 | Replaced the pedal's global-Master link with local `reverbIrLevel` (0 dB) |
| 13 | Added `chorusStereo` (on by default) |
| 14 | Added `delayTone` and `delayFuzz` (both 0) |
| 15 | Added wah/auto-wah/envelope filter, clean boost, and IR polarity parameters |
| 16 | Added `envelopePhaseBypass` and `boostTabBypass` (both active by default) |
| 17 | Replaced the selectable-stage/feedback phaser with a fixed four-stage Phase 90 model; removed `phaserFeedback` and `phaserStages` |
| 18 | Added the Feedbacker (bypassed by default), its envelope/sustain controls, and the momentary HOLD switch |
| 19 | Added `reverbTone` (−100…+100 %, default 0) and moved the algorithmic reverb to a wet-only tone-shaped path |
| 20 | Added the Feedbacker Response macro (50 %) |
| 21 | Added per-band Post EQ enable switches (on) |
| 22 | Added Post EQ HPF/LPF enable switches (off) and slope controls |
| 23 | Added `reverbShimmer` (off), preserving the existing reverb sound in older sessions |

Rules for a new migration:

1. Increment the state version.
2. Add the new child parameter(s) with a value that preserves the old sound.
3. Remove obsolete children so a later save cannot retain two representations.
4. Run the migrations in order in `setStateInformation()`.
5. Add a migration test following `--post-eq-state`, `--ir-state`,
   `--fx-state` or `--reverb-ir-state`.
6. Update this table and the changelog notes in the user guide if behavior is
   visible.

---

## Non-parameter state

### Per-user settings (`PropertiesFile`)

Stored outside DAW state:

| Key | Meaning |
|---|---|
| `ampModelPath` | Last amp `.nam` |
| `pedalModelPath` | Last pedal `.nam` |
| `irSlot0Path`, `irSlot1Path` | Last cabinet IRs |
| `reverbIrLeftPath`, `reverbIrRightPath` | Last reverb IRs |
| `lastAmpDirectory` | Amp browser folder |
| `lastPedalDirectory` | Pedal browser folder |
| `lastIrDirectory` | Cabinet IR browser folder |
| `lastReverbIrLeftDirectory`, `lastReverbIrRightDirectory` | Reverb IR folders |
| `lastPresetDirectory` | Preset browser folder |
| `midiMappings` | `cc:parameterId;...` mapping table |

Legacy `lastNamDirectory` and `reverbIrPath` are read as fallbacks. Do not add
model/IR paths or MIDI mappings to DAW state or presets.

### Presets

`.namberrypreset` XML with:

- root `NAMBERRYPRESET`, version `1`,
- `PARAMETERS` child: the full APVTS state,
- `FILES` child: amp, pedal, both cabinet IRs and both reverb IR paths.

A v9 preset with a single `reverbIr` path loads it into the left slot. Missing
files warn but do not discard the parameter state.

### Settings file location

- Linux: `~/.config/NAMBerry/NAMBerry.settings`
- macOS/Windows: `NAMBerry/NAMBerry.settings` under the standard
  application-data directory

Tests that construct `NAMBerryProcessor` must set `NAMBERRY_SETTINGS_FILE` to a
scratch path so they cannot clobber real user settings.
