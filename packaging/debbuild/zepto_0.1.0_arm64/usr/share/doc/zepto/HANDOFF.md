# HANDOFF - zepto

## Goal
Build a simple, monolithic, extremely portable TUI text editor in C named `zepto`.

## Delivered
- `zepto.c` - single-file, monolithic C editor (~1k lines)
- Compiled binary: `zepto` (when built)

## Features implemented
- Monolithic single source file: `zepto.c`
- Portable C (C99) with platform guards:
  - POSIX: termios raw mode, ANSI escape rendering, `select()` input, SIGWINCH resize
  - Windows: Win32 console mode + console input events (best-effort VT output)
- Raw-byte file I/O (`rb`/`wb`) to preserve file contents/encodings exactly (no conversion)
- TUI interface with:
  - title bar (name, file, modified state, cursor position)
  - button/menu bar for F1-F7 commands
  - text editing area
  - status + message/prompt line
- Commands (F1-F7, also clickable on button bar in mouse-capable terminals):
  - **F1 Save** (or Ctrl-S): save to current filename, or prompt for name
  - **F2 Save As**: prompt for filename and save
  - **F3 Load**: prompt for filename; if modified, asks to save first (y/n/c)
  - **F4 Find** (or Ctrl-F): prompt for text, find next (wraps)
  - **F5 Replace**: prompt for find/replace, interactive (y/n/a/q)
  - **F6 Grep** (or Ctrl-G): prompt for pattern, shows in-buffer match list; Enter jumps to match
  - **F7 Exit** (or Ctrl-Q): if modified, asks save on exit (y/n/c)
- Editing/navigation: arrows, Home/End, PgUp/PgDn, Backspace/Delete, Enter, Tab, printable bytes
- Mouse: enables xterm mouse reporting (SGR/1006 + basic) for clicking top button bar

## Encoding / portability notes
- Files are loaded and saved as raw bytes, so any encoding is preserved round-trip.
- Editing/display is byte-oriented with basic UTF-8 continuation-byte cursor handling (best-effort) to avoid splitting UTF-8 sequences during left/right/backspace/delete.
- Control chars are displayed as `^X`; tabs are expanded to tab stops.

## Build
```sh
cc -std=c99 -Wall -Wextra -pedantic -o zepto zepto.c
```

## Run
```sh
./zepto                 # new empty buffer
./zepto path/to/file   # open file
```

## Quick smoke tests performed
- Compiled cleanly with `cc -std=c99 -Wall -Wextra -pedantic` on Linux.
- PTY smoke test: launched `./zepto /tmp/test_zepto.txt`, confirmed UI rendered, file loaded (including UTF-8 bytes), F-keys shown.
- PTY save test: typed text in a new file, Ctrl-S save prompt flow, confirmed file contents saved as `Hello from zepto!`.

## Known limitations / next steps (if desired)
- Not a full Unicode grapheme-width editor (display width is approximate for wide/combining chars).
- Replace "all" wraps through buffer (simple behavior); could be constrained to single pass.
- Mouse click positions are based on fixed button-bar layout.
- No undo/redo, no syntax highlighting, no multi-file grep (by design/minimal scope).
- On non-POSIX/non-Windows systems without termios, terminal backend may need adaptation.
