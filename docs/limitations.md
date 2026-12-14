# Known limitations and platform-specific behavior

- Equalizer APO's Windows driver, Configurator, registry expressions,
  SFX/MFX/LFX installation and VST hosting have no native Linux equivalent.
  Imports preserve or diagnose these constructs.
- Peace's Windows executable/window automation is mapped to Linux application
  identities. Binary `.peaceset` files are not executed; supported text INI
  automation rules are migrated and other sections are retained as metadata.
- Wine Peace is optional. Native operation does not use Wine, Python, jq,
  `pw-dump`, `pw-cli` or `pactl`.
- Bluetooth codec choices are shown only when BlueZ/WirePlumber reports them.
  Some codecs are profiles rather than a second independent selector.
- Simultaneous multi-device playback and per-output delay controls are not
  shipped in this release. Playback and capture each have a managed target;
  multi-clock/drift-compensated output is out of scope and is not faked.
- Convolution accepts PCM16/24/32 and float32/64 WAV up to five seconds. IRs
  are converted to the graph rate with linear interpolation and copied into
  the Peacepipe config directory.
- The spectral noise suppressor uses a single adaptive noise profile per
  channel group. It is not an RNNoise/ONNX model and does not load third-party
  code into the PipeWire server.
- EasyEffects and `.peaceset` migrations are one-way, versioned imports.
  Unsupported plugins remain in diagnostics; live state is never shared.
- Physical hotplug of real hardware, Bluetooth, suspend/resume and 24-hour soak
  acceptance require the target hardware. The repository contains the harness
  and non-hardware gates, including isolated source-hotplug failover, not
  fabricated physical-test results.
