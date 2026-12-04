---
name: signal-chain
description: Work on NAMBerry processing order, tab/group bypass, dry-path invariants and latency. Use when moving a stage, adding a stage to the chain, or fixing routing/bypass behavior.
---

# Signal chain work

Canonical reference: [`docs/signal-chain.md`](../docs/signal-chain.md). Read it
before changing `processBlock()`.

## Where the chain lives

`src/PluginProcessor.cpp` → `NAMBerryProcessor::processBlock()`.
The comment block at the top names the order. Keep it in sync.

## The order

```
Input Gain
Tuner (detect)
Impersonator
Pitch
Noise Gate
Acoustic Sim
Wah / Auto-Wah / Envelope Filter
Feedbacker
Phaser
Compressor
NAM Pedal
Pre-Amp EQ
Clean Boost
NAM Amp
Post-Amp EQ
Spectrum tap (analysis)
IR Loader
Post FX
Reverb IR
Room
Master
```

## Group bypass rules

| Group | Parameter | Gates |
|---|---|---|
| Pre FX | `preFxBypass` | Impersonator, Pitch, Gate, Acoustic Sim |
| Envelope/Phase | `envelopePhaseBypass` | Wah, Auto-Wah, Envelope Filter, Feedbacker, Phaser |
| Boost | `boostTabBypass` | Compressor, NAM Pedal, Pre-EQ, Clean Boost |
| Post FX | `postFxBypass` | PostEffects and Reverb IR |

Key points:

- `preFxBypass` does **not** gate Envelope/Phase or Boost.
- Group bypass must not modify child bypass parameters. The UI right-click model
  depends on preserving them.
- Amp, IR and Post EQ have their own bypass only.
- Room has no bypass; amount 0 is passthrough.

## Moving or inserting a stage

1. Confirm the new position against the docs and the existing tests.
2. Move the `processBlock()` call, not just the member order.
3. Update the group bypass expression at the new location.
4. Check whether the stage depends on a signal property:
   - pitch detection wants clean input → before pitch,
   - envelope/wah wants a stable level → after compression,
   - IR/post FX want the amp/cab signal → after the NAM amp,
   - room wants the final musical signal → after reverb,
   - master trim is always last.
5. Check latency interactions. Pitch compensation is local to the pitch stage.
   Moving it around does not move the compensation.
6. Check the spectrum tap: it intentionally captures post-EQ, pre-IR.
7. Update `docs/signal-chain.md` and the comment in `processBlock()`.

## Invariants you must not break

- NAM models are mono and stateful: sum to mono, one instance, copy out.
- Dry path is centred while pitch is active; bypass/0/0 % passes dry
  immediately.
- Pitch latency is applied on the message thread only.
- Acoustic Sim auto-off flips six bypass parameters on the message thread and
  restores only what it changed.
- IR Blend is unity-sum.
- Reverb IR dry gain is `1 − max(Mix L, Mix R)`.
- Master applies `masterOutput + 6 dB`.
- Stereo in / stereo out only.
- Feedbacker `BYP` disables automatic sustain only. It must never reset the
  loop, pitch tracker or HOLD state and must never mute the HOLD path. HOLD is
  Sensitivity-gated at the start; once latched it opens instantly.

## Verification

Run the modes that cover the affected section:

```bash
TEST=./build-standalone/NAMBerryOfflineTest_artefacts/Release/NAMBerryOfflineTest

"$TEST"                 # smoke
"$TEST" --dry-center
"$TEST" --ir-level
"$TEST" --reverb-ir
"$TEST" --room
"$TEST" --tab-bypass
"$TEST" --acoustic-auto-off
"$TEST" --feedbacker
"$TEST" --pitch
```

Add a new mode if the routing change is not covered.

## Red flags

- A stage processes while its group is bypassed.
- A group bypass writes child parameters.
- The master trim is applied before Room or Reverb IR.
- The tuner runs after pitch.
- The spectrum tap moves after the IR.
- A new stage allocates in `processBlock()`.
- A new stage ignores the group bypass.
- A feedbacker bypass resets the loop, tracker or HOLD state.
- A feedbacker bypass mutes the HOLD path.
- The feedbacker auto-engages from silence (before a real note).
- The feedbacker HOLD starts with no note above the Sensitivity threshold.

## Related

- [Audio real-time safety](audio-realtime-safety.md)
- [Feature implementation](feature-implementation.md)
- [Testing](testing.md)
