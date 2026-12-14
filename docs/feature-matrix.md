# Feature parity and implementation status

This is the working compatibility matrix for Peacepipe. “Implemented” means there is code and a test in this repository, not merely a UI mock-up.

| Area | Capability | Status | Notes |
|---|---|---|---|
| DSP | RBJ peak/shelf/pass/notch/band-pass/all-pass biquads | Implemented | `dsp/`; 27 math/signal tests |
| DSP | Allocation-free multi-channel biquad processing | Implemented | No file I/O, logging or allocation in `process*` |
| DSP | Frequency-response evaluation | Implemented | One per-channel calculation in the daemon feeds both response graphs |
| DSP | Native `pw_filter` playback and capture hosts | Implemented | `DspEngine`; 1–8 channels, separate playback/capture chains, captured-signal tests |
| DSP | Dynamic EQ bands and filter chains | Implemented | 1–64 bands, per-channel filters, 10/15/31-band layouts, smoothed coefficient updates |
| DSP | Combined-response headroom | Implemented | Both modes account for existing cuts and overlapping boosts. Migrated `legacy` also reserves the largest individual boost |
| DSP | True limiter, compressor, gate, expander, de-esser | Implemented | Look-ahead limiter plus RMS-style dynamics; unit and captured-audio tests |
| DSP | Channel matrix, delay, polarity, L/R and multichannel | Implemented | Up to eight channels, matrix/swap/invert/per-channel delay/gain/balance |
| DSP | Crossfeed, widening, bass and loudness | Implemented | Bass/treble shelves, stereo width/crossfeed and a documented loudness approximation |
| DSP | Convolution / impulse responses | Implemented | Partitioned FFT, WAV validation/copy, rate conversion, latency reporting and restart restore |
| Compatibility | APO filter/GraphicEQ/Include/metadata parser | Implemented subset | `compat/`; unsupported commands are diagnosed, not dropped |
| Compatibility | AutoEq ParametricEQ/GraphicEQ parser | Implemented | Local files; no network dependency |
| Compatibility | Peace `.peace` parser, repeated sections, channel banks | Implemented | The 13- and 31-band presets load without duplicated neutral banks. Separate speaker preamps are reported as unsupported |
| Compatibility | APO export | Implemented | Channel-scoped APO output; refuses exports that would drop native effects unless explicitly acknowledged |
| Compatibility | Peace `.peaceset`, `peace.ini`, `.peace` effects | Implemented with limits | Text automation rules map to application profiles; binary/Windows-only data is retained in diagnostics |
| Compatibility | EasyEffects preset migration | Implemented with limits | Versioned one-way JSON import for supported EQ/effects; unsupported plugins are reported |
| Control | Persistent native daemon and versioned IPC | Implemented | `peacepiped`; Unix socket with revisioned state/graph events |
| Control | Event-driven PipeWire node/metadata model | Implemented | No `pw-dump`/`pw-cli` in the control path |
| Control | Volume/mute, default sink/source, stream target | Implemented | Uses SPA Props and WirePlumber metadata |
| Control | Device profiles/routes/codecs | Implemented | Native `Device` params and a shared jack regression test. Bluetooth codecs appear when the device reports them |
| Control | Per-channel volumes/balance | Implemented | SPA channel volumes and channel maps |
| Control | Hotplug/reconnect/stable identity | Implemented | Serial/name identity, structural graph events, playback/capture target fallback and reconnect reconciliation |
| Control | Visual patchbay and routing intent | Implemented | Activated/passive, Pin and Exclusive link creation, owned-link destruction only, persistent intent |
| Control | Virtual devices and loopbacks | Implemented | Peacepipe-owned virtual sinks/sources and persistent intent |
| Control | Simultaneous multi-output with per-output delay | Not shipped | Single-target playback/capture is implemented; multi-clock output and per-output delay are explicitly out of scope for this release |
| State | Versioned state, atomic writes, locking | Implemented | `StateStore`; unknown fields survive round trips |
| State | Legacy state migration with backup manifest | Implemented | Dry-run supported; activation is separate |
| State | Presets, custom presets, four comparison slots | Implemented | Legacy semantics preserved |
| State | Search, favourites, undo/redo, snapshots | Implemented | Preset metadata, named full-chain snapshots and 100-step history |
| UI | Normal and Advanced | Implemented | Shared daemon mode and controls. Normal is the default, with a notice for active extra effects |
| Audio | Playback recording | Implemented | Select a folder once. `pw-record` captures the target monitor as stereo 24-bit WAV |
| UI | Standalone Qt Quick application | Implemented | Overview, Equalizer, Effects, Applications, Devices, Routing, Profiles, Advanced and Diagnostics pages |
| UI | Omarchy quick panel | Implemented | Compact replacement source in `quick/`; explicit installer activation |
| UI | Theme following and Prussian Blue peace icon | Implemented | Shared `quick/Brand.js`, blue app and panel rims, SVG plus eight raster sizes. Green/red EQ switch and red REC |
| UI | Draggable graph, spectrum, keyboard/focus | Implemented | Draggable EQ response and live Goertzel spectrum; keyboard/focus/high-DPI smoke tests |
| Lifecycle | User installer, staging, activation, rollback | Implemented | Explicit staging, service/widget/config backups and rollback |
| Lifecycle | Arch package and release pipeline | Implemented | `packaging/PKGBUILD` with check() tests; release tag/checksum workflow documented |
| Verification | DSP, parser, state, IPC and UI tests | Implemented | Run with `./bin/test` |
| Verification | Real captured audio signal through an isolated graph | Implemented | `dsp_signal_path` and `routing_signal_path` verify +6 dB EQ, limiter, convolution, compressor, channel, stereo and noise suppression, plus IR-slot reconciliation and automatic/pinned routing intent |
| Verification | ASan/UBSan and TSan | Implemented | `bin/sanitize-test asan` and `bin/sanitize-test tsan`; Qt/PipeWire system-library suppressions are documented |
| Verification | DSP allocation/performance budget | Implemented | `bin/bench` reports 0 audio-path allocations in both DSP-library and real `DspEngine` paths, with a CPU threshold |
| Verification | IPC latency and control-plane soak | Implemented | `ipc_latency` measures p95 < 2 ms; `control_plane_soak` measures RSS growth |
| Verification | PipeWire/WirePlumber reconnect | Implemented | Service-like startup with no target flags, isolated restart tests, capture-source hotplug failover and restored virtual/pinned intent |
| Verification | Hotplug/Bluetooth/suspend/long-duration hardware soak | Requires target hardware | Test harness and reconnect recovery are implemented; physical acceptance must run on the target machine |

## Platform-specific and incompatible features

- Equalizer APO’s Windows driver, Configurator, registry expressions, SFX/MFX/LFX installation and VST hosting have no native Linux equivalent. Import must retain or diagnose these constructs rather than silently discard them.
- Peace’s Windows executable/window automation is replaced by stable Linux application identities (desktop/Flatpak/process/PipeWire properties). PIDs and runtime node IDs are never persistent identities.
- Wine Peace remains an optional legacy integration. Native operation has no Wine dependency.
- Bluetooth codec choices are exposed only when BlueZ/WirePlumber reports support. Some codecs are represented as profiles rather than a second independent codec selector.
- Equalizer APO `Device:` names are Windows-specific and require a user-confirmed mapping to PipeWire devices/routes.

## Compatibility notes from source review

- Peace `.peace` files are INI-like but may repeat sections, omit defaults, use 1-based band keys and suffix channel banks. `[Speakers]` determines channel targets; suffix 1 does not universally mean “right”.
- Peace filter type IDs 10–13 expand into Butterworth/Linkwitz-Riley cascades. They are not ordinary single biquads.
- AutoEq `ParametricEQ.txt` can contain shelves, not just peaking filters. `GraphicEQ.txt` must preserve interpolation or report an approximation error.
- EasyEffects uses `APO (DR)` band mode for APO-like behavior; `RLC (BT)` is not a transparent equivalent.
- EasyEffects preset JSON is release-dependent. Migration output must be validated against supported target releases.

See `docs/upstream-sources.md` for the reviewed projects, versions and licenses.