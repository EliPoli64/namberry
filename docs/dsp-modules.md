# DSP modules

Reference for every signal-chain module: placement, controls, implementation,
and the invariants that make it safe. For the routing overview see
[Signal chain](signal-chain.md); for parameter IDs and ranges see
[Parameters](parameters.md).

---

## NAM model loader

**Files:** `src/nam_model_loader.cpp`, `include/namberry/NamModelLoader.h`

**Used twice:** `namModel_` (amp) and `namPedal_` (pedal/preamp). Both wrap
`NeuralAudio::NeuralModel` and are loaded independently.

**Why mono:** NAM models are mono and stateful. Each loader sums all input
channels to mono, runs one model instance, applies the tone stack, then copies
the result to every output channel. Running one model per channel produces
different state and different distortion in L/R.

**Tone stack:** bass low shelf, mid peak, treble high shelf. The amp additionally
exposes presence (high shelf) and depth (low shelf). Gain and Output trim the
model input/output.

**Controls:** amp — Power, Gain, Bass, Mid, Treble, Presence, Depth, Output;
pedal — bypass, Gain, Bass, Mid, Treble, Volume.

**Rules:**

- Never process a NAM model per channel.
- Loading happens on the message thread. The audio thread only runs the model.
- A missing model or a bypassed stage leaves the dry signal.
- NAM latency is not separately reported.

---

## Impersonator

**Files:** `src/impersonator.cpp`, `include/namberry/Impersonator.h`

**Placement:** after the tuner detector, before the pitch stage.

**Purpose:** approximate the broad tonal shift between bridge and neck pickup
positions using two fixed IIR chains and a short crossfade when the direction
changes.

**Bridge → Neck:** 80 Hz high-pass, +4.5 dB low shelf at 180 Hz, +2 dB peak at
450 Hz, −4 dB peak at 3 kHz, −8 dB high shelf at 4 kHz, 5 kHz low-pass.

**Neck → Bridge:** 130 Hz high-pass, −5 dB peak at 400 Hz, +4 dB peak at 3 kHz,
+3 dB high shelf at 5.5 kHz.

**Controls:** **B → N / N → B** switch, **Level** (−12…+12 dB, default 0 dB),
bypass. Starts bypassed.

**Limits:** an EQ approximation, not a pickup/phase model. There is no automatic
+3 dB makeup.

---

## Pitch stage

**Files:** `src/pitch_shifter.cpp`, `src/digital_capo.cpp`,
`include/namberry/PitchShifter.h`, `include/namberry/DigitalCapo.h`

**Purpose:** one shared −12…+12 semitone stage for capo and drop tune.

**Engines:**

- **Splice** — the only engine: a self-contained time-domain shifter. It sums
  input channels to mono, reads that delay line back at the transposition ratio
  with two heads and crossfades at each wrap, then copies the shifted mono
  result to every output channel so the wet signal stays dead centre. An ~80 ms
  input history feeds a cumulative mean normalized difference (YIN-style) period
  tracker plus an FFT pass that finds
  the distinct partials of a chord. Each splice is chosen in two stages: a
  bounded, normalized waveform cross-correlation search over the crossfade
  window, weighted by tracked-period phase error and by a transient detector so
  recent pick attacks are not smeared; then the best four candidates are
  re-ranked with a whole-period window. The phase term is scaled by tracker
  confidence. The fixed delay window holds a whole input period down to 41 Hz,
  including crossfade drift room at the worst-case ratio, and the crossfade
  shrinks when a whole-period jump would otherwise not fit. A polarity-inverted
  splice is only allowed when no whole-period jump fits. This engine needs no
  external library.
The engine uses fixed-size input/output buffers and a fixed internal chunk
size, so host block-size and sample-rate changes cannot reallocate or corrupt
state.

**Controls:** Semitones (−12…+12), Mix (0–100 %, default 100 %), bypass.

**Latency:** the stage reports the fixed splice delay, roughly 29 ms
(1274/1387/2773 samples at 44.1/48/96 kHz). While active, the dry path is
delayed by the same amount and mono-summed so both paths stay centred. Bypassed,
0 semitones or 0 % mix passes dry immediately and reports 0 samples.

**Formants:** the splice engine is a time-domain resampler, so it has no formant
control. There is no engine switch and no Tone Match parameter.

**Accuracy:** the splice engine combines period/partial tracking with local
waveform matching at each splice. The fixed delay window covers whole periods
down to 41 Hz (E1) plus the crossfade guard; the offline tests include this
floor and measure sub-cent error on steady low tones. Chord tests check shifted
energy per note, while transient weighting favors splice windows that preserve
recent pick attacks. The shifter still processes the mixed waveform as a whole;
it does not independently separate or transpose each chord note, so dense
chords and material below the 41 Hz window floor are its weakest cases.

Three ideas were measured on guitar-like fixtures (inharmonic partials, decaying
envelopes, repeated pick attacks, scored across eight transpositions) and
rejected: blending a whole-period window into the primary score, extending the
crossfade for low notes, and splitting the wet path into two independently
spliced bands. The first hurt an 8-string low E at −12 semitones, the second
broke the steady A5 chord gate, and the third improved chord worst cases but
cost single-note accuracy and gate margin. The whole-period window survives
only as the shortlist re-ranker.

**Rules:**

- Report latency only through the message-thread `AsyncUpdater`, never from
  `processBlock()`.
- Do not run the pitch engine per channel or change its internal buffer sizes
  from the audio thread; keep the mono-summed input and centred output.

---

## Drop tuner

**Files:** `src/drop_tuner.cpp`, `include/namberry/DropTuner.h`

**Purpose:** detection only. It never changes audio and has no bypass.

**Detection:** 80 ms analysis window, decimation, first-peak autocorrelation
with confidence, parabolic interpolation and median smoothing. Reliable down to
~80 Hz.

**Display:** note name and cents, horizontal strobe guide, editable reference
frequency 400–480 Hz (default 440).

**Rules:** reference frequency affects note/cents math only, not transposition.
The tuner runs before the pitch stage so it analyses the clean input.

---

## Noise gate

**Files:** `src/noise_gate.cpp`, `include/namberry/NoiseGate.h`

**Purpose:** linked peak-detector gate with attack and release.

**Controls / defaults:** threshold −100…0 dB (default −60), attack 0.1–1000 ms
(default 1), release 0.1–2000 ms (default 20), bypass (off by default).

**Rule:** both channels open and close together; do not make it a per-channel
gate.

---

## Acoustic simulator

**Files:** `src/acoustic_sim.cpp`, `include/namberry/AcousticSim.h`

**Placement:** after the gate, before the wah and compressor, so it shapes the
raw pickup before dynamics.

**Model:** four fixed modal-EQ curves (Standard, Jumbo, Enhanced, Piezo),
crossfaded by a smoothed weight vector (20 ms on mode switch). Three parallel
sections crossfade with smoothed per-sample gains:

- **Body** — 85 Hz (Q 2.2, +4.5 dB), 180 Hz (Q 1.8, +4 dB), 360 Hz (Q 1.5,
  +3 dB), a −3.5 dB dip at 700 Hz and −2 dB at 2.5 kHz. The envelope briefly
  lifts this section on attack.
- **Top** — −2 dB at 2.4 kHz, +2 dB at 3.5 kHz, +5 dB high shelf at 5.5 kHz,
  +3 dB air at 9 kHz. The envelope opens it on the pick and closes during
  sustain.
- **Piezo** — +4 dB peak at 2.4 kHz and +3 dB high shelf at 4 kHz, with a mild
  `tanh` soft clipper on 2–5 kHz only (drive 1.5, unity-normalised).

A 55–90 Hz high-pass (mode-dependent) conditions the input. A mono fast/slow
envelope pair (1 ms attack, 70 ms fast release, 250 ms slow follow) derives the
attack amount.

**Controls / defaults:** Mode, Top 60 %, Body 65 %, Piezo 20 %, Level ±12 dB,
bypass (starts bypassed).

**Auto-off:** engaging the pedal force-bypasses the NAM Pedal, NAM Amp, Pre-EQ,
Post-EQ, IR Loader and Clean Boost by flipping their bypass parameters.
Disengaging restores only the stages it switched off and the user left alone. A
loaded preset is ground truth. This bookkeeping runs in
`syncAcousticSimChainState()` on the message thread.

**Rules:** all coefficients and envelope state are prepared up front; the audio
thread allocates nothing. A knob at 0 must be bit-transparent.

---

## Compressor

**Files:** `src/compressor.cpp`, `include/namberry/Compressor.h`

**Placement:** Boost tab, after the Envelope/Phase pedals and before the NAM
pedal. `boostTabBypass` gates it along with the pedal, pre-EQ and clean boost.

**Purpose:** feed-forward compressor with optional low-band sidechain.

**Controls / defaults:** threshold −60…0 dB (−24), ratio 1:1–20:1 (8:1), attack
0.1–1000 ms (5), release 0.1–1000 ms (120), makeup −60…+60 dB (0), Tight,
bypass.

**Automatic makeup:** a modest gain derived from threshold and ratio is applied
on top of the user Makeup, so compression is audible without a level drop.

**Tight:** derives the detector from a low-passed sidechain (~80–150 Hz), so
palm mutes and low transients trigger it more strongly.

---

## Wah, auto-wah and envelope filter

**Files:** `src/wah_effects.cpp`, `include/namberry/WahEffects.h`

All three share `WahFilterCore`: one `juce::dsp::StateVariableTPTFilter<float>`
per channel in lowpass mode. Cutoff and wet/dry mix are smoothed; cutoff updates
per sample so LFO and envelope sweeps stay continuous.

### ManualWah

- Position 0–100 % (default 50) maps logarithmically to 80 Hz–4 kHz.
- Q 0.5–10 (default 2.5).
- Mix 0–100 % (default 100).
- Map MIDI CC/expression to Position for a classic wah.

### AutoWah

- Rate 0.05–8 Hz (default 0.5).
- Depth 0–100 % (default 70).
- Freq 100–2000 Hz (default 700).
- Q 0.5–10 (default 2.5).
- Mix 0–100 % (default 100).
- Wave: sine or triangle.

The LFO sweeps ±1.5 octaves around Freq at full depth. Changing the waveform
resets the LFO.

### EnvelopeFilter

- Sensitivity 0–100 % (default 50).
- Depth 0–100 % (default 70).
- Freq 100–1000 Hz (default 300).
- Q 0.5–10 (default 2.5).
- Attack 1–100 ms (default 5).
- Release 20–1000 ms (default 250).
- Mode: up (default) or down.
- Mix 0–100 % (default 100).

A rectified, attack/release-smoothed envelope moves the cutoff around Freq.
Sensitivity uses a linear base plus a strong top-end curve; 100 % reaches about
4× the old envelope gain, so quiet playing drives the filter fully open while
the lower half of the range stays close to the previous response.

**Bypass:** each pedal has its own bypass (all default bypassed). The
`envelopePhaseBypass` group gates all four Envelope/Phase pedals without
changing their individual switches.

---

## Feedbacker

**Files:** `src/feedbacker.cpp`, `include/namberry/Feedbacker.h`

**Placement:** Envelope/Phase tab, after the envelope filter and before the
phaser. The phaser and the rest of the pre-amp chain therefore sweep and shape
the sustained note.

**DSP:** automatic sustain plus a momentary, sensitivity-gated hold override.

- The dry input envelope uses a 1 ms attack and 60 ms release.
- A hysteresis detector enters “playing” above the high threshold and leaves
  below the low threshold, with a hold time to stop note decay from chattering.
  The detector drives automatic engagement, the HOLD start gate and the pitch
  tracker.
- The pedal has two activation paths:
  - **Automatic:** with `BYP` active (not bypassed), the pedal is bypassed while
    the detector says “playing” and blooms to `Sustain` (>1 self-sustains) as
    soon as the detector releases, so the last note sustains when you stop.
    Auto-engage is armed only after a real note, so silence cannot bloom.
  - **HOLD:** momentary. It only starts while a note is present above the
    `Sensitivity` threshold (or while the loop is already running). Once
    started it latches and opens instantly, even if you keep playing. Releasing
    a latched HOLD stops the sustain.
- `BYP` disables automatic sustain only. It does not affect the HOLD button, so
  HOLD stays audible while `BYP` is on.
- While a latched HOLD is active, new input stops entering the loop, so the
  current note is preserved rather than replaced. The wet gate opens over
  ~100 ms for automatic engage and ~8 ms for HOLD, and the wet mix follows the
  loop gain so the sustain eases in.
- `Response` scales the automatic path as a macro: the detector hold, the
  loop-gain bloom and the automatic wet-gate fade are all multiplied by the
  same factor. 50 % is the neutral factor of 1.0 (historical timing), 100 %
  drops it to 0.05 for an almost instant engage, and 0 % raises it to 3.0 for
  a slow swell. The momentary HOLD wet gate keeps its fast 8 ms open time, but
  the shared loop-gain bloom still applies to HOLD.
- `Bloom` is the loop-gain rise time. At 0 ms the gain snaps straight to the
  target; the Response multiplier still applies, so 0 ms stays instant.
- A pitch tracker is fed only while the detector says “playing” and HOLD is not
  active. It latches the last confident pitch and freezes the loop delay while
  held, so the sustain rings at that note. The tracker uses decimated
  autocorrelation over roughly 45 ms and a 70–1200 Hz range.
- The loop uses a fractional delay, a one-pole tone lowpass, a DC blocker and
  `tanh(drive·y)/drive` saturation, so the loop gain is the true gain and the
  output stays bounded.
- A tiny noise seed lets the loop bloom. The loop is mono-summed and written to
  both channels to keep the sustain centred.

**Controls / defaults:** Sensitivity 50 %, Sustain 1.15, Duck 0.35, Hold 120 ms,
Bloom 900 ms, Response 50 %, Drive 4, Tone 3000 Hz, Mix 60 %, momentary HOLD
switch, `BYP` (automatic sustain; starts bypassed).

**Rule:** `BYP` never resets the loop, tracker or HOLD state and never mutes a
latched HOLD. The public module is independent of the tuner; it tracks the
signal at its own position, so capo/drop tuning does not desynchronise it.

**Test:** `--feedbacker` verifies pitch latching/freezing, the held bloom,
ease-in, release-to-off, bounded output, automatic engage on stop and re-duck on
restart, `BYP` disabling automatic sustain, HOLD staying audible while
bypassed, HOLD opening while playing, HOLD refusing to start in silence, the
Response macro speeding up automatic engagement, and zero Bloom snapping the
loop gain on instantly.

---

## Phaser

**Files:** `src/modulation_effects.cpp`, `include/namberry/ModulationEffects.h`

**Placement:** pre-amp, after the envelope filter and before the NAM pedal. It
used to live in `PostEffects`; the processor now owns it.

**DSP:** fixed four-stage first-order all-pass phaser modelled on the script-logo
MXR Phase 90. One triangle LFO moves every stage's cutoff exponentially between
100 Hz and 3.5 kHz (scaled by Depth), with a small per-stage spread so the two
notches do not land on exactly the same frequency. There is no feedback, and the
wet signal is never boosted above unity.

**Mix:** clash-driven add, not a crossfade. The dry signal stays at unity in the
numerator and the all-pass output is added with a gain of `Mix × clash`, where
`clash` comes from a smoothed normalised correlation between dry and all-pass:
`clash = 0.5 × (1 − corr)`. In-phase material (`corr = +1`) gives `clash = 0`
(pure dry), uncorrelated material gives 0.5, and a 180° clash (`corr = −1`)
gives the full Mix amount. The sum is scaled by `1 / (1 + Mix × clash)` so the
detector lag cannot turn the add into a level surge; this also keeps the
in-phase regions at the dry level instead of a bare all-pass signal. At 100 %
the anti-phase point nulls completely. The clash is smoothed quickly on onset
and released slowly so the notch does not flicker.

**Controls / defaults:** Rate 0.05–8 Hz (0.8), Depth 0–100 % (100), Mix 0–100 %
(50), bypass.

**Rule:** bypass resets the all-pass state. `phaserFeedback` and `phaserStages`
were removed in state version 17; the phaser is always four stages with no
feedback.

---

## Pre-Amp EQ

**Files:** `src/multi_band_eq.cpp`, `include/namberry/MultiBandEQ.h`

**Bands:** three `juce::dsp::IIR` bands — low shelf, mid peak, high shelf.

**Ranges:** frequency 20 Hz–20 kHz, gain −24…+24 dB, Q 0.1–10.

**Controls:** per-band frequency/gain/Q plus a centred bypass footswitch.

**Legacy:** `preEqVolume` (−12…+12 dB after the bands) still exists in state
and automation for compatibility, but the editor no longer shows a knob.

---

## Clean boost

**Files:** `src/clean_boost.cpp`, `include/namberry/CleanBoost.h`

**Placement:** after the pre-EQ, before the NAM amp.

**DSP:** smoothed `boostLevel` gain, −12…+12 dB, default 0 dB. `boostBypass`
defaults to off (active), so it passes at unity.

**Group:** the Boost tab's `boostTabBypass` gates the NAM pedal, pre-EQ and clean
boost together without changing their individual bypasses.

---

## Post-Amp EQ

**Files:** `src/post_amp_eq.cpp`, `include/namberry/PostAmpEQ.h`

**Bands:** eight, each with frequency, gain, Q, curve type and an enable flag.
A disabled band keeps its settings but contributes unity gain, so it is removed
from both the audio path and `getResponseDb()` without losing its gain.

- **Low Pass** = low shelf
- **High Pass** = high shelf
- **Band** = peaking bell

Shelves are used for the Low/High Pass names so the gain knob keeps its
boost/cut meaning instead of muting the band.

**Defaults:** band 0 Low Pass, bands 1–6 Band, band 7 High Pass. Frequency
20 Hz–20 kHz, gain −24…+24 dB, Q 0.1–10.

**Filters:** high-pass (20 Hz–2 kHz) and low-pass (2–20 kHz), both disabled by
default. Each has an independent enable switch, adjustable Q (default 0.707) and
a 12/24/48 dB/oct slope (default 24). A slope is implemented by cascading one,
two or four biquad sections; the first section uses the user Q and the remaining
sections use 0.707. The cutoff sits at the handle line. Disabled filters are
skipped by both the audio path and `getResponseDb()`.

**Shared response:** the static response helper drives both the audio filters
and `getResponseDb()`, so the drawn curve matches the sound. Change both
together.

**UI coupling:** the editor draws the summed response and lets the user drag
nodes/filter handles. A double-click toggles a band off/on; the node keeps its
vertical position and gain, while an off band is a hollow **OFF** outline and is
excluded from the curve and audio. The same double-click on an HPF/LPF handle
toggles that filter without moving it. The focus strip retargets the Boost/Q
knobs to the selected band or filter and switches between the band type selector
and the HPF/LPF slope selector.

**Parameter caching:** the processor caches raw pointers at construction and
reads them in `processBlock()` instead of building ID strings.

**State:** version 5 migrated the old three-band EQ; version 6 added per-band
types with legacy curve defaults; version 21 added the per-band enable switch;
version 22 added the HPF/LPF enable switches and slopes (both filters default
off, so older sessions are unchanged).

---

## Spectrum tap

**Files:** `src/signal_spectrum.cpp`, `include/namberry/SignalSpectrum.h`

**Purpose:** draw the live pre-EQ input and post-EQ output spectra beneath the
Post EQ response curve, allowing direct visual comparison of the EQ's effect.

**Mechanism:** two taps bracket the Post-Amp EQ. The audio thread copies samples
into separate lock-free FIFOs (`pushBlock`); the editor runs both FFTs on its
timer and reads magnitude bins. Performance mode skips both taps and FFTs.

**Rule:** no FFT, allocation or locking on the audio thread.

---

## Cabinet IR loader

**Files:** `src/ir_loader.cpp`, `include/namberry/IrLoader.h`

**Slots:** exactly two `juce::dsp::Convolution` instances.

**Blend:** with both loaded, gains are `1 − blend` and `blend` (unity sum). With
one loaded, that IR plays at unity regardless of the knob. With none, dry passes
through.

**Polarity:** `irInvert0` / `irInvert1` apply a smoothed ±1 gain per slot after
convolution. Useful when two cabinets are out of phase; the flip is click-free.

**Smoothing:** IR loads are asynchronous; the prepared buffer is swapped in
without blocking playback. Scratch buffers are pre-allocated.

**Bypass:** the section has its own bypass. With no IR loaded the stage is an
exact passthrough.

**Tests:** `--ir-level` (unity across Blend) and `--ir-state` (four-slot
migration to `irBlend`).

---

## Post effects

**Files:** `src/post_effects.cpp`, `src/chorus_ensemble.cpp`,
`src/modulation_effects.cpp`

`PostEffects` wraps four independent pedals. `postFxBypass` gates the group; each
pedal also has its own bypass.

### ChorusEnsemble

Three-voice stereo chorus:

- 120°-spread sine voices panned left/centre/right,
- slow wide LFO plus a fast shallow LFO (6× rate, clamped 2–8 Hz),
- 5–30 ms centre delay,
- depth sweep is half the original excursion, so the Depth knob stays musical
  across its whole range (default 20 %),
- BBD-style wet filtering: 120 Hz high-pass, 5.5 kHz low-pass, gentle
  saturation,
- feedback 0–70 %,
- Mix 0–100 %: 50 % is classic chorus, 100 % removes dry and gives pure vibrato,
- **Stereo** switch (default on) crossfades the panned voices to a centred mono
  wet signal.

Uses Lagrange3rd fractional delay taps.

**Tests:** `--chorus-ensemble`.

### Flanger

- dedicated BBD-style flanger with a sine LFO,
- exponential delay sweep: Depth moves the delay by up to ±1.5 octaves around
  Manual, rather than a fixed millisecond offset,
- 0.5–10 ms manual delay,
- signed feedback −95…+95 %, processed through a 6 kHz damping low-pass, a DC
  blocker and `tanh` soft limiting,
- Mix 0–50 %; 50 % is an equal-level dry/wet blend (deepest notches).

**Tests:** `--modulation`.

### Delay

- Two `juce::dsp::DelayLine` channels,
- Time 10 ms–2 s,
- Feedback 0–10 (0 = one repeat, 10 = near-endless),
- Mix 0–100 %,
- Tone −100…+100 % (default 0): one-pole tilt at 800 Hz; negative keeps lows,
  positive keeps highs, 0 is flat,
- Fuzz 0–100 % (default 0): blends the delay input into a `tanh` soft clipper
  with unity small-signal gain,
- Ping-Pong / Mono (default Ping-Pong).

Ping-Pong sums to mono, feeds left, then feeds right from the left echo and
returns right to left scaled by feedback, so repeats alternate. Mono feeds one
delay and copies the centred echo to both outputs. Dry stays stereo.

Switching mode or bypassing clears both delay lines. Tone and Fuzz are smoothed
over 20 ms and applied to the delay-line input, so character compounds per
repeat.

**Tests:** `--delay-feedback`, `--delay-reset`, `--delay-ping-pong`,
`--delay-character`.

### Reverb

`juce::dsp::Reverb` with Mix, Decay, Width, Tone, Shimmer and bypass. The reverb
runs wet-only and the tail is tone-shaped with a tilt filter around 1 kHz before
the explicit dry/wet mix, so negative Tone darkens the tail, positive Tone
brightens it, and 0 is neutral. Shimmer adds a smoothed, octave-up wet layer from
the `PitchShifter` quality engine at a fixed +12 semitones, with partial formant
shift, a stronger wet blend and a subtle high-frequency tilt. Its higher latency
is confined to the added layer; the
dry and unshifted reverb paths keep their existing timing. The shifter and buffers
are prepared outside the audio callback. Shimmer does not feed back into the
reverb or touch the dry path. The dry/wet scaling is compensated so
increasing reverb never boosts the dry guitar.

**Tests:** `--reverb-dry`, `--reverb-tone`, `--reverb-shimmer`.

---

## Reverb IR loader

**Files:** `src/reverb_ir_loader.cpp`, `include/namberry/ReverbIrLoader.h`

**Placement:** after `PostEffects`, before `RoomSim`. `postFxBypass` also gates
it.

**Structure:** two parallel `juce::dsp::Convolution` slots, stereo, trimming
disabled (preserves pre-delay), normalisation enabled. Mono files are expanded
to stereo.

**Mix:** both slots read the same dry block. Each wet result is scaled by its own
smoothed Mix. The shared dry gain is `1 − max(Mix L, Mix R)`, so 100 % on either
removes dry while both IRs still sound. There is no Blend knob.

**Master:** a local wet boost/cut (−24…+12 dB) folded into the smoothed Mix
gains. It never changes the global Master Output or the dry path.

**Cutoff:** a tail-length trim, not a tone filter. The audio thread stores the
new seconds value and triggers async work. `applyPendingCutoffChanges()` rereads
the file on the message thread, cosine-fades the last 50 ms before the cutoff,
zeroes the rest, and hands the buffer to `Convolution`. No file I/O in
`processBlock()`.

**Polarity:** smoothed ±1 gain per slot.

**Passthrough:** no IR, both Mix at 0, or bypass is exact passthrough.
Engaging bypass clears both tails. `reset()` snaps Mix gains without unloading
IRs.

**Tests:** `--reverb-ir`, `--reverb-ir-state`.

---

## Room

**Files:** `src/room_sim.cpp`, `include/namberry/RoomSim.h`

**Placement:** after the Reverb IR pedal and before the master trim.

**DSP:** input channels sum to mono, then feed two filtered feedback delays of
28 ms (left) and 34 ms (right). The offset creates width from a mono source.
Feedback is intentionally low: 1 % at minimum to 5 % at full amount. The wet
path is 200 Hz high-passed and 2300 Hz low-passed. Wet gain is shaped from zero
to unity at full amount; dry stays at unity.

**Control:** `roomAmount` 0–100 %, default 0. 0 % is exact passthrough; higher
values fade the wet in and increase feedback. Parameter changes use 30 ms
smoothing. Stale delay/filter state is cleared when Room is turned back on.

**Rules:** allocate delays/filters in `prepare()`, clear in `reset()`, read the
cached raw atomic on audio.

**Test:** `--room`.

---

## Master output

Applied at the very end:

```cpp
gain = Decibels::decibelsToGain (masterOutput + 6.0f);
```

The saved Master range is −60…+6 dB with a default of 0 dB. The fixed **+6 dB**
trim is intentional and must not be “corrected”.

---

## MIDI CC control

**Files:** `src/midi_control_map.cpp`, `include/namberry/MidiControlMap.h`

The processor accepts MIDI but only consumes control-change messages. Note data
is ignored and no MIDI is produced.

**Mapping:** one parameter per CC and one CC per parameter, channel-agnostic.
`processBlock()` scans raw MIDI bytes without allocating. A mapped CC writes
`value / 127` through `setValueNotifyingHost()`, so attachments and host
automation follow. Bool parameters turn on at CC ≥ 64.

**Learn:** the editor arms one parameter (header MIDI menu or right-click). The
first CC received binds and applies immediately, then disarms. The binding is
parked on the audio thread and committed on the message thread via
`AsyncUpdater`. Re-learning removes the parameter's old CC and the CC's old
parameter.

**Persistence:** mappings live only in the per-user settings file
(`midiMappings`, `cc:parameterId;...`), never in DAW state or presets. Unknown
parameter IDs are skipped on load.

**Tests:** `--midi` (uses `NAMBERRY_SETTINGS_FILE` to avoid clobbering real
settings).

---

## Audio thread checklist for any module

- Buffers allocated in `prepare()`, never in `processBlock()`.
- Sample-rate changes handled in `prepare()`; frequencies clamped below Nyquist.
- `reset()` clears delay/filter state when the user expects a fresh start.
- Bypass is an exact passthrough where the tests require it.
- Parameter changes that affect gain/mode are smoothed.
- Output is finite and bounded at extremes.
- No parameter-ID `juce::String` construction on audio.
