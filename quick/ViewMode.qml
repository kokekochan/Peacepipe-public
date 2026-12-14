import QtQuick
import "Brand.js" as Brand

Rectangle {
    id: view
    required property QtObject controller
    required property color ink
    property bool compact: false
    implicitWidth: compact ? 144 : 194
    implicitHeight: compact ? 26 : 36
    radius: 6
    color: Brand.tint(ink, 0.08)
    enabled: controller.daemonConnected

    Row {
        anchors.fill: parent
        anchors.margins: 2
        Repeater {
            model: [qsTr("Normal"), qsTr("Advanced")]
            FlatButton {
                required property int index
                required property string modelData
                objectName: index === 1 ? "advancedModeButton" : "normalModeButton"
                width: parent.width / 2
                height: parent.height
                ink: view.ink
                label: modelData
                compact: view.compact
                active: view.controller.advancedMode === (index === 1)
                Accessible.role: Accessible.RadioButton
                Accessible.checked: active
                onClicked: if (!active) view.controller.setAdvancedMode(index === 1)
            }
        }
    }
}
