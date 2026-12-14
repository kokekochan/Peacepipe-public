import QtQuick
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

Controls.Button {
    id: control
    required property color ink
    property string label: ""
    property bool active: false
    property color activeColor: Brand.blue
    property bool compact: false
    property bool enabledBtn: true
    signal rightClicked()

    text: label
    enabled: enabledBtn
    implicitWidth: Math.max(compact ? 26 : 44, Math.ceil(implicitContentWidth) + (compact ? 12 : 20))
    implicitHeight: compact ? 22 : 28
    padding: compact ? 3 : 6
    opacity: enabled ? 1 : 0.48
    font.pixelSize: compact ? 10 : 12
    font.bold: active
    hoverEnabled: true

    background: Rectangle {
        radius: 4
        color: control.active ? control.activeColor
                              : Brand.tint(control.ink, control.down ? 0.21 : control.hovered ? 0.15 : 0.08)
        border.width: control.visualFocus ? 2 : 0
        border.color: control.ink
    }
    contentItem: Text {
        textFormat: Text.PlainText
        text: control.label
        color: control.active ? "white" : control.ink
        font: control.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: control.rightClicked()
    }
}
