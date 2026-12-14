import QtQuick
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

Controls.Slider {
    id: volume
    required property color ink
    required property color surface
    property bool compact: false
    readonly property bool dark: ink.hslLightness > surface.hslLightness
    implicitHeight: compact ? 18 : 28
    implicitWidth: 100
    padding: compact ? 0 : 4
    snapMode: Controls.Slider.SnapAlways
    background: Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        x: volume.leftPadding
        width: volume.availableWidth
        height: volume.compact ? 4 : 6
        radius: 3
        color: Brand.tint(volume.ink, 0.15)
        Rectangle {
            width: parent.width * volume.visualPosition
            height: parent.height
            radius: 3
            color: volume.dark ? Brand.track : Brand.blue
        }
    }
    handle: Rectangle {
        x: volume.leftPadding + volume.visualPosition * (volume.availableWidth - width)
        anchors.verticalCenter: parent.verticalCenter
        width: volume.compact ? 11 : 16
        height: volume.compact ? 13 : 16
        radius: volume.compact ? 3 : 8
        color: volume.dark && !volume.compact ? volume.ink : Brand.blue
        border.color: volume.visualFocus || (volume.dark && volume.compact) ? volume.ink : volume.surface
    }
}
