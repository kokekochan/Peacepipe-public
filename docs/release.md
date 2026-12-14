# Release and activation

## Build artifacts

- `peacepiped`: native PipeWire control/DSP daemon.
- `peacepipe-ctl`: CLI and compatibility entry point for `eapo-ctl`.
- `peacepipe`: Qt Quick management window.
- `quick/`: Omarchy quick-panel source.
- `packaging/PKGBUILD`: Arch package recipe.
- `install-peacepipe`: user-prefix staging/activation/rollback.

## Release checklist

1. Update `project(VERSION ...)`, `packaging/PKGBUILD` and `app.setApplicationVersion`.
2. Run `./bin/test`, `./bin/sanitize-test asan`, `./bin/sanitize-test tsan`,
   `./bin/bench`, `python3 tests/integration/ipc-latency-test.py` and the
   target-hardware checks in `docs/verification.md`.
3. Run `PEACEPIPE_SOAK_SECONDS=86400 ./bin/soak` on the release machine.
4. Tag `vX.Y.Z`, update the PKGBUILD checksum, and build with `makepkg -si`.
5. Verify the published source archive before running the package build.

## Activation

```sh
./install-peacepipe --stage
./install-peacepipe --activate --replace-legacy --activate-widget
```

Staging builds, installs, migrates state and backs up the legacy service,
widget, PipeWire config and `wpctl status`. Activation stops the legacy restore
service, removes the legacy filter-chain config, restarts PipeWire, WirePlumber and an active PipeWire-Pulse, starts
`peacepiped --dsp-engine --manage-routing`, and verifies the managed playback links. The
quick panel is installed only when `--activate-widget` is requested.

Rollback restores the previous service, widget, `eapo-ctl`, PipeWire config and
legacy restore service. The installer preserves hardware volume and saves the pre-install
`wpctl status` snapshot for review.
