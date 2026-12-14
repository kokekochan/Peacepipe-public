import QtQuick
import QtQuick.Controls.Basic as Controls
import "Brand.js" as Brand

// Use an integer model so a state update cannot replace the slider
// while it owns a drag. Additional imported bands remain accessible.
Item {
    id: bank
    required property QtObject controller
    required property color ink
    required property color surface
    property bool compact: false
    property bool detailed: false
    property int selected: 0
    objectName: detailed ? "advancedBandBank" : "normalBandBank"
    readonly property int bandCount: controller.bands.length
    // Keep an imported set together when it fits. Balance larger banks so
    // 31 bands in a standard panel show 16 and 15, with no orphan fader.
    readonly property int capacity: Math.max(1, Math.floor((width - scaleWidth) / (compact ? 42 : 50)))
    readonly property int pageCount: Math.max(1, Math.ceil(bandCount / capacity))
    readonly property int pageSize: Math.max(1, Math.ceil(bandCount / pageCount))
    readonly property int page: Math.floor(selected / pageSize)
    readonly property bool dark: ink.hslLightness > surface.hslLightness
    readonly property color accent: Brand.blue
    readonly property color subtle: Brand.tint(ink, 0.76)
    readonly property bool eqStageOff: controller.effects.some(e => !e.enabled && e.type === "eq")
    onBandCountChanged: selected = Math.max(0, Math.min(selected, bandCount - 1))
    function selectPage(number) { selected = number * pageSize }

    component Caption: Text {
        color: bank.ink
        textFormat: Text.PlainText
    }

    readonly property int scaleWidth: bank.compact ? 34 : 43
    readonly property int inset: bank.compact ? 30 : 40
    readonly property int count: Math.max(0, Math.min(bank.pageSize,
                                 bank.bandCount - bank.page * bank.pageSize))
    visible: count > 0
    enabled: bank.controller.daemonConnected
    opacity: bank.controller.eqEnabled && !bank.eqStageOff ? 1 : 0.64

    Repeater {
        model: [12, 6, 0, -6, -12]
        Item {
            required property int index
            required property int modelData
            y: bank.inset + index / 4 * (bank.height - 2 * bank.inset)
            width: bank.width
            Caption {
                anchors.verticalCenter: parent.verticalCenter
                color: bank.subtle
                font.pixelSize: bank.compact ? 10 : 12
                text: (modelData > 0 ? "+" : "") + modelData
            }
            Rectangle {
                x: bank.scaleWidth
                width: bank.width - x
                height: 1
                color: Brand.tint(bank.ink, modelData === 0 ? 0.27 : 0.09)
            }
        }
    }
    Caption {
        text: qsTr("dB")
        color: bank.subtle
        font.pixelSize: bank.compact ? 10 : 12
    }
    Caption {
        anchors.bottom: parent.bottom
        text: qsTr("Hz")
        color: bank.subtle
        font.pixelSize: bank.compact ? 10 : 12
    }

    Row {
        x: bank.scaleWidth
        width: bank.width - x
        height: bank.height
        Repeater {
            model: bank.count
            Item {
                id: strip
                required property int index
                readonly property int bandIndex: bank.page * bank.pageSize + index
                readonly property var band: bank.controller.bands[bandIndex] || ({})
                readonly property real gain: band.gain || 0
                readonly property real hz: band.freq || 0
                width: parent.width / Math.max(1, bank.count)
                height: parent.height
                readonly property bool chosen: bank.detailed && bank.selected === bandIndex
                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 2
                    anchors.rightMargin: 2
                    radius: 5
                    color: Brand.tint(bank.dark ? bank.ink : bank.accent, 0.09)
                    visible: strip.chosen
                }
                TapHandler {
                    enabled: bank.detailed
                    onTapped: bank.selected = strip.bandIndex
                }
                opacity: band.enabled === false ? 0.55 : 1
                Caption {
                    anchors.horizontalCenter: parent.horizontalCenter
                    font.pixelSize: bank.compact ? 11 : 14
                    font.bold: strip.gain !== 0
                    text: (strip.gain > 0 ? "+" : "") + Number(strip.gain.toFixed(1))
                }
                Controls.Slider {
                    id: fader
                    objectName: (bank.detailed ? "bandSlider" : "normalBand") + strip.bandIndex
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(strip.width, 56)
                    height: strip.height - 2 * bank.inset + handle.height
                    padding: 0
                    orientation: Qt.Vertical
                    from: -12
                    to: 12
                    stepSize: 0.5
                    snapMode: Controls.Slider.SnapAlways
                    value: strip.gain
                    Accessible.name: qsTr("%1 Hz gain").arg(strip.hz)
                    onPressedChanged: if (pressed) bank.selected = strip.bandIndex
                    onMoved: {
                        bank.selected = strip.bandIndex
                        bank.controller.setBand(strip.bandIndex, value)
                    }
                    background: Rectangle {
                        anchors.centerIn: parent
                        width: bank.compact ? 6 : 8
                        height: bank.height - 2 * bank.inset
                        color: Brand.tint(bank.ink, 0.16)
                        radius: width / 2
                        Rectangle {
                            width: parent.width
                            y: Math.min(0.5, fader.visualPosition) * parent.height
                            height: Math.abs(0.5 - fader.visualPosition) * parent.height
                            radius: parent.radius
                            color: bank.dark ? Brand.track : bank.accent
                        }
                    }
                    handle: Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: fader.visualPosition * (fader.availableHeight - height)
                        width: Math.min(strip.width - 6, bank.compact ? 26 : 34)
                        height: bank.compact ? 14 : 18
                        radius: 4
                        color: bank.accent
                        border.width: fader.visualFocus || fader.pressed ? 2 : 1
                        border.color: bank.dark ? Brand.track : bank.ink
                        Rectangle {
                            anchors.centerIn: parent
                            width: parent.width * 0.55
                            height: 2
                            color: "white"
                        }
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: {
                            bank.selected = strip.bandIndex
                            bank.controller.setBand(strip.bandIndex, 0)
                        }
                    }
                }
                Caption {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    text: strip.hz >= 1000 ? Number((strip.hz / 1000).toFixed(2)) + "k"
                                          : String(Number(strip.hz.toFixed(1)))
                    font.pixelSize: bank.compact ? 11 : 13
                    font.bold: true
                }
            }
        }
    }
}
