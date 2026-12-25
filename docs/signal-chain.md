# Signal chain

This document is the authoritative description of NAMBerry's audio path and the
rules around it. The implementation lives in
`src/PluginProcessor.cpp` → `NAMBerryProcessor::processBlock()`.

## Order

```
Input (stereo)
  │
  ├─ Input Gain                 inputGain              −24…+24 dB, default 0
  ├─ Tuner                      detection only          no audio change
  ├─ Impersonator               pickup shaper           preFxBypass gated
  ├─ Pitch                      capo / drop tune        preFxBypass gated
  ├─ Noise Gate                 gate                    preFxBypass gated
  ├─ Acoustic Sim               modal body model        preFxBypass gated
  ├─ Wah                        manual/MIDI lowpass     envelopePhaseBypass gated
  ├─ Auto-Wah                   LFO lowpass             envelopePhaseBypass gated
  ├─ Envelope Filter            dynamics lowpass        envelopePhaseBypass gated
  ├─ Feedbacker                 momentary hold loop    envelopePhaseBypass gated
  ├─ Phaser                     four-stage all-pass    envelopePhaseBypass gated
  ├─ Compressor                 dynamics                boostTabBypass gated
  ├─ NAM Pedal / Preamp         second NAM model        boostTabBypass gated
  ├─ Pre-Amp EQ                 3-band EQ               boostTabBypass gated
  ├─ Clean Boost                transparent gain        boostTabBypass gated
  ├─ NAM Amp                    first NAM model         own bypass
  ├─ Pre-EQ spectrum tap        analysis only           skipped in Performance
  ├─ Post-Amp EQ                8-band graphical EQ     own bypass
  ├─ Post-EQ spectrum tap       analysis only           skipped in Performance
  ├─ IR Loader                  2 IRs + Blend           own bypass
  ├─ Post FX                    chorus/flanger/delay/reverb   postFxBypass gated
  ├─ Reverb IR                  2 parallel stereo IRs   postFxBypass gated
  ├─ Room                       short stereo ambience   amount = 0 is bypass
  └─ Master Output              +6 dB fixed trim + saved masterOutput
```

The chain is deliberately ordered so every tone-shaping stage sees a sensible
signal:

- The tuner analyses the clean input before pitch shifting.
- The Impersonator shapes the pickup before pitch and dynamics.
- Pitch runs before the gate, acoustic sim, wah and compressor so every
  downstream stage sees the transposed signal.
- Acoustic Sim runs before the wah and compressor so it shapes the raw pickup.
- Wah and envelope pedals run before the compressor so their sweeps respond to
  the playing dynamics; the compressor then feeds the pedal and pre-EQ a
  consistent level.
- The Feedbacker engages automatically: with `BYP` active it is dry while you
  play and blooms the last note when the Sensitivity detector releases. The
  momentary HOLD switch is a sensitivity-gated instant override: it opens the
  circuit immediately while a note is present, even if you keep playing.
  `BYP` disables only the automatic sustain and never affects HOLD. It runs
  before the phaser so the sustained note is swept by the phaser and the rest
  of the pre-amp chain.
- The compressor lives on the Boost tab and runs before the NAM pedal.
- The pedal and pre-EQ shape the signal before the amp model.
- The IR loader and post FX run after the amp and post-EQ.
- Room runs last so it adds ambience after all musical effects.

## Tabs and bypass

| Tab | Stages | Section bypass |
|---|---|---|
| Pre FX | Impersonator, Pitch, Gate, Acoustic Sim | `preFxBypass` |
| Envelope/Phase | Wah, Auto-Wah, Envelope Filter, Feedbacker, Phaser | `envelopePhaseBypass` |
| Boost | Compressor, NAM Pedal, Pre-Amp EQ, Clean Boost | `boostTabBypass` |
| Amp | NAM Amp | `ampBypass` |
| IR | IR Loader | `irBypass` |
| Post EQ | Post-Amp EQ | `postEqBypass` |
| Post FX | Chorus, Flanger, Delay, Reverb, Reverb IR | `postFxBypass` |

Right-clicking a tab icon toggles that tab's section bypass. The icon dims and
shows a red LED.

Important bypass rules:

- **Pre FX** is a group gate for the first four stages. It does not affect the
  Envelope/Phase or Boost tabs.
- **Envelope/Phase** and **Boost** have their own group bypasses. Gating the
  group does **not** change the individual pedal bypass values inside it. This
  is what lets a user keep a wah, compressor or pedal configured while
  temporarily muting the whole group.
- **Post FX** gates the modulation/delay/reverb block and the separate Reverb IR
  pedal. If `postFxBypass` is on, both are bypassed regardless of their own
  switches.
- **Room** is a global control, not a tab. It has no bypass switch; amount 0 is
  an exact passthrough. Higher amounts add mono-derived, filtered 28 ms / 34 ms
  stereo reflections and clear stale tails when re-enabled.
- Individual pedals keep their own footswitch and are additionally gated by
  their section.

## Invariants

These are load-bearing. Do not “simplify” them without updating tests and this
document.

### NAM models are mono and stateful

Both NAM loaders sum the input channels to mono, run one model instance, apply
the tone stack, then copy the result to every output channel. Running a stateful
model independently per channel produces different distortion and state in L/R.

### The pitch stage stays centred

The shifter sums input channels to mono, runs one stateful engine, and copies the
shifted result to every output channel. The dry path is delayed by the same
amount and mono-summed so the blend stays time-aligned and dead centre.
Bypassed, 0 semitones, or 0 % mix passes the dry signal immediately with no
latency compensation.

### Pitch latency is reported on the message thread

The audio thread only stores a pending latency value and calls
`triggerAsyncUpdate()`. `handleAsyncUpdate()` calls `setLatencySamples()`.
Calling it from `processBlock()` can make a host reconfigure its audio stream
mid-block.

### Acoustic Sim auto-off is message-thread bookkeeping

The audio thread detects the engage edge. `handleAsyncUpdate()` flips the bypass
parameters for:

- `pedalBypass`
- `ampBypass`
- `preEqBypass`
- `postEqBypass`
- `irBypass`
- `boostBypass`

Disengaging restores only stages the sim switched off and the user left alone. A
newly loaded preset is treated as ground truth and clears the bookkeeping.

### IR Blend is unity-sum

With both IRs loaded, gains are `1 − blend` and `blend`. With one loaded, that
IR plays at unity regardless of the knob. With none loaded, the dry signal
passes through. The cabinet level must stay constant across the blend range.

### Reverb IR has no Blend

The two reverb IR slots are parallel wet sends. Each slot has its own Mix. The
shared dry gain is `1 − max(Mix L, Mix R)`, so 100 % on either slot removes the
dry signal and 0 % on both is an exact passthrough.

### Master output has a fixed +6 dB trim

`masterOutput` is the saved user value; the applied gain is
`masterOutput + 6 dB`. Do not “correct” the extra trim — it is part of the
plugin's gain staging and tests.

### Bypass is part of the contract

Several offline tests require exact dry passthrough:

- no IR loaded,
- Reverb IR at 0 % or bypassed,
- Room at 0 %,
- fully bypassed post FX,
- pitch at 0 semitones / 0 % mix / bypassed.

### Stereo only

`isBusesLayoutSupported()` accepts only stereo input and stereo output. Do not
loosen this without updating the NAM mono-sum logic and the tests.

## Latency

| Condition | Reported latency |
|---|---|
| Pitch active | measured engine latency (~29 ms) |
| Pitch bypassed / 0 semitones / 0 % mix | 0 samples |
| NAM model | not separately reported |
| IR convolution | zero-latency mode; not reported |

The standalone app does not apply host-style delay compensation, so active pitch
latency is audible there. DAWs compensate it.

## Where to change the chain

When inserting a stage:

1. Add the module pointer to `src/PluginProcessor.h`.
2. Allocate and `prepare()` it in `prepareToPlay()`; `reset()` it where
   appropriate.
3. Insert the processing call at the correct point in `processBlock()`, reading
   cached raw parameter pointers.
4. Decide which group bypass gates it and apply it explicitly.
5. Add or update the test that proves dry passthrough and normal operation.
6. Update this document, [parameters.md](parameters.md) and the
   [user guide](user-guide.md).

See [architecture.md](architecture.md) for the module conventions and
[development.md](development.md) for the full checklist.
