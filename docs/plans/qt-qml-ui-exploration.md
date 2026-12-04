# NAMberry UI Implementation Plan

> **Historical design record.** The shipped editor is native JUCE. Current UI
> behavior is documented in [`docs/ui.md`](../ui.md); this file records the
> earlier Qt/QML exploration and should not be used as an implementation guide.
>
> **Implementation note:** the shipped editor is JUCE, not Qt/QML. This document
> is retained as the earlier UI exploration. The current Post EQ is a JUCE
> component (`PostEqEditor`) that fills a rack panel with a live 8-band response
> graph, draggable band nodes, draggable HPF/LPF handles, wheel-adjusted Q, a
> per-band curve-type switch in the focus strip, a Flat button and a bypass
> toggle. The QML component sketches below are historical and are not part of
> the build.
>
> **2026 UI refresh:** the editor now uses a light studio palette built on white
> and the NAMberry brand indigo (`#0E0052`) with high-contrast lettering and one
> distinct die-cast colour per effect. The header is light too, with the coloured
> wordmark. The hardware rendering returned in an improved form: realistic
> stompbox pedals (screen-printed titles, 3D die-cast enclosures, metal knobs
> with chassis-coloured arcs/pointers, LEDs with glow halos, footswitches) on Pre
> FX, Envelope/Phase, Boost and Post FX, an amplifier head on the Amp tab (tolex,
> gold faceplate, grille cloth with the model display, jewel pilot light), and
> brushed-aluminium rack units for the Post EQ and the IR cabinet loader. The tab
> bar is centred in a bottom control row that also carries **Input Gain** at the left
> end and **Room** / **Master** at the right end. The editor opens on the **Amp**
> tab. Cabinet and reverb IR rows carry a **Ø** polarity toggle. Filenames, the
> tuner and the EQ graph use dark LCD readouts for visibility on every chassis
> colour. The Post EQ interaction model and the set of stable component names used
> by the headless snapshot test were preserved.

This document describes the visual language and interaction model for the **NAMberry** plugin editor: a grounded, playful, stompbox-inspired interface built around a clear signal flow. The editor must feel like a tiny pedalboard and amp stack, not a dense rack of controls.

## Design Direction

### Core visual language
- Every effect block reads like a physical pedal.
- Controls sit on the top half of each pedal card.
- The bottom half is a stomp switch area with a larger bypass toggle.
- The tab order follows the broad signal flow: Pre FX → Envelope/Phase → Boost → Amp → IR → Post EQ → Post FX.
- The amp section is a single amp-style block with a grille, control caps, and simplified knob layout.
- The UI is intentionally simple, readable, and fun without sacrificing usability.
- The design is inspired by classic amp front panels: dark metal chassis, centered grille, bright white labels, and a clean horizontal control row.

### Pedal card pattern
- Dark metal chassis with subtle highlight rings.
- Top area holds the knob/slider controls.
- Bottom area is a large bypass stomp pad.
- Bypass state changes the pad colour and glow.
- The card title sits in a compact lens label above the controls.

### Amp pattern
- A rectangular amp body with a perforated grille pattern.
- The preamp tone controls are represented as top-mounted knobs.
- Gain, Bass, Mid, Treble, Presence, Depth, and Output are laid out in a compact horizontal band.
- A wide model display is centred on the grille, with previous/next arrows flanking it and the **LOAD** button underneath.
- The bypass switch sits as the amp’s footswitch below the control row.
- The overall composition is intentionally similar to a hardware amp front panel: wide dark body, bright metal details, and white labeling that feels premium and tactile.

### Post EQ pattern
- A single full-width rack panel rather than a grid of knobs.
- A dark inset screen shows the summed EQ response from 20 Hz to 20 kHz.
- Eight colour-coded, numbered nodes sit on the curve. Dragging changes frequency and gain; the wheel changes Q. Double-clicking a node flattens it (gain 0 dB) and draws it as a hollow outline to show the band is inactive.
- A narrow focus strip on the right holds one **Boost** and one **Q** knob plus a three-way **LOW / HIGH / BAND** curve switch. They always edit the focused band, so the panel needs only a single set of knobs; with an HPF/LPF focused, Q edits the filter and Boost and the curve switch are inactive.
- HPF and LPF handles sit along the bottom of the graph and are dragged horizontally.
- The top bar names the focused band and its frequency, with **Flat** and **Bypass** controls on the right.
- The graph and readout update from host automation as well as mouse input.
- The panel stretches with the window; the graph row absorbs leftover height.

### MIDI learn (current JUCE UI)
- The header **MIDI** button (beside **PRESET**) lists every parameter grouped by effect section; right-clicking any knob or footswitch offers the same learn/unmap actions for just that control.
- While learn is armed, the first CC received binds to the armed parameter and the control follows the controller; the button highlights until the binding lands.
- Mapped controls show a small indigo dot in the top-right corner.

This is the current target design for the JUCE editor implementation.

---

## 1. Architectural Overview & Qt Integration

Using Qt 6 / QML allows for hardware-accelerated, high-DPI responsive graphics with a clean separation between the audio/DSP domain and the user interface.


```

┌─────────────────────────────────────────────────────────┐
│                      Qt 6 / QML UI                      │
│   (Custom Rotary Knobs, Visual EQs, File Drop, Tabs)    │
└───────────────────────────┬─────────────────────────────┘
│ Q_PROPERTY / Signal-Slot / QAbstractItemModel
┌───────────────────────────▼─────────────────────────────┐
│                 NAMberry C++ GUI Bridge                 │
│         (QtParamBridge / PresetManager / DragDrop)      │
└───────────────────────────┬─────────────────────────────┘
│ Atomic / Lock-Free Sync
┌───────────────────────────▼─────────────────────────────┐
│                 C++ Real-Time DSP Engine                │
│    (NAM Core, 4-Slot IR, MultiBand EQs, FX Modules)     │
└─────────────────────────────────────────────────────────┘

```

### Key Technical Strategies
* **Hardware Acceleration**: QML uses Scene Graph (RHI) to offload custom rendering (e.g., EQ curves, meters) to Vulkan, Metal, Direct3D 11/12, or OpenGL.
* **Thread Isolation**: The QML engine runs entirely on the GUI thread. Real-time safe C++ structures communicate parameter changes atomically without locking the audio thread.
* **Declarative Styling**: Modular QML controls with custom state triggers for bypass, active indicators, and drag-and-drop hit boxes.

---

## 2. Directory Structure


```

ui/
├── CMakeLists.txt
├── main.qml
├── qml.qrc
├── components/
│   ├── Knob.qml
│   ├── ToggleSwitch.qml
│   ├── MultiBandEqGraph.qml
│   ├── IrSlotControl.qml
│   ├── NamDropArea.qml
│   └── Meter.qml
├── views/
│   ├── PreChainView.qml
│   ├── AmpCabView.qml
│   └── PostFxView.qml
└── cpp_bridge/
├── QtParamBridge.h
├── QtParamBridge.cpp
├── FileDropHandler.h
└── FileDropHandler.cpp

```

---

## 3. C++ / QML Parameter Bridge

The C++ bridge exposes plugin parameters to QML using `QObject`, `Q_PROPERTY`, and reactive signals.

### 3.1 `QtParamBridge.h`

```cpp
#pragma once

#include <QObject>
#include <QVariantMap>

class QtParamBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(float ampGain READ ampGain WRITE setAmpGain NOTIFY ampGainChanged)
    Q_PROPERTY(float ampPresence READ ampPresence WRITE setAmpPresence NOTIFY ampPresenceChanged)
    Q_PROPERTY(float ampDepth READ ampDepth WRITE setAmpDepth NOTIFY ampDepthChanged)
    Q_PROPERTY(float ampOutput READ ampOutput WRITE setAmpOutput NOTIFY ampOutputChanged)

public:
    explicit QtParamBridge(QObject *parent = nullptr);

    float ampGain() const { return m_ampGain; }
    float ampPresence() const { return m_ampPresence; }
    float ampDepth() const { return m_ampDepth; }
    float ampOutput() const { return m_ampOutput; }

public slots:
    void setAmpGain(float value);
    void setAmpPresence(float value);
    void setAmpDepth(float value);
    void setAmpOutput(float value);
    void loadNamModel(const QString &filePath);
    void loadIrFile(int slotIndex, const QString &filePath);

signals:
    void ampGainChanged(float value);
    void ampPresenceChanged(float value);
    void ampDepthChanged(float value);
    void ampOutputChanged(float value);
    void namModelLoaded(const QString &fileName);
    void irFileLoaded(int slotIndex, const QString &fileName);

private:
    float m_ampGain { 0.5f };
    float m_ampPresence { 0.5f };
    float m_ampDepth { 0.5f };
    float m_ampOutput { 0.8f };
};

```

---

## 4. Custom QML Components

### 4.1 Custom Rotary Knob (`ui/components/Knob.qml`)

```qml
import QtQuick 2.15
import QtQuick.Controls 2.15

Item {
    id: root

    property real value: 0.0          // 0.0 to 1.0
    property real minimumValue: 0.0
    property real maximumValue: 1.0
    property string label: "KNOB"
    property color accentColor: "#06b6d4"

    width: 70
    height: 90

    signal valueModified(real newValue)

    // Outer Track & Pointer
    Canvas {
        id: canvas
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        width: 60
        height: 60

        onPaint: {
            var ctx = getContext("2d");
            ctx.reset();

            var cx = width / 2;
            var cy = height / 2;
            var radius = 24;

            var startAngle = 0.75 * Math.PI;
            var endAngle = 2.25 * Math.PI;
            var currentAngle = startAngle + (root.value - root.minimumValue) / 
                               (root.maximumValue - root.minimumValue) * (endAngle - startAngle);

            // Background Arc
            ctx.beginPath();
            ctx.arc(cx, cy, radius, startAngle, endAngle, false);
            ctx.lineWidth = 4;
            ctx.strokeStyle = "#27272a";
            ctx.stroke();

            // Value Active Arc
            ctx.beginPath();
            ctx.arc(cx, cy, radius, startAngle, currentAngle, false);
            ctx.lineWidth = 4;
            ctx.strokeStyle = root.accentColor;
            ctx.stroke();

            // Rotary Cap Background
            ctx.beginPath();
            ctx.arc(cx, cy, radius - 6, 0, 2 * Math.PI, false);
            ctx.fillStyle = "#18181b";
            ctx.fill();
            ctx.lineWidth = 1;
            ctx.strokeStyle = "#3f3f46";
            ctx.stroke();

            // Pointer Line
            ctx.beginPath();
            ctx.moveTo(cx, cy);
            ctx.lineTo(cx + (radius - 8) * Math.cos(currentAngle), 
                       cy + (radius - 8) * Math.sin(currentAngle));
            ctx.lineWidth = 2;
            ctx.strokeStyle = root.accentColor;
            ctx.stroke();
        }

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
    }

    // Interactive Drag Region
    MouseArea {
        anchors.fill: canvas
        property real lastY: 0

        onPressed: lastY = mouseY
        onPositionChanged: {
            if (pressed) {
                var dy = lastY - mouseY;
                var step = (root.maximumValue - root.minimumValue) / 200.0;
                var newVal = Math.max(root.minimumValue, Math.min(root.maximumValue, root.value + dy * step));
                if (newVal !== root.value) {
                    root.value = newVal;
                    root.valueModified(newVal);
                    canvas.requestPaint();
                }
                lastY = mouseY;
            }
        }
    }

    // Label Text
    Text {
        anchors.top: canvas.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: 4
        text: root.label
        color: "#a1a1aa"
        font.pixelSize: 10
        font.bold: true
    }
}

```

---

### 4.2 NAM Drop Target & Loader Box (`ui/components/NamDropArea.qml`)

```qml
import QtQuick 2.15
import QtQuick.Controls 2.15

Rectangle {
    id: dropZone
    width: 280
    height: 90
    radius: 8
    color: dropArea.containsDrag ? "#27272a" : "#18181b"
    border.color: dropArea.containsDrag ? "#06b6d4" : "#3f3f46"
    border.width: 1

    property string currentModelName: "No .nam model loaded"

    signal fileDropped(string filePath)

    Column {
        anchors.centerIn: parent
        spacing: 6

        Text {
            text: "⚡ NAM MODEL LOADER"
            color: "#06b6d4"
            font.bold: true
            font.pixelSize: 11
            anchors.horizontalCenter: parent.horizontalCenter
        }

        Text {
            text: dropZone.currentModelName
            color: "#f4f4f5"
            font.pixelSize: 12
            elide: Text.ElideMiddle
            width: dropZone.width - 20
            horizontalAlignment: Text.AlignHCenter
        }

        Text {
            text: "Drag & Drop .nam file here"
            color: "#71717a"
            font.pixelSize: 10
            anchors.horizontalCenter: parent.horizontalCenter
        }
    }

    DropArea {
        id: dropArea
        anchors.fill: parent
        keys: ["text/uri-list"]

        onDropped: (drop) => {
            if (drop.hasUrls) {
                var url = drop.urls[0];
                if (url.endsWith(".nam")) {
                    dropZone.fileDropped(url);
                    dropZone.currentModelName = url.substring(url.lastIndexOf('/') + 1);
                }
            }
        }
    }
}

```

---

## 5. Main Application View & Layout Container

### 5.1 `ui/main.qml`

```qml
import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

import "components"
import "views"

Window {
    width: 960
    height: 640
    visible: true
    title: "NAMberry - High Performance Amp & FX Suite"
    color: "#09090b"

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header Navigation Bar
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 50
            color: "#18181b"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16

                Text {
                    text: "NAMBERRY"
                    color: "#ffffff"
                    font.bold: true
                    font.pixelSize: 16
                    font.letterSpacing: 2
                }

                Item { Layout.fillWidth: true }

                // Workspace Selector Tabs
                TabBar {
                    id: tabBar
                    background: Rectangle { color: "transparent" }

                    TabButton { text: "PRE-FX & TUNER" }
                    TabButton { text: "AMP & CAB" }
                    TabButton { text: "POST-FX" }
                }
            }
        }

        // View Stack
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: tabBar.currentIndex

            PreChainView {}
            AmpCabView {}
            PostFxView {}
        }
    }
}

```

---

## 6. Real-Time Performance & Threading Guidelines

1. **GUI vs Audio Isolation**: Never perform file parsing or allocation inside QML signal handlers directly affecting the audio loop. Pass file strings to `QtParamBridge`, which triggers background loading threads.
2. **Atomic Parameter Sync**: Map values modified in `Knob.qml` to `std::atomic<float>` buffers inside your C++ DSP engine.
3. **Canvas Redraw Batching**: Use `requestPaint()` only when mouse positions actually change values to maintain low GPU overhead during high audio performance.
