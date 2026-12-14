# Packaging

`PKGBUILD` is the Arch Linux package recipe. Put the verified release source
archive in this directory under the name `peacepipe-VERSION.tar.gz` (it must
extract to `peacepipe-VERSION/`). Set `pkgver` and the archive SHA-256 in
`PKGBUILD`, then run `makepkg -si`. For direct source builds use the commands
in the repository README.

The package installs `/usr/bin/peacepiped`, `/usr/bin/peacepipe-ctl`,
`/usr/bin/peacepipe`, the user service, the Qt Quick window and the quick-panel
source. It does not activate the service or replace the legacy EQ; the user
installer (`install-peacepipe`) owns that explicit lifecycle step.
