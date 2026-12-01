---
name: ui-development
description: Work on the NAMBerry JUCE editor — tabs, hardware components, APVTS attachments, custom controls, Post EQ, snapshots and embedded assets. Use when changing PluginEditor or UI behavior.
---

# UI development

Reference: [`docs/ui.md`](../docs/ui.md).

## Where the UI lives

- `src/PluginEditor.h` — class declarations.
- `src/PluginEditor.cpp` — everything else. Large and intentionally JUCE-native.
- `tests/ui_snapshot.cpp` — headless render + interaction checks.

Private helpers belong in an anonymous namespace in `PluginEditor.cpp` unless
they are shared.

## Ground rules

- Use `juce::` explicitly. Do not introduce Qt/QML or a web view.
- Follow the palette constants: `kBg`, `kPanel`, `kPanelLine`, `kAccent`,
  `kText`, `kTextDim`.
- Use the existing `HardwareLookAndFeel`, `SectionPanel`, pedal/amp/rack visual
  units.
- Owning components use `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR`.
- The editor opens on the **Amp** tab.
- Keep the seven-tab order: Pre FX, Envelope/Phase, Boost, Amp, IR, Post EQ,
  Post FX.

## Standard controls

Use APVTS attachments:

```cpp
juce::Slider slider;
std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
// attachment = std::make_unique<...> (apvts, "paramId", slider);
```

Bools use `ButtonAttachment`. This handles automation and state automatically.

## Custom controls

If a control is not an APVTS attachment:

- poll `apvts.getRawParameterValue("id")->load()` on the editor timer (~30 Hz),
- update cached visual state,
- on mouse/keyboard change, call `beginChangeGesture()`, write the parameter,
  then `endChangeGesture()`,
- never write parameters from `paint()`.

Host automation can move the parameter without a mouse event, so the timer poll
is mandatory.

## Tabs and section bypass

- Right-click a tab toggles its section bypass parameter.
- The icon dims and shows a red LED.
- Envelope/Phase and Boost group bypasses must preserve child pedal bypass
  values.
- Do not implement group bypass by writing child parameters.

## Post EQ

`PostEqEditor` owns:

- the response graph (`PostEqGraph`),
- eight draggable nodes,
- HPF/LPF handles,
- `PostEqBoostSlider`, `PostEqQSlider`,
- `PostEqTypeSelector` with `PostEqTypeLow`, `PostEqTypeHigh`,
  `PostEqTypeBand`,
- Flat and Bypass.

Rules:

- Dragging changes frequency/gain; wheel changes Q.
- Double-click flattens a band and draws a hollow OFF node; double-click restores
  the previous gain.
- The focused-band knobs retarget; for HPF/LPF, Q edits the filter and Boost is
  inactive.
- The graph and audio share `PostAmpEQ::getResponseDb()`. Change both together.
- Update `tests/ui_snapshot.cpp` coordinates if the panel geometry changes.

## File screens and popups

- `AmpScreen`, `ModelScreen`, `IrScreen0/1` open `FilePopup`.
- The popup shows `..`, folders, then matching files; `Esc` or a tap elsewhere
  closes it.
- The browsed folder becomes the loader's next starting folder.
- Drag-and-drop accepts `.nam` and IR files.

Keep component names stable: the snapshot test finds them by `setName()`.

## Performance mode

`reducedMotion` (“Performance”) must stop:

- panel hover-glow animations and their timers,
- decorative section timers,
- the live Post EQ FFT and repaints,
- the audio-thread spectrum tap (handled in the processor),
- the tuner strobe bands.

Audio quality must not change.

## Embedded assets

- SVGs must be path-only. **No `<text>`** — JUCE builds a `juce::Font` from
  `font-family`, and a missing system font can crash in `paint()`.
- Convert lettering to paths or use an embedded TTF.
- CI rejects `<text` in `src/*.svg`.
- Do not add screenshots or generated images to git.

## Snapshot workflow

```bash
cmake --build build-standalone --target NAMBerryUiSnapshot -j"$(nproc)"

xvfb-run -a -s "-screen 0 1280x800x24" \
  ./build-standalone/NAMBerryUiSnapshot_artefacts/Release/NAMBerryUiSnapshot \
  /tmp/opencode/namberry-ui
```

Then open the PNGs. The tool also fails on interaction regressions:

- editor must open on the Amp tab,
- no tab may overflow the default viewport,
- IR polarity click,
- amp/IR folder popups,
- Post EQ drag/wheel/double-click/knobs/type switch,
- grouped tab right-click preserves child bypasses.

If layout geometry changes, recalculate the coordinates in the test. If a
component name changes, update the lookup.

## Common pitfalls

- A custom control does not follow host automation (missing timer poll).
- A custom write has no gestures (dirty automation).
- A group bypass writes child parameters.
- The typeface is null because an SVG used `<text>`.
- A tab overflows at 1280×720.
- A new timer keeps running in Performance mode.
- The snapshot test finds a stale component name.
- A parameter attachment outlives the slider (member order).

## Related

- [Feature implementation](feature-implementation.md)
- [Testing](testing.md)
- [Signal chain](signal-chain.md)
