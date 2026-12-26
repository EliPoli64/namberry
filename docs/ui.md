# UI

The editor is native JUCE (`src/PluginEditor.cpp`) and deliberately
hardware-inspired: a light studio bench with stompboxes, an amp head, and
brushed-aluminium rack units. There is no web view, Qt, QML or second event
loop.

The historical Qt/QML sketch is preserved in
[plans/qt-qml-ui-exploration.md](plans/qt-qml-ui-exploration.md) for design
context only.

---

## Layout

```
┌──────────────────────────────────────────────────────────────────────┐
│ Header: wordmark · tuner · Performance · MIDI · PRESET              │
├──────────────────────────────────────────────────────────────────────┤
│                                                                      │
│  Active tab content (horizontally scrollable viewport if narrow)     │
│                                                                      │
├──────────────────────────────────────────────────────────────────────┤
│ Bottom control row: Input Gain · seven tabs · Room · Master         │
└──────────────────────────────────────────────────────────────────────┘
```

- The editor opens on the **Amp** tab.
- At the default 1280×720 size, every tab fits without horizontal scrolling.
  Narrower windows use a scrollable viewport.
- The header is light and carries the coloured wordmark, the tuner, the
  **Performance** toggle, the **MIDI** button and the **PRESET** menu.
- Input Gain sits at the left end of the bottom tab row; Room and Master sit
  at the right end.

## Tabs

| Index | Tab | Visual unit |
|---|---|---|
| 0 | Pre FX | Pedals: Impersonator, Pitch, Gate, Acoustic Sim |
| 1 | Envelope/Phase | Pedals: Wah, Auto-Wah, Envelope Filter, Feedbacker, Phaser |
| 2 | Boost | Compressor, Pedal (NAM), pre-EQ rack, clean boost |
| 3 | Amp | Amplifier head with grille and model display |
| 4 | IR | Brushed-aluminium rack with two IR rows and Blend |
| 5 | Post EQ | Full-width graphical EQ rack |
| 6 | Post FX | Pedals: Chorus, Flanger, Delay, Reverb (including Shimmer), Reverb IR |

Each tab has a hardware icon and a larger label. **Right-click a tab** to toggle
that section's bypass; the icon dims and shows a red LED while bypassed. The
Envelope/Phase and Boost tabs preserve their child pedal bypass values when
their group is bypassed.

## Visual language

Palette constants in `PluginEditor.cpp`:

```cpp
kBg
kPanel
kPanelLine
kAccent
kText
kTextDim
```

The light studio palette is built on white and the NAMberry indigo `#0E0052`,
with one distinct die-cast colour per effect. Additional conventions:

- realistic stompboxes: screen-printed titles, 3D die-cast enclosures, metal
  knobs with chassis-coloured arcs/pointers, LEDs with glow halos, footswitches,
- amp head: tolex cabinet, gold faceplate, grille cloth, jewel pilot light,
- rack units: brushed aluminium for Post EQ and IR,
- dark LCD readouts for filenames, the tuner and the EQ graph, so they stay
  readable on every chassis colour,
- footswitch LEDs show **active** (not bypassed) state,
- mapped MIDI controls show a small indigo dot.

## Components and ownership

- `HardwareLookAndFeel` — draws the hardware look.
- `SectionPanel` — rack/pedal/amp container and title height by unit style.
- APVTS `SliderAttachment` / `ButtonAttachment` — standard controls.
- Custom graphical editors — Post EQ, tuner, filename screens, spectrum.
- `FilePopup` — the tap-to-list folder overlay.
- Private helpers live in an anonymous namespace in `PluginEditor.cpp`.

Every owning UI component should use
`JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR`.

## Controls that are not APVTS attachments

Custom controls cache settings and poll raw values on a ~30 Hz timer, because
host automation can move the underlying parameter without a mouse event.

- Update cached UI state on the timer.
- Call `beginChangeGesture()` / `endChangeGesture()` around parameter writes
  from custom mouse/keyboard interaction.
- Do not write parameters from `paint()`.

## Post EQ interaction

`PostEqEditor` is a full-width rack panel, not a grid of knobs.

- A dark inset graph shows the summed response from 20 Hz to 20 kHz, with
  overlaid live pre-EQ input and post-EQ output spectra.
- Eight colour-coded, numbered nodes sit on the curve.
- Drag horizontally for frequency, vertically for gain.
- Mouse wheel changes Q.
- Double-click a node to turn that band off or on. The band keeps its
  frequency, gain and Q, so the node stays at its vertical position; an off band
  is a hollow outline marked **OFF** and is removed from the curve and audio.
- Double-click an HPF/LPF handle to toggle that filter without moving its
  cutoff. Filters start disabled; a disabled filter is dimmed but its handle
  stays at the cutoff line.
- A focus strip holds one **Boost** and one **Q** knob plus a selector. Bands
  show a three-way **LOW / HIGH / BAND** type selector; HPF/LPF show a
  **12 / 24 / 48 dB/oct** slope selector. With an HPF/LPF focused, Q edits the
  filter and Boost is inactive.
- HPF and LPF handles are dragged horizontally along the bottom.
- The top bar names the focused band and frequency, with **Flat** and
  **Bypass** controls on the right.
- The graph and readout update from host automation as well as mouse input.
- The panel stretches with the window; the graph row absorbs extra height.

Stable component names used by `tests/ui_snapshot.cpp`:

| Name | Purpose |
|---|---|
| `PostEqGraph` | Graph and node hit testing |
| `PostEqBoostSlider` | Focused-band gain knob |
| `PostEqQSlider` | Focused-band Q knob |
| `PostEqTypeSelector` | Curve-type strip |
| `PostEqTypeLow`, `PostEqTypeHigh`, `PostEqTypeBand` | Type buttons |
| `PostEqSlopeSelector` | HPF/LPF slope strip |
| `PostEqSlope12`, `PostEqSlope24`, `PostEqSlope48` | Slope buttons |

Do not rename these without updating the snapshot test.

## File pickers

Each loader uses the same two entry points:

- tap the filename screen → `FilePopup` lists `..`, folders, then matching
  files,
- **LOAD** → asynchronous system file chooser.

The folder popup highlights the currently loaded file for that slot (accent bar,
accent filename, and a `Loaded` marker) and scrolls it into view when opened.

Stable names:

| Name | Loader |
|---|---|
| `AmpScreen` | Amp model display |
| `ModelScreen` | generic model screen |
| `IrScreen0`, `IrScreen1` | Cabinet IR rows |
| `irInvert0`, `irInvert1` | Cabinet IR polarity buttons |
| `FilePopup` | Folder overlay |

The popup closes on a tap elsewhere or `Esc`, and the browsed folder becomes
that loader's next starting folder. Previous/next arrows wrap through matching
files in the current folder. Drag-and-drop accepts `.nam` and IR files.

## Tuner

The tuner is a permanent header panel on every tab:

- horizontal strobe guide,
- cents needle and note/cents readout,
- editable **Ref Hz** field (400–480, default 440),
- green within ±2 cents, amber within ±10, red beyond.

Performance mode stops the moving strobe bands but keeps the readout.

## MIDI learn UI

- The header **MIDI** button lists every parameter grouped by effect section.
- Right-click any knob or footswitch for learn/unmap on just that control.
- While learn is armed, the button highlights; the first CC binds and the
  control follows.
- Mapped controls show a small indigo dot, refreshed by the timer.

## Performance mode

The header **Performance** toggle (parameter `reducedMotion`) must:

- snap panel hover glows instead of animating and stop their timers,
- stop decorative section timers,
- skip both live Post EQ spectrum FFTs and their repaints,
- skip both audio-thread spectrum taps,
- draw the tuner without moving strobe bands.

Audio quality must not change. Preserve this behavior when adding animated
components: check the preference before starting timers or FFT work.

## Asset rules

- Embedded SVGs must be **path-only**. Do not use SVG `<text>`: JUCE's parser
  creates a `juce::Font` from `font-family`, and a missing system font can
  dereference a null typeface during `paint()`. Convert lettering to paths or
  use one of the embedded TTFs.
- CI rejects `<text` in `src/*.svg`.
- Keep the existing palette and hardware look rather than introducing a new
  design system.
- Do not add generated screenshots or build output to git.

## Adding or changing a control

1. Add the parameter in `createParameterLayout()` with a stable ID.
2. Add the APVTS attachment (or custom polled control) in the editor.
3. Give test-relevant components a stable `setName()`.
4. If layout geometry changes, update the coordinate calculations in
   `tests/ui_snapshot.cpp`.
5. Run the snapshot tool under Xvfb and inspect the PNGs.
6. Update the [user guide](user-guide.md), [parameters](parameters.md) and this
   document.

See [skills/ui-development.md](../skills/ui-development.md) for the agent
workflow.
