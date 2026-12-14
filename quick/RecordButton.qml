import QtQuick
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

FlatButton {
    id: button
    required property AudioDevices devices
    readonly property var recording: devices.recording
    readonly property bool running: !!recording.active
    readonly property string folder: devices.controller.state.settings?.recordingFolder || ""
    active: true
    activeColor: Brand.offRed
    label: running ? qsTr("■ STOP") : qsTr("● REC")
    implicitWidth: compact ? 58 : 78
    enabledBtn: devices.controller.daemonConnected && !recording.stopping && !chooser.active
    Accessible.name: running ? qsTr("Stop recording") : qsTr("Record playback")
    Controls.ToolTip.visible: hovered && !chooser.active
    Controls.ToolTip.delay: 450
    Controls.ToolTip.text: running ? recording.file
        : qsTr("Record playback to WAV. Right-click to choose another folder.")
          + (recording.file ? "\n" + recording.file : "")

    onClicked: {
        if (running) devices.controller.stopRecording()
        else if (!folder || recording.needsFolder) chooseFolder()
        else devices.controller.startRecording(folder)
    }
    onRightClicked: if (!running) chooseFolder()

    function chooseFolder() {
        devices.dialogError = ""
        devices.pickingFolder = true
        chooser.active = true
    }

    // Load dialogs on demand. A system missing Qt's optional dialogs module
    // must still be able to open the EQ and change the output.
    Loader {
        id: chooser
        active: false
        source: "RecordingFolder.qml"
        onLoaded: {
            item.parentWindow = button.devices.dialogWindow || button.Window.window
            if (button.folder && !button.recording.needsFolder) item.currentFolder = button.folder
            if (!item.openForRecording()) failed()
        }
        onStatusChanged: if (status === Loader.Error) failed()
        function failed() {
            button.devices.dialogError = qsTr("Install Qt Quick Dialogs to choose a recording folder.")
            button.devices.pickingFolder = false
            active = false
        }
    }
    Connections {
        target: chooser.item
        ignoreUnknownSignals: true
        function onAccepted() {
            const folder = chooser.item.selectedFolder.toString()
            button.devices.pickingFolder = false
            chooser.active = false
            button.devices.controller.startRecording(folder)
        }
        function onRejected() {
            button.devices.pickingFolder = false
            chooser.active = false
        }
    }
}
