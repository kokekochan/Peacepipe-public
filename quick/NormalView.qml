import QtQuick
import QtQuick.Layouts
import "Brand.js" as Brand

// Both clients bind to the same daemon state. No private EQ or preset copy.
Item {
    id: view
    objectName: "normalView"
    required property QtObject controller
    required property AudioDevices devices
    required property color ink
    required property color surface
    property bool compact: false
    signal openWindowRequested()
    readonly property int controlHeight: compact ? 28 : 36
    readonly property color subtle: Brand.tint(ink, 0.76)
    readonly property var sink: devices.currentSink
    readonly property bool editable: controller.daemonConnected && controller.bands.length > 0
    readonly property bool extraEffects: controller.effects.some(e => e.enabled && e.type !== "eq")
    readonly property bool eqStageOff: bank.eqStageOff
    readonly property string notice: controller.lastError || devices.status
        || (eqStageOff ? qsTr("EQ stage off in Advanced")
            : extraEffects && controller.eqEnabled ? qsTr("Advanced effects active") : "")
    implicitHeight: (compact ? 340 : 480) + (notice.length > 0 || bank.pageCount > 1 ? 38 : 0)

    component Caption: Text {
        color: view.ink
        font.pixelSize: view.compact ? 12 : 14
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }

    component Action: FlatButton {
        ink: view.ink
        implicitHeight: view.controlHeight
        font.pixelSize: view.compact ? 11 : 13
    }

    component Picker: FlatPicker {
        ink: view.ink
        surface: view.surface
        compact: view.compact
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: view.compact ? 10 : 18

        RowLayout {
            Layout.fillWidth: true
            spacing: view.compact ? 9 : 12
            Item {
                implicitWidth: view.compact ? 30 : 40
                implicitHeight: implicitWidth
                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    source: Qt.resolvedUrl("peacepipe.svg")
                    sourceSize: Qt.size(48, 48)
                    fillMode: Image.PreserveAspectFit
                }
            }
            Caption {
                text: qsTr("Peacepipe")
                font.pixelSize: view.compact ? 17 : 23
                font.bold: true
            }
            Item { Layout.fillWidth: true }
            RecordButton {
                objectName: "normalRecord"
                ink: view.ink
                devices: view.devices
                compact: view.compact
                implicitHeight: view.controlHeight
            }
            ViewMode {
                controller: view.controller
                ink: view.ink
                compact: view.compact
            }
            Action {
                visible: view.compact
                label: qsTr("Window")
                onClicked: view.openWindowRequested()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Caption { text: qsTr("Output"); color: view.subtle }
            OutputPicker {
                id: outputPicker
                objectName: "outputPicker"
                Layout.fillWidth: true
                Layout.preferredWidth: 250
                Layout.minimumWidth: 125
                devices: view.devices
                compact: view.compact
                ink: view.ink
                surface: view.surface
            }
            FlatSlider {
                id: volume
                objectName: "outputVolume"
                Layout.fillWidth: true
                Layout.preferredWidth: 150
                Layout.minimumWidth: 90
                enabled: outputPicker.enabled
                Accessible.name: qsTr("Output volume")
                from: 0
                to: view.devices.volumeLimit
                stepSize: 0.01
                value: view.devices.volume(view.sink)
                onMoved: view.devices.setVolume(view.sink, value)
                ink: view.ink
                surface: view.surface
            }
            Caption {
                Layout.preferredWidth: view.compact ? 40 : 48
                horizontalAlignment: Text.AlignRight
                text: Math.round(view.devices.volume(view.sink) * 100) + "%"
            }
            Action {
                objectName: "outputMute"
                Layout.preferredWidth: view.compact ? 70 : 82
                enabledBtn: outputPicker.enabled
                active: !!view.sink?.muted
                label: active ? qsTr("Unmute") : qsTr("Mute")
                onClicked: view.controller.setNodeMuted(view.sink.id, !view.sink.muted)
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Brand.tint(view.ink, 0.12) }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Caption {
                text: qsTr("Equalizer")
                font.pixelSize: view.compact ? 14 : 18
                font.bold: true
            }
            EqButton {
                objectName: "normalBypass"
                ink: view.ink
                devices: view.devices
                compact: view.compact
                implicitHeight: view.controlHeight
            }
            Item { Layout.fillWidth: true }
            Caption { text: qsTr("Preset"); color: view.subtle }
            Picker {
                id: presets
                objectName: "presetPicker"
                Layout.preferredWidth: Math.min(view.width * 0.33, 240)
                Accessible.name: qsTr("Preset")
                enabled: view.editable
                model: view.controller.presetNames
                currentIndex: model.indexOf(view.controller.activePreset)
                displayText: view.controller.activePreset || qsTr("Flat")
                onActivated: index => view.controller.selectPreset(model[index])
            }
            Action {
                label: qsTr("Reset")
                enabledBtn: view.editable
                onClicked: view.controller.selectPreset("Flat")
            }
        }

        BandBank {
            id: bank
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 134
            controller: view.controller
            ink: view.ink
            surface: view.surface
            compact: view.compact
        }

        RowLayout {
            Layout.fillWidth: true
            visible: view.notice.length > 0 || bank.pageCount > 1
            Caption {
                Layout.fillWidth: true
                color: view.subtle
                text: view.notice
            }
            Action {
                visible: !view.devices.playbackReady || !!view.controller.lastError || view.devices.overdriven
                label: view.devices.action
                onClicked: view.devices.retry()
            }
            Action {
                visible: bank.pageCount > 1
                label: "‹"
                Accessible.name: qsTr("Previous bands")
                enabledBtn: bank.page > 0
                onClicked: bank.selectPage(bank.page - 1)
            }
            Caption {
                visible: bank.pageCount > 1
                text: (bank.page + 1) + " / " + bank.pageCount
            }
            Action {
                visible: bank.pageCount > 1
                label: "›"
                Accessible.name: qsTr("Next bands")
                enabledBtn: bank.page + 1 < bank.pageCount
                onClicked: bank.selectPage(bank.page + 1)
            }
        }
    }
}
