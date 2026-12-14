# Upstream sources and licensing

The following projects were reviewed at source level for architecture and compatibility. Snapshot versions are research references, not runtime requirements.

| Project | Snapshot/source | License finding | How Peacepipe uses it |
|---|---|---|---|
| PipeWire | 1.7.0 development snapshot `7a6955a`; stable 1.6.x docs | Core MIT with documented exceptions | Native runtime and filter-chain API |
| WirePlumber | 0.5 snapshot `9472bea` and current docs | MIT | Device/profile/default/stream policy owner |
| EasyEffects | 8.3.3 snapshot `edcd9d8` | GPL-3.0-or-later | Architecture and preset interoperability reference |
| CamillaDSP | 4.1.3 snapshot `05e9cfd` | GPL-3.0-only OR MPL-2.0 | Optional advanced multichannel backend candidate |
| JDSP4Linux / libjamesdsp | Snapshot `3b92457` | Mixed; GPL headers and third-party notices require audit | Feature research only until resolved |
| Helvum | 0.3.2 snapshot `8ab3497` | GPL-3.0-only | Thread/channel architecture reference |
| qpwgraph | 1.1.0 snapshot `ea9607e` | GPL-2.0-or-later | Patchbay semantics reference |
| pavucontrol | 6.2 snapshot `23c3a664` | GPL-2.0-or-later | Mixer feature checklist |
| Equalizer APO | Configuration wiki and source mirror | GPL-2.0-or-later according to source headers; project metadata says GPLv2 | Documented format/behavior research |
| Peace Equalizer | Official SourceForge `Peace17012.au3` | Project metadata declares GPLv2; clarify before copying source/assets | `.peace`, automation and effect behavior research |
| AutoEq | `jaakkopasanen/AutoEq`, result generators and results | MIT; third-party measurement provenance varies | Local result import and optional catalog integration |

Peacepipe itself is GPL-3.0-or-later. The Omarchy application starter files are used under the MIT notice in `LICENSES/Omarchy-App-Templates-MIT.txt`.

## Primary references

- PipeWire: <https://docs.pipewire.org/page_module_filter_chain.html>, <https://docs.pipewire.org/page_latency.html>, <https://docs.pipewire.org/page_thread_loop.html>, <https://docs.pipewire.org/props_8h_source.html>
- WirePlumber: <https://pipewire.pages.freedesktop.org/wireplumber/policies/smart_filters.html>, <https://pipewire.pages.freedesktop.org/wireplumber/policies/linking.html>, <https://pipewire.pages.freedesktop.org/wireplumber/daemon/configuration/bluetooth.html>
- EasyEffects: <https://github.com/wwmm/easyeffects>
- CamillaDSP: <https://github.com/HEnquist/camilladsp>
- Helvum: <https://github.com/relulz/helvum>
- qpwgraph: <https://github.com/rncbc/qpwgraph>
- pavucontrol: <https://gitlab.freedesktop.org/pulseaudio/pavucontrol>
- Equalizer APO configuration: <https://sourceforge.net/p/equalizerapo/wiki/Configuration%20reference/>
- Peace Equalizer source: <https://sourceforge.net/projects/peace-equalizer-apo-extension/files/Source%20code/>
- AutoEq: <https://github.com/jaakkopasanen/AutoEq>

## References for the playback and recording changes

- [PipeWire’s DSP example](https://github.com/PipeWire/pipewire/blob/1.6.9/src/examples/audio-dsp-filter.c), [parametric EQ module](https://github.com/PipeWire/pipewire/blob/1.6.9/src/modules/module-parametric-equalizer.c) and [ALSA ACP route parser](https://github.com/PipeWire/pipewire/blob/1.6.9/spa/plugins/alsa/alsa-acp-device.c) inform port, chain and profile-device handling. The parametric EQ module is MIT licensed. Hosting it as another stage would duplicate processing.
- [PipeWire SPA audio layouts](https://github.com/PipeWire/pipewire/blob/1.6.9/spa/include/spa/param/audio/layout.h) by Wim Taymans (MIT) define speaker order for the 5.0R, 5.1R, 7.0 and 7.1 configurations.
- [PipeWire pw-cat and pw-record](https://github.com/PipeWire/pipewire/blob/1.6.9/src/tools/pw-cat.c) are MIT licensed, credited to Konsulko Group and Pantelis Antoniou. Peacepipe invokes the installed recorder for WAV encoding, stream negotiation and file finalization.
- [WirePlumber stream state](https://github.com/PipeWire/wireplumber/blob/0.5.12/src/scripts/node/state-stream.lua) and [mixer API](https://github.com/PipeWire/wireplumber/blob/0.5.12/modules/module-mixer-api.c) inform stream moves, cubic volume display, and hardware route properties. Both files are MIT licensed, credited to Collabora and George Kiagiadakis, with earlier stream work by Wim Taymans.
- [PipeWire’s SPA device export example](https://github.com/PipeWire/pipewire/blob/1.6.9/src/examples/export-spa-device.c) by Wim Taymans (MIT) documents the client-device API used for the test-only simulated headphone jack.
- [EasyEffects link manager](https://github.com/wwmm/easyeffects/blob/master/src/pw_link_manager.cpp) and [plugin clock handling](https://github.com/wwmm/easyeffects/blob/master/src/plugin_base.cpp) informed channel matching and negotiated sample rate handling. GPL-3.0-or-later is compatible with this project.
- [LSP parametric equalizer](https://github.com/lsp-plugins/lsp-plugins-para-equalizer) is a reference for an established alternative implementation (LGPL-3.0-or-later). AutoEq, JamesDSP, APO and Peace remain format or feature references under the terms above. No plugins, preset databases or measurement data were bundled.
- [Omarchy](https://github.com/omacom/omarchy/tree/quattro) (MIT, David Heinemeier Hansson) supplies the host panel and border API. The shared controls use Qt Quick Controls and Qt Quick Dialogs. The shell's own theme remains untouched.

All new behavior uses local implementation or installed APIs. No additional
third-party source files or assets were copied into the tree.

## Reuse rules

1. Do not copy upstream code without checking the file’s license and preserving notices.
2. Do not assume a project’s code license covers bundled measurement data or assets.
3. Do not treat process separation as a license boundary.
4. Keep third-party code out of the PipeWire server process by default.
5. Preserve unsupported source constructs and report them; do not silently turn them into no-ops.
