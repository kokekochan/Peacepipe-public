<p align="center">
  <img src="app/share/peacepipe.svg" width="72" height="72" alt="Peacepipe logo">
</p>

<h1 align="center">Peacepipe</h1>
<p align="center">A native Linux equalizer and mixer for PipeWire.</p>
<p align="center">
  <a href="#install-or-update-native-peacepipe">Install</a> ·
  <a href="#listen-and-record">Listen &amp; record</a> ·
  <a href="#build-and-test">Build &amp; test</a>
</p>

![Peacepipe’s native Omarchy panel, showing the response curve and ten-band equalizer](docs/images/peacepipe-native-equalizer.png)

*The native Omarchy panel with a custom ten-band EQ curve.*

**Normal** keeps the equalizer, presets, output and volume at hand.
**Advanced** adds a draggable response graph, per-band frequency, gain and Q,
effects, mixing, routing and imports. The standalone Qt window and compact
Omarchy panel control the same PipeWire user service, so changing views leaves
the sound and active effects in place. Use the mode switch, or Ctrl+M in the
Qt window.

## Install or update Native Peacepipe

On Omarchy, extract the source archive or clone the public source repository,
then enter the resulting directory. Run the installer as your desktop user.
For a later update, repeat these steps with the newer source.

With PipeWire and WirePlumber running and the [build dependencies](#build-and-test)
installed, run

```sh
./install-peacepipe --stage &&
  ./install-peacepipe --activate --activate-widget
```

Staging backs up the current installation. Activation restarts the user
service and reloads the Omarchy shell. Omit `--activate-widget` on other
desktops. If you have the legacy Equalizer APO filter installed, follow
the [migration and rollback guide](docs/migration.md) before switching.

## Listen and record

Choose the output, including a headphone port on a shared speaker sink.
If an earlier version left the volume boosted, **Set 100%** returns boosted
playback levels to unity. Anti-Clip is on for a new Flat setup. The
[verification guide](docs/verification.md) explains how to test the playback
path on your hardware.

Press **● REC** and choose a local folder. Accepting starts a stereo 24-bit
WAV of the selected output monitor, including other audio playing there.
**■ STOP** finishes the file. The next take uses the same folder and a
unique name. Right-click REC to change folders. The daemon keeps recording
when you close the panel or change views. Switching output devices ends
the take. Peacepipe never selects a microphone for REC.

```sh
peacepipe-ctl mode normal          # or advanced
peacepipe-ctl graph-routing
peacepipe-ctl record "$HOME/Music" # choose an existing folder
peacepipe-ctl stop-recording
peacepipe-ctl record               # reuse that folder
peacepipe-ctl stop-recording
```

Recording uses PipeWire's `pw-record` and Qt Quick Dialogs for folder
selection. On Debian the corresponding packages are `pipewire-bin` and
`qml6-module-qtquick-dialogs` with `qml6-module-qtcore`. The EQ can run without the recorder.

If one application bypasses the EQ, open **Advanced → Applications** in the
window, choose **System default** for that stream and press **Move**.
WirePlumber can remember an earlier output assignment by media role.

## Design

- Applications play to `peacepipe.sink`. A native `pw_filter` processes the audio before it reaches the selected device. WirePlumber handles device policy.
- Managed routing waits for the required playback links before changing the default and falls back to direct audio if the path breaks.
- The daemon receives PipeWire events directly. File I/O, preset loading and process management stay outside the real-time callback.
- [Installation and rollback](docs/migration.md) are explicit. Replacing the legacy filter-chain briefly restarts audio. Keep only one EQ graph active.

## Project layout

| Path | Purpose |
|---|---|
| `dsp/` | Pure C++ DSP primitives and mathematical tests |
| `compat/` | Equalizer APO, AutoEq and Peace preset parsers |
| `daemon/` | Native PipeWire control service, state store, IPC, routing and `pw_filter` DSP engines |
| `app/` | Standalone Qt Quick application and Omarchy theme/translation integration |
| `quick/` | Native compact Omarchy quick panel (keeps the `lucia.audio` plugin ID) |
| `lucia.audio/` | Original Omarchy quick panel retained for rollback/reference |
| `tests/` | Cross-component integration and signal-path tests |
| `docs/` | Architecture, compatibility, migration and release documentation |

## Build and test

```sh
./bin/build
./bin/test
```

The build requires a C++17 compiler, CMake, Qt 6 development files, PipeWire development files and GTest. The legacy `test-install` script remains available for the original controller while it is supported.

Run `./bin/test` for the full suite, `./bin/bench` for DSP allocation/CPU
checks, `./bin/soak` for the control-plane soak, and `./bin/sanitize-test` for
ASan/UBSan/TSan gates. See `docs/verification.md` for the test/signal/performance
evidence, `docs/migration.md` for state migration, `docs/limitations.md` for
explicit platform boundaries, and `docs/release.md` for packaging and
activation.

## License

Peacepipe is licensed under GPL-3.0-or-later. The Omarchy application starter files are used under their MIT license; see `LICENSES/Omarchy-App-Templates-MIT.txt`. Upstream DSP and routing projects are reviewed individually before any code is reused.
