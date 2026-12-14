import QtQuick

// A jack is often a second route on the speaker node. Preserve both the
// card and the node so the daemon can resolve the correct profile device.
QtObject {
    id: model
    required property QtObject controller

    property var dialogWindow: null
    property bool pickingFolder: false
    property string dialogError: ""
    readonly property var recording: controller.daemonConnected ? controller.state.recording || ({}) : ({})
    property int recordedSeconds: 0
    property Timer clock: Timer {
        repeat: true
        triggeredOnStart: true
        interval: 1000
        running: !!model.recording.active
        onTriggered: model.recordedSeconds = Math.max(0,
                     Math.floor((Date.now() - model.recording.startedAt) / 1000))
    }
    readonly property string recordingStatus: {
        if (dialogError || recording.error) return dialogError || recording.error
        if (!recording.active) return ""
        if (recording.stopping) return qsTr("Saving recording…")
        const time = Math.floor(recordedSeconds / 60) + ":" + String(recordedSeconds % 60).padStart(2, "0")
        return qsTr("Recording %1").arg(time) + " · " + recording.file.split("/").pop()
    }

    function endpoints(output) {
        const foreign = controller.routing.graph || []
        return controller.nodes.filter(n => n && !n.isStream && (output ? n.isSink : n.isSource)
            && !String(n.name).startsWith("peacepipe.") && !foreign.includes(n.name))
    }

    function label(node) {
        return node ? node.description || node.applicationName || node.name : ""
    }

    readonly property var sinks: endpoints(true)
    readonly property var sources: endpoints(false)
    readonly property var currentSink: sinks.find(n => controller.routing.enabled && n.id === controller.targetSinkId)
                                        || sinks.find(n => n.name === controller.defaultSinkName)
                                        || sinks[0] || null
    readonly property var currentSource: sources.find(n => controller.routing.enabled && n.id === controller.targetSourceId)
                                          || sources.find(n => n.name === controller.defaultSourceName)
                                          || sources[0] || null
    readonly property var outputs: {
        const result = []
        for (const sink of sinks) {
            const card = controller.devices.find(c => String(c.id) === String(sink.deviceId))
            const routes = (card?.selectableRoutes || []).filter(r => r.node === sink.id
                                                                   && r.direction === "output")
            if (!routes.length) {
                result.push({ sink, label: label(sink) })
            } else {
                for (const route of routes) {
                    const port = route.description || route.name
                    result.push({ sink, route, card: card.id,
                                  label: sinks.length > 1 ? port + " · " + label(sink) : port })
                }
            }
        }
        return result
    }
    readonly property int outputIndex: selectedOutput(outputs)
    function selectedOutput(rows) {
        if (!currentSink || !rows) return -1
        // Don't mark an arbitrary jack as selected while EnumRoute arrives.
        return rows.findIndex(o => o.sink.id === currentSink.id && (!o.route || o.route.active))
    }

    // SPA carries linear amplitude. Desktop mixer percentages (wpctl and
    // PulseAudio) use the cubic volume scale. Keep the IPC contract linear.
    readonly property real volumeLimit: 1
    readonly property var virtualSink: controller.nodes.find(n => n.id === controller.routing.virtualSink)
    readonly property bool overdriven: currentSink?.volume > 1.001 || virtualSink?.volume > 1.001
    function restoreUnity() {
        for (const sink of [currentSink, virtualSink])
            if (sink?.volume > 1.001) setVolume(sink, 1)
    }
    function volume(node) { return Math.cbrt(Math.max(0, node?.volume || 0)) }
    function setVolume(node, value) {
        if (node) controller.setNodeVolume(node.id, Math.pow(Math.max(0, Math.min(volumeLimit, value)), 3))
    }

    function selectOutput(choice) {
        if (!choice) return
        if (choice.route)
            controller.setDeviceRoute(choice.card, choice.route.index, "output", true, choice.sink.id)
        else
            controller.setDefaultSink(choice.sink.id)
    }

    readonly property var disabledEq: controller.effects.find(e => !e.enabled && e.type === "eq")
    readonly property bool eqOn: controller.eqEnabled && !disabledEq && playbackReady
    function toggleEq() {
        if (!playbackReady) {
            if (!canRoute) {
                retry()
                return
            }
            controller.setRoutingEnabled(true)
            if (controller.eqEnabled && !disabledEq) return
        }
        if (disabledEq) controller.setEffectEnabled(disabledEq.id, true)
        if (!disabledEq || !controller.eqEnabled) controller.setEqEnabled(!eqOn)
    }

    readonly property bool nativeEngine: controller.state.engine === "dsp"
    readonly property bool playbackReady: controller.daemonConnected && controller.graphConnected
        && (nativeEngine ? !!controller.routing.playbackReady
                         : controller.controlEq && controller.nodes.some(n => n.name === "equalizer_apo"))
    readonly property string status: {
        if (!controller.daemonConnected) return qsTr("Reconnecting to Peacepipe…")
        if (!controller.graphConnected) return qsTr("Reconnecting to PipeWire…")
        if (controller.state.saveError) return controller.state.saveError
        if (controller.state.recovery) return qsTr("Check state.json. Edits go to state.recovery.json.")
        if (nativeEngine && !controller.routing.enabled) return qsTr("Direct playback")
        if (!currentSink) return qsTr("Connect an output to start listening")
        if (!playbackReady) return nativeEngine ? qsTr("Connecting to output…") : qsTr("Start the native audio service")
        if (overdriven) return qsTr("Output above 100% can distort")
        return recordingStatus
    }
    readonly property bool canRoute: nativeEngine && controller.daemonConnected
                                     && controller.graphConnected && !controller.routing.enabled
    readonly property string action: !controller.daemonConnected ? qsTr("Start service")
                                     : canRoute ? qsTr("Enable EQ")
                                     : overdriven && playbackReady ? qsTr("Set 100%") : qsTr("Retry")
    function retry() {
        if (!controller.daemonConnected) controller.startService()
        else if (canRoute) toggleEq()
        else if (nativeEngine && controller.graphConnected && !playbackReady)
            controller.setRoutingEnabled(true)
        else if (overdriven && playbackReady) restoreUnity()
        else controller.refresh()
    }
}
