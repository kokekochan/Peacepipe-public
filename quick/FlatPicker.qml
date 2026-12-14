import QtQuick
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

Controls.ComboBox {
    id: picker
    required property color ink
    required property color surface
    property bool compact: false
    readonly property int controlHeight: compact ? 28 : 36
    implicitHeight: picker.controlHeight
    leftPadding: 12
    rightPadding: 30
    palette.text: picker.ink
    palette.windowText: picker.ink
    palette.buttonText: picker.ink
    palette.button: picker.surface
    palette.window: picker.surface
    palette.base: picker.surface
    palette.highlight: Brand.blue
    palette.highlightedText: "white"
    font.pixelSize: picker.compact ? 12 : 14
    contentItem: Text {
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font: picker.font
        verticalAlignment: Text.AlignVCenter
        color: picker.ink
        text: picker.displayText
    }
    indicator: Text {
        x: picker.width - width - 11
        anchors.verticalCenter: parent.verticalCenter
        text: "▾"
        color: picker.ink
        font.pixelSize: 14
    }
    background: Rectangle {
        radius: 5
        color: Brand.tint(picker.ink, picker.hovered ? 0.12 : 0.07)
        border.color: picker.visualFocus ? picker.ink : Brand.tint(picker.ink, 0.14)
    }
    delegate: Controls.ItemDelegate {
        required property int index
        width: picker.width
        height: picker.controlHeight
        highlighted: picker.highlightedIndex === index
        contentItem: Text {
            textFormat: Text.PlainText
            elide: Text.ElideRight
            font: picker.font
            text: picker.textAt(index)
            color: parent.highlighted ? "white" : picker.ink
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            color: parent.highlighted ? Brand.blue : picker.surface
        }
    }
    popup.height: Math.min(7, count) * picker.controlHeight + 2
}
