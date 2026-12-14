import QtQuick
import Quickshell
import Quickshell.Io

QtObject {
    id: root

    property bool connected: false
    property var state: ({})
    property var graph: ({})
    property var routing: ({})
    property var meters: []
    property var captureMeters: []
    property var spectrum: []
    property string errorMessage: ""
    property string statusMessage: ""
    property int nextRequestId: 1

    readonly property bool daemonConnected: connected
    readonly property bool advancedMode: state.settings?.mode === "advanced"
    readonly property string lastError: errorMessage
    readonly property bool graphConnected: !!graph.connected
    readonly property bool controlEq: !!state.controlEq
    readonly property bool eqEnabled: state.enabled !== false
    readonly property bool preventClipping: !!state.preventClipping
    readonly property string activePreset: state.preset || "Flat"
    readonly property string headroomMode: state.headroomMode || "legacy"
    readonly property double preampDb: state.preamp || 0
    readonly property double effectivePreampDb: state.effectivePreamp !== undefined
                                                 ? state.effectivePreamp : preampDb
    readonly property var bands: state.bands || []
    readonly property var effects: state.effects || []
    readonly property var presetNames: state.presetNames || []
    readonly property var customPresets: state.customPresets || ({})
    readonly property var presetMetadata: state.presetMetadata || []
    readonly property var slots: state.slots || ({})
    readonly property var snapshots: state.snapshots || ({})
    readonly property int revision: state.revision || 0

    readonly property var nodes: graph.nodes || []
    readonly property var devices: graph.devices || []
    readonly property var links: graph.links || []
    readonly property var ports: graph.ports || []
    readonly property var foreignProcessors: graph.foreignProcessors || routing.graph || []

    readonly property bool routingEnabled: !!routing.enabled
    readonly property int targetSinkId: routing.targetSink || 0
    readonly property int targetSourceId: routing.targetSource || 0
    readonly property string targetSinkName: routing.targetSinkName || ""
    readonly property string targetSourceName: routing.targetSourceName || ""
    readonly property int ownedLinks: routing.ownedLinks || 0
    readonly property var routingDiagnostics: routing.diagnostics || []
    readonly property double virtualSinkVolume: routing.virtualSinkVolume !== undefined
                                                ? routing.virtualSinkVolume : 1.0
    readonly property bool virtualSinkOverdriven: !!routing.virtualSinkOverdriven
    readonly property string defaultSinkName: graph.defaultSink || ""
    readonly property string defaultSourceName: graph.defaultSource || ""

    function request(method, params) {
        var message = { id: nextRequestId++, method: method }
        if (params) message.params = params
        if (socket.connected) {
            socket.write(JSON.stringify(message) + "\n")
            socket.flush()
        }
        return message.id
    }

    property Process service: Process {
        command: ["systemctl", "--user", "start", "peacepipe.service"]
        onExited: function(code) {
            if (code && !root.connected)
                root.errorMessage = qsTr("Check peacepipe.service in the user journal")
            root.refresh()
        }
    }

    function startService() {
        if (!connected && !service.running) service.running = true
    }

    function refresh() {
        if (socket.connected) request("state.get", { includeGraph: true })
        else reconnect.restart()
    }

    // Only the daemon mutates EQ state. A rejected or disconnected write
    // must not leave the widget showing a value that was never applied.
    function setBand(index, gain) {
        request("eq.setBand", { index, gain })
    }
    function setBandPoint(index, freq, gain) {
        request("eq.setBand", { index, freq, gain })
    }
    function setFrequency(index, frequency) {
        request("eq.setBand", { index, freq: Math.round(frequency) })
    }
    function setQ(index, q) {
        request("eq.setBand", { index, q })
    }

    function setBandType(index, type) {
        request("eq.setBand", { index: index, field: "type", value: type })
    }

    function setBandEnabled(index, enabled) {
        request("eq.setBand", { index: index, field: "enabled", value: !!enabled })
    }

    function setBandChannel(index, channel) {
        request("eq.setBand", { index: index, field: "channel", value: channel })
    }

    function addBand(index, freq, gain, q, type) {
        request("eq.addBand", { index, freq, gain, q, type })
    }
    function removeBand(index) { request("eq.removeBand", { index: index }) }
    function setBandLayout(count) { request("eq.setLayout", { count: count }) }
    function setHeadroomMode(mode) { request("eq.setHeadroomMode", { mode: mode }) }
    function undo() { request("eq.undo") }
    function redo() { request("eq.redo") }
    function resetMeters() { request("mixer.resetMeters") }
    function startRecording(folder) { request("recording.start", { folder }) }
    function stopRecording() { request("recording.stop") }
    function setAdvancedMode(advanced) {
        request("settings.setMode", { mode: advanced ? "advanced" : "normal" })
    }

    function setPreamp(value) { request("eq.setPreamp", { value }) }
    function setEqEnabled(value) { request("eq.setEnabled", { value: !!value }) }
    function setPreventClipping(value) { request("eq.setPreventClipping", { value: !!value }) }
    function selectPreset(name) { request("eq.selectPreset", { name: name }) }
    function savePreset(name) { if (name && name.trim().length) request("eq.savePreset", { name: name.trim() }) }
    function deletePreset(name) { if (name) request("eq.deletePreset", { name: name }) }
    function togglePresetFavorite(name, fav) { request("presets.favorite", { name: name, favorite: !!fav }) }
    function storeSlot(slot) { request("eq.storeSlot", { slot: String(slot) }) }
    function recallSlot(slot) { request("eq.recallSlot", { slot: String(slot) }) }
    function scaleBands(factor) { request("eq.scale", { value: factor }) }
    function resetFlat() { request("eq.reset") }

    // Effects -----------------------------------------------------------------
    function addEffect(type) { request("effects.add", { type: type }) }
    function removeEffect(id) { request("effects.remove", { id: id }) }
    function moveEffect(id, index) { request("effects.move", { id: id, index: index }) }
    function setEffectEnabled(id, enabled) { request("effects.setEnabled", { id: id, enabled: !!enabled }) }
    function setEffectParam(id, key, value) { request("effects.setParam", { id: id, key: key, value: value }) }
    function setEffectParams(id, params) { request("effects.setParams", { id: id, params: params }) }
    function setConvolutionIr(id, path) { request("effects.setConvolutionIr", { id: id, path: path }) }

    // Snapshots & Import / Export ---------------------------------------------
    function saveSnapshot(name) { if (name && name.trim().length) request("snapshots.save", { name: name.trim() }) }
    function recallSnapshot(name) { if (name) request("snapshots.recall", { name: name }) }
    function deleteSnapshot(name) { if (name) request("snapshots.delete", { name: name }) }
    function importFile(path) { if (path && path.trim().length) request("import.file", { path: path.trim() }) }
    function importEasyEffects(path) { if (path && path.trim().length) request("migration.easyEffects", { path: path.trim(), apply: true }) }
    function importPeaceAutomation(path) { if (path && path.trim().length) request("migration.peaceAutomation", { path: path.trim(), apply: true }) }
    function exportApo(path) { if (path && path.trim().length) request("export.apo", { path: path.trim() }) }

    // Mixer, Devices & Routing ------------------------------------------------
    function setNodeVolume(node, volume) { request("mixer.setVolume", { node: node, value: volume }) }
    function setNodeMuted(node, muted) { request("mixer.setMute", { node: node, muted: !!muted }) }
    function setDefaultSink(node) { request("mixer.setDefaultSink", { node: node }) }
    function setDefaultSource(node) { request("mixer.setDefaultSource", { node: node }) }
    function moveStream(node, target) { request("mixer.moveStream", { node: node, target: target }) }
    function setRoutingEnabled(enabled) { request("routing.setEnabled", { enabled: !!enabled }) }
    function setTargetSink(node) { request("routing.setTargetSink", { node: node }) }
    function setTargetSource(node) { request("routing.setTargetSource", { node: node }) }
    function createVirtualSink(name, description, channels) {
        request("routing.createVirtualSink", { name: name, description: description || name, channels: channels || 2 })
    }
    function createVirtualSource(name, description, channels) {
        request("routing.createVirtualSource", { name: name, description: description || name, channels: channels || 2 })
    }
    function destroyVirtual(node) { request("routing.destroyVirtual", { node: node }) }
    function connectNodes(outputNode, inputNode, pin, passive, exclusive) {
        request("routing.connect", {
            outputNode: outputNode, inputNode: inputNode,
            pin: !!pin, passive: !!passive, exclusive: !!exclusive
        })
    }
    function disconnectLink(linkId) { request("routing.disconnect", { link: linkId }) }
    function setDeviceProfile(deviceId, profileIndex) {
        request("devices.setProfile", { device: deviceId, index: profileIndex })
    }
    function setDeviceRoute(device, index, direction, save, node) {
        request("devices.setRoute", { device, index, direction, save, node,
                                      selectOutput: direction === "output" })
    }
    function setClock(rate, quantum) {
        var params = {}
        if (rate > 0) params.rate = rate
        if (quantum > 0) params.quantum = quantum
        request("settings.setClock", params)
    }

    readonly property var response: state.responseDb || []
    readonly property int sampleRate: state.sampleRate || 48000

    function applyStatePayload(st) {
        if (!st) return
        state = st
        if (st.meters) meters = st.meters
        if (st.captureMeters) captureMeters = st.captureMeters
        if (st.spectrum) spectrum = st.spectrum
        if (st.routing) routing = st.routing
    }

    function handleMessage(message) {
        if (message.event === "graph.changed") {
            if (message.graph) graph = message.graph
            return
        }
        if (message.event === "graph.parameters") {
            var list = (graph.nodes || []).slice()
            var updates = message.nodes || []
            for (var u = 0; u < updates.length; u++) {
                for (var n = 0; n < list.length; n++) {
                    if (list[n].id === updates[u].id) {
                        list[n] = updates[u]
                        break
                    }
                }
            }
            graph = Object.assign({}, graph, { nodes: list })
            return
        }
        if (message.event === "meters") {
            if (message.meters) meters = message.meters
            if (message.captureMeters) captureMeters = message.captureMeters
            if (message.spectrum) spectrum = message.spectrum
            return
        }
        if (message.event === "state.changed" || message.event === "hello") {
            applyStatePayload(message.state)
            if (message.routing) routing = message.routing
            if (message.graph) graph = message.graph
            errorMessage = ""
            return
        }
        if (message.id) {
            if (message.ok === false) {
                errorMessage = message.error || "Peacepipe request failed"
            } else {
                errorMessage = ""
                applyStatePayload(message.state)
                if (message.routing) routing = message.routing
                if (message.graph) graph = message.graph
            }
        }
    }

    property Socket socket: Socket {
        path: (Quickshell.env("XDG_RUNTIME_DIR") || "/tmp") + "/peacepipe/control.sock"
        connected: true
        parser: SplitParser { onRead: function(line) {
            try {
                let message = JSON.parse(line)
                root.handleMessage(message)
            } catch (e) {
                root.errorMessage = "Invalid response from Peacepipe"
            }
        } }
        onConnectionStateChanged: {
            root.connected = connected
            if (connected) {
                reconnect.stop()
                // hello already includes state, graph and routing.
            } else {
                reconnect.start()
            }
        }
        onError: function() {
            root.connected = false
            reconnect.start()
        }
    }

    property Timer reconnect: Timer {
        interval: 1000
        repeat: false
        onTriggered: {
            if (root.socket.connected) return
            root.socket.connected = false
            root.socket.connected = true
        }
    }

}
