import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

ColumnLayout {
    id: eq
    required property QtObject controller
    required property color ink
    required property color surface
    property bool compact: false
    readonly property bool dense: compact || width < 820
    readonly property bool dark: ink.hslLightness > surface.hslLightness
    readonly property var band: controller.bands[bank.selected] || ({})
    readonly property var types: ["peak", "lowShelf", "highShelf", "lowPass", "highPass",
                                  "notch", "bandPass", "allPass"]
    readonly property real upperHz: Math.min(20000, controller.sampleRate / 2 - 1)
    readonly property int controlHeight: dense ? 28 : 34
    spacing: compact ? 8 : 12
    enabled: controller.daemonConnected

    component Label: Text {
        color: eq.ink
        font.pixelSize: eq.dense ? 11 : 13
        textFormat: Text.PlainText
    }
    component Button: FlatButton {
        ink: eq.ink
        compact: eq.dense
        implicitHeight: eq.controlHeight
    }
    component Picker: FlatPicker {
        ink: eq.ink
        surface: eq.surface
        compact: eq.dense
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: eq.compact ? 90 : 140
        Layout.minimumHeight: eq.compact ? 90 : 76
        color: Brand.tint(eq.ink, 0.045)
        radius: 5
        clip: true
        Canvas {
            id: plot
            objectName: "responseCanvas"
            anchors.fill: parent
            anchors.margins: eq.compact ? 6 : 10
            readonly property var points: eq.controller.response
            readonly property var spectrum: visible ? eq.controller.spectrum : []
            readonly property int selection: bank.selected
            readonly property color line: eq.dark ? Brand.track : Brand.blue
            readonly property real range: 15
            // Leave room for the entire handle at 20 Hz and 20 kHz.
            readonly property real edge: 5
            readonly property real span: Math.max(1, width - 2 * edge)
            onPointsChanged: requestPaint()
            onSpectrumChanged: requestPaint()
            onSelectionChanged: requestPaint()
            onLineChanged: requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            function xAt(hz) {
                return edge + Math.log(Math.min(eq.upperHz, Math.max(20, hz)) / 20)
                    / Math.log(eq.upperHz / 20) * span
            }
            function yAt(db) {
                return height * (0.5 - Math.max(-range, Math.min(range, db)) / (2 * range))
            }
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                ctx.lineWidth = 1
                for (let db = -12; db <= 12; db += 6) {
                    ctx.strokeStyle = Brand.tint(eq.ink, db === 0 ? 0.24 : 0.09)
                    ctx.beginPath()
                    ctx.moveTo(0, yAt(db))
                    ctx.lineTo(width, yAt(db))
                    ctx.stroke()
                }
                ctx.fillStyle = Brand.tint(line, 0.23)
                for (let i = 0; i < spectrum.length; ++i) {
                    const bar = span / spectrum.length
                    const amplitude = height * Math.max(0, Math.min(1, (spectrum[i] + 90) / 90))
                    ctx.fillRect(edge + i * bar, height - amplitude, Math.max(1, bar - 2), amplitude)
                }
                ctx.lineWidth = 2
                ctx.strokeStyle = line
                ctx.beginPath()
                for (let j = 0; j < points.length; ++j) {
                    const x = edge + j / (points.length - 1) * span
                    if (j === 0) ctx.moveTo(x, yAt(points[j]))
                    else ctx.lineTo(x, yAt(points[j]))
                }
                ctx.stroke()
                const bands = eq.controller.bands
                for (let k = 0; k < bands.length; k++) {
                    const b = bands[k]
                    ctx.beginPath()
                    ctx.arc(xAt(b.freq), yAt(b.gain), k === selection ? 5 : 3, 0, 2 * Math.PI)
                    ctx.fillStyle = b.enabled === false ? Brand.tint(eq.ink, 0.3)
                                      : k === selection ? eq.ink : line
                    ctx.fill()
                }
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.CrossCursor
                onPressed: mouse => {
                    let nearest = Infinity
                    const bands = eq.controller.bands
                    for (let i = 0; i < bands.length; ++i) {
                        const distance = Math.hypot(plot.xAt(bands[i].freq) - mouse.x,
                                                    plot.yAt(bands[i].gain) - mouse.y)
                        if (distance < nearest) {
                            nearest = distance
                            bank.selected = i
                        }
                    }
                }
                onPositionChanged: mouse => {
                    if (!pressed || !bank.bandCount) return
                    const fraction = Math.max(0, Math.min(1, (mouse.x - plot.edge) / plot.span))
                    const hz = Math.round(20 * Math.pow(eq.upperHz / 20, fraction))
                    const db = Math.max(-12, Math.min(12, (0.5 - mouse.y / height) * 2 * plot.range))
                    eq.controller.setBandPoint(bank.selected, hz, Math.round(db * 10) / 10)
                }
            }
        }
        Label {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 5
            text: qsTr("%1 Hz response").arg(eq.controller.sampleRate)
            color: Brand.tint(eq.ink, 0.75)
            font.pixelSize: eq.compact ? 9 : 11
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: eq.dense ? 4 : 6
        Repeater {
            model: [10, 15, 31]
            Button {
                required property int modelData
                label: String(modelData)
                active: bank.bandCount === modelData
                Accessible.name: qsTr("%1 bands").arg(modelData)
                onClicked: {
                    bank.selected = 0
                    eq.controller.setBandLayout(modelData)
                }
            }
        }
        Button {
            label: eq.dense ? "+ Band" : qsTr("Add band")
            enabledBtn: bank.bandCount < 64
            onClicked: eq.controller.addBand(bank.bandCount, 1000, 0, 1.41, "peak")
        }
        Button {
            label: eq.dense ? "− Band" : qsTr("Remove band")
            enabledBtn: bank.bandCount > 1
            onClicked: eq.controller.removeBand(bank.selected)
        }
        Button { label: "×0.8"; Accessible.name: qsTr("Compress"); onClicked: eq.controller.scaleBands(0.8) }
        Button { label: "×1.25"; Accessible.name: qsTr("Expand"); onClicked: eq.controller.scaleBands(1.25) }
        Button { label: qsTr("Flat"); onClicked: eq.controller.selectPreset("Flat") }
        Item { Layout.fillWidth: true }
        Button {
            visible: bank.pageCount > 1
            label: "‹"
            Accessible.name: qsTr("Previous bands")
            enabledBtn: bank.page > 0
            onClicked: bank.selectPage(bank.page - 1)
        }
        Label { visible: bank.pageCount > 1; text: (bank.page + 1) + " / " + bank.pageCount }
        Button {
            visible: bank.pageCount > 1
            label: "›"
            Accessible.name: qsTr("Next bands")
            enabledBtn: bank.page + 1 < bank.pageCount
            onClicked: bank.selectPage(bank.page + 1)
        }
        Label { visible: !eq.dense && bank.pageCount === 1; text: qsTr("A/B slots") }
        Repeater {
            model: ["A", "B", "C", "D"]
            Button {
                required property string modelData
                required property int index
                readonly property int slotId: index + 1
                objectName: "slot" + slotId
                label: modelData
                active: !!eq.controller.state.slots?.[String(slotId)]
                Accessible.name: qsTr("Slot %1").arg(slotId)
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.delay: 450
                Controls.ToolTip.text: qsTr("Click to recall or save an empty slot. Right-click to replace.")
                onClicked: active ? eq.controller.recallSlot(slotId) : eq.controller.storeSlot(slotId)
                onRightClicked: eq.controller.storeSlot(slotId)
                onPressAndHold: eq.controller.storeSlot(slotId)
            }
        }
    }

    BandBank {
        id: bank
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: eq.compact ? 158 : 208
        Layout.minimumHeight: eq.compact ? 158 : 130
        controller: eq.controller
        ink: eq.ink
        surface: eq.surface
        compact: eq.compact || height < 190
        detailed: true
    }

    component NumberField: FlatNumber {
        ink: eq.ink
        compact: eq.dense
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: eq.dense ? 5 : 9
        Label {
            text: qsTr("Band %1").arg(bank.selected + 1)
            font.bold: true
        }
        Button {
            readonly property bool bandOn: eq.band.enabled !== false
            active: true
            activeColor: bandOn ? Brand.onGreen : Brand.offRed
            label: bandOn ? qsTr("On") : qsTr("Off")
            onClicked: eq.controller.setBandEnabled(bank.selected, !bandOn)
        }
        Label { text: qsTr("Hz") }
        NumberField {
            objectName: "frequencyEditor"
            unit: qsTr("Frequency")
            number: eq.band.freq || 0
            minimum: 20
            maximum: 20000
            onEntered: v => eq.controller.setFrequency(bank.selected, v)
        }
        Label { text: qsTr("dB") }
        NumberField {
            objectName: "gainEditor"
            unit: qsTr("Gain")
            number: eq.band.gain || 0
            minimum: -12
            maximum: 12
            onEntered: v => eq.controller.setBand(bank.selected, v)
        }
        Label { text: qsTr("Q") }
        NumberField {
            objectName: "qEditor"
            unit: qsTr("Q")
            number: eq.band.q || 1.41
            minimum: 0.1
            maximum: 20
            onEntered: v => eq.controller.setQ(bank.selected, v)
        }
        Picker {
            Accessible.name: qsTr("Filter")
            Layout.preferredWidth: eq.dense ? 106 : 134
            model: eq.types
            currentIndex: model.indexOf(eq.band.type || "peak")
            onActivated: eq.controller.setBandType(bank.selected, currentText)
        }
        Picker {
            Accessible.name: qsTr("Channel")
            Layout.preferredWidth: eq.dense ? 76 : 96
            model: [qsTr("All")].concat(eq.controller.state.channelPositions || ["FL", "FR"])
            readonly property int channel: eq.band.channel ?? -1
            readonly property var speakers: [-1].concat(eq.controller.state.channelIndices || [0, 1])
            currentIndex: speakers.indexOf(channel)
            displayText: currentIndex < 0 ? qsTr("Ch %1").arg(channel + 1) : currentText
            onActivated: index => eq.controller.setBandChannel(bank.selected, speakers[index])
        }
    }
}
