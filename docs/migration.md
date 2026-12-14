# Native installation and recovery

## State

Schema 4 stores EQ bands, the ordered effects chain, routing intent, clock
settings, snapshots, preset metadata and compatibility data. Unknown fields
survive round trips. Native state is in `$XDG_CONFIG_HOME/peacepipe/state.json`.
The config directory defaults to `~/.config`. The daemon keeps a single
state for the window and widget.

New installations start in Normal with Flat, Anti-Clip on and combined
headroom. Migration preserves the saved curve, preamp, clipping preference,
custom presets, four comparison slots and legacy headroom preference.
Both headroom modes now protect against overlapping EQ boosts without
double counting an existing preamp cut. Legacy also reserves at least the
largest positive band gain. An existing boosted output is left alone until
you select **Set 100%**. Mode and the recording folder stay independent of
EQ undo, resets and snapshots. No recording starts automatically.

## Stage and activate

1. **Stage** with `./install-peacepipe --stage`. The installer backs up the
   active files, builds and installs the native binaries, stages the widget
   and initializes a missing native state. If legacy state exists under
   `$XDG_CONFIG_HOME/equalizerapo`, it is backed up and migrated. Staging
   leaves the running audio graph and widget untouched. Use `--no-build`
   only with an up-to-date build.
2. **Activate native playback** with `./install-peacepipe --activate`.
   When replacing the old Equalizer APO service or its PipeWire drop-in,
   use `./install-peacepipe --activate --replace-legacy`. Replacing the
   drop-in restarts PipeWire, WirePlumber and an active PipeWire-Pulse.
   Expect a brief interruption. The service runs
   `peacepiped --dsp-engine --manage-routing`. The legacy `--control-eq`
   option is mutually exclusive with the native engine.
3. **Verify playback** with `peacepipe-ctl graph-routing`. The installer
   checks `playbackReady`, including the managed port pairs through the DSP.
   A microphone is optional. Verify actual sound at the desired output
   using Flat and bypass at matched levels. See the [verification guide](verification.md).
4. **Install the widget** with `./install-peacepipe --activate-widget` on
   Omarchy. This can also be added to the activation command. The widget
   retains the `lucia.audio` ID. It is backed up before replacement.
5. **Roll back** with `./install-peacepipe --rollback`. This restores the
   previous controller, service enablement, widget when replaced and the
   legacy drop-in when applicable. Restoring a changed drop-in also briefly
   restarts audio. A failed service start or playback readiness check
   triggers rollback automatically.

## Backups and recovery

- Installation backups are in `$XDG_STATE_HOME/peacepipe/backups/install-<timestamp>`.
  They include existing binaries, service files, enablement and activity
  information, the widget, the legacy config and a pre-install `wpctl status`
  snapshot when available. XDG state defaults to `~/.local/state`.
- Legacy migration keeps the original files and writes a timestamped backup
  with hashes and a manifest. `peacepiped --migrate-legacy --dry-run` validates
  a legacy file before staging. Wine Peace data stays independent.
- A malformed native `state.json` is preserved. The engine can run on a
  separate `state.recovery.json` or temporary Flat settings. If both files
  are broken, edits stay in memory. Back up the files and repair the primary
  state before restarting the service.
- `./install-peacepipe --uninstall` removes the installed native files and
  retains user state. Adding `--purge` deletes Peacepipe configuration and
  backups. WAV recordings are saved to the chosen folder.
