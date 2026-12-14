import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

Controls.TextField {
    id: editor
    required property color ink
    property bool compact: false
    required property string unit
    required property real number
    required property real minimum
    required property real maximum
    signal entered(real newValue)
    Layout.fillWidth: true
    Layout.minimumWidth: 48
    Layout.preferredWidth: 76
    implicitHeight: compact ? 28 : 34
    horizontalAlignment: TextInput.AlignHCenter
    font.pixelSize: compact ? 11 : 13
    color: editor.ink
    selectionColor: Brand.blue
    selectedTextColor: "white"
    Accessible.name: unit
    selectByMouse: true
    placeholderText: unit
    text: String(Number(number.toFixed(3)))
    validator: DoubleValidator {
        bottom: editor.minimum
        top: editor.maximum
        locale: "C"
        notation: DoubleValidator.StandardNotation
    }
    onEditingFinished: {
        if (acceptableInput && Number(text) !== number) entered(Number(text))
        text = Qt.binding(() => String(Number(number.toFixed(3))))
    }
    onActiveFocusChanged: if (activeFocus) selectAll()
    background: Rectangle {
        radius: 4
        border.color: editor.activeFocus ? editor.ink : Brand.tint(editor.ink, 0.16)
        color: Brand.tint(editor.ink, 0.06)
    }
}
