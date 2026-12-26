# zepto

**zepto** is a tiny, portable, monolithic TUI text editor written in C.

- Single source file: `zepto.c`
- Minimal dependencies (C standard library + OS terminal APIs)
- Raw-byte file I/O by default (safe for any text encoding)
- Simple F-key interface with built-in help

## Features

- **Monolithic & portable:** one C file, C99, POSIX/Windows terminal guards
- **TUI editor:** clean title bar, command bar, editor area, status/message line
- **Core commands:** Save, Save As, Open/Load, Find, Replace, Grep, Exit, Help
- **Encoding-safe:** loads/saves raw bytes by default (no silent conversion)
- **Optional encoding conversion:** `raw`, `utf-8`, `ascii`, `latin1`, `utf-16le`, `utf-16be` (best-effort)
- **Configurable:** `zepto.conf` controls paths, encoding, tab width, mouse, file picker, and keybindings
- **Dynamic help:** F8 shows a built-in manual with keybindings pulled from your config

## Build

```sh
make
# or
cc -std=c99 -Wall -Wextra -pedantic -O2 -o zepto zepto.c
```

## Run

```sh
./zepto
./zepto path/to/file.txt
./zepto --help
./zepto --version
```

## Default controls

| Key | Action |
|---|---|
| F1 | Save (overwrite current file; unnamed -> `untitled_<timestamp>.txt`) |
| F2 | Save As (file picker when available; prompt fallback) |
| F3 | Open / Load (file picker when available; prompt fallback) |
| F4 | Find |
| F5 | Find & Replace (`y/n/a/q`) |
| F6 | Grep (in-buffer matches, Enter jumps) |
| F7 | Exit (prompts if modified) |
| F8 | Help (full manual + dynamic keybindings) |

Shortcuts: `Ctrl-S` save, `Ctrl-F` find, `Ctrl-G` grep, `Ctrl-Q` quit.

Movement defaults (configurable): arrows, Home/End, PageUp/PageDown, `Ctrl+Left/Right` (word), `Ctrl+Home/End` (top/bottom).

## Save / Open behavior

- **Save:** if the file has a name, zepto overwrites it. If not, it saves to `default_save_dir` as `untitled_YYYYMMDD_HHMMSS.txt`.
- **Save As / Open:** zepto tries a system file picker (save/open mode) when available (`zenity`, `kdialog`, `yad`, auto-detected). If unavailable, it falls back to an in-app prompt.
- **Encoding flags in prompts:** you can select an encoding in Save As / Open prompts:

```text
/path/to/file.txt -e utf-8
/path/to/file.txt --encoding=latin1
```

## Configuration

Default config file: `zepto.conf` (repo) / installed config (see below).

Zepto reads config in this order (later overrides earlier):

1. `/etc/zepto/zepto.conf`
2. `~/.config/zepto/zepto.conf`
3. `~/.zeptorc`
4. `./zepto.conf`

Key options:

```ini
# Paths
default_save_dir=.
default_open_dir=.
documents_dir=~/Documents

# Encoding
default_encoding=raw   # raw|utf-8|ascii|latin1|utf-16le|utf-16be

# UI/behavior
tab_stop=4
mouse=true
show_line_numbers=false
file_picker=auto       # auto|zenity|kdialog|yad|none

# Keybindings
key_save=F1
key_saveas=F2
key_load=F3
key_find=F4
key_replace=F5
key_grep=F6
key_exit=F7
key_help=F8
```

See [`zepto.conf`](./zepto.conf) for the full documented template.

## Install

```sh
./install.sh --system   # installs to /usr/local + /etc/zepto (may need sudo)
./install.sh --user     # installs to ~/.local + ~/.config/zepto
```

The installer:
- builds `zepto`
- installs the binary
- installs config to the correct location (keeps existing config; writes `.example` if present)
- installs the desktop menu entry (`Terminal=true`)
- installs the man page (`docs/zepto.1`)

## Packaging

Packaging files and build script are in [`packaging/`](./packaging/).

```sh
./packaging/build-packages.sh
```

Included/targeted ecosystems: Debian/apt (`.deb`), RPM (`.spec`), Arch/pacman (`PKGBUILD`), Alpine (`APKBUILD`), Homebrew, Nix, Snap, Flatpak, Gentoo. See [`packaging/README.md`](./packaging/README.md).

## Project layout

```text
zepto.c                 # editor source (monolithic)
zepto.conf              # default config template
docs/zepto.1            # man page
install.sh              # installer (binary + config + desktop + man)
Makefile                # build/install helpers
packaging/              # desktop file + package manifests/scripts
```

## License

MIT (project distribution).
