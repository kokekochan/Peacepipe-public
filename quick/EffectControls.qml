import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand
import "Effects.js" as Effects

ColumnLayout {
    id: editor
    required property QtObject controller
    required property var effect
    required property color ink
    required property color surface
    property bool compact: false
    readonly property string type: effect?.type || ""
    readonly property var params: effect?.params || ({})
    readonly property var positions: controller.state.channelPositions || ["FL", "FR"]
    readonly property int rowHeight: compact ? 24 : 32
    signal editEq()
    spacing: compact ? 4 : 7

    function setParam(key, value) {
        controller.setEffectParam(effect.id, key, value)
    }
    function setChannel(key, index, value) {
        const updated = (params[key] || []).slice()
        while (updated.length <= index) updated.push(key === "invert" ? false : 0)
        updated[index] = value
        setParam(key, updated)
    }

    component Caption: Text {
        color: editor.ink
        font.pixelSize: editor.compact ? 11 : 13
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }
    component Action: FlatButton {
        ink: editor.ink
        compact: editor.compact
        implicitHeight: editor.rowHeight
    }
    component ChannelPicker: FlatPicker {
        ink: editor.ink
        surface: editor.surface
        compact: editor.compact
        Layout.preferredWidth: editor.compact ? 78 : 92
        model: editor.positions
        readonly property int speaker: editor.controller.state.channelIndices?.[currentIndex]
                                      ?? Math.max(0, currentIndex)
    }
    component Parameter: RowLayout {
        id: line
        required property string title
        required property real current
        required property real low
        required property real high
        required property real step
        signal edited(real number)
        spacing: 8
        Layout.fillWidth: true
        Caption {
            text: line.title
            Layout.preferredWidth: editor.compact ? 108 : 150
        }
        FlatSlider {
            Layout.fillWidth: true
            Layout.minimumWidth: 42
            compact: editor.compact
            ink: editor.ink
            surface: editor.surface
            Accessible.name: line.title
            from: line.low
            to: line.high
            stepSize: line.step
            value: line.current
            onMoved: line.edited(Number(value.toFixed(3)))
        }
        FlatNumber {
            ink: editor.ink
            compact: editor.compact
            unit: line.title
            number: line.current
            minimum: line.low
            maximum: line.high
            Layout.fillWidth: false
            Layout.preferredWidth: editor.compact ? 58 : 78
            Layout.preferredHeight: editor.rowHeight
            onEntered: number => line.edited(number)
        }
    }

    Action {
        visible: editor.type === "eq"
        label: qsTr("Edit equalizer")
        active: true
        onClicked: editor.editEq()
    }
    Repeater {
        model: Effects.parameters(editor.type)
        Parameter {
            required property var modelData
            objectName: "effect_" + (editor.effect?.id || "") + "_" + modelData.key
            title: Effects.paramLabel(modelData.key)
            low: modelData.min
            high: modelData.max
            step: modelData.step
            current: editor.params[modelData.key] ?? modelData.def
            onEdited: value => editor.setParam(modelData.key, value)
        }
    }

    // One selector per axis keeps the full 8x8 matrix usable in the panel.
    ColumnLayout {
        id: channels
        visible: editor.type === "channel"
        Layout.fillWidth: true
        spacing: editor.spacing
        readonly property int output: destination.speaker
        readonly property int input: source.speaker
        readonly property int cell: output * 8 + input
        readonly property var matrix: editor.params.matrix || []
        function setWeight(weight) {
            const updated = matrix.length ? matrix.slice() : Array(64).fill(0)
            if (!matrix.length)
                for (let i = 0; i < 8; ++i) updated[i * 8 + i] = 1
            updated[cell] = weight
            editor.setParam("matrix", updated)
        }
        RowLayout {
            Caption { text: qsTr("Output") }
            ChannelPicker { id: destination; Accessible.name: qsTr("Output channel") }
            Action {
                label: qsTr("Invert")
                active: !!editor.params.invert?.[channels.output]
                onClicked: editor.setChannel("invert", channels.output, !active)
            }
            Action {
                label: qsTr("Swap L/R")
                active: !!editor.params.swap
                enabledBtn: editor.positions.length >= 2
                onClicked: editor.setParam("swap", !active)
            }
        }
        Parameter {
            title: qsTr("Gain (dB)")
            low: -60; high: 60; step: 0.1
            current: editor.params.gainsDb?.[channels.output] || 0
            onEdited: value => editor.setChannel("gainsDb", channels.output, value)
        }
        Parameter {
            title: qsTr("Delay (ms)")
            low: 0; high: 250; step: 0.1
            current: editor.params.delayMs?.[channels.output] || 0
            onEdited: value => editor.setChannel("delayMs", channels.output, value)
        }
        RowLayout {
            Caption { text: qsTr("Input") }
            ChannelPicker { id: source; Accessible.name: qsTr("Input channel") }
            Action {
                label: qsTr("Reset matrix")
                enabledBtn: channels.matrix.length > 0
                onClicked: editor.setParam("matrix", [])
            }
        }
        Parameter {
            title: source.currentText + " → " + destination.currentText
            low: -4; high: 4; step: 0.01
            current: channels.matrix.length ? channels.matrix[channels.cell] || 0
                     : channels.input === channels.output ? 1 : 0
            onEdited: value => channels.setWeight(value)
        }
    }

    ColumnLayout {
        visible: editor.type === "convolution"
        Layout.fillWidth: true
        RowLayout {
            Layout.fillWidth: true
            Controls.TextField {
                id: path
                Layout.fillWidth: true
                placeholderText: qsTr("Impulse response WAV path")
                text: editor.params.irPath || ""
                color: editor.ink
                placeholderTextColor: Brand.tint(editor.ink, 0.75)
                selectionColor: Brand.blue
                selectedTextColor: "white"
                background: Rectangle {
                    color: Brand.tint(editor.ink, 0.08)
                    border.color: path.activeFocus ? editor.ink : Brand.tint(editor.ink, 0.22)
                    radius: 4
                }
            }
            Action {
                label: qsTr("Load IR")
                enabledBtn: !!path.text.trim()
                onClicked: editor.controller.setConvolutionIr(editor.effect.id, path.text.trim())
            }
        }
        Caption {
            Layout.fillWidth: true
            text: editor.params.irFrames
                ? qsTr("%1 frames @ %2 Hz, %3 channels").arg(editor.params.irFrames)
                      .arg(editor.params.irRate).arg(editor.params.irChannels)
                : qsTr("No IR loaded")
        }
    }
}
