import QtQuick

FlatPicker {
    required property AudioDevices devices
    Accessible.name: qsTr("Output")
    enabled: devices.controller.daemonConnected && devices.controller.graphConnected && count > 0
    model: devices.outputs
    textRole: "label"
    // A ComboBox model replacement resets the native selection. Re-evaluate
    // against that exact model even when the numeric index hasn't changed.
    currentIndex: devices.selectedOutput(model)
    displayText: devices.outputs[devices.outputIndex]?.label
                 || devices.label(devices.currentSink) || qsTr("No output device")
    onActivated: index => devices.selectOutput(model[index])
}
