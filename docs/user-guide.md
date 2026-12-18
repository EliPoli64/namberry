# User guide

This is the complete NAMBerry manual. For a quick install, see
[Installation](installation.md). For the processing order behind these controls,
see [Signal chain](signal-chain.md).

Contents:

- [First run](#first-run)
- [Loading models and IRs](#loading-models-and-irs)
- [Tuner](#tuner)
- [Impersonator](#impersonator)
- [Pitch (capo / drop tune)](#pitch-capo--drop-tune)
- [Amp](#amp)
- [Pedal](#pedal)
- [Clean boost](#clean-boost)
- [Gate and compressor](#gate-and-compressor)
- [Acoustic sim](#acoustic-sim)
- [Wah, auto-wah and envelope filter](#wah-auto-wah-and-envelope-filter)
- [EQs](#eqs)
- [IR](#ir)
- [Post FX](#post-fx)
- [Room](#room)
- [Performance mode](#performance-mode)
- [MIDI control](#midi-control)
- [Presets](#presets)
- [State and settings](#state-and-settings)
- [Known limitations](#known-limitations)

---

## First run

1. Open the **Standalone** app, or insert the VST3 on a stereo track.
2. The standalone opens at a 128-sample buffer by default. Use the audio
   settings to change the device, sample rate or buffer size; the choice is
   saved for next time.
3. Load an amp model in the **Amp** tab.
4. Optionally load a pedal model in **Boost → PEDAL**.
5. Load one or more IRs in the **IR** tab.
6. Play.

NAMBerry is stereo in / stereo out. The NAM stages are mono internally and
copied to both channels; the dry path is centred.

The editor opens on the **Amp** tab. The tab order follows the signal flow:
**Pre FX → Envelope/Phase → Boost → Amp → IR → Post EQ → Post FX**.

---

## Loading models and IRs

Every loader offers the same two ways to pick a file:

- **Tap its filename screen** to list the folder in place.
- Press **LOAD** to open the system file browser.

The popup:

1. Opens at the folder of the loaded file, or at that loader's starting folder
   when nothing is loaded.
2. Shows `..` first, then folders, then matching files.
3. Tap a folder to enter it; tap a file to load it.
4. Touch anywhere else on the UI — or press `Esc` — to dismiss it without
   loading.
5. When it closes, the folder you were browsing becomes that loader's starting
   folder.

Each loader remembers its own folder and selection:

| Loader | Where | Starting folder |
|---|---|---|
| NAM amp | Amp tab model display | amp folder |
| NAM pedal/preamp | Boost → PEDAL | pedal folder |
| Cabinet IR 1 | IR tab, row 1 | cabinet IR folder |
| Cabinet IR 2 | IR tab, row 2 | cabinet IR folder |
| Reverb IR L | Post FX → REVERB IR | left reverb IR folder |
| Reverb IR R | Post FX → REVERB IR | right reverb IR folder |

**Previous/next arrows** step through matching files in the current file's
folder and wrap at the ends. You can also drag `.nam` and IR files directly onto
the corresponding loader or field.

The plugin restores the last selected amp, pedal, cabinet IRs and reverb IRs on
the next session, provided the files still exist.

### If a file moved

The loader shows an empty field until you reload it. The path stays in the
per-user settings, so it is picked up again if the file returns to that path.
Missing preset files produce a warning but do not discard the parameter state.

---

## Tuner

The tuner is a permanent compact panel in the editor header, visible on every
tab.

- A horizontal strobe guide shows cents error.
- **Green:** within ±2 cents.
- **Amber:** within ±10 cents.
- **Red:** further out.
- The left readout shows note and cents, e.g. `A3 23.4 c`.
- **Ref Hz** is an editable numeric field on the right:
  - range 400–480 Hz,
  - default 440.0 Hz,
  - type a value (432, 440, 441, 442…), then press **Enter** or click away,
  - **Escape** restores the current value.

The reference affects the note and cents display only. It does not transpose
audio.

---

## Impersonator

The **IMPERSONATOR** pickup shaper sits between the tuner and the pitch stage.

| Control | Meaning |
|---|---|
| **B → N** | Softens bridge-pickup bite and adds body/warmth |
| **N → B** | Tightens neck-pickup lows and adds bridge-like attack/presence |
| **Level** | Manual −12…+12 dB trim, default 0 dB |
| **Footswitch** | Bypass; starts bypassed |

There is no automatic +3 dB makeup gain. Use **Level** only if the shaped tone
needs matching.

The shaper is an EQ approximation. It cannot reproduce the physical pick-attack
geometry or the full phase relationship between pickup positions.

---

## Pitch (capo / drop tune)

The shared **PITCH** pedal handles both capo and drop tuning.

| Control | Meaning |
|---|---|
| **Semitones** | −12…+12; 0 = no shift |
| **Tone Match** | 0–100 % formant matching; 100 % keeps the source brightness when detuning |
| **Mix** | 0–100 % wet (default 100 %) |
| **Quality** | Low Latency or Quality engine mode |
| **Footswitch** | Bypass |

**Low Latency** uses a self-contained time-domain splice engine, so it works
without Rubber Band and stays responsive for live playing. **Quality** uses a
real-time Rubber Band engine when `librubberband` is available at runtime, with a
self-contained Signalsmith Stretch fallback. Both accept arbitrary host block
sizes and sample rates through a fixed-size streaming layer, so block-size
changes cannot reallocate or corrupt the shifter state.

While pitch shifting is active, the stage reports its measured latency to the
host and delays the dry path by the same amount. When bypassed, at 0 semitones,
or at 0 % mix, it reports **0 ms** and passes the dry signal immediately. The
dry path is always mono-centred.

**Quality modes**

- **Low Latency** uses a ~23 ms splice engine: it tracks the note period and
  places splices on whole-period boundaries. Its delay window holds a complete
  input period down to 55 Hz, so standard tuning, Drop D and Drop A / 7-string
  low B all splice on a real period boundary instead of a least-bad jump. It is
  accurate to well under 1 cent on clean low notes in the offline tests.
- **Quality** uses a longer phase-vocoder engine for more stable dense chords,
  at a much higher latency.

**Tone Match** auto-corrects the formant envelope to match the original guitar,
so detuning down does not turn the instrument dark. At 100 % the source formants
are held in place; at 0 % they shift naturally with the pitch. It applies to the
Quality engine only; the Low Latency splice engine is a time-domain resampler.

**Accuracy**

Quality mode with Rubber Band is studio-grade (well under 1 cent in the tests).
The Stretch fallback uses a 4 ms analysis hop and is roughly ±13 cents across
the guitar range. Low Latency tracks the full guitar down to 55 Hz to well under
1 cent on low notes, with the
tightest accuracy on the higher strings. It detects the separate partials of a
chord and keeps a triad's shifted notes dominant; notes below 55 Hz (8-string
F#, for example) fall outside the window, so use Quality for those. Quality
remains the reference for dense chords.

---

## Amp

- Load the amp `.nam` from the model display on the grille: tap it to list the
  folder, use `<` / `>` to step, or **LOAD** for the file browser.
- Controls: **Power** (bypass), **Gain**, **Bass**, **Mid**, **Treble**,
  **Presence**, **Depth**, **Output**.
- The tone stack runs after the model.

Presence is a high shelf and Depth is a low shelf, both applied after the NAM
model. Gain and Output trim the model input/output.

---

## Pedal

- Load the pedal/preamp `.nam` with **PEDAL MODEL** on the **Boost** tab.
- Bass, Mid and Treble sit on the top row; Gain and Volume on the bottom row.
- The pedal has its own bypass footswitch.
- The pedal is a second NAM model, not a waveshaper.

Tone and character come entirely from the loaded capture. The EQ and gain knobs
shape it afterwards.

---

## Clean boost

**Boost Level** is a transparent −12…+12 dB gain stage after the pre-EQ and
before the amp. It has its own bypass footswitch and defaults to active at 0 dB.
The Acoustic Sim auto-off also bypasses it.

---

## Gate and compressor

### Gate

The gate lives on the **Pre FX** tab, after the pitch stage.

- **Threshold**, **Attack**, **Release**, bypass.
- Default release: **20 ms**.

The gate uses a linked peak detector, so both channels open and close together.

### Compressor

The compressor lives on the **Boost** tab, after the Envelope/Phase pedals and
before the NAM pedal. It sets the level the pedal and pre-EQ see.

- **Threshold**, **Ratio**, **Attack**, **Release**, **Makeup**, **Tight**,
  bypass.
- Defaults: −24 dB threshold, 8:1 ratio, 5 ms attack, 120 ms release, 0 dB
  user makeup.

**Tight** derives the detector from a low-passed sidechain, so palm mutes and
low transients trigger it more strongly. Automatic makeup gain is applied on top
of the Makeup control, so lowering the threshold or raising the ratio produces
obvious compression without simply lowering the level.

---

## Acoustic sim

The **ACOUSTIC** pedal sits after the gate and before the wah/compressor. It
shapes the raw pickup before dynamics.

| Control | Meaning |
|---|---|
| **Mode** | Standard / Jumbo / Enhanced / Piezo — four fixed body curves, crossfaded on switch |
| **Top** | 0–100 % brilliance, air and pick attack (default 60 %) |
| **Body** | 0–100 % modal body resonance, honk removal and low-string bloom (default 65 %) |
| **Piezo** | 0–100 % piezo quack and 2–5 kHz saturation (default 20 %) |
| **Level** | −12…+12 dB manual trim, default 0 dB |
| **Footswitch** | Bypass; starts bypassed |

The pedal is a modal filter bank plus an envelope, aimed at a real steel-string
acoustic rather than a vintage AC-2/AC-3 voicing. It cannot add true body
radiance or room projection.

**Auto-off:** engaging the pedal force-bypasses the NAM Pedal, NAM Amp, Pre-EQ,
Post-EQ, IR Loader and Clean Boost by flipping their bypass parameters, so the
UI reflects the change. Disengaging restores each stage the sim switched off —
unless you changed it by hand while the sim was on. A freshly loaded preset is
treated as ground truth and clears this bookkeeping.

---

## Wah, auto-wah and envelope filter

The **Envelope/Phase** tab contains three resonant-filter pedals, the
feedbacker and the phaser. They sit after the acoustic sim and before the
compressor and NAM pedal.

### Wah

A manual/MIDI-controlled resonant lowpass.

- **Position** sweeps the cutoff from 80 Hz to 4 kHz.
- **Q** sets the resonance.
- **Mix** blends the filtered signal with the dry input.
- Map a MIDI expression pedal or CC to **Position** for a classic wah.

### Auto-Wah

A timing-based sweep.

- **Rate** and **Wave** drive the LFO around **Freq**.
- **Depth** sets the sweep range.
- **Q** sets resonance.
- **Mix** sets the wet/dry balance.

### Envelope Filter

A dynamics-based sweep.

- **Sensitivity**, **Attack** and **Release** set the input envelope.
  Sensitivity is extended at the top: at 100 % even quiet playing drives the
  filter fully open.
- **Mode** chooses up or down (default up).
- **Depth** moves the cutoff around **Freq**.
- **Q** and **Mix** shape the result.

### Feedbacker

A sustain/feedback pedal with two ways to activate it. Normally it is silent
while you play and engages automatically when you stop; press **HOLD** when you
want feedback immediately.

| Control | Meaning |
|---|---|
| **Sensitivity** | How easily a note is detected for auto-engage, HOLD start and pitch tracking (0–100 %, default 50) |
| **Sustain** | Loop gain while engaged (1.0–1.5, default 1.15); above 1 it self-sustains |
| **Duck** | Resting loop gain while the pedal is auto-bypassed (0–1, default 0.35) |
| **Hold** | How long playing stays latched after the input drops (0–500 ms, default 120) |
| **Bloom** | How slowly the loop gain rises (0–3000 ms, default 900; 0 is instant) |
| **Response** | Macro speed for auto-engage: scales Hold, Bloom and the wet fade together (0–100 %, default 50; higher is more immediate) |
| **Drive** | In-loop saturation drive (1–12, default 4) |
| **Tone** | In-loop lowpass (500–10000 Hz, default 3000) |
| **Mix** | Dry/wet blend (0–100 %, default 60) |
| **HOLD switch** | Momentary: press while a note is present to open instantly, release to stop |
| **Footswitch (BYP)** | Enables automatic sustain; starts bypassed |

**Automatic sustain:** with the footswitch active (not bypassed), the pedal is
dry while you play and blooms the last note as soon as the playing detector
releases. **Sensitivity** and **Hold** set how easily and how long the detector
stays latched, so quiet playing still engages the sustain if you raise
Sensitivity. **Response** is the quick macro: turn it up for an almost instant
engage, or down for a slow swell. **Hold** and **Bloom** remain the base times
that Response scales.

**HOLD:** pressing it while a note is present latches the circuit and opens it
instantly, even if you keep playing. It is sensitivity-gated, so holding in
silence does not start the loop. While HOLD is latched, new input stops entering
the loop so the current note is preserved. The pitch tracker listens while you
play and freezes when HOLD is pressed, so the loop rings at that note. Release
HOLD to stop.

The footswitch disables only the automatic sustain. It never affects the HOLD
button, so you can press or keep holding HOLD while the pedal is bypassed and
the sustain is still heard.

### Phaser

A four-stage Phase 90-style phaser: four first-order all-pass filters swept by
one triangle LFO and summed with the dry signal.

- **Rate** sets the LFO speed (0.05–8 Hz, default 0.8).
- **Depth** sets the sweep width (0–100 %, default 100).
- **Mix** is a clash-driven blend. The all-pass signal is added to the dry in
  proportion to how far the two are out of phase, and the sum is
  level-compensated so the sweep does not pump the volume. 0 % is dry, and
  100 % reaches the full wet amount exactly where the waves clash (180°),
  giving the deepest notches instead of the near-inaudible all-pass-only signal
  you get from a plain crossfade.
- Fixed four stages, no feedback. There is no stage selector.
- Sits after the envelope filter and before the NAM pedal.

All five units have their own bypass footswitch. The whole tab also has a
right-click section bypass that preserves the individual pedal states.

---

## EQs

### Pre-EQ

The Pre-EQ has three bands: low shelf, mid peak, high shelf, each with
frequency, gain and Q, plus a centred bypass footswitch.

The old footer **Volume** knob is no longer shown. The saved `preEqVolume` value
remains for compatibility with existing sessions.

### Post-EQ

The Post-EQ is a full-width **8-band graphical EQ**. The graph overlays the live
**PRE-EQ** spectrum (the signal entering the EQ) and **POST-EQ** spectrum so you
can compare the unaltered and processed signals beneath the EQ response curve.

- Drag a node horizontally to change frequency, vertically to change gain.
- Use the mouse wheel for Q.
- A label above the graph names the focused band and frequency (or the focused
  HPF/LPF).
- Double-click a node to turn that band off or on. The band keeps its
  frequency, gain and Q, and the node stays at its vertical position. An off band
  is drawn as a hollow outline marked **OFF** and no longer affects the curve or
  the audio; double-click again to re-enable it.
- Double-click an **HPF** or **LPF** handle to turn that filter off or on without
  moving its cutoff. Filters start disabled and are drawn dimmed when off.
- Right-click for reset options.
- A fixed **Boost** and **Q** knob pair on the right retargets to whichever band
  or filter is focused. For HPF/LPF, Q adjusts the filter and Boost is inactive.
  The focus strip shows a **Slope** selector for HPF/LPF and a **Type** selector
  for bands.
- The **Flat** button zeroes all gains, resets the filters and re-enables every
  band.

Every point has a selectable curve type in the focus strip: **Low Pass** (low
shelf), **High Pass** (high shelf) or **Band** (peaking bell). All three use the
Boost knob, so the type changes the shape rather than muting the control. The
default curves are Low Pass on band 1, Band on bands 2–7 and High Pass on
band 8.

The Post-EQ also has a high-pass and low-pass filter (defaults 20 Hz and
20 kHz), with draggable cutoff handles. Both start disabled. When enabled, the
cutoff sits on the handle line and the **Slope** selector chooses 12, 24 or 48
dB/octave (default 24).

Older presets migrate automatically. Projects from the eight-band era keep their
curves because each band's saved type defaults to the shape it had before the
selector was added.

---

## IR

The **IR** tab has two cabinet IR rows plus one **Blend** knob.

- Each row shows its filename, with a tap-to-list screen, a **Ø** polarity
  toggle, **LOAD** and previous/next arrows.
- **Blend** crossfades between them: 0 % is IR 1, 100 % is IR 2.
- **Ø** inverts that IR's polarity, useful when two cabinets are out of phase.
  The flip is smoothed to avoid clicks.
- With only one IR loaded, that IR plays at unity regardless of the knob.
- With nothing loaded, the section passes the dry signal through.
- The IR section keeps its own bypass.

With both IRs loaded, gains are `1 − Blend` and `Blend`, which always sum to
unity, so the cabinet level stays constant across the whole range.

---

## Post FX

### Chorus

Rate, depth, feedback, delay, mix, a **Stereo** switch and bypass. It uses a
Boss-style three-voice stereo ensemble with a slow wide LFO, a fast shallow LFO,
120° voice phases and BBD-style wet tone shaping.

Mix runs 0–100 %: 50 % is the classic chorus blend, and 100 % removes the dry
signal for a pure three-voice vibrato without a level jump. **Stereo** spreads
the voices across the field; turning it off folds them to mono.

### Flanger

Rate, depth, manual delay, feedback, mix, bypass. Depth sweeps the delay
exponentially by up to ±1.5 octaves around Manual, so the notches stay musical
across the range. Mix tops out at 50 %, which is an equal-level dry/wet blend.

### Delay

- **Mix**, **Time**, **Feedback**, **Tone**, **Fuzz**, and a **Ping-Pong/Mono**
  toggle.
- Feedback is 0–10: 0 is one repeat, 10 is an almost endless tail.
- Ping-Pong bounces echoes between left and right; Mono keeps them centred.
- **Tone** tilts repeats from dark (negative) through neutral (0 %) to bright
  (positive).
- **Fuzz** drives the repeats into tape-like saturation at 100 %.
- Switching the delay off or changing mode clears the delay lines, so old
  feedback cannot reappear in the wrong mode.

### Reverb

Mix, decay, width, tone, **Shimmer**, bypass. The dry level is normalized so
increasing reverb never boosts the dry guitar. **Tone** tilts the reverb tail:
−100 is dark, +100 is bright, and 0 is neutral; it leaves the dry signal
untouched. **Shimmer** adds a more present octave-up layer to the wet tail with
less emphasis on the very high frequencies; it does not change the dry guitar
path. The ordinary reverb response stays immediate;
only the added octave layer has pitch-shifter latency.

### Reverb IR

A separate convolution reverb pedal with two full stereo IR slots, **L** and
**R**.

- Both slots run in parallel as wet sends. There is no Blend knob.
- **Mix L** and **Mix R** set each send level and crossfade the shared dry
  signal out: 0 % is an exact passthrough; 100 % removes the dry signal. With
  two slots, the higher Mix decides how much dry remains.
- Each row has a long filename screen, **Ø** polarity, **LOAD**, arrows and
  drag-and-drop.
- **Cutoff L** / **Cutoff R** trim an overly long IR tail with a short,
  click-free fade.
- **Master** is a local wet-output boost/cut (−24 to +12 dB) and does not affect
  the global Master Output control.
- With no IR loaded, or while bypassed, the stage is an exact passthrough.
- Loading a new IR applies the current Cutoff and discards that slot's previous
  tail.

The Mix knobs are highlighted with an accent ring because they are the main
tone-shaping controls. Each slot keeps its own last-used folder and preset path.

---

## Room

**Room** lives in the bottom control row beside the tabs and the Master Output.

- 0 % is an exact passthrough and the default.
- Higher values fade in a short, dark stereo tail without changing the dry
  level. The wet path uses 28 ms / 34 ms left-right reflections and a 200 Hz–2300 Hz
  tonal range.
- There is no separate Room bypass; turn it to 0 %. Turning it back on clears
  the previous tail.
- It is a short algorithmic ambience, not a convolution of a real space. Use
  Reverb or Reverb IR for longer tails.

Room and Reverb are independent: Room adds early reflections; Reverb adds the
tail.

---

## Performance mode

The header **Performance** toggle makes the editor lighter:

- panel hover glows snap instead of animating and their timers stop,
- decorative section timers stop,
- both live Post EQ spectrum FFTs and their repaints are skipped,
- both audio-thread spectrum taps are bypassed,
- the tuner drops the moving strobe bands.

Audio quality is unchanged. The setting is saved with the plugin state.

---

## MIDI control

NAMBerry accepts MIDI CC input to drive any parameter: every knob, switch and
bypass of every effect, including the Post EQ bands. Nothing is pre-assigned;
you map controllers with MIDI learn.

- The **MIDI** button in the header (next to **PRESET**) lists every parameter
  grouped by effect section. Pick one, then move a hardware controller: the
  first CC received is bound to that parameter and the control follows the
  controller from then on. The same menu unmaps individual bindings and clears
  them all.
- **Right-click any knob or footswitch** for the same learn/unmap actions
  targeted at just that control.
- A small dot on a control marks it as mapped.

Mappings are one-to-one (a CC drives one parameter and a parameter takes one CC)
and channel-agnostic: CC values 0–127 sweep the parameter's full range. The
controller number is the next CC the plugin sees while learning, so rotary
encoders and expression pedals both work by moving them at that moment (7-bit
absolute CC).

Mappings are stored per user in the settings file — not in DAW projects or
presets — so one controller layout works across every session. The VST3 exposes
a MIDI input event pin for this purpose; MIDI note data is ignored.

---

## Presets

Use the **PRESET** button in the header:

- **Save Preset...** writes a `.namberrypreset` file containing every parameter
  value plus the current amp, pedal, both cabinet IR paths and both reverb IR
  paths.
- **Load Preset...** restores parameters and loads any referenced model/IR files
  that still exist.
- **Open Preset Folder** opens the default preset directory.

The default preset folder is `NAMBerry/Presets` under the user application-data
directory. The last-used preset folder is remembered. If a preset references a
missing model or IR, the parameters are applied and NAMBerry warns that one or
more files could not be loaded.

Presets do **not** contain MIDI CC mappings. Those are per-user settings.

---

## State and settings

DAW projects save all parameter values with the plugin. Model and IR paths are
deliberately kept out of project state.

The per-user settings file saves:

- amp folder,
- pedal folder,
- cabinet IR folder and a folder for each reverb IR slot,
- last amp model path,
- last pedal model path,
- last IR path for each of the two cabinet slots,
- last reverb IR path for each of the two slots,
- last preset directory,
- MIDI CC → parameter mappings.

Settings location:

- Linux: `~/.config/NAMBerry/NAMBerry.settings`
- macOS/Windows: `NAMBerry/NAMBerry.settings` under the standard
  application-data directory.

If a saved file has moved, the loader shows no model/empty until it is reloaded;
the path remains in the settings for when it returns.

---

## Known limitations

- **Pitch latency is reported only while pitch shifting is active.** Bypassed,
  0-semitone or 0 % mix states report 0 ms and pass the dry signal immediately;
  the host latency changes when the pitch stage is toggled. Low Latency reports
  about 23 ms; Quality reports a longer measured latency.
- **Tone Match applies to Quality mode only.** The Low Latency splice engine is
  a time-domain resampler and has no formant control.
- The **Standalone app** does not apply host-style plugin delay compensation;
  active pitch latency is audible there. DAWs compensate it.
- The optional Rubber Band engine affects Quality mode, not correctness. The
  Stretch fallback is less accurate on low notes and at 96 kHz.
- The **Impersonator** is an EQ approximation, not a pickup/phase model.
- The **Acoustic Sim** is a filter bank plus envelope, not a body model.
- NAM model latency is not separately reported; only pitch-stage latency is.
- **Room** is short and dark by design; use Reverb for long tails.
- The plugin is **stereo in / stereo out only**.
- Model and IR paths are **per-user settings**, not embedded in the DAW project.
  Moving a project to another machine may require reloading them.
- The repository contains no NAM models or IR files. Use your own `.nam`
  captures and WAV/AIFF IRs.
- NAMBerry is **MIT licensed**. JUCE and Rubber Band keep their own terms — see
  [Licensing](licensing.md).
