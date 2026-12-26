# zepto

`zepto` is a tiny, monolithic, portable TUI text editor written in C.

## Features
- Single-file C source (`zepto.c`), portable C99
- TUI with F1-F7 command bar (and clickable buttons in mouse-capable terminals)
- Commands: Save, Save As, Load, Find, Find & Replace, Grep, Exit
- Raw-byte file I/O (preserves any encoding round-trip)
- Optional encoding selection on Save As / Load prompt using flags (e.g. `-e utf-8`)
- Configurable via `zepto.conf` (paths, encoding, keybindings, mouse, tab width, etc.)
- Default file picker integration (zenity/kdialog/yad) with prompt fallback

## Build
```sh
cc -std=c99 -Wall -Wextra -pedantic -O2 -o zepto zepto.c
```

## Run
```sh
./zepto
./zepto path/to/file.txt
```

## Keys
- `F1` Save (overwrites current file; if unnamed saves as `untitled_TIMESTAMP.txt` in default save dir)
- `F2` Save As (file picker when available; prompt fallback; supports `-e <encoding>`)
- `F3` Load (file picker when available; prompt fallback)
- `F4` Find
- `F5` Find & Replace
- `F6` Grep (in-buffer match list, Enter jumps)
- `F7` Exit (prompts if modified)

Also: `Ctrl-S` save, `Ctrl-F` find, `Ctrl-G` grep, `Ctrl-Q` quit.

## Config
See `zepto.conf`. Zepto reads:
- `/etc/zepto/zepto.conf`
- `~/.config/zepto/zepto.conf`
- `~/.zeptorc`
- `./zepto.conf`

## Install
```sh
./install.sh --system   # or: sudo ./install.sh --system
./install.sh --user
```

## Packages
Packaging artifacts/scripts are in `packaging/`. See `packaging/README.md`.
