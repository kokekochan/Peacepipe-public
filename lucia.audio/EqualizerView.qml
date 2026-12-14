import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls
import "../quick/Brand.js" as Brand
import Quickshell
import Quickshell.Io
import qs.Ui
import qs.Commons
import qs.Commons as Commons

Column {
  id: eqRoot
  width: parent ? parent.width : Style.space(400)
  spacing: Style.space(10)

  required property var bar
  required property var strings
  property bool panelOpen: false

  property bool eqEnabled: true
  property string activePreset: "Flat"
  property real preampDb: 0
  property bool preventClipping: true
  property real effectivePreampDb: preampDb
  property var presetNames: []
  property var bands: []

  readonly property color fg: bar ? bar.foreground : "#e8e2e8"
  readonly property color mutedFg: Qt.darker(fg, 1.45)
  readonly property color accentCol: Brand.blue
  readonly property color cardBg: Qt.rgba(fg.r, fg.g, fg.b, 0.05)
  readonly property color borderCol: Qt.rgba(fg.r, fg.g, fg.b, 0.12)
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family

  // Pending throttled command queue for smooth real-time dragging
  property var commands: []
  property var customNames: []
  property bool offline: false
  property bool connected: false
  property var snapshots: ({})
  property bool editing: false
  signal finishEditing()
  readonly property bool userPreset: customNames.indexOf(activePreset) >= 0

  function formatFreq(f) {
    if (f >= 1000) return (f / 1000) + "k"
    return String(f)
  }

  function formatDb(v) {
    var r = Math.round(v * 10) / 10
    var s = (r > 0 ? "+" : "") + r.toFixed(1)
    return s
  }

  function applyStateJson(raw) {
    try {
      var response = JSON.parse(raw)
      var st = response.state || response
      snapshots = st.slots || {}
      connected = st.connected !== false
      customNames = Object.keys(st.customPresets || {})
      if (st.enabled !== undefined) eqEnabled = !!st.enabled
      if (st.preset !== undefined) activePreset = String(st.preset)
      if (st.preamp !== undefined) preampDb = Number(st.preamp)
      preventClipping = !!st.preventClipping
      effectivePreampDb = st.effectivePreamp !== undefined ? Number(st.effectivePreamp) : preampDb
      if (Array.isArray(st.bands) && st.bands.length === 10) {
        var next = []
        for (var i = 0; i < st.bands.length; i++) {
          next.push({
            freq: Number(st.bands[i].freq),
            gain: Number(st.bands[i].gain),
            q: Number(st.bands[i].q || 1.41)
          })
        }
        bands = next
      }
      if (Array.isArray(st.presetNames)) presetNames = st.presetNames
      curveCanvas.requestPaint()
    } catch (e) {}
  }

  // Merge only consecutive moves on the same slider. Preserve other edits in order.
  function enqueue(args, delay) {
    var pending = commands.slice()
    var last = pending[pending.length - 1]
    if (last && last[0] === args[0] && (args[0] === "set-preamp" ||
        (args[0] === "set-band" && last[1] === args[1])))
      pending.pop()
    pending.push(args)
    commands = pending
    if (!ctlProc.running && !throttleTimer.running) {
      throttleTimer.interval = delay
      throttleTimer.start()
    }
  }

  function runCtl(args) { enqueue(args, 1) }
  function queueCtl(args) { enqueue(args, 32) }

  function refresh() {
    runCtl(["get"])
  }

  function setBandGain(idx, gain) {
    var clamped = Math.round(Math.max(-12, Math.min(12, gain)) * 10) / 10
    var copy = bands.slice()
    copy[idx] = { freq: copy[idx].freq, gain: clamped, q: copy[idx].q }
    bands = copy
    activePreset = "Custom"
    curveCanvas.requestPaint()
    queueCtl(["set-band", String(idx), clamped.toFixed(1)])
  }

  function setPreamp(db) {
    var clamped = Math.round(Math.max(-12, Math.min(12, db)) * 10) / 10
    preampDb = clamped
    activePreset = "Custom"
    curveCanvas.requestPaint()
    queueCtl(["set-preamp", clamped.toFixed(1)])
  }

  function selectPreset(name) {
    activePreset = name
    runCtl(["set-preset", name])
  }

  function toggleEq() {
    eqEnabled = !eqEnabled
    curveCanvas.requestPaint()
    runCtl(["set-enabled", eqEnabled ? "1" : "0"])
  }

  function setPreventClipping(on) {
    preventClipping = on
    runCtl(["set-prevent-clipping", on ? "1" : "0"])
  }

  function resetFlat() {
    runCtl(["reset"])
  }

  // Legacy writes are persisted before the graph is updated. Reapply the
  // saved settings when the filter returns, only while the panel is open.
  Timer {
    interval: 2000
    repeat: true
    running: eqRoot.panelOpen && (eqRoot.offline || !eqRoot.connected)
    onTriggered: if (!ctlProc.running && !eqRoot.commands.length) eqRoot.runCtl(["apply"])
  }

  Component.onCompleted: refresh()
  onPanelOpenChanged: if (panelOpen) refresh()

  Timer {
    id: throttleTimer
    onTriggered: {
      if (ctlProc.running || !eqRoot.commands.length) return
      ctlProc.command = ["eapo-ctl"].concat(eqRoot.commands[0])
      eqRoot.commands = eqRoot.commands.slice(1)
      ctlProc.running = true
    }
  }

  Process {
    id: ctlProc
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        if (!eqRoot.commands.length && text.trim().startsWith("{"))
          eqRoot.applyStateJson(text.trim())
      }
    }
    onExited: function(code, status) {
      eqRoot.offline = code !== 0
      if (eqRoot.commands.length) {
        throttleTimer.interval = 1
        throttleTimer.restart()
      }
    }
  }

  component ActionChip: Rectangle {
    required property string label
    signal triggered()
    implicitHeight: Style.space(26)
    implicitWidth: caption.implicitWidth + Style.space(16)
    radius: Style.space(6)
    border.color: eqRoot.borderCol
    color: hit.containsMouse ? Style.hoverFillFor(eqRoot.fg, eqRoot.accentCol) : eqRoot.cardBg
    opacity: enabled ? 1 : 0.45
    Text {
      id: caption
      anchors.centerIn: parent
      textFormat: Text.PlainText
      text: parent.label
      font.family: eqRoot.fontFamily
      font.pixelSize: Style.font.caption
      color: eqRoot.fg
    }
    MouseArea {
      id: hit
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: parent.triggered()
    }
  }

  component ValueField: Rectangle {
    id: box
    required property string display
    required property string command
    required property int bandIndex
    required property real low
    required property real high
    width: parent.width
    height: Style.space(23)
    radius: Style.space(4)
    color: eqRoot.cardBg
    border.color: edit.activeFocus ? eqRoot.accentCol : eqRoot.borderCol
    TextInput {
      id: edit
      anchors.fill: parent
      text: box.display
      clip: true
      selectByMouse: true
      horizontalAlignment: TextInput.AlignHCenter
      verticalAlignment: TextInput.AlignVCenter
      color: eqRoot.fg
      selectionColor: eqRoot.accentCol
      selectedTextColor: "white"
      font.family: eqRoot.fontFamily
      font.pixelSize: Style.font.caption
      maximumLength: 7
      onActiveFocusChanged: {
        eqRoot.editing = activeFocus
        if (activeFocus) selectAll()
        else {
          var v = Number(text.replace(",", "."))
          if (text.trim() && text !== box.display && isFinite(v) && v >= box.low && v <= box.high)
            eqRoot.runCtl([box.command, String(box.bandIndex), String(v)])
          text = Qt.binding(function() { return box.display })
        }
      }
      onAccepted: eqRoot.finishEditing()
      Keys.onEscapePressed: { text = box.display; eqRoot.finishEditing() }
    }
  }

  // ---------- Header: Equalizer APO toggle + Flat reset ----------
  RowLayout {
    width: parent.width
    spacing: Style.space(8)

    Column {
      Layout.fillWidth: true
      spacing: Style.space(2)

      Text {
        textFormat: Text.PlainText
        text: eqRoot.strings.t("eq.title")
        color: eqRoot.mutedFg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
        font.bold: true
        font.letterSpacing: 1.2
      }

      Text {
        textFormat: Text.PlainText
        text: eqRoot.offline ? eqRoot.strings.t("eq.error") : !eqRoot.connected ? eqRoot.strings.t("eq.offline") : (eqRoot.eqEnabled ? eqRoot.strings.t("eq.active") : eqRoot.strings.t("eq.bypassed"))
              + " · " + eqRoot.activePreset
        color: eqRoot.eqEnabled ? eqRoot.fg : eqRoot.mutedFg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.body
        font.bold: true
        elide: Text.ElideRight
        width: parent.width
      }
    }

    ActionChip {
      label: eqRoot.strings.t("eq.compress")
      onTriggered: eqRoot.runCtl(["scale", "0.8"])
    }
    ActionChip {
      label: eqRoot.strings.t("eq.expand")
      onTriggered: eqRoot.runCtl(["scale", "1.25"])
    }
    Rectangle {
      id: resetBtn
      implicitWidth: resetLabel.implicitWidth + Style.space(16)
      implicitHeight: Style.space(26)
      radius: Style.space(6)
      color: resetMouse.containsMouse ? Style.hoverFillFor(eqRoot.fg, eqRoot.accentCol) : eqRoot.cardBg
      border.width: 1
      border.color: eqRoot.borderCol

      Text {
        id: resetLabel
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: eqRoot.strings.t("eq.reset")
        color: eqRoot.fg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
        font.bold: true
      }

      MouseArea {
        id: resetMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: eqRoot.resetFlat()
      }
    }

    Controls.Button {
      text: eqRoot.eqEnabled ? "EQ ON" : "EQ OFF"
      font.bold: true
      palette.buttonText: "white"
      background: Rectangle {
        color: eqRoot.eqEnabled ? Brand.onGreen : Brand.offRed
        radius: Style.space(4)
      }
      onClicked: eqRoot.toggleEq()
    }
  }

  // ---------- Preamp Slider ----------
  Column {
    width: parent.width
    spacing: Style.space(4)
    opacity: eqRoot.eqEnabled ? 1.0 : 0.45
    Behavior on opacity { NumberAnimation { duration: Style.duration(150); easing.type: Easing.OutCubic } }

    RowLayout {
      width: parent.width
      Text {
        textFormat: Text.PlainText
        text: eqRoot.strings.t("eq.preamp")
        color: eqRoot.mutedFg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
        font.bold: true
        font.letterSpacing: 1.0
      }
      Item { Layout.fillWidth: true }
      Text {
        textFormat: Text.PlainText
        text: eqRoot.formatDb(eqRoot.preampDb) + " dB"
        color: eqRoot.fg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
        font.bold: true
      }
    }

    Item {
      id: preampTrack
      width: parent.width
      height: Style.space(22)

      Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: Style.space(5)
        radius: Style.space(3)
        color: eqRoot.borderCol

        // Center 0 dB tick
        Rectangle {
          anchors.horizontalCenter: parent.horizontalCenter
          anchors.verticalCenter: parent.verticalCenter
          width: 1
          height: Style.space(10)
          color: Qt.rgba(eqRoot.fg.r, eqRoot.fg.g, eqRoot.fg.b, 0.35)
        }

        // Active fill from center
        Rectangle {
          readonly property real norm: (eqRoot.preampDb + 12.0) / 24.0
          readonly property real cx: parent.width * 0.5
          readonly property real px: parent.width * norm
          x: Math.min(cx, px)
          width: Math.abs(px - cx)
          height: parent.height
          radius: parent.radius
          color: eqRoot.accentCol
        }
      }

      Rectangle {
        readonly property real norm: (eqRoot.preampDb + 12.0) / 24.0
        x: Math.max(0, Math.min(parent.width - width, parent.width * norm - width * 0.5))
        anchors.verticalCenter: parent.verticalCenter
        width: Style.space(12)
        height: Style.space(12)
        radius: width * 0.5
        color: eqRoot.fg
        border.width: 2
        border.color: eqRoot.accentCol
      }

      MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        function updateFromX(mx) {
          var norm = Math.max(0.0, Math.min(1.0, mx / width))
          eqRoot.setPreamp(norm * 24.0 - 12.0)
        }
        onPressed: function(mouse) { updateFromX(mouse.x) }
        onPositionChanged: function(mouse) { if (pressed) updateFromX(mouse.x) }
        onDoubleClicked: eqRoot.setPreamp(0.0)
        onWheel: function(wheel) {
          var step = wheel.angleDelta.y > 0 ? 0.5 : -0.5
          eqRoot.setPreamp(eqRoot.preampDb + step)
        }
      }
    }

    // Prevent clipping checkbox (off by default)
    Item {
      width: parent.width
      height: Style.space(22)

      Row {
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        spacing: Style.space(8)

        Rectangle {
          id: clipBox
          anchors.verticalCenter: parent.verticalCenter
          width: Style.space(14)
          height: Style.space(14)
          radius: Style.space(3)
          color: eqRoot.preventClipping ? eqRoot.accentCol
                 : (clipMouse.containsMouse ? Style.hoverFillFor(eqRoot.fg, eqRoot.accentCol) : eqRoot.cardBg)
          border.width: 1
          border.color: eqRoot.preventClipping ? eqRoot.accentCol : Qt.rgba(eqRoot.fg.r, eqRoot.fg.g, eqRoot.fg.b, 0.45)

          Text {
            anchors.centerIn: parent
            visible: eqRoot.preventClipping
            textFormat: Text.PlainText
            text: "✓"
            color: "white"
            font.family: eqRoot.fontFamily
            font.pixelSize: Style.font.caption
            font.bold: true
          }
        }

        Text {
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: eqRoot.strings.t("eq.preventClipping")
          color: eqRoot.preventClipping ? eqRoot.fg : eqRoot.mutedFg
          font.family: eqRoot.fontFamily
          font.pixelSize: Style.font.caption
          font.bold: true
        }
      }

      Text {
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        visible: eqRoot.preventClipping && eqRoot.effectivePreampDb < eqRoot.preampDb - 0.05
        textFormat: Text.PlainText
        text: eqRoot.strings.t("eq.applied") + " " + eqRoot.formatDb(eqRoot.effectivePreampDb) + " dB"
        color: eqRoot.mutedFg
        font.family: eqRoot.fontFamily
        font.pixelSize: Math.max(9, Style.font.caption - 1)
      }

      MouseArea {
        id: clipMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: eqRoot.setPreventClipping(!eqRoot.preventClipping)
      }
    }
  }

  // ---------- 10-Band Vertical Parametric EQ ----------
  Row {
    id: bandsRow
    width: parent.width
    spacing: Style.space(3)
    opacity: eqRoot.eqEnabled ? 1.0 : 0.45
    Behavior on opacity { NumberAnimation { duration: Style.duration(150); easing.type: Easing.OutCubic } }

    Column {
      id: legend
      width: Style.space(34)
      spacing: Style.space(4)
      Repeater {
        model: ["Hz", "±12", "dB", "Q"]
        Text {
          required property string modelData
          required property int index
          width: legend.width
          height: Style.space(index === 1 ? 128 : 23)
          text: modelData
          textFormat: Text.PlainText
          verticalAlignment: Text.AlignVCenter
          color: eqRoot.mutedFg
          font.family: eqRoot.fontFamily
          font.pixelSize: Style.font.caption
        }
      }
    }

    Repeater {
      model: eqRoot.bands.length
      delegate: Column {
        required property int index
        readonly property var band: eqRoot.bands[index]
        readonly property real gain: band ? band.gain : 0.0
        readonly property int freq: band ? band.freq : 1000
        width: Math.floor((bandsRow.width - legend.width - bandsRow.spacing * 10) / 10)
        spacing: Style.space(4)

        ValueField {
          display: String(parent.freq)
          bandIndex: index
          command: "set-freq"
          low: 20
          high: 20000
        }

        Item {
          id: sliderArea
          width: parent.width
          height: Style.space(128)

          // Rail
          Rectangle {
            id: rail
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: Style.space(6)
            anchors.bottomMargin: Style.space(6)
            width: Style.space(4)
            radius: Style.space(2)
            color: eqRoot.borderCol

            // Center 0 dB tick
            Rectangle {
              anchors.horizontalCenter: parent.horizontalCenter
              anchors.verticalCenter: parent.verticalCenter
              width: Style.space(10)
              height: 1
              color: Qt.rgba(eqRoot.fg.r, eqRoot.fg.g, eqRoot.fg.b, 0.28)
            }

            // Fill from center
            Rectangle {
              readonly property real norm: (12.0 - gain) / 24.0
              readonly property real cy: parent.height * 0.5
              readonly property real py: parent.height * norm
              y: Math.min(cy, py)
              height: Math.abs(py - cy)
              width: parent.width
              radius: parent.radius
              color: eqRoot.accentCol
            }
          }

          // Thumb
          Rectangle {
            readonly property real norm: (12.0 - gain) / 24.0
            readonly property real trackTop: Style.space(6)
            readonly property real trackH: parent.height - Style.space(12)
            anchors.horizontalCenter: parent.horizontalCenter
            y: trackTop + trackH * norm - height * 0.5
            width: Style.space(11)
            height: Style.space(11)
            radius: width * 0.5
            color: bandMouse.containsMouse || bandMouse.pressed ? eqRoot.fg : Qt.darker(eqRoot.fg, 1.1)
            border.width: 2
            border.color: eqRoot.accentCol
          }

          MouseArea {
            id: bandMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            function updateFromY(my) {
              var trackTop = Style.space(6)
              var trackH = Math.max(1, height - Style.space(12))
              var norm = Math.max(0.0, Math.min(1.0, (my - trackTop) / trackH))
              eqRoot.setBandGain(index, 12.0 - norm * 24.0)
            }
            onPressed: function(mouse) { updateFromY(mouse.y) }
            onPositionChanged: function(mouse) { if (pressed) updateFromY(mouse.y) }
            onDoubleClicked: eqRoot.setBandGain(index, 0.0)
            onWheel: function(wheel) {
              var step = wheel.angleDelta.y > 0 ? 0.5 : -0.5
              eqRoot.setBandGain(index, gain + step)
            }
          }
        }

        ValueField {
          display: eqRoot.formatDb(parent.gain)
          bandIndex: index
          command: "set-band"
          low: -12
          high: 12
        }
        ValueField {
          display: parent.band.q.toFixed(2)
          bandIndex: index
          command: "set-q"
          low: 0.1
          high: 20
        }
      }
    }
  }

  // ---------- Live Frequency Response Curve ----------
  Rectangle {
    width: parent.width
    height: Style.space(86)
    radius: Style.space(8)
    color: eqRoot.cardBg
    border.width: 1
    border.color: eqRoot.borderCol
    clip: true

    Canvas {
      id: curveCanvas
      anchors.fill: parent
      anchors.margins: Style.space(6)

      onPaint: {
        var ctx = getContext("2d")
        var w = width
        var h = height
        ctx.clearRect(0, 0, w, h)
        if (w <= 2 || h <= 2) return

        // Grid lines (+6, 0, -6 dB)
        ctx.strokeStyle = Qt.rgba(eqRoot.fg.r, eqRoot.fg.g, eqRoot.fg.b, 0.12)
        ctx.lineWidth = 1
        var yLevels = [0.25, 0.5, 0.75]
        for (var g = 0; g < yLevels.length; g++) {
          var gy = Math.round(h * yLevels[g]) + 0.5
          ctx.beginPath()
          ctx.moveTo(0, gy)
          ctx.lineTo(w, gy)
          ctx.stroke()
        }

        // Compute peaking biquad response at log-spaced frequencies (20 Hz - 20 kHz)
        var fs = 48000.0
        var minLog = Math.log(20.0)
        var maxLog = Math.log(20000.0)
        var steps = Math.max(48, Math.min(120, Math.floor(w / 3)))

        // Precompute biquad coefficients for active bands
        var coeffs = []
        if (eqRoot.eqEnabled) {
          for (var b = 0; b < eqRoot.bands.length; b++) {
            var band = eqRoot.bands[b]
            if (Math.abs(band.gain) < 0.05) continue
            var A = Math.pow(10.0, band.gain / 40.0)
            var w0 = 2.0 * Math.PI * band.freq / fs
            var cosW0 = Math.cos(w0)
            var alpha = Math.sin(w0) / (2.0 * (band.q || 1.41))
            var a0 = 1.0 + alpha / A
            coeffs.push({
              b0: (1.0 + alpha * A) / a0,
              b1: (-2.0 * cosW0) / a0,
              b2: (1.0 - alpha * A) / a0,
              a1: (-2.0 * cosW0) / a0,
              a2: (1.0 - alpha / A) / a0
            })
          }
        }

        var pts = []
        for (var i = 0; i <= steps; i++) {
          var t = i / steps
          var freq = Math.exp(minLog + t * (maxLog - minLog))
          var db = eqRoot.eqEnabled ? eqRoot.effectivePreampDb : 0.0

          if (eqRoot.eqEnabled && coeffs.length > 0) {
            var omega = 2.0 * Math.PI * freq / fs
            var c1 = Math.cos(omega)
            var s1 = Math.sin(omega)
            var c2 = Math.cos(2.0 * omega)
            var s2 = Math.sin(2.0 * omega)
            var magSq = 1.0
            for (var k = 0; k < coeffs.length; k++) {
              var cf = coeffs[k]
              var nr = cf.b0 + cf.b1 * c1 + cf.b2 * c2
              var ni = -(cf.b1 * s1 + cf.b2 * s2)
              var dr = 1.0 + cf.a1 * c1 + cf.a2 * c2
              var di = -(cf.a1 * s1 + cf.a2 * s2)
              var num = nr * nr + ni * ni
              var den = dr * dr + di * di
              if (den > 1e-12) magSq *= (num / den)
            }
            db += 10.0 * Math.log(Math.max(magSq, 1e-12)) / Math.LN10
          }

          var clampedDb = Math.max(-14.0, Math.min(14.0, db))
          var x = t * w
          var y = h * 0.5 - (clampedDb / 14.0) * (h * 0.44)
          pts.push({ x: x, y: y })
        }

        // Fill area to 0 dB line
        var lineCol = eqRoot.eqEnabled ? eqRoot.accentCol : eqRoot.mutedFg
        ctx.beginPath()
        ctx.moveTo(pts[0].x, h * 0.5)
        for (var p = 0; p < pts.length; p++) ctx.lineTo(pts[p].x, pts[p].y)
        ctx.lineTo(pts[pts.length - 1].x, h * 0.5)
        ctx.closePath()
        ctx.fillStyle = Qt.rgba(lineCol.r, lineCol.g, lineCol.b, eqRoot.eqEnabled ? 0.22 : 0.08)
        ctx.fill()

        // Stroke curve
        ctx.beginPath()
        for (var p2 = 0; p2 < pts.length; p2++) {
          if (p2 === 0) ctx.moveTo(pts[p2].x, pts[p2].y)
          else ctx.lineTo(pts[p2].x, pts[p2].y)
        }
        ctx.strokeStyle = lineCol
        ctx.lineWidth = 2.0
        ctx.stroke()
      }
    }
  }

  // ---------- Presets ----------
  Flow {
    width: parent.width
    spacing: Style.space(5)

    Repeater {
      model: eqRoot.presetNames
      delegate: Rectangle {
        required property string modelData
        readonly property bool selected: eqRoot.activePreset === modelData
        implicitWidth: Math.min(eqRoot.width, pillText.implicitWidth + Style.space(14))
        implicitHeight: Style.space(24)
        radius: Style.space(6)
        color: selected
          ? Style.selectedFillFor(eqRoot.fg, eqRoot.accentCol)
          : (pillMouse.containsMouse ? Style.hoverFillFor(eqRoot.fg, eqRoot.accentCol) : eqRoot.cardBg)
        border.width: 1
        border.color: selected ? eqRoot.accentCol : eqRoot.borderCol

        Text {
          id: pillText
          anchors.centerIn: parent
          textFormat: Text.PlainText
          text: modelData
          width: parent.width - Style.space(14)
          elide: Text.ElideRight
          color: selected ? eqRoot.fg : eqRoot.mutedFg
          font.family: eqRoot.fontFamily
          font.pixelSize: Style.font.caption
          font.bold: selected
        }

        MouseArea {
          id: pillMouse
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onClicked: eqRoot.selectPreset(modelData)
        }
      }
    }
  }

  RowLayout {
    width: parent.width
    spacing: Style.space(6)
    Rectangle {
      Layout.fillWidth: true
      implicitHeight: Style.space(27)
      color: eqRoot.cardBg
      radius: Style.space(5)
      border.color: nameInput.activeFocus ? eqRoot.accentCol : eqRoot.borderCol
      Text {
        anchors.left: parent.left
        anchors.leftMargin: Style.space(8)
        anchors.verticalCenter: parent.verticalCenter
        visible: !nameInput.text && !nameInput.activeFocus
        text: eqRoot.strings.t("eq.name")
        textFormat: Text.PlainText
        color: eqRoot.mutedFg
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
      }
      TextInput {
        id: nameInput
        anchors.fill: parent
        anchors.leftMargin: Style.space(8)
        anchors.rightMargin: Style.space(8)
        verticalAlignment: TextInput.AlignVCenter
        color: eqRoot.fg
        selectByMouse: true
        clip: true
        maximumLength: 48
        font.family: eqRoot.fontFamily
        font.pixelSize: Style.font.caption
        onActiveFocusChanged: eqRoot.editing = activeFocus
        Keys.onEscapePressed: eqRoot.finishEditing()
        onAccepted: if (save.enabled) save.triggered()
      }
    }
    ActionChip {
      id: save
      label: eqRoot.strings.t("eq.save")
      enabled: nameInput.text.trim().length > 0 && nameInput.text.trim() !== "Custom"
               && eqRoot.presetNames.indexOf(nameInput.text.trim()) < 0
      onTriggered: {
        eqRoot.runCtl(["save-preset", nameInput.text.trim()])
        nameInput.clear()
        eqRoot.finishEditing()
      }
    }
    ActionChip {
      id: removePreset
      property string armed: ""
      Timer { id: disarm; interval: 3000; onTriggered: removePreset.armed = "" }
      enabled: eqRoot.userPreset
      label: eqRoot.strings.t(armed === eqRoot.activePreset ? "eq.confirm" : "eq.delete")
      onTriggered: {
        if (armed === eqRoot.activePreset) {
          eqRoot.runCtl(["delete-preset", armed])
          armed = ""
        } else {
          armed = eqRoot.activePreset
          disarm.restart()
        }
      }
    }
  }

  Text {
    width: parent.width
    horizontalAlignment: Text.AlignHCenter
    textFormat: Text.PlainText
    text: eqRoot.strings.t("eq.hint")
    color: eqRoot.mutedFg
    font.family: eqRoot.fontFamily
    font.pixelSize: Math.max(9, Style.font.caption - 1)
    opacity: 0.75
  }
}
