# Zepto packaging

This folder contains packaging/build artifacts for common package ecosystems.

## Built artifacts (generated on this host when possible)
Run:
```sh
./packaging/build-packages.sh
```
Outputs go to `dist/`.

On this aarch64 host the script built:
- Debian package: `dist/zepto_0.1.0_arm64.deb`
- Arch Linux package: `dist/zepto-0.1.0-1-aarch64.pkg.tar.zst`
- Alpine package (best-effort tarball): `dist/zepto-0.1.0-r0-aarch64.apk`
- Generic tarballs: `.tar.gz`, `.tar.xz`, `.tar.zst`, `.zip`
- Source tarball: `dist/zepto-0.1.0-src.tar.gz`

## Package-manager files included
- **APT / dpkg (.deb)**: built by `build-packages.sh` (uses `dpkg-deb`)
- **RPM / DNF / YUM / zypper**: `packaging/rpm/zepto.spec` (+ source tarball). Build with `rpmbuild -bb packaging/rpm/zepto.spec` on an RPM-based system, or use `fpm`.
- **Pacman / AUR (Arch)**: `packaging/arch/PKGBUILD` (also script builds a local `.pkg.tar.zst`)
- **APK (Alpine)**: `packaging/alpine/APKBUILD` (script also emits a best-effort `.apk`)
- **Homebrew (brew)**: `packaging/brew/zepto.rb`
- **Nix**: `packaging/nix/default.nix`
- **Snap**: `packaging/snap/snapcraft.yaml`
- **Flatpak**: `packaging/flatpak/io.example.Zepto.yml`
- **Gentoo Portage**: `packaging/gentoo/zepto-0.1.0.ebuild`
- **Generic / any distro**: `Makefile` + `install.sh` (`install.sh` also installs desktop menu entry)

## Notes
- The binary package arch matches the build host architecture.
- RPM binary generation requires `rpmbuild` or `fpm` on the build host; the spec/source are provided.
- Desktop/menu integration is provided by `packaging/linux/zepto.desktop` and `install.sh`.
