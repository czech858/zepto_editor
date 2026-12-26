#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
VER="${VER:-0.1.0}"
NAME=zepto
ARCH_NATIVE=$(uname -m)
case "$ARCH_NATIVE" in
  x86_64) DEB_ARCH=amd64; RPM_ARCH=x86_64; ARCH_ARCH=x86_64;;
  aarch64|arm64) DEB_ARCH=arm64; RPM_ARCH=aarch64; ARCH_ARCH=aarch64;;
  armv7l|armhf) DEB_ARCH=armhf; RPM_ARCH=armv7hl; ARCH_ARCH=armv7h;;
  *) DEB_ARCH="$ARCH_NATIVE"; RPM_ARCH="$ARCH_NATIVE"; ARCH_ARCH="$ARCH_NATIVE";;
esac

echo "==> Building binary"
cc -std=c99 -Wall -Wextra -pedantic -O2 -o zepto zepto.c

mkdir -p dist

echo "==> Generic tarballs"
STAGE="dist/${NAME}-${VER}-${ARCH_NATIVE}-linux"
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp zepto "$STAGE/"
cp zepto.c zepto.conf README.md HANDOFF.md install.sh Makefile "$STAGE/"
cp -r packaging docs "$STAGE/"
tar -C dist -czf "dist/${NAME}-${VER}-${ARCH_NATIVE}-linux.tar.gz" "$(basename "$STAGE")"
tar -C dist -cJf "dist/${NAME}-${VER}-${ARCH_NATIVE}-linux.tar.xz" "$(basename "$STAGE")"
if command -v zstd >/dev/null 2>&1; then
  tar -C dist --zstd -cf "dist/${NAME}-${VER}-${ARCH_NATIVE}-linux.tar.zst" "$(basename "$STAGE")"
fi
if command -v zip >/dev/null 2>&1; then
  ( cd dist && zip -qr "${NAME}-${VER}-${ARCH_NATIVE}-linux.zip" "$(basename "$STAGE")" )
else
  ( cd dist && python3 -m zipfile -c "${NAME}-${VER}-${ARCH_NATIVE}-linux.zip" "$(basename "$STAGE")" )
fi
rm -rf "$STAGE"

echo "==> Source tarball"
SRCSTAGE="dist/${NAME}-${VER}"
rm -rf "$SRCSTAGE"
mkdir -p "$SRCSTAGE"
cp zepto.c zepto.conf README.md HANDOFF.md install.sh Makefile "$SRCSTAGE/"
cp -r packaging docs "$SRCSTAGE/"
tar -C dist -czf "dist/${NAME}-${VER}-src.tar.gz" "$(basename "$SRCSTAGE")"
rm -rf "$SRCSTAGE"

echo "==> Debian .deb (if dpkg-deb available)"
if command -v dpkg-deb >/dev/null 2>&1; then
  PKGDIR="dist/debbuild/${NAME}_${VER}_${DEB_ARCH}"
  rm -rf dist/debbuild
  mkdir -p "$PKGDIR/DEBIAN" "$PKGDIR/usr/bin" "$PKGDIR/usr/share/applications" "$PKGDIR/usr/share/doc/$NAME" "$PKGDIR/etc/$NAME" "$PKGDIR/usr/share/man/man1"
  install -m 0755 zepto "$PKGDIR/usr/bin/zepto"
  install -m 0644 zepto.conf "$PKGDIR/etc/$NAME/zepto.conf"
  install -m 0644 README.md "$PKGDIR/usr/share/doc/$NAME/README.md"
  install -m 0644 packaging/linux/zepto.desktop "$PKGDIR/usr/share/applications/zepto.desktop"
  install -m 0644 docs/zepto.1 "$PKGDIR/usr/share/man/man1/zepto.1"
  gzip -9 -n -f "$PKGDIR/usr/share/man/man1/zepto.1"
  cat > "$PKGDIR/DEBIAN/control" << EOF
Package: $NAME
Version: $VER
Section: editors
Priority: optional
Architecture: $DEB_ARCH
Maintainer: Zepto Maintainer <zepto@example.com>
Depends: libc6
Recommends: zenity | kdialog | yad
Description: Tiny portable monolithic TUI text editor
 Zepto is a single-file C TUI editor with save/load/find/replace/grep,
 raw-byte encoding-safe file I/O, and configurable keybindings via zepto.conf.
EOF
  cat > "$PKGDIR/DEBIAN/conffiles" << EOF
/etc/$NAME/zepto.conf
EOF
  cat > "$PKGDIR/DEBIAN/postinst" << 'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
EOF
  chmod 0755 "$PKGDIR/DEBIAN/postinst"
  dpkg-deb --build --root-owner-group "$PKGDIR" "dist/${NAME}_${VER}_${DEB_ARCH}.deb" >/dev/null
  rm -rf dist/debbuild
fi

echo "==> Arch Linux package (tar.zst with .PKGINFO) if zstd available"
if command -v zstd >/dev/null 2>&1; then
  AROOT="dist/archpkg"
  rm -rf "$AROOT"
  mkdir -p "$AROOT/usr/bin" "$AROOT/usr/share/applications" "$AROOT/usr/share/doc/$NAME" "$AROOT/etc/$NAME" "$AROOT/usr/share/man/man1"
  install -m 0755 zepto "$AROOT/usr/bin/zepto"
  install -m 0644 zepto.conf "$AROOT/etc/$NAME/zepto.conf"
  install -m 0644 README.md "$AROOT/usr/share/doc/$NAME/README.md"
  install -m 0644 packaging/linux/zepto.desktop "$AROOT/usr/share/applications/zepto.desktop"
  install -m 0644 docs/zepto.1 "$AROOT/usr/share/man/man1/zepto.1"
  SIZE=$(du -sb "$AROOT" | awk '{print $1}')
  cat > "$AROOT/.PKGINFO" << EOF
pkgname = $NAME
pkgver = ${VER}-1
pkgdesc = Tiny portable monolithic TUI text editor
url = https://example.invalid/zepto
builddate = $(date +%s)
size = $SIZE
arch = $ARCH_ARCH
license = MIT
depend = glibc
optdepend = zenity: file picker dialog
optdepend = kdialog: file picker dialog
EOF
  # mtree not required for simple local packages; create .MTREE stub
  (cd "$AROOT" && tar --zstd -cf "../${NAME}-${VER}-1-${ARCH_ARCH}.pkg.tar.zst" .PKGINFO usr etc)
  rm -rf "$AROOT"
fi

echo "==> Alpine APK (tar.gz) best-effort"
AROOT="dist/alpinepkg"
rm -rf "$AROOT"
mkdir -p "$AROOT/usr/bin" "$AROOT/usr/share/applications" "$AROOT/usr/share/doc/$NAME" "$AROOT/etc/$NAME" "$AROOT/usr/share/man/man1"
install -m 0755 zepto "$AROOT/usr/bin/zepto"
install -m 0644 zepto.conf "$AROOT/etc/$NAME/zepto.conf"
install -m 0644 README.md "$AROOT/usr/share/doc/$NAME/README.md"
install -m 0644 packaging/linux/zepto.desktop "$AROOT/usr/share/applications/zepto.desktop"
install -m 0644 docs/zepto.1 "$AROOT/usr/share/man/man1/zepto.1"
cat > "$AROOT/.PKGINFO" << EOF
pkgname = $NAME
pkgver = ${VER}-r0
pkgdesc = Tiny portable monolithic TUI text editor
url = https://example.invalid/zepto
size = $(du -sb "$AROOT" | awk '{print $1}')
arch = $ARCH_NATIVE
origin = $NAME
license = MIT
depend = musl
EOF
(cd "$AROOT" && tar -czf "../${NAME}-${VER}-r0-${ARCH_NATIVE}.apk" .PKGINFO usr etc)
rm -rf "$AROOT"

echo "==> RPM"
# Try rpmbuild, then fpm, else produce spec+srctar only
if command -v rpmbuild >/dev/null 2>&1; then
  RPMTOP=$(pwd)/dist/rpmbuild
  mkdir -p "$RPMTOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
  cp dist/${NAME}-${VER}-src.tar.gz "$RPMTOP/SOURCES/"
  cp packaging/rpm/zepto.spec "$RPMTOP/SPECS/"
  rpmbuild --define "_topdir $RPMTOP" --define "version $VER" -bb "$RPMTOP/SPECS/zepto.spec" || true
  find "$RPMTOP/RPMS" -name '*.rpm' -exec cp {} dist/ \; || true
elif command -v fpm >/dev/null 2>&1; then
  fpm -s dir -t rpm -n "$NAME" -v "$VER" --architecture "$RPM_ARCH" \
    --description "Tiny portable monolithic TUI text editor" \
    --license MIT --category editors \
    --config-files /etc/zepto/zepto.conf \
    zepto=/usr/bin/zepto zepto.conf=/etc/zepto/zepto.conf \
    packaging/linux/zepto.desktop=/usr/share/applications/zepto.desktop \
    README.md=/usr/share/doc/zepto/README.md \
    -p "dist/${NAME}-${VER}-1.${RPM_ARCH}.rpm" || true
else
  echo "   rpmbuild/fpm not found; creating RPM spec + source tarball only (see packaging/rpm/)"
fi

echo "==> Done. Artifacts in dist/"
ls -lh dist/ | sed -n '1,120p'
