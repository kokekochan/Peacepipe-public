# Verification

## Automated gates

```sh
./bin/build
./bin/test                    # includes captured-audio integration
python3 tests/integration/ipc-latency-test.py
./bin/bench                   # allocation count + real-time factor
./bin/soak                    # 60 s by default; set PEACEPIPE_SOAK_SECONDS
./bin/sanitize-test asan      # ASan/UBSan
./bin/sanitize-test tsan      # TSan with documented Qt/PipeWire suppressions
```

The test suite covers:

- biquad stability, frequency response, dynamics, limiter, channel tools,
  stereo tools, convolution and spectral noise suppression;
- APO, AutoEq and Peace parsers, diagnostics, malformed inputs and per-channel
  banks;
- state migration, private atomic writes, unknown-field preservation and
  versioned JSON;
- daemon IPC, dynamic bands, effects, snapshots, undo/redo, 13- and 31-band
  Peace imports and channel-scoped APO round trips,
- Qt Quick page loading, keyboard navigation, theme and translation catalogs;
- real captured audio through an isolated PipeWire/WirePlumber instance:
  - +6 dB 1 kHz EQ on both channels through the application-facing virtual sink,
    exact stereo port pairing after reconnect, and post-EQ WAV recording with
    a remembered folder and output switch.
  - live stereo links through direct and managed playback, manual stream moves
    and a 44.1 kHz player at 44.1, 48 and 96 kHz graph rates.
  - a simulated shared speaker and headphone jack through an exported SPA
    device, including independent port gain, mute, plug and unplug events.
  - service startup before PipeWire, corrupt state recovery, loss of a
    single DSP node and continued playback during capture repair.
  - limiter ceiling;
  - convolution with a restored IR after daemon restart;
  - compressor attenuation;
  - per-channel gain;
  - stereo width/downmix;
  - STFT noise suppression;
  - output switching without changing the session default or hardware volume;
  - service-like startup with no target flags, playback and capture routing,
    five-channel ports, isolated rear-right APO gain through a five-speaker
    monitor, daemon restart, and PipeWire/WirePlumber restart recovery.
  - capture-source hotplug failover, live source switching with stale-link
    removal, and source removal/re-addition;
  - graph-visible limiter latency (5 ms);
  - quick-panel QML loading and the installer failure/rollback path.

`routing_signal_path` creates its own PipeWire/WirePlumber processes and a
fresh runtime directory. It never uses the user's audio graph. The older
`dsp_signal_path` uses only uniquely named null-sink/probe nodes and explicit
links in the host session; it never changes default devices or hardware
volumes.

## Performance checks

Run `./bin/bench` to measure the audio processing cost and allocations.
Run the IPC latency test against the newly built daemon.

## Soak test

`tests/integration/soak-test.py` drives state mutations and IPC reads, samples
RSS after warmup and fails when post-warmup growth reaches 5%. The CTest gate
uses 30 seconds; release testing should use:

```sh
PEACEPIPE_SOAK_SECONDS=86400 ./bin/soak
```

## Hardware acceptance (target machine)

The following checks require physical devices and are intentionally not faked:

1. Hotplug the output device 20 times; ensure no stale-ID crash and no duplicate
   Peacepipe links.
2. Reconnect a Bluetooth headset and verify only supported profiles/codecs are
   shown.
3. Suspend/resume and restart PipeWire/WirePlumber; verify playback recovers
   within two seconds.
4. Compare `wpctl status`, default devices and hardware volumes before and
   after installation/activation.
5. Run the 24-hour soak and the one-hour EQ playback test while watching
   `pw-top` for xruns.

Use `PEACEPIPE_DEBUG_GRAPH=1` to include benign object-lifecycle messages that
are normally filtered from the diagnostics stream.
