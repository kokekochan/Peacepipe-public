import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Brand.js" as Brand
import "Effects.js" as Effects

ApplicationWindow {
    AudioDevices { id: audio; controller: backend }
    readonly property bool eqReady: audio.playbackReady

    id: win
    width: backend.advancedMode ? 1220 : 920
    height: backend.advancedMode ? 800 : 540
    minimumWidth: backend.advancedMode ? 900 : 660
    minimumHeight: backend.advancedMode ? 600 : 430
    visible: true
    title: qsTr("Peacepipe")
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.brand
    readonly property color secondaryInk: Brand.tint(theme.foreground, 0.76)
    Rectangle {
        objectName: "windowRim"
        anchors.fill: parent
        z: 100
        color: "transparent"
        border.color: theme.brand
        border.width: 2
        radius: theme.radius
    }
    Material.background: theme.background
    Material.foreground: theme.foreground

    component LevelSlider: FlatSlider {
        ink: theme.foreground
        surface: theme.background
    }

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property string currentPage: "overview"
    readonly property var pageIds: ["overview", "equalizer", "effects", "applications",
                                    "devices", "routing", "profiles", "advanced", "diagnostics"]
    readonly property bool editing: !!activeFocusItem && (activeFocusItem instanceof TextInput
                                                         || activeFocusItem instanceof TextEdit)
    readonly property var currentSink: audio.currentSink
    readonly property real outputVolume: audio.volume(currentSink)

    function pageTitle(page) {
        if (page === "equalizer") return qsTr("Equalizer")
        if (page === "effects") return qsTr("Effects")
        if (page === "applications") return qsTr("Applications")
        if (page === "devices") return qsTr("Devices")
        if (page === "routing") return qsTr("Routing")
        if (page === "profiles") return qsTr("Profiles")
        if (page === "advanced") return qsTr("Settings")
        if (page === "diagnostics") return qsTr("Diagnostics")
        return qsTr("Overview")
    }
    function pageIndex(page) { return pageIds.indexOf(page) }
    function nodeById(id) {
        let values = backend.nodes
        for (let i = 0; i < values.length; ++i)
            if (values[i].id === id) return values[i]
        return null
    }
    function nodeLabel(node) { return audio.label(node) }
    readonly property var streams: backend.nodes.filter(n => n && n.isStream && n.name !== "peacepipe.recorder")
    function portsFor(nodeId, direction) {
        return backend.ports.filter(function(p) {
            return p && p.nodeId === nodeId && (!direction || p.direction === direction)
        })
    }
    function linksFor(nodeId) {
        return backend.links.filter(function(l) {
            return l && (l.outputNode === nodeId || l.inputNode === nodeId)
        })
    }
    Shortcut { sequence: "Ctrl+M"; enabled: backend.daemonConnected
               onActivated: backend.setAdvancedMode(!backend.advancedMode) }
    Shortcut { sequence: "?"; enabled: !win.editing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.editing; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: !win.editing; onActivated: audio.toggleEq() }
    Shortcut { sequence: "M"; enabled: !win.editing && win.currentSink; onActivated: backend.setNodeMuted(win.currentSink.id, !win.currentSink.muted) }
    Shortcut { sequence: "1"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "overview" }
    Shortcut { sequence: "2"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "equalizer" }
    Shortcut { sequence: "3"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "effects" }
    Shortcut { sequence: "4"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "applications" }
    Shortcut { sequence: "5"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "devices" }
    Shortcut { sequence: "6"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "routing" }
    Shortcut { sequence: "7"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "profiles" }
    Shortcut { sequence: "8"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "advanced" }
    Shortcut { sequence: "9"; enabled: backend.advancedMode && !win.editing; onActivated: win.currentPage = "diagnostics" }
    Shortcut { sequence: "["; enabled: !win.editing; onActivated: {
        var names = backend.presetNames
        var i = names.indexOf(backend.activePreset)
        if (names.length) backend.selectPreset(names[(i - 1 + names.length) % names.length])
    } }
    Shortcut { sequence: "]"; enabled: !win.editing; onActivated: {
        var names = backend.presetNames
        var i = names.indexOf(backend.activePreset)
        if (names.length) backend.selectPreset(names[(i + 1) % names.length])
    } }
    Shortcut { sequence: "Ctrl+Z"; enabled: !win.editing; onActivated: backend.undo() }
    Shortcut { sequence: "Ctrl+Shift+Z"; enabled: !win.editing; onActivated: backend.redo() }
    Shortcut { sequence: "Ctrl+S"; enabled: !win.editing && presetName.text.trim().length > 0
               onActivated: { backend.savePreset(presetName.text.trim()); presetName.clear() } }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        NormalView {
            anchors.fill: parent
            anchors.margins: Math.min(32, win.width * 0.035)
            visible: !backend.advancedMode
            controller: backend
            devices: audio
            ink: theme.foreground
            surface: theme.background
        }

        RowLayout {
            objectName: "advancedView"
            visible: backend.advancedMode
            anchors.fill: parent
            spacing: 0

            Rectangle {
                Layout.preferredWidth: 222
                Layout.fillHeight: true
                color: theme.colors.color0 || theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Item {
                            implicitWidth: 30
                            implicitHeight: 30
                            Image {
                                anchors.centerIn: parent
                                source: "qrc:/peacepipe.svg"
                                sourceSize: Qt.size(24, 24)
                            }
                        }
                        Label {
                            text: qsTr("Peacepipe")
                            font.pixelSize: 18
                            font.bold: true
                        }
                    }
                    ViewMode {
                        controller: backend
                        ink: theme.foreground
                        Layout.fillWidth: true
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        Layout.bottomMargin: 10
                        text: audio.status || qsTr("Connected")
                        color: theme.foreground
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    FlatButton {
                        visible: !audio.playbackReady || audio.overdriven
                        ink: theme.foreground
                        label: audio.action
                        active: true
                        onClicked: audio.retry()
                    }
                    Repeater {
                        model: [
                            { id: "overview", label: qsTr("Overview"), key: "1" },
                            { id: "equalizer", label: qsTr("Equalizer"), key: "2" },
                            { id: "effects", label: qsTr("Effects"), key: "3" },
                            { id: "applications", label: qsTr("Applications"), key: "4" },
                            { id: "devices", label: qsTr("Devices"), key: "5" },
                            { id: "routing", label: qsTr("Routing"), key: "6" },
                            { id: "profiles", label: qsTr("Profiles"), key: "7" },
                            { id: "advanced", label: qsTr("Settings"), key: "8" },
                            { id: "diagnostics", label: qsTr("Diagnostics"), key: "9" }
                        ]
                        delegate: Button {
                            required property var modelData
                            id: navButton
                            Layout.fillWidth: true
                            text: modelData.label
                            highlighted: win.currentPage === modelData.id
                            Layout.preferredHeight: Math.min(46, Math.max(28, (win.height - 255) / 9))
                            background: Rectangle {
                                radius: 5
                                color: navButton.highlighted ? theme.brand
                                    : Brand.tint(theme.foreground, navButton.hovered ? 0.1 : 0)
                                border.width: navButton.visualFocus ? 1 : 0
                                border.color: theme.foreground
                            }
                            onClicked: win.currentPage = modelData.id
                            contentItem: Label {
                                text: navButton.text
                                color: navButton.highlighted ? "white" : theme.foreground
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Label {
                        visible: win.height >= 685 && audio.playbackReady
                        Layout.fillWidth: true
                        text: audio.playbackReady ? qsTr("Managed routing active") : audio.status
                        color: win.secondaryInk
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        text: backend.activePreset
                        font.pixelSize: 12
                        font.bold: true
                        elide: Text.ElideRight
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 22
                    spacing: 16

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                text: win.pageTitle(win.currentPage)
                                font.pixelSize: 24
                                font.bold: true
                            }
                            OutputPicker {
                                objectName: "advancedOutputPicker"
                                devices: audio
                                compact: true
                                ink: theme.foreground
                                surface: theme.background
                                Layout.fillWidth: true
                                Layout.maximumWidth: 380
                            }
                        }
                        Label {
                            visible: backend.lastError.length > 0
                            text: qsTr("Error: %1").arg(backend.lastError)
                            color: theme.foreground
                            font.pixelSize: 11
                            Layout.maximumWidth: 320
                            elide: Text.ElideRight
                        }
                        RecordButton {
                            objectName: "record"
                            ink: theme.foreground
                            devices: audio
                            implicitHeight: 36
                        }
                        EqButton {
                            objectName: "bypass"
                            ink: theme.foreground
                            devices: audio
                            implicitHeight: 36
                        }
                        Button {
                            objectName: "helpButton"
                            text: "?"
                            flat: true
                            Material.roundedScale: theme.radius
                            onClicked: help.open()
                        }
                    }

                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: win.pageIndex(win.currentPage)

                        // Overview -------------------------------------------------
                        Item {
                            objectName: "overviewPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 14
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 14
                                    Repeater {
                                        model: [
                                            { label: qsTr("Output"), value: Math.round(win.outputVolume * 100) + "%" },
                                            { label: qsTr("EQ"), value: audio.eqOn ? qsTr("Active") : qsTr("Bypassed") },
                                            { label: qsTr("Preset"), value: backend.activePreset },
                                            { label: qsTr("Effective preamp"), value: backend.effectivePreampDb.toFixed(1) + " dB" }
                                        ]
                                        delegate: Rectangle {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 88
                                            radius: Math.min(4, theme.radius)
                                            color: theme.colors.color0 || theme.background
                                            border.color: Brand.tint(theme.foreground, 0.2)
                                            ColumnLayout {
                                                anchors.centerIn: parent
                                                spacing: 4
                                                Label {
                                                    Layout.alignment: Qt.AlignHCenter
                                                    text: modelData.label
                                                    color: win.secondaryInk
                                                    font.pixelSize: 11
                                                }
                                                Label {
                                                    Layout.alignment: Qt.AlignHCenter
                                                    text: modelData.value
                                                    font.pixelSize: 18
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    radius: Math.min(4, theme.radius)
                                    color: theme.colors.color0 || theme.background
                                    border.color: Brand.tint(theme.foreground, 0.2)
                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.margins: 20
                                        spacing: 10
                                        Label {
                                            text: qsTr("Quick actions")
                                            font.pixelSize: 16
                                            font.bold: true
                                        }
                                        Flow {
                                            Layout.fillWidth: true
                                            spacing: 4
                                            Button { text: qsTr("Flat"); Material.roundedScale: theme.radius; onClicked: backend.selectPreset("Flat") }
                                            Button { text: qsTr("Compress ×0.8"); Material.roundedScale: theme.radius; onClicked: backend.scaleBands(0.8) }
                                            Button { text: qsTr("Expand ×1.25"); Material.roundedScale: theme.radius; onClicked: backend.scaleBands(1.25) }
                                            Button { text: qsTr("Open equalizer"); Material.roundedScale: theme.radius; onClicked: win.currentPage = "equalizer" }
                                            Button { text: qsTr("Open effects"); Material.roundedScale: theme.radius; onClicked: win.currentPage = "effects" }
                                            Button { text: qsTr("Undo"); Material.roundedScale: theme.radius; onClicked: backend.undo() }
                                            Button { text: qsTr("Redo"); Material.roundedScale: theme.radius; onClicked: backend.redo() }
                                        }
                                        GridLayout {
                                            columns: 2
                                            columnSpacing: 24
                                            rowSpacing: 6
                                            Label { text: qsTr("Routing") }
                                            Label { text: backend.routing.enabled ? qsTr("Managed") : qsTr("Direct playback") }
                                            Label { text: qsTr("Target output") }
                                            Label { text: audio.label(audio.currentSink) || qsTr("None") }
                                            Label { text: qsTr("Owned links") }
                                            Label { text: String(backend.routing.ownedLinks || 0) }
                                            Label { text: qsTr("Audio engine") }
                                            Label { text: backend.controlEq ? qsTr("Filter-chain") : qsTr("Native DSP") }
                                        }
                                        Item { Layout.fillHeight: true }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Managed routing makes Peacepipe the default once the output is ready. Hardware volume stays at your chosen level.")
                                            wrapMode: Text.Wrap
                                            color: win.secondaryInk
                                            font.pixelSize: 11
                                        }
                                    }
                                }
                            }
                        }

                        // Equalizer ----------------------------------------------
                        Item {
                            objectName: "equalizerPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Label { text: qsTr("Preamp"); font.pixelSize: 12 }
                                    LevelSlider {
                                        id: preamp
                                        objectName: "preamp"
                                        Layout.fillWidth: true
                                        from: -12; to: 12; stepSize: 0.5
                                        value: backend.preampDb
                                        Material.roundedScale: theme.radius
                                        onMoved: backend.setPreamp(value)
                                    }
                                    Label { text: backend.preampDb.toFixed(1) + " dB"; Layout.preferredWidth: 70; font.pixelSize: 12 }
                                    CheckBox {
                                        id: clipping
                                        text: qsTr("Prevent clipping")
                                        checked: backend.preventClipping
                                        Material.roundedScale: theme.radius
                                        onToggled: backend.setPreventClipping(checked)
                                    }
                                    Label { text: qsTr("Headroom") }
                                    FlatPicker {
                                        ink: theme.foreground
                                        surface: theme.background
                                        model: [qsTr("Legacy"), qsTr("Combined")]
                                        currentIndex: backend.state.headroomMode === "combined" ? 1 : 0
                                        onActivated: backend.setHeadroomMode(currentIndex === 1 ? "combined" : "legacy")
                                    }
                                }

                                AdvancedEqualizer {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    controller: backend
                                    ink: theme.foreground
                                    surface: theme.background
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label { text: qsTr("Presets"); font.pixelSize: 12; font.bold: true }
                                    ComboBox {
                                        id: presetPicker
                                        Layout.fillWidth: true
                                        model: backend.activePreset === "Custom"
                                               ? ["Custom"].concat(backend.presetNames)
                                               : backend.presetNames
                                        currentIndex: Math.max(0, model.indexOf(backend.activePreset))
                                        Material.roundedScale: theme.radius
                                        onActivated: { if (currentText !== "Custom") backend.selectPreset(currentText) }
                                    }
                                    TextField {
                                        id: presetName
                                        Layout.preferredWidth: 190
                                        placeholderText: qsTr("New preset name")
                                        Material.roundedScale: theme.radius
                                        onAccepted: { if (text.trim().length) { backend.savePreset(text.trim()); clear() } }
                                    }
                                    Button {
                                        text: qsTr("Save")
                                        enabled: presetName.text.trim().length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: { backend.savePreset(presetName.text.trim()); presetName.clear() }
                                    }
                                    Button {
                                        text: qsTr("Delete")
                                        enabled: !!backend.state.customPresets?.[backend.activePreset]
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.deletePreset(backend.activePreset)
                                    }
                                }
                            }
                        }

                        // Effects ------------------------------------------------
                        Item {
                            objectName: "effectsPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    ComboBox {
                                        id: effectType
                                        model: Effects.types.map(type => Effects.name(type))
                                        Material.roundedScale: theme.radius
                                    }
                                    Button {
                                        text: qsTr("Add effect")
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.addEffect(Effects.types[effectType.currentIndex])
                                    }
                                    Label {
                                        text: qsTr("Effects run from top to bottom. Use the arrows to change the order.")
                                        color: win.secondaryInk
                                        font.pixelSize: 11
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                    }
                                }
                                ListView {
                                    id: effectList
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 8
                                    model: backend.effects.length
                                    delegate: Rectangle {
                                        id: rack
                                        required property int index
                                        readonly property var effect: backend.effects[index] || ({})
                                        width: ListView.view.width
                                        implicitHeight: effectColumn.implicitHeight + 20
                                        radius: Math.min(4, theme.radius)
                                        color: theme.colors.color0 || theme.background
                                        border.color: Brand.tint(theme.foreground, 0.2)
                                        ColumnLayout {
                                            id: effectColumn
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 10
                                            spacing: 6
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                Label {
                                                    text: Effects.name(effect.type) + (effect.id !== effect.type ? " · " + effect.id : "")
                                                    font.bold: true
                                                    Layout.fillWidth: true
                                                }
                                                FlatButton {
                                                    ink: theme.foreground
                                                    active: effect.type === "eq" || effect.enabled !== false
                                                    activeColor: effect.type === "eq"
                                                        ? effect.enabled ? Brand.onGreen : Brand.offRed
                                                        : Brand.blue
                                                    label: effect.enabled ? qsTr("On") : qsTr("Off")
                                                    onClicked: backend.setEffectEnabled(effect.id, !effect.enabled)
                                                }
                                                Button {
                                                    text: "↑"
                                                    enabled: index > 0
                                                    onClicked: backend.moveEffect(effect.id, index - 1)
                                                }
                                                Button {
                                                    text: "↓"
                                                    enabled: index + 1 < backend.effects.length
                                                    onClicked: backend.moveEffect(effect.id, index + 1)
                                                }
                                                Button {
                                                    text: qsTr("Remove")
                                                    enabled: effect.type !== "eq"
                                                    onClicked: backend.removeEffect(effect.id)
                                                }
                                            }
                                            EffectControls {
                                                Layout.fillWidth: true
                                                controller: backend
                                                effect: rack.effect
                                                ink: theme.foreground
                                                surface: theme.background
                                                onEditEq: win.currentPage = "equalizer"
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Applications -------------------------------------------
                        Item {
                            objectName: "applicationsPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                Label {
                                    text: qsTr("Playback and recording streams")
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 6
                                    model: win.streams.length
                                    delegate: Rectangle {
                                        required property int index
                                        readonly property var modelData: win.streams[index] || ({})
                                        width: ListView.view.width
                                        height: 88
                                        radius: Math.min(4, theme.radius)
                                        color: theme.colors.color0 || theme.background
                                        border.color: Brand.tint(theme.foreground, 0.2)
                                        ColumnLayout {
                                            anchors.fill: parent
                                            anchors.margins: 10
                                            spacing: 4
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: win.nodeLabel(modelData)
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: modelData.mediaClass
                                                    color: win.secondaryInk
                                                    font.pixelSize: 10
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                LevelSlider {
                                                    Layout.fillWidth: true
                                                    from: 0; to: audio.volumeLimit; stepSize: 0.01
                                                    value: audio.volume(modelData)
                                                    Material.roundedScale: theme.radius
                                                    onMoved: audio.setVolume(modelData, value)
                                                }
                                                Label {
                                                    text: Math.round(audio.volume(modelData) * 100) + "%"
                                                    Layout.preferredWidth: 48
                                                }
                                                Button {
                                                    text: modelData.muted ? qsTr("Unmute") : qsTr("Mute")
                                                    Material.roundedScale: theme.radius
                                                    onClicked: backend.setNodeMuted(modelData.id, !modelData.muted)
                                                }
                                                ComboBox {
                                                    id: streamTarget
                                                    Layout.preferredWidth: 220
                                                    model: [{ id: 0, description: qsTr("System default") }]
                                                        .concat(modelData.isSink ? audio.sinks : audio.sources)
                                                    textRole: "description"
                                                    valueRole: "id"
                                                    Material.roundedScale: theme.radius
                                                }
                                                Button {
                                                    text: qsTr("Move")
                                                    enabled: streamTarget.currentValue !== undefined
                                                    Material.roundedScale: theme.radius
                                                    onClicked: backend.moveStream(modelData.id, streamTarget.currentValue)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Devices ------------------------------------------------
                        Item {
                            objectName: "devicesPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                Label {
                                    text: qsTr("Hardware profiles, routes and channel volumes")
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 8
                                    model: backend.devices.length
                                    delegate: Rectangle {
                                        id: cardRow
                                        required property int index
                                        readonly property var modelData: backend.devices[index] || ({})
                                        readonly property var nodes: backend.nodes.filter(n => n && !n.isStream
                                            && String(n.deviceId || "") === String(cardRow.modelData.id))
                                        width: ListView.view.width
                                        implicitHeight: deviceColumn.implicitHeight + 20
                                        radius: Math.min(4, theme.radius)
                                        color: theme.colors.color0 || theme.background
                                        border.color: Brand.tint(theme.foreground, 0.2)
                                        ColumnLayout {
                                            id: deviceColumn
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 10
                                            spacing: 6
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.description || modelData.name || ""
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: (modelData.isBluetooth ? "Bluetooth · " : "") + (modelData.api || "")
                                                    color: win.secondaryInk
                                                    font.pixelSize: 10
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                visible: (modelData.profiles || []).length > 0
                                                Label { text: qsTr("Profile"); Layout.preferredWidth: 70; font.pixelSize: 11 }
                                                ComboBox {
                                                    id: profilePicker
                                                    Layout.fillWidth: true
                                                    model: modelData.profiles || []
                                                    currentIndex: model.findIndex(profile => profile.index === modelData.currentProfile?.index)
                                                    textRole: "description"
                                                    valueRole: "index"
                                                    Material.roundedScale: theme.radius
                                                }
                                                Button {
                                                    text: qsTr("Apply")
                                                    enabled: profilePicker.currentValue !== undefined
                                                    Material.roundedScale: theme.radius
                                                    onClicked: backend.setDeviceProfile(modelData.id, profilePicker.currentValue, true)
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                visible: (modelData.selectableRoutes || []).length > 0
                                                Label { text: qsTr("Route"); Layout.preferredWidth: 70; font.pixelSize: 11 }
                                                ComboBox {
                                                    id: routePicker
                                                    Layout.fillWidth: true
                                                    model: modelData.selectableRoutes || []
                                                    currentIndex: Math.max(0, model.findIndex(r => r.active))
                                                    textRole: "description"
                                                    valueRole: "index"
                                                    Material.roundedScale: theme.radius
                                                }
                                                Button {
                                                    text: qsTr("Apply")
                                                    enabled: routePicker.currentValue !== undefined
                                                    Material.roundedScale: theme.radius
                                                    onClicked: {
                                                        const port = routePicker.model[routePicker.currentIndex]
                                                        backend.setDeviceRoute(modelData.id, port.index, port.direction, true, port.node)
                                                    }
                                                }
                                            }
                                            Repeater {
                                                model: cardRow.nodes.length
                                                delegate: GridLayout {
                                                    id: nodeRow
                                                    required property int index
                                                    readonly property var modelData: cardRow.nodes[index] || ({})
                                                    readonly property var volumes: modelData.channelVolumes || []
                                                    columns: Math.max(2, Math.floor((width - 186) / 140) + 1)
                                                    Layout.fillWidth: true
                                                    columnSpacing: 6
                                                    Label {
                                                        text: nodeRow.modelData.description || nodeRow.modelData.name
                                                        Layout.preferredWidth: 180
                                                        elide: Text.ElideRight
                                                        font.pixelSize: 11
                                                    }
                                                    Repeater {
                                                        model: nodeRow.volumes.length
                                                        delegate: RowLayout {
                                                            required property int index
                                                            Label {
                                                                text: nodeRow.modelData.channelNames?.[index] || String(index + 1)
                                                                font.pixelSize: 10
                                                            }
                                                            LevelSlider {
                                                                from: 0; to: audio.volumeLimit; stepSize: 0.01
                                                                value: Math.cbrt(nodeRow.volumes[index] || 0)
                                                                Layout.preferredWidth: 110
                                                                onMoved: {
                                                                    let volumes = nodeRow.volumes.slice()
                                                                    volumes[index] = value * value * value
                                                                    backend.setNodeChannelVolumes(nodeRow.modelData.id, volumes)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Routing ------------------------------------------------
                        Item {
                            objectName: "routingPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                Label {
                                    text: qsTr("Patchbay and virtual nodes")
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    ComboBox { id: outputNode; Layout.fillWidth: true; model: backend.nodes; textRole: "name"; valueRole: "id"; Material.roundedScale: theme.radius }
                                    ComboBox { id: outputPort; Layout.preferredWidth: 160; model: outputNode.currentValue !== undefined ? win.portsFor(outputNode.currentValue, "out") : []; textRole: "name"; valueRole: "name"; Material.roundedScale: theme.radius }
                                    Label { text: "→" }
                                    ComboBox { id: inputNode; Layout.fillWidth: true; model: backend.nodes; textRole: "name"; valueRole: "id"; Material.roundedScale: theme.radius }
                                    ComboBox { id: inputPort; Layout.preferredWidth: 160; model: inputNode.currentValue !== undefined ? win.portsFor(inputNode.currentValue, "in") : []; textRole: "name"; valueRole: "name"; Material.roundedScale: theme.radius }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    CheckBox { id: activeLink; text: qsTr("Activated"); checked: true }
                                    CheckBox { id: exclusiveLink; text: qsTr("Exclusive") }
                                    CheckBox { id: pinLink; text: qsTr("Pin") }
                                    Button {
                                        text: qsTr("Connect")
                                        enabled: outputNode.currentValue !== undefined && inputNode.currentValue !== undefined
                                                 && outputPort.currentText.length > 0 && inputPort.currentText.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.connectLinkWithFlags(outputNode.currentValue, inputNode.currentValue,
                                                                               outputPort.currentText, inputPort.currentText,
                                                                               exclusiveLink.checked,
                                                                               pinLink.checked,
                                                                               activeLink.checked)
                                    }
                                    Label {
                                        text: qsTr("Exclusive only replaces Peacepipe-owned links; foreign links are never destroyed.")
                                        color: win.secondaryInk
                                        font.pixelSize: 10
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                    }
                                }
                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 4
                                    model: backend.links
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: ListView.view.width
                                        height: 48
                                        radius: Math.min(4, theme.radius)
                                        color: theme.colors.color0 || theme.background
                                        border.color: Brand.tint(theme.foreground, 0.2)
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 8
                                            Label {
                                                Layout.fillWidth: true
                                                text: (win.nodeLabel(win.nodeById(modelData.outputNode)) || modelData.outputNode)
                                                      + ":" + modelData.outputPort + " → "
                                                      + (win.nodeLabel(win.nodeById(modelData.inputNode)) || modelData.inputNode)
                                                      + ":" + modelData.inputPort
                                                elide: Text.ElideRight
                                                font.pixelSize: 11
                                            }
                                            Label {
                                                text: modelData.state || ""
                                                font.pixelSize: 10
                                                color: win.secondaryInk
                                            }
                                            Button {
                                                text: qsTr("Disconnect")
                                                enabled: modelData.peacepipeOwned === true
                                                Material.roundedScale: theme.radius
                                                onClicked: backend.disconnectLink(modelData.id)
                                            }
                                        }
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField {
                                        id: virtualName
                                        Layout.fillWidth: true
                                        placeholderText: qsTr("peacepipe.user.name")
                                        text: "peacepipe.user."
                                        Material.roundedScale: theme.radius
                                    }
                                    ComboBox { id: virtualKind; model: [qsTr("Sink"), qsTr("Source")]; Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Create virtual node")
                                        enabled: virtualName.text.startsWith("peacepipe.user.") && virtualName.text.length > 16
                                        Material.roundedScale: theme.radius
                                        onClicked: {
                                            if (virtualKind.currentIndex === 0)
                                                backend.createVirtualSink(virtualName.text, virtualName.text, 2)
                                            else
                                                backend.createVirtualSource(virtualName.text, virtualName.text, 2)
                                        }
                                    }
                                }
                            }
                        }

                        // Profiles -----------------------------------------------
                        Item {
                            objectName: "profilesPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField {
                                        id: presetSearch
                                        Layout.fillWidth: true
                                        placeholderText: qsTr("Search presets or tags")
                                        onTextChanged: backend.searchPresets(text, "")
                                        Material.roundedScale: theme.radius
                                    }
                                    TextField {
                                        id: snapshotName
                                        Layout.preferredWidth: 200
                                        placeholderText: qsTr("Snapshot name")
                                        Material.roundedScale: theme.radius
                                    }
                                    Button {
                                        text: qsTr("Save snapshot")
                                        enabled: snapshotName.text.trim().length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: { backend.saveSnapshot(snapshotName.text.trim()); snapshotName.clear() }
                                    }
                                }
                                ListView {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    spacing: 4
                                    model: presetSearch.text.length ? backend.presetSearchResults : backend.presetNames
                                    delegate: Rectangle {
                                        required property var modelData
                                        readonly property string presetName: typeof modelData === "string" ? modelData : modelData.name
                                        readonly property bool favorite: !!(backend.state.presetMetadata || [])
                                            .find(p => p.name === presetName)?.favorite
                                        width: ListView.view.width
                                        height: 48
                                        radius: Math.min(4, theme.radius)
                                        color: theme.colors.color0 || theme.background
                                        border.color: Brand.tint(theme.foreground, 0.2)
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 8
                                            Button {
                                                text: favorite ? "★" : "☆"
                                                flat: true
                                                onClicked: backend.setPresetFavorite(presetName, !favorite)
                                            }
                                            Label { text: presetName; Layout.fillWidth: true; elide: Text.ElideRight }
                                            Button {
                                                text: qsTr("Apply")
                                                Material.roundedScale: theme.radius
                                                onClicked: backend.selectPreset(presetName)
                                            }
                                            Button {
                                                text: qsTr("Tag")
                                                Material.roundedScale: theme.radius
                                                onClicked: {
                                                    let tags = tagEditor.text.length ? tagEditor.text.split(",") : []
                                                    backend.setPresetTags(presetName, tags)
                                                }
                                            }
                                        }
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField { id: tagEditor; Layout.fillWidth: true; placeholderText: qsTr("Tags for the selected preset (comma separated)"); Material.roundedScale: theme.radius }
                                }
                                Label { text: qsTr("Snapshots"); font.bold: true; font.pixelSize: 13 }
                                RowLayout {
                                    Layout.fillWidth: true
                                    visible: snapshotChoice.count > 0
                                    ComboBox {
                                        id: snapshotChoice
                                        Layout.fillWidth: true
                                        model: Object.keys(backend.snapshots).sort()
                                        Material.roundedScale: theme.radius
                                    }
                                    Button { text: qsTr("Recall"); Material.roundedScale: theme.radius; onClicked: backend.recallSnapshot(snapshotChoice.currentText) }
                                    Button { text: qsTr("Delete"); Material.roundedScale: theme.radius; onClicked: backend.deleteSnapshot(snapshotChoice.currentText) }
                                }
                                Label { text: qsTr("Automatic profiles"); font.bold: true; font.pixelSize: 13 }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField { id: autoMatch; Layout.fillWidth: true; placeholderText: qsTr("Application name contains"); Material.roundedScale: theme.radius }
                                    ComboBox { id: autoPreset; Layout.preferredWidth: 180; model: backend.presetNames; Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Add rule")
                                        enabled: autoMatch.text.length > 0 && autoPreset.currentText.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: {
                                            let rules = (backend.routing.autoProfiles || []).slice()
                                            rules.push({enabled: true, contains: autoMatch.text, preset: autoPreset.currentText})
                                            backend.setAutoProfiles(rules)
                                            autoMatch.clear()
                                        }
                                    }
                                }
                                ListView {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: Math.min(92, count * 48)
                                    visible: count > 0
                                    clip: true
                                    model: backend.routing.autoProfiles || []
                                    delegate: RowLayout {
                                        required property var modelData
                                        required property int index
                                        width: ListView.view.width
                                        spacing: 6
                                        Label {
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            text: (modelData.enabled === false ? "[off] " : "") + modelData.contains + " → " + modelData.preset
                                        }
                                        Button {
                                            text: qsTr("Remove")
                                            Material.roundedScale: theme.radius
                                            onClicked: {
                                                let rules = (backend.routing.autoProfiles || []).slice()
                                                rules.splice(index, 1)
                                                backend.setAutoProfiles(rules)
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Advanced -----------------------------------------------
                        Item {
                            objectName: "advancedPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 10
                                Label { text: qsTr("Clock and latency"); font.pixelSize: 16; font.bold: true }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label { text: qsTr("Rate"); Layout.preferredWidth: 104 }
                                    ComboBox { id: clockRate; model: [44100, 48000, 88200, 96000, 176400, 192000]; currentIndex: model.indexOf(backend.state.sampleRate || 48000); Material.roundedScale: theme.radius }
                                    Label { text: qsTr("Quantum") }
                                    ComboBox { id: clockQuantum; model: [32, 64, 128, 256, 512, 1024, 2048]; currentIndex: model.indexOf(backend.state.settings?.quantum || 256); Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Apply clock")
                                        enabled: clockRate.currentIndex >= 0 && clockQuantum.currentIndex >= 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.setClock(clockRate.currentValue, clockQuantum.currentValue, 32, 8192)
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label { text: qsTr("Node latency"); Layout.preferredWidth: 104 }
                                    ComboBox { id: latencyNode; Layout.fillWidth: true; model: backend.nodes; textRole: "name"; valueRole: "id"; Material.roundedScale: theme.radius }
                                    TextField { id: latencyNs; Layout.preferredWidth: 120; text: "0"; inputMethodHints: Qt.ImhDigitsOnly; Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Set latency (ns)")
                                        enabled: latencyNode.currentValue !== undefined
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.setNodeLatency(latencyNode.currentValue, Number(latencyNs.text))
                                    }
                                }
                                Label { text: qsTr("Preset import and export"); font.pixelSize: 16; font.bold: true }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField { id: importPath; Layout.fillWidth: true; placeholderText: qsTr("APO / AutoEq / Peace file to import"); Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Import")
                                        enabled: importPath.text.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.importFile(importPath.text, false)
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField { id: exportPath; Layout.fillWidth: true; placeholderText: qsTr("Export Equalizer APO file"); Material.roundedScale: theme.radius }
                                    Button {
                                        text: qsTr("Export")
                                        enabled: exportPath.text.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.exportApo(exportPath.text)
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    TextField {
                                        id: easyEffectsPath
                                        Layout.fillWidth: true
                                        placeholderText: qsTr("EasyEffects preset JSON")
                                        Material.roundedScale: theme.radius
                                    }
                                    Button {
                                        text: qsTr("Import EasyEffects")
                                        enabled: easyEffectsPath.text.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.importEasyEffects(easyEffectsPath.text, true)
                                    }
                                    TextField {
                                        id: peaceAutomationPath
                                        Layout.fillWidth: true
                                        placeholderText: qsTr("Peace .peaceset / peace.ini")
                                        Material.roundedScale: theme.radius
                                    }
                                    Button {
                                        text: qsTr("Import automation")
                                        enabled: peaceAutomationPath.text.length > 0
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.importPeaceAutomation(peaceAutomationPath.text, true)
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("The import report and exported files identify unsupported settings.")
                                    color: win.secondaryInk
                                    font.pixelSize: 11
                                    wrapMode: Text.Wrap
                                }
                                Label { text: qsTr("Import report"); font.bold: true }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    radius: theme.radius
                                    clip: true
                                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                                    Label {
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        text: backend.lastImportReport || qsTr("No import has been performed.")
                                        wrapMode: Text.Wrap
                                        elide: Text.ElideRight
                                        font.family: "monospace"
                                        font.pixelSize: 10
                                    }
                                }
                            }
                        }

                        // Diagnostics --------------------------------------------
                        Item {
                            objectName: "diagnosticsPage"
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 12
                                Label { text: qsTr("Backend status"); font.pixelSize: 16; font.bold: true }
                                GridLayout {
                                    columns: 2
                                    columnSpacing: 20
                                    rowSpacing: 8
                                    Label { text: qsTr("Daemon") }
                                    Label { text: backend.daemonConnected ? qsTr("Connected") : qsTr("Reconnecting…") }
                                    Label { text: qsTr("PipeWire graph") }
                                    Label { text: backend.graphConnected ? qsTr("Connected") : qsTr("Reconnecting…") }
                                    Label { text: qsTr("EQ control") }
                                    Label { text: !eqReady ? audio.status : audio.eqOn ? qsTr("Active") : qsTr("Bypassed") }
                                    Label { text: qsTr("Engine format") }
                                    Label { text: (backend.state.sampleRate || 0) + " Hz · " + (backend.state.channelPositions || []).join(" ") }
                                    Label { text: qsTr("Known audio nodes") }
                                    Label { text: String(backend.nodes.length) }
                                    Label { text: qsTr("Devices") }
                                    Label { text: String(backend.devices.length) }
                                    Label { text: qsTr("Links") }
                                    Label { text: String(backend.links.length) }
                                    Label { text: qsTr("State revision") }
                                    Label { text: String(backend.revision) }
                                    Label { text: qsTr("Routing") }
                                    Label { text: backend.routing.enabled ? qsTr("Managed") : qsTr("Direct playback") }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: backend.lastError.length > 0
                                    text: qsTr("Error: %1").arg(backend.lastError)
                                    color: theme.foreground
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: (backend.routing.graph || []).length
                                          ? qsTr("Foreign processors: %1").arg((backend.routing.graph || []).join(", "))
                                          : qsTr("No foreign processors detected")
                                    color: win.secondaryInk
                                    font.pixelSize: 11
                                    wrapMode: Text.Wrap
                                }
                                RowLayout {
                                    spacing: 8
                                    Button { text: qsTr("Refresh"); Material.roundedScale: theme.radius; onClicked: backend.refresh() }
                                    Button {
                                        text: eqReady ? qsTr("Apply EQ") : audio.action
                                        Material.roundedScale: theme.radius
                                        onClicked: eqReady ? backend.applyEq() : audio.retry()
                                    }
                                    Button { text: qsTr("Reset meters"); Material.roundedScale: theme.radius; onClicked: backend.resetMeters() }
                                }
                                Item { Layout.fillHeight: true }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Use one EQ at a time. Running the legacy filter and Peacepipe together can apply the curve twice.")
                                    color: win.secondaryInk
                                    font.pixelSize: 11
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: Brand.tint(theme.foreground, 0.2)
            radius: theme.radius
        }
        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Repeater {
                model: [
                    { keys: "Ctrl+M", action: qsTr("Switch mode") },
                    { keys: "1–9", action: qsTr("Switch page") },
                    { keys: "Space", action: qsTr("Toggle EQ bypass") },
                    { keys: "M", action: qsTr("Mute the current output") },
                    { keys: "[", action: qsTr("Previous preset") },
                    { keys: "]", action: qsTr("Next preset") },
                    { keys: "Ctrl+Z", action: qsTr("Undo") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "Ctrl+S", action: qsTr("Save the named preset") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label { Layout.preferredWidth: 100; text: modelData.keys; color: theme.foreground; font.bold: true }
                    Label { text: modelData.action }
                }
            }
        }
    }
}