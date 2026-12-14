import QtQuick
import "Brand.js" as Brand

FlatButton {
    required property AudioDevices devices
    active: true
    activeColor: devices.eqOn ? Brand.onGreen : Brand.offRed
    label: devices.eqOn ? qsTr("EQ ON") : qsTr("EQ OFF")
    implicitWidth: compact ? 58 : 78
    Accessible.role: Accessible.CheckBox
    Accessible.checked: devices.eqOn
    Accessible.description: devices.playbackReady ? label : devices.action
    onClicked: devices.toggleEq()
}
