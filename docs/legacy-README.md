# Legacy peace-pipewire runbook

This file preserves the original host-specific runbook for the native Equalizer APO controller while the Peacepipe migration is in progress. The commands and paths below are legacy, not the future Peacepipe interface.

---

# Peace and PipeWire for the main PC

The native stereo PipeWire filter does the DSP. the legacy lucia.audio panel calls the short-lived Python eapo-ctl controller. A oneshot restores settings at login. No Python audio daemon, Mac clock overrides, driver changes or Wine dependency for EQ.

## Main PC runbook

1. As the desktop user, check PipeWire, WirePlumber, pw-cli, pw-dump, jq and Python 3. Check that ~/.local/bin is on the desktop PATH and the host Omarchy panel is available. Record wpctl status, existing default device and service enablement. Check for duplicate equalizer_apo graphs or a running legacy equalizerapo.service before installing. Do not stack them. Keep host audio choices intact.
2. Run ./test-install then ./install. Keep the printed backup path. Existing state.json wins on updates. On first install the bundled ten-band factory default starts flat at 0 dB with clipping protection enabled. Clipping compensation is not a limiter.
3. Pause playback and lower volume before activating. A PipeWire restart briefly interrupts audio. Run the following in the desktop session.

```sh
systemctl --user daemon-reload
systemctl --user enable equalizerapo-restore.service
systemctl --user restart pipewire.service
systemctl --user restart equalizerapo-restore.service
./verify
wpctl status
```

4. Verify must print true and exit successfully. Check the EQ panel controls and inspect pw-link -l during playback for the path from player through equalizer_apo to the selected physical output. Gain readback alone cannot prove routing. Do not force a new default or change the device volume upwards. Preserve the desktop sync host exclusions.
5. For rollback, disable the restore unit if newly enabled, remove only newly installed paths listed in the backup/new-files manifest, restore backed-up .config and .local files from that backup and restore prior service enablement. Reload user systemd and restart PipeWire when audio is idle.

## Optional Peace under Wine

Peace is a separate Windows UI. Its peace.txt is independent of the live PipeWire filter. Use lucia.audio for live EQ changes. No Wine prefix, third-party executable or personal Wine registry is in Git.

For the matching build, obtain standalone Peace.exe from https://sourceforge.net/projects/peace-equalizer-apo-extension/files/. With Wine installed run ./install-peace /path/to/Peace.exe then launch peace. The installer checks the original file hash and avoids overwriting existing installations. If unavailable, report this separately without blocking the native EQ.

## Unified Omarchy audio panel

Run `./install-widget` from this checkout after installing the native EQ on a desktop with the existing lucia.audio widget enabled. The command backs up the old plugin, controller and state, updates the plugin and controller, and restarts the Omarchy shell to clear cached QML. PipeWire does not need to restart for widget updates. Run this step again after installing an older dotfiles copy.

The speaker button opens a single panel. The ten stereo peaking filters share the view with the usual output, input, meters, mute controls and per-app mixer. Narrow screens stack the two sections. All controls use the existing Omarchy skin. The Windows application is optional and its settings remain independent.

- Drag a fader or scroll in 0.5 dB steps. Double-click to zero a gain. Edit Hz (20–20000), gain (±12 dB) or Q (0.1–20) directly. Enter accepts an edit and Escape cancels it.
- Expand multiplies gains by 1.25. Compress multiplies by 0.8. Both respect the ±12 dB range. Flat restores the ten default frequencies, Q and zero gain, including the preamp. The graph estimates the combined peaking-filter response at 48 kHz. It does not set the device rate.
- Click an empty comparison slot to store bands, preamp and clipping preference. Click a saved slot to recall it. Right-click a filled slot and confirm within three seconds to replace it. The bypass switch remains independent.
- Save a named curve with a new name. Named curves store frequency, gain, Q and preamp. They leave the current clipping preference alone. Select a custom preset and click Delete twice to remove it. Built-in presets are protected.
- The panel controls the native stereo graph. It does not install Windows APO drivers, change the output device on startup or emulate Peace's multichannel effects.

The widget installer sets owner-only permissions for this desktop's dotfile exporter. The separate sync tool may still apply incoming files from its own repository. Keep this checkout as the source for widget updates. No changes to sync rules are required.

Run `./test-install` for isolated installation, controller and preset tests. With PipeWire running, `./verify` checks the single EQ sink, effective preamp and ten live gains, frequencies and Q values (gains only when bypassed). Confirm both playback channels with `pw-link -l` as described above.

For widget rollback, restore the backed-up lucia.audio directory to ~/.config/omarchy/plugins/ and eapo-ctl to ~/.local/bin/. If needed, restore the equalizerapo directory to ~/.config/ after backing up any later edits. Run `omarchy restart shell` and `systemctl --user restart equalizerapo-restore.service`.