import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtQuick.Layouts
import "Brand.js" as Brand
import "Effects.js" as Effects
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons

Panel {
    id: root
    moduleName: "lucia.audio"
    ipcTarget: "lucia.audio"

    property Backend backend: Backend {}

    AudioDevices { id: audio; controller: root.backend; dialogWindow: root.Window.window }
    readonly property color brandBlue: Brand.blue
    readonly property color fg: Commons.Color.foreground
    readonly property string font: Style.font.family

    property int activeTab: 0
    property bool previewOpen: false
    property int selectedEffectIndex: 0
    property int effectPage: 0
    property int awaitingEffect: -1
    readonly property int effectCount: backend.effects.length
    onEffectCountChanged: {
        if (awaitingEffect >= 0 && effectCount > awaitingEffect) {
            selectedEffectIndex = effectCount - 1
            effectPage = Math.floor(selectedEffectIndex / 6)
        } else {
            selectedEffectIndex = Math.max(0, Math.min(selectedEffectIndex, effectCount - 1))
            effectPage = Math.max(0, Math.min(effectPage, Math.ceil(effectCount / 6) - 1))
        }
        awaitingEffect = -1
    }
    function selectEffect(index) {
        selectedEffectIndex = index
        effectPage = Math.floor(index / 6)
    }
    property int outputPage: 0
    property int inputPage: 0
    property int streamPage: 0
    property int linkPage: 0
    property int presetPage: 0
    property int snapshotPage: 0
    property real wheelAccumulator: 0

    readonly property var sources: audio.sources
    readonly property var outputs: audio.outputs
    readonly property var streams: filterNodes(function(n) {
        return n.isStream && String(n.mediaClass || "").indexOf("Stream/Output/Audio") === 0
    })
    readonly property var virtualNodes: filterNodes(function(n) {
        return String(n.name || "").indexOf("peacepipe.user.") === 0
    })
    readonly property var currentSink: audio.currentSink
    readonly property var currentSource: audio.currentSource
    readonly property real outputVolume: audio.volume(currentSink)
    readonly property bool outputMuted: !!(currentSink && currentSink.muted)
    readonly property var snapshotNames: {
        let obj = backend.snapshots || ({})
        return Object.keys(obj).sort()
    }
    readonly property var allPresetNames: backend.presetNames
    onSourcesChanged: inputPage = Math.min(inputPage, Math.max(0, Math.ceil(sources.length / 4) - 1))
    onStreamsChanged: streamPage = Math.min(streamPage, Math.max(0, Math.ceil(streams.length / 4) - 1))
    onOutputsChanged: outputPage = Math.min(outputPage, Math.max(0, Math.ceil(outputs.length / 4) - 1))
    readonly property var selectedEffect: {
        let list = backend.effects || []
        if (selectedEffectIndex >= 0 && selectedEffectIndex < list.length)
            return list[selectedEffectIndex]
        return list.length > 0 ? list[0] : null
    }
    readonly property var currentDevice: {
        if (!currentSink || !currentSink.deviceId) return null
        let devs = backend.devices || []
        for (let i = 0; i < devs.length; ++i)
            if (String(devs[i].id) === String(currentSink.deviceId)) return devs[i]
        return null
    }

    function filterNodes(predicate) {
        let result = []
        let list = backend.nodes || []
        for (let i = 0; i < list.length; ++i)
            if (predicate(list[i])) result.push(list[i])
        return result
    }

    function nodeLabel(node) { return audio.label(node) }

    function openFullWindow() {
        Quickshell.execDetached(["peacepipe"])
        close()
    }

    // Compact flat Prussian Blue button helper --------------------------------
    component FlatBtn: FlatButton {
        ink: root.fg
        font.family: root.font
        font.pixelSize: compact ? 10 : 11
        implicitHeight: compact ? 22 : 24
    }

    component PanelField: TextField {
        color: root.fg
        placeholderTextColor: Brand.tint(root.fg, 0.7)
        selectedTextColor: "white"
        selectionColor: root.brandBlue
        font.family: root.font
        font.pixelSize: 11
        leftPadding: 8
        rightPadding: 6
        topPadding: 4
        bottomPadding: 4
        background: Rectangle {
            color: Brand.tint(root.fg, 0.065)
            border.color: parent.activeFocus ? root.fg : Brand.tint(root.fg, 0.2)
            radius: 4
        }
    }

    component PanelSlider: FlatSlider {
        ink: root.fg
        surface: Commons.Color.background
        compact: true
    }

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight

    WidgetButton {
        id: button
        activeColor: root.brandBlue
        anchors.fill: parent
        bar: root.bar
        labelVisible: false
        hasVisualContent: true
        fixedWidth: vertical ? -1 : Style.bar.iconSlot
        fixedHeight: vertical ? Style.bar.iconSlot : -1

        // BarIconButton normalizes SVGs back to the glyph size. Give the
        // thin peace mark more room inside the same horizontal or vertical slot.
        Image {
            anchors.centerIn: parent
            width: Math.min(button.width, button.height, Math.round(Style.bar.iconSize * 4 / 3))
            height: width
            scale: button.pressScale
            source: Qt.resolvedUrl("peacepipe.svg")
            sourceSize: Qt.size(width * 2, height * 2)
            fillMode: Image.PreserveAspectFit
            opacity: root.outputMuted && !audio.recording.active ? 0.5 : 1.0
            Rectangle {
                anchors.top: parent.top
                anchors.right: parent.right
                visible: !!audio.recording.active
                color: Brand.offRed
                border.color: "white"
                width: Math.round(parent.width * 3 / 8)
                height: width
                radius: width / 2
            }
        }
        onPressed: function(b) {
            if (b === Qt.RightButton) {
                if (root.currentSink) root.backend.setNodeMuted(root.currentSink.id, !root.outputMuted)
            } else {
                root.toggle()
            }
        }
        onWheelMoved: function(delta) {
            if (!root.currentSink) return
            let wheel = Util.wheelSteps(root.wheelAccumulator, delta)
            root.wheelAccumulator = wheel.remainder
            if (wheel.steps === 0) return
            let volume = Math.max(0, Math.min(1, root.outputVolume + wheel.steps * 0.05))
            audio.setVolume(root.currentSink, volume)
        }
    }

    KeyboardPanel {
        id: panel
        borderSpec: Commons.Border.flat(root.brandBlue, Math.max(1, Style.space(2)))
        anchorItem: button
        owner: root
        bar: root.bar
        // The layer-shell overlay would otherwise cover the folder dialog.
        // KeyboardPanel keeps its content alive when the surface is hidden.
        open: (root.opened || root.previewOpen) && !audio.pickingFolder
        yielding: audio.pickingFolder
        focusTarget: panel.loadedContent
        contentWidth: panel.fittedContentWidth(Style.space(760))
        contentHeight: panel.fittedContentHeight(panel.loadedContentHeight)

        content: PanelKeyCatcher {
            id: keyCatcher
            blocked: Window.activeFocusItem instanceof TextInput
                  || Window.activeFocusItem instanceof TextEdit
            implicitHeight: root.backend.advancedMode ? consoleColumn.implicitHeight : normal.implicitHeight
            anchors.fill: parent
            onCloseRequested: root.close()
            onTabRequested: function(direction) { root.switchPanel(direction) }
            onTextKey: function(t) {
                if (t === "1" && root.backend.advancedMode) root.activeTab = 0
                else if (t === "2" && root.backend.advancedMode) root.activeTab = 1
                else if (t === "3" && root.backend.advancedMode) root.activeTab = 2
                else if (t === "4" && root.backend.advancedMode) root.activeTab = 3
                else if (t === "5" && root.backend.advancedMode) root.activeTab = 4
                else if (t === "m" || t === "M") {
                    if (root.currentSink) root.backend.setNodeMuted(root.currentSink.id, !root.outputMuted)
                } else if (t === "e" || t === "E") {
                    audio.toggleEq()
                } else if (t === "o" || t === "O") {
                    root.openFullWindow()
                }
            }

            NormalView {
                id: normal
                visible: !root.backend.advancedMode
                anchors.fill: parent
                compact: true
                controller: root.backend
                devices: audio
                ink: root.fg
                surface: Commons.Color.background
                onOpenWindowRequested: root.openFullWindow()
            }

            Column {
                id: consoleColumn
                visible: root.backend.advancedMode
                width: parent.width
                spacing: 8

                RowLayout {
                    width: parent.width
                    spacing: 5

                    Item {
                        implicitWidth: 24
                        implicitHeight: 24
                        Image {
                            anchors.centerIn: parent
                            source: Qt.resolvedUrl("peacepipe.svg")
                            sourceSize: Qt.size(20, 20)
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: consoleColumn.width >= 680
                        text: strings.t("panel.title")
                        color: root.fg
                        font.family: root.font
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        clip: true
                        text: root.backend.activePreset
                        color: Brand.tint(root.fg, 0.8)
                        font.family: root.font
                        font.pixelSize: 11
                    }
                    ViewMode {
                        controller: root.backend
                        ink: root.fg
                        compact: true
                    }
                    RecordButton {
                        objectName: "panelRecord"
                        devices: audio
                        ink: root.fg
                        compact: true
                    }
                    EqButton {
                        devices: audio
                        ink: root.fg
                        compact: true
                    }
                    FlatBtn {
                        label: "Anti-Clip"
                        active: root.backend.preventClipping
                        compact: true
                        onClicked: root.backend.setPreventClipping(!root.backend.preventClipping)
                    }
                    FlatBtn {
                        label: root.backend.headroomMode === "combined" ? "Comb" : "Leg"
                        active: root.backend.headroomMode === "combined"
                        compact: true
                        onClicked: root.backend.setHeadroomMode(
                            root.backend.headroomMode === "combined" ? "legacy" : "combined")
                    }
                    FlatBtn { label: "Undo"; compact: true; onClicked: root.backend.undo() }
                    FlatBtn { label: "Redo"; compact: true; onClicked: root.backend.redo() }
                    FlatBtn { label: strings.t("panel.open"); compact: true; onClicked: root.openFullWindow() }
                }

                // ── MASTER VOLUME + PREAMP + LIVE METER STRIP ───────────────
                RowLayout {
                    width: parent.width
                    spacing: 12

                    // Master output volume
                    Row {
                        spacing: 6
                        FlatBtn {
                            label: root.outputMuted ? "Muted" : ("Out " + Math.round(root.outputVolume * 100) + "%")
                            active: !root.outputMuted
                            compact: true
                            onClicked: if (root.currentSink) root.backend.setNodeMuted(root.currentSink.id, !root.outputMuted)
                        }
                        PanelSlider {
                            width: 110
                            from: 0; to: audio.volumeLimit; stepSize: 0.01
                            value: root.outputVolume
                            anchors.verticalCenter: parent.verticalCenter
                            onMoved: if (root.currentSink) audio.setVolume(root.currentSink, value)
                        }
                    }

                    FlatBtn {
                        visible: !audio.playbackReady || audio.overdriven
                        label: audio.action
                        compact: true
                        active: true
                        onClicked: audio.retry()
                    }

                    // Preamp slider
                    Row {
                        spacing: 6
                        Text {
                            textFormat: Text.PlainText
                            text: "Pre " + (root.backend.effectivePreampDb >= 0 ? "+" : "")
                                  + root.backend.effectivePreampDb.toFixed(1) + "dB"
                            color: root.fg
                            font.family: root.font
                            font.pixelSize: 11
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        PanelSlider {
                            width: 110
                            from: -12; to: 12; stepSize: 0.5
                            value: root.backend.preampDb
                            anchors.verticalCenter: parent.verticalCenter
                            onMoved: root.backend.setPreamp(value)
                        }
                    }

                    // Stereo L/R peak meter
                    Column {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 48
                        spacing: 3
                        Repeater {
                            model: 2
                            Rectangle {
                                required property int index
                                width: parent.width
                                height: 4
                                radius: 2
                                color: Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.14)
                                Rectangle {
                                    width: parent.width * Math.max(0, Math.min(1,
                                        root.backend.meters[index] ? root.backend.meters[index].peak : 0))
                                    height: parent.height
                                    radius: 2
                                    color: root.fg.hslLightness > 0.5 ? Brand.track : root.brandBlue
                                }
                            }
                        }
                    }

                    FlatBtn {
                        visible: !!((root.backend.meters[0] && root.backend.meters[0].clipped)
                                    || (root.backend.meters[1] && root.backend.meters[1].clipped))
                        label: "CLIP"
                        active: true
                        compact: true
                        onClicked: root.backend.resetMeters()
                    }
                }

                // ── NAVIGATION TABS (1..5) ──────────────────────────────────
                Row {
                    width: parent.width
                    spacing: 4
                    Repeater {
                        model: [
                            "1 " + strings.t("panel.equalizer"),
                            "2 " + strings.t("panel.effects"),
                            "3 " + strings.t("panel.mixer"),
                            "4 " + strings.t("panel.routing"),
                            "5 " + strings.t("panel.presets")
                        ]
                        FlatBtn {
                            required property int index
                            required property string modelData
                            width: (parent.width - 16) / 5
                            label: modelData
                            active: root.activeTab === index
                            onClicked: root.activeTab = index
                        }
                    }
                }

                // ============================================================
                // TAB 0: PEACE / EQUALIZER APO MAIN CONSOLE
                // ============================================================
                Column {
                    visible: root.activeTab === 0
                    width: parent.width
                    spacing: 8

                    AdvancedEqualizer {
                        width: parent.width
                        height: implicitHeight
                        controller: root.backend
                        ink: root.fg
                        surface: Commons.Color.background
                        compact: true
                    }

                    Row {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: root.allPresetNames.slice(0, 9)
                            FlatBtn {
                                required property string modelData
                                label: modelData
                                compact: true
                                active: root.backend.activePreset === modelData
                                onClicked: root.backend.selectPreset(modelData)
                            }
                        }
                    }
                }

                // ============================================================
                // TAB 1: EFFECTS RACK (FULL DSP PARITY, ZERO SCROLL)
                // ============================================================
                Column {
                    visible: root.activeTab === 1
                    width: parent.width
                    spacing: 8

                    Flow {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: Effects.types
                            FlatBtn {
                                required property string modelData
                                label: "+ " + Effects.name(modelData)
                                compact: true
                                onClicked: {
                                    root.awaitingEffect = root.effectCount
                                    root.backend.addEffect(modelData)
                                }
                            }
                        }
                    }

                    // 2-column rack: Left = Chain, Right = Selected effect params
                    Row {
                        width: parent.width
                        spacing: 10

                        // Left: Ordered Effect Chain (paginated 6/page)
                        Column {
                            id: effectChain
                            width: Math.min(290, parent.width * 0.41)
                            spacing: 4

                            Row {
                                width: parent.width
                                spacing: 6
                                Text {
                                    textFormat: Text.PlainText
                                    text: "Chain (" + (root.backend.effects || []).length + ")"
                                    color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                FlatBtn {
                                    label: "<"; compact: true
                                    enabledBtn: root.effectPage > 0
                                    onClicked: root.effectPage = Math.max(0, root.effectPage - 1)
                                }
                                FlatBtn {
                                    label: ">"; compact: true
                                    enabledBtn: (root.effectPage + 1) * 6 < (root.backend.effects || []).length
                                    onClicked: root.effectPage = root.effectPage + 1
                                }
                            }

                            Text {
                                visible: (root.backend.effects || []).length === 0
                                textFormat: Text.PlainText
                                text: "No effects added. Click + above to insert into the DSP chain."
                                color: Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.65)
                                font.family: root.font; font.pixelSize: 11
                                wrapMode: Text.Wrap; width: parent.width
                            }

                            Repeater {
                                model: (root.backend.effects || []).slice(root.effectPage * 6, root.effectPage * 6 + 6)
                                Rectangle {
                                    required property var modelData
                                    required property int index
                                    readonly property int absIdx: root.effectPage * 6 + index
                                    width: parent.width
                                    height: 28
                                    radius: 3
                                    color: root.selectedEffectIndex === absIdx
                                           ? Brand.tint(root.brandBlue, 0.35)
                                           : Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.05)

                                    Row {
                                        anchors.fill: parent; anchors.margins: 3; spacing: 4
                                        FlatBtn {
                                            label: modelData.enabled !== false ? "On" : "Off"
                                            compact: true
                                            active: modelData.type === "eq" || modelData.enabled !== false
                                            activeColor: modelData.type === "eq"
                                                ? modelData.enabled ? Brand.onGreen : Brand.offRed
                                                : Brand.blue
                                            onClicked: root.backend.setEffectEnabled(modelData.id, !(modelData.enabled !== false))
                                        }
                                        Text {
                                            width: parent.width - 137
                                            elide: Text.ElideRight
                                            textFormat: Text.PlainText
                                            text: Effects.name(modelData.type) + (modelData.id !== modelData.type ? " · " + modelData.id : "")
                                            color: root.fg; font.family: root.font; font.pixelSize: 11
                                            anchors.verticalCenter: parent.verticalCenter
                                            MouseArea { anchors.fill: parent; onClicked: root.selectedEffectIndex = absIdx }
                                        }
                                        FlatBtn {
                                            label: "↑"; compact: true
                                            enabledBtn: absIdx > 0
                                            onClicked: { root.backend.moveEffect(modelData.id, absIdx - 1); root.selectEffect(absIdx - 1) }
                                        }
                                        FlatBtn {
                                            label: "↓"; compact: true
                                            enabledBtn: absIdx + 1 < (root.backend.effects || []).length
                                            onClicked: { root.backend.moveEffect(modelData.id, absIdx + 1); root.selectEffect(absIdx + 1) }
                                        }
                                        FlatBtn {
                                            label: "×"; compact: true
                                            enabledBtn: modelData.type !== "eq"
                                            onClicked: root.backend.removeEffect(modelData.id)
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            width: parent.width - effectChain.width - parent.spacing
                            height: Math.max(120, editorColumn.implicitHeight + 16)
                            radius: 4
                            color: Brand.tint(root.fg, 0.04)
                            Column {
                                id: editorColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 8
                                spacing: 8
                                Text {
                                    textFormat: Text.PlainText
                                    text: root.selectedEffect ? Effects.name(root.selectedEffect.type) : ""
                                    color: root.fg
                                    font.family: root.font
                                    font.pixelSize: 12
                                    font.bold: true
                                }
                                EffectControls {
                                    width: parent.width
                                    controller: root.backend
                                    effect: root.selectedEffect
                                    ink: root.fg
                                    surface: Commons.Color.background
                                    compact: true
                                    onEditEq: root.activeTab = 0
                                }
                            }
                        }
                    }
                }

                // ============================================================
                // TAB 2: MIXER & DEVICES (3-COLUMN NON-SCROLLING GRID)
                // ============================================================
                Row {
                    visible: root.activeTab === 2
                    width: parent.width
                    spacing: 8

                    // Column 1: Outputs + Active Device Profile
                    Column {
                        width: (parent.width - 16) / 3
                        spacing: 5
                        Row {
                            width: parent.width; spacing: 6
                            Text { textFormat: Text.PlainText; text: strings.t("panel.output") + " (" + root.outputs.length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            FlatBtn { label: "<"; compact: true; enabledBtn: root.outputPage > 0; onClicked: root.outputPage-- }
                            FlatBtn { label: ">"; compact: true; enabledBtn: (root.outputPage + 1) * 4 < root.outputs.length; onClicked: root.outputPage++ }
                        }
                        Repeater {
                            model: Math.min(4, Math.max(0, root.outputs.length - root.outputPage * 4))
                            Rectangle {
                                required property int index
                                readonly property var choice: root.outputs[root.outputPage * 4 + index]
                                readonly property var modelData: choice?.sink || ({})
                                readonly property bool isCur: audio.outputIndex === root.outputPage * 4 + index
                                width: parent.width; height: 42; radius: 3
                                color: isCur ? Brand.tint(root.brandBlue, 0.32) : Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.05)
                                Column {
                                    anchors.fill: parent; anchors.margins: 4; spacing: 3
                                    Row {
                                        width: parent.width; spacing: 4
                                        Text {
                                            width: parent.width - 50; elide: Text.ElideRight; textFormat: Text.PlainText
                                            text: (isCur ? "● " : "") + (choice?.label || "")
                                            color: root.fg; font.family: root.font; font.pixelSize: 10; font.bold: isCur
                                            MouseArea { anchors.fill: parent; onClicked: audio.selectOutput(choice) }
                                        }
                                        FlatBtn {
                                            label: modelData.muted ? "M" : Math.round(audio.volume(modelData) * 100) + "%"
                                            compact: true; active: !modelData.muted; implicitWidth: 44; implicitHeight: 16
                                            onClicked: root.backend.setNodeMuted(modelData.id, !modelData.muted)
                                        }
                                    }
                                    PanelSlider {
                                        width: parent.width; from: 0; to: audio.volumeLimit; stepSize: 0.01; value: audio.volume(modelData)
                                        onMoved: audio.setVolume(modelData, value)
                                    }
                                }
                            }
                        }
                        FlatPicker {
                            visible: model.length > 0
                            width: parent.width
                            ink: root.fg
                            surface: Commons.Color.background
                            compact: true
                            Accessible.name: qsTr("Profile")
                            model: root.currentDevice?.profiles || []
                            textRole: "description"
                            currentIndex: model.findIndex(profile => profile.index === root.currentDevice?.currentProfile?.index)
                            displayText: currentIndex < 0 ? qsTr("Profile") : currentText
                            onActivated: root.backend.setDeviceProfile(root.currentDevice.id, model[currentIndex].index)
                        }
                    }

                    // Column 2: Inputs / Microphones
                    Column {
                        width: (parent.width - 16) / 3
                        spacing: 5
                        Row {
                            width: parent.width; spacing: 6
                            Text { textFormat: Text.PlainText; text: strings.t("panel.input") + " (" + root.sources.length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            FlatBtn { label: "<"; compact: true; enabledBtn: root.inputPage > 0; onClicked: root.inputPage-- }
                            FlatBtn { label: ">"; compact: true; enabledBtn: (root.inputPage + 1) * 4 < root.sources.length; onClicked: root.inputPage++ }
                        }
                        Repeater {
                            model: Math.min(4, Math.max(0, root.sources.length - root.inputPage * 4))
                            Rectangle {
                                required property int index
                                readonly property var modelData: root.sources[root.inputPage * 4 + index] || ({})
                                readonly property bool isCur: !!(root.currentSource && root.currentSource.id === modelData.id)
                                width: parent.width; height: 42; radius: 3
                                color: isCur ? Brand.tint(root.brandBlue, 0.32) : Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.05)
                                Column {
                                    anchors.fill: parent; anchors.margins: 4; spacing: 3
                                    Row {
                                        width: parent.width; spacing: 4
                                        Text {
                                            width: parent.width - 50; elide: Text.ElideRight; textFormat: Text.PlainText
                                            text: (isCur ? "● " : "") + root.nodeLabel(modelData)
                                            color: root.fg; font.family: root.font; font.pixelSize: 10; font.bold: isCur
                                            MouseArea { anchors.fill: parent; onClicked: root.backend.setDefaultSource(modelData.id) }
                                        }
                                        FlatBtn {
                                            label: modelData.muted ? "M" : Math.round(audio.volume(modelData) * 100) + "%"
                                            compact: true; active: !modelData.muted; implicitWidth: 44; implicitHeight: 16
                                            onClicked: root.backend.setNodeMuted(modelData.id, !modelData.muted)
                                        }
                                    }
                                    PanelSlider {
                                        width: parent.width; from: 0; to: audio.volumeLimit; stepSize: 0.01; value: audio.volume(modelData)
                                        onMoved: audio.setVolume(modelData, value)
                                    }
                                }
                            }
                        }
                    }

                    // Column 3: Application Streams
                    Column {
                        width: (parent.width - 16) / 3
                        spacing: 5
                        Row {
                            width: parent.width; spacing: 6
                            Text { textFormat: Text.PlainText; text: strings.t("panel.applications") + " (" + root.streams.length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            FlatBtn { label: "<"; compact: true; enabledBtn: root.streamPage > 0; onClicked: root.streamPage-- }
                            FlatBtn { label: ">"; compact: true; enabledBtn: (root.streamPage + 1) * 4 < root.streams.length; onClicked: root.streamPage++ }
                        }
                        Text {
                            visible: root.streams.length === 0
                            textFormat: Text.PlainText
                            text: "No active playback streams"
                            color: Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.6)
                            font.family: root.font; font.pixelSize: 10
                        }
                        Repeater {
                            model: Math.min(4, Math.max(0, root.streams.length - root.streamPage * 4))
                            Rectangle {
                                required property int index
                                readonly property var modelData: root.streams[root.streamPage * 4 + index] || ({})
                                width: parent.width; height: 42; radius: 3
                                color: Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.05)
                                Column {
                                    anchors.fill: parent; anchors.margins: 4; spacing: 3
                                    Row {
                                        width: parent.width; spacing: 4
                                        Text {
                                            width: parent.width - 50; elide: Text.ElideRight; textFormat: Text.PlainText
                                            text: root.nodeLabel(modelData)
                                            color: root.fg; font.family: root.font; font.pixelSize: 10
                                        }
                                        FlatBtn {
                                            label: modelData.muted ? "M" : Math.round(audio.volume(modelData) * 100) + "%"
                                            compact: true; active: !modelData.muted; implicitWidth: 44; implicitHeight: 16
                                            onClicked: root.backend.setNodeMuted(modelData.id, !modelData.muted)
                                        }
                                    }
                                    PanelSlider {
                                        width: parent.width; from: 0; to: audio.volumeLimit; stepSize: 0.01; value: audio.volume(modelData)
                                        onMoved: audio.setVolume(modelData, value)
                                    }
                                }
                            }
                        }
                    }
                }

                // ============================================================
                // TAB 3: ROUTING, VIRTUAL NODES & CLOCK (ZERO SCROLL)
                // ============================================================
                Column {
                    visible: root.activeTab === 3
                    width: parent.width
                    spacing: 8

                    Row {
                        width: parent.width; spacing: 8
                        FlatBtn {
                            id: routingToggle
                            label: root.backend.routingEnabled ? "Managed Routing: ON" : "Managed Routing: OFF"
                            active: root.backend.routingEnabled
                            onClicked: root.backend.setRoutingEnabled(!root.backend.routingEnabled)
                        }
                        Text {
                            textFormat: Text.PlainText
                            width: parent.width - routingToggle.width - parent.spacing
                            elide: Text.ElideRight
                            text: "Links: " + root.backend.ownedLinks
                                  + "  |  Sink Vol: " + Math.round(Math.cbrt(root.backend.virtualSinkVolume) * 100) + "%"
                                  + (root.backend.virtualSinkOverdriven ? " (OVERDRIVEN)" : "")
                                  + (root.backend.foreignProcessors.length ? ("  |  Foreign: " + root.backend.foreignProcessors.join(",")) : "")
                            color: root.fg; font.family: root.font; font.pixelSize: 11
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }

                    Row {
                        width: parent.width; spacing: 10

                        // Left: Virtual Nodes + Clock
                        Column {
                            id: clockColumn
                            width: Math.min(340, parent.width * 0.52); spacing: 6
                            Text { textFormat: Text.PlainText; text: "Virtual Devices"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            Row {
                                width: parent.width; spacing: 4
                                PanelField {
                                    id: virtNameField
                                    width: 150; placeholderText: "virtual-name"
                                    color: root.fg; font.family: root.font; font.pixelSize: 11
                                }
                                FlatBtn { label: "+Sink"; compact: true; onClicked: if (virtNameField.text.trim().length) root.backend.createVirtualSink("peacepipe.user." + virtNameField.text.trim(), virtNameField.text.trim(), 2) }
                                FlatBtn { label: "+Src"; compact: true; onClicked: if (virtNameField.text.trim().length) root.backend.createVirtualSource("peacepipe.user." + virtNameField.text.trim(), virtNameField.text.trim(), 2) }
                            }
                            Repeater {
                                model: root.virtualNodes.slice(0, 3)
                                Row {
                                    required property var modelData
                                    width: parent.width; spacing: 6
                                    Text { width: 250; elide: Text.ElideRight; textFormat: Text.PlainText; text: modelData.name; color: root.fg; font.family: root.font; font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                                    FlatBtn { label: "Del"; compact: true; onClicked: root.backend.destroyVirtual(modelData.id) }
                                }
                            }

                            Text { textFormat: Text.PlainText; text: "PipeWire Clock"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            Flow {
                                width: parent.width
                                spacing: 4
                                Repeater {
                                    model: [44100, 48000, 96000]
                                    FlatBtn { required property int modelData; label: (modelData / 1000) + "k"; compact: true; onClicked: root.backend.setClock(modelData, 0) }
                                }
                                Repeater {
                                    model: [64, 128, 256, 512, 1024]
                                    FlatBtn { required property int modelData; label: String(modelData); compact: true; onClicked: root.backend.setClock(0, modelData) }
                                }
                            }
                        }

                        // Right: Patchbay Links (paginated 5/page)
                        Column {
                            width: parent.width - clockColumn.width - parent.spacing; spacing: 4
                            Row {
                                width: parent.width; spacing: 6
                                Text { textFormat: Text.PlainText; text: "Active Links (" + (root.backend.links || []).length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                                FlatBtn { label: "<"; compact: true; enabledBtn: root.linkPage > 0; onClicked: root.linkPage-- }
                                FlatBtn { label: ">"; compact: true; enabledBtn: (root.linkPage + 1) * 5 < (root.backend.links || []).length; onClicked: root.linkPage++ }
                            }
                            Repeater {
                                model: (root.backend.links || []).slice(root.linkPage * 5, root.linkPage * 5 + 5)
                                Rectangle {
                                    required property var modelData
                                    width: parent.width; height: 24; radius: 3
                                    color: Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.05)
                                    Row {
                                        anchors.fill: parent; anchors.margins: 3; spacing: 6
                                        Text {
                                            width: parent.width - 52; elide: Text.ElideRight; textFormat: Text.PlainText
                                            text: "#" + modelData.id + "  " + modelData.outputNode + " → " + modelData.inputNode
                                                  + (modelData.peacepipeOwned ? " [owned]" : "")
                                            color: root.fg; font.family: root.font; font.pixelSize: 10
                                            anchors.verticalCenter: parent.verticalCenter
                                        }
                                        FlatBtn {
                                            label: "Cut"; compact: true; enabledBtn: !!modelData.peacepipeOwned
                                            onClicked: root.backend.disconnectLink(modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ============================================================
                // TAB 4: PRESETS, SNAPSHOTS & IMPORT / EXPORT (ZERO SCROLL)
                // ============================================================
                Row {
                    visible: root.activeTab === 4
                    width: parent.width
                    spacing: 10

                    // Left: Presets (paginated 6/page + Save Custom)
                    Column {
                        id: presetColumn
                        width: Math.min(360, (parent.width - parent.spacing) * 0.46); spacing: 5
                        Row {
                            width: parent.width; spacing: 6
                            Text { textFormat: Text.PlainText; text: "Presets (" + root.allPresetNames.length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            FlatBtn { label: "<"; compact: true; enabledBtn: root.presetPage > 0; onClicked: root.presetPage-- }
                            FlatBtn { label: ">"; compact: true; enabledBtn: (root.presetPage + 1) * 6 < root.allPresetNames.length; onClicked: root.presetPage++ }
                        }
                        Row {
                            width: parent.width; spacing: 4
                            PanelField {
                                id: presetSaveField
                                width: parent.width - 70; placeholderText: "New preset name"
                                color: root.fg; font.family: root.font; font.pixelSize: 11
                            }
                            FlatBtn { label: "Save"; active: true; onClicked: { root.backend.savePreset(presetSaveField.text); presetSaveField.text = "" } }
                        }
                        Grid {
                            columns: 2; spacing: 4; width: parent.width
                            Repeater {
                                model: root.allPresetNames.slice(root.presetPage * 6, root.presetPage * 6 + 6)
                                Rectangle {
                                    required property string modelData
                                    readonly property bool isCustom: !!(root.backend.customPresets && root.backend.customPresets[modelData])
                                    width: (parent.width - 4) / 2; height: 26; radius: 3
                                    color: root.backend.activePreset === modelData
                                           ? root.brandBlue : Qt.rgba(root.fg.r, root.fg.g, root.fg.b, 0.06)
                                    Row {
                                        anchors.fill: parent; anchors.margins: 3; spacing: 4
                                        Text {
                                            width: parent.width - (isCustom ? 32 : 4); elide: Text.ElideRight; textFormat: Text.PlainText
                                            text: modelData
                                            color: root.backend.activePreset === modelData ? "white" : root.fg
                                            font.family: root.font
                                            font.pixelSize: 10
                                            anchors.verticalCenter: parent.verticalCenter
                                            MouseArea { anchors.fill: parent; onClicked: root.backend.selectPreset(modelData) }
                                        }
                                        FlatBtn {
                                            ink: root.backend.activePreset === modelData ? "white" : root.fg
                                            visible: isCustom; label: "×"; compact: true; implicitWidth: 22; implicitHeight: 18
                                            onClicked: root.backend.deletePreset(modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Right: Snapshots + Import / Export
                    Column {
                        width: parent.width - presetColumn.width - parent.spacing; spacing: 6
                        Row {
                            width: parent.width; spacing: 6
                            Text { textFormat: Text.PlainText; text: "Snapshots (" + root.snapshotNames.length + ")"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                            FlatBtn { label: "<"; compact: true; enabledBtn: root.snapshotPage > 0; onClicked: root.snapshotPage-- }
                            FlatBtn { label: ">"; compact: true; enabledBtn: (root.snapshotPage + 1) * 3 < root.snapshotNames.length; onClicked: root.snapshotPage++ }
                        }
                        Row {
                            width: parent.width; spacing: 4
                            PanelField {
                                id: snapField
                                width: parent.width - 70; placeholderText: "Snapshot name"
                                color: root.fg; font.family: root.font; font.pixelSize: 11
                            }
                            FlatBtn { label: "Snap"; active: true; onClicked: { root.backend.saveSnapshot(snapField.text); snapField.text = "" } }
                        }
                        Repeater {
                            model: root.snapshotNames.slice(root.snapshotPage * 3, root.snapshotPage * 3 + 3)
                            Row {
                                required property string modelData
                                width: parent.width; spacing: 4
                                Text { width: parent.width - 110; elide: Text.ElideRight; textFormat: Text.PlainText; text: modelData; color: root.fg; font.family: root.font; font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                                FlatBtn { label: "Load"; compact: true; onClicked: root.backend.recallSnapshot(modelData) }
                                FlatBtn { label: "Del"; compact: true; onClicked: root.backend.deleteSnapshot(modelData) }
                            }
                        }

                        Text { width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: "Import / Export (APO · AutoEq · Peace · EasyEffects)"; color: root.fg; font.family: root.font; font.pixelSize: 11; font.bold: true }
                        PanelField {
                            id: ioPathField
                            width: parent.width; placeholderText: "/path/to/preset.txt or .peace or .json"
                            color: root.fg; font.family: root.font; font.pixelSize: 11
                        }
                        Flow {
                            width: parent.width; spacing: 4
                            FlatBtn { label: "Import File"; compact: true; onClicked: root.backend.importFile(ioPathField.text) }
                            FlatBtn { label: "EasyFX"; compact: true; onClicked: root.backend.importEasyEffects(ioPathField.text) }
                            FlatBtn { label: "Peace Auto"; compact: true; onClicked: root.backend.importPeaceAutomation(ioPathField.text) }
                            FlatBtn { label: "Export APO"; compact: true; active: true; onClicked: root.backend.exportApo(ioPathField.text) }
                        }
                    }
                }

                RowLayout {
                    width: parent.width
                    visible: root.backend.errorMessage.length > 0 || !!audio.status
                    Text {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: root.backend.errorMessage || audio.status
                        color: root.fg
                        font.family: root.font
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    FlatBtn {
                        visible: !!root.backend.errorMessage
                        label: audio.action
                        active: true
                        onClicked: audio.retry()
                    }
                }
            }
        }
    }

    Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
}
