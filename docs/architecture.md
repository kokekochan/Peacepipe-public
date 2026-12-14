# Architecture

## Process model

```text
Omarchy quick panel ─┐
                     ├─ peacepipe-client / Unix socket ─ peacepiped
Standalone Qt app ───┤                                      │
CLI / scripts ───────┘                         ┌────────────┼────────────┐
                                               │            │            │
                                          State store   PipeWire graph  DSP host
                                               │        / metadata       (RT)
                                          XDG config     WirePlumber
```

- `peacepiped` is the only writer of Peacepipe state. It serializes UI and CLI commands and owns the audio graph.
- The IPC protocol is newline-delimited JSON on an owner-only socket under `$XDG_RUNTIME_DIR/peacepipe`. Every response carries a revision; clients receive revisioned state/graph events.
- There are no `pw-dump`, `pw-cli`, `wpctl`, `pactl`, Python or jq calls in the interactive path.
- The DSP library is separate from Qt and the control plane. Audio callbacks must not allocate, lock, log, read files or call UI code.
- `peacepipe-client` is the shared C++ client library. The QML quick panel uses the same protocol through `Quickshell.Io.Socket`.

## PipeWire and WirePlumber ownership

| Concern | Owner |
|---|---|
| Hardware profiles/routes, defaults and stream restoration | WirePlumber |
| Nodes, ports, links and clocks | PipeWire |
| Peacepipe effect nodes and links | Peacepipe |
| Presets, routing intent, automatic-switch rules | Peacepipe |
| Hardware volume | Only explicit user action |

Peacepipe requests default sinks and sources through WirePlumber’s `default.configured.audio.*` metadata and reads actual defaults from `default.audio.*`. Ordinary streams follow session policy. Only an explicit stream move sets `target.object`. Choosing **System default** removes that assignment. Disabling managed routing returns the default to hardware and removes the managed virtual endpoints. User-created virtual devices and their saved routing rules survive.

## Stable identity

Runtime objects are tracked by `object.serial`, node name, media class and device association. `PwNode` QObjects are never stored in QML models. Persisted rules use device names, application IDs/process binaries/Flatpak IDs and route names, not PIDs or reusable runtime IDs.

## State model

Four states are kept distinct:

1. Desired state: what the user asked for.
2. Runtime state: what PipeWire currently has.
3. Persistent state: atomically saved user data.
4. Routing intent: what should be re-established after reconnects.

The persistent file is `$XDG_CONFIG_HOME/peacepipe/state.json`, schema version 4. Writes use `QSaveFile` with direct-write fallback disabled, a cross-process lock, mode 0600 for user state, and a trailing debounce for live edits. Explicit saves, migrations and shutdown flush immediately. Unknown fields are retained for forward compatibility.

## DSP hosting

The daemon uses `dsp/` for the native `pw_filter` hosts (`daemon/src/dsp_engine.cpp`) and supplies sampled response values to both clients. The clock comes from the processing callback and is read from the control thread. Playback and capture engines share the same biquad/effects implementation. Coefficient/preamp/bypass updates are smoothed; the audio callback does not allocate, lock, log or read files.

`AudioRouter` owns only tagged Peacepipe nodes and links. It creates a virtual sink (and, when capture processing is active, a virtual source), remembers the physical target and leaves hardware profile/default policy to WirePlumber. It reconciles on structural graph events, never destroys foreign links, and records pinned patchbay intent separately from runtime links.

An optional CamillaDSP sidecar may be added for advanced multichannel/FIR workloads; it is not a core dependency. Third-party LV2/LADSPA, ONNX or EEL2 code must not be loaded into the PipeWire server process by default. Convolution uses Peacepipe's own partitioned FFT implementation.

## UI architecture

The standalone app uses Qt Quick/QML with C++ models and the Omarchy app theme/translation adapter. It uses `QAbstractListModel`-style data rather than live PipeWire objects. The quick panel uses `qs.Commons`/`qs.Ui`, preserves the `lucia.audio` ID for bar-layout compatibility, and remains a thin client of the daemon.

Normal and Advanced are views over the same state. The desktop app embeds
shared QML from `quick/`. The panel loads those files directly. The daemon
persists mode and recording folder outside the EQ history. A single
`PlaybackRecorder` owns the on-demand `pw-record` child. It targets the
selected sink monitor by serial with source fallback and reconnect disabled.
Only the destination folder persists between daemon sessions.

## Failure handling

- Corrupt state is reported and preserved. The native engine can continue with an independent recovery file.
- Missing PipeWire sessions trigger retries while local IPC remains usable. A broken playback path releases the default until its channel links are ready again.
- Reconnect uses bounded backoff and generation checks.
- Node/proxy destruction is handled on the PipeWire loop; UI snapshots are immutable.
- A single-instance socket and uniquely tagged processing nodes prevent duplicate Peacepipe chains.
- Foreign processing (EasyEffects, speaker tuning, etc.) is detected and reported, not destroyed.