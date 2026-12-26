#!/usr/bin/env bash
set -euo pipefail

PREFIX="${PREFIX:-/usr/local}"
BINDIR="$PREFIX/bin"
APPDIR="/usr/share/applications"
DOCDIR="$PREFIX/share/doc/zepto"
MANDIR="$PREFIX/share/man/man1"
CONFDIR="/etc/zepto"
CONFIG_HOME="${XDG_CONFIG_HOME:-$HOME/.config}/zepto"

usage() {
  cat <<EOF
zepto installer

Usage:
  ./install.sh --system    Install system-wide (default; may require sudo)
  ./install.sh --user      Install for current user (~/.local)

Environment:
  PREFIX=/usr/local        Install prefix (system mode)
  CC=cc                    C compiler
  CFLAGS="..."             Compiler flags
EOF
}

MODE="system"
case "${1:-}" in
  --help|-h) usage; exit 0 ;;
  --user) MODE="user"; PREFIX="${HOME}/.local"; BINDIR="$PREFIX/bin"; APPDIR="${HOME}/.local/share/applications"; DOCDIR="$PREFIX/share/doc/zepto"; MANDIR="$PREFIX/share/man/man1"; CONFDIR="$CONFIG_HOME" ;;
  --system|"") MODE="system" ;;
  *) echo "Unknown option: $1" >&2; usage; exit 1 ;;
esac

echo "[zepto] Install mode: $MODE"
echo "[zepto] Building..."
CC="${CC:-cc}"
CFLAGS="${CFLAGS:--std=c99 -Wall -Wextra -pedantic -O2}"
$CC $CFLAGS -o zepto zepto.c

echo "[zepto] Installing binary -> $BINDIR/zepto"
mkdir -p "$BINDIR"
install -m 0755 zepto "$BINDIR/zepto"

echo "[zepto] Installing config -> $CONFDIR/zepto.conf"
mkdir -p "$CONFDIR"
if [ ! -f "$CONFDIR/zepto.conf" ]; then
  install -m 0644 zepto.conf "$CONFDIR/zepto.conf"
else
  echo "[zepto] Existing config kept: $CONFDIR/zepto.conf"
  install -m 0644 zepto.conf "$CONFDIR/zepto.conf.example"
fi

echo "[zepto] Installing docs -> $DOCDIR"
mkdir -p "$DOCDIR"
install -m 0644 README.md "$DOCDIR/README.md"
install -m 0644 zepto.conf "$DOCDIR/zepto.conf.example"
[ -f HANDOFF.md ] && install -m 0644 HANDOFF.md "$DOCDIR/HANDOFF.md" || true

echo "[zepto] Installing man page -> $MANDIR/zepto.1"
mkdir -p "$MANDIR"
if [ -f docs/zepto.1 ]; then
  install -m 0644 docs/zepto.1 "$MANDIR/zepto.1"
elif [ -f packaging/zepto.1 ]; then
  install -m 0644 packaging/zepto.1 "$MANDIR/zepto.1"
fi

echo "[zepto] Installing desktop entry -> $APPDIR/zepto.desktop"
mkdir -p "$APPDIR"
install -m 0644 packaging/linux/zepto.desktop "$APPDIR/zepto.desktop"

echo "[zepto] Updating desktop/menu caches (best effort)"
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database "$APPDIR" >/dev/null 2>&1 || true
fi
if command -v xdg-desktop-menu >/dev/null 2>&1; then
  xdg-desktop-menu forceupdate >/dev/null 2>&1 || true
fi
if command -v mandb >/dev/null 2>&1 && [ "$MODE" = "system" ]; then
  mandb >/dev/null 2>&1 || true
fi

echo "[zepto] Installed."
echo "  Binary:  $BINDIR/zepto"
echo "  Config:  $CONFDIR/zepto.conf"
echo "  Desktop: $APPDIR/zepto.desktop"
echo "Run: zepto [file]"
