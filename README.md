# C64-MD (16MB REU Edition)

A Markdown text editor for the Commodore 64 with 40-, 64-, and 80-column display modes, 16MB REU document storage, local Drive 8 support, and a companion Windows TCP Markdown file server.

## Features

- **Three Display Modes** (switchable at runtime with `C=+8` / `Tab+8`):
  - **40-Column** hardware text mode with a custom `$1800-$1FFF` charset patched with Markdown glyphs
  - **64-Column** 320x200 hi-res bitmap mode (`5x8` font with 6502 assembly row packing)
  - **80-Column** 320x200 hi-res bitmap mode (`4x8` font with 6502 assembly row packing)
- **Wrap Modes** (cycle with `F7`):
  - 254-column horizontal scroll
  - Soft wrap
  - Word wrap
- **16MB REU Storage**: Stores document lines in REU banks (256-byte slots per line) and uses REU DMA for fast 1-line bitmap scrolling.
- **TCP File Server & Drive 8**: Loads and saves `.md` files over SwiftLink (`$DE00`) ACIA TCP (`127.0.0.1:25232`) via `MdServer.exe`, with fallback to Commodore Drive 8.

## Project Structure

- `c64/` — C64 editor source (`src/main.c`, `src/editor.c`, `src/bmp64_asm.s`, `src/bmp80_asm.s`, `src/font.c`, `src/reu.c`, `src/net_acia.c`, `src/disk.c`), linker config (`c64md.cfg`), and VICE config/keymap (`vice.ini`, `c64md_sym.vkm`)
- `server/` — Windows TCP Markdown server (`MdServer.cs`) and `sample_docs/`
- `build.ps1` — PowerShell build and launch script
- `GTK3VICE-3.9-win64/` — Bundled VICE emulator (ignored in Git)
- `tools/` — Bundled `cc65` toolchain (ignored in Git)

## Building and Running

Requires Windows with `cc65` in `tools\cc65`, VICE in `GTK3VICE-3.9-win64`, and .NET Framework `csc.exe`.

Build, start the TCP server, and launch VICE:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -StartServer -Launch
```

### Build Options

- `-Cols64` — Default to 64-column hi-res mode at startup
- `-Cols80` — Default to 80-column hi-res bitmap mode at startup
- `-StartServer` — Compile and start `build\MdServer.exe` on `127.0.0.1:25232` (serves `server\sample_docs` by default; accepts optional `[sharedDir] [port]` arguments)
- `-Launch` — Launch `x64sc.exe` with `c64\vice.ini`, `c64\c64md_sym.vkm`, and `build\c64md.prg`

Build outputs are written to `build\c64md.prg`, `build\c64md.d64`, and `build\MdServer.exe`.

## Keyboard Shortcuts

### File & Mode Controls
- `F1` — Load file (Windows server or Drive 8)
- `F2` — Shortcuts help screen
- `F3` — Save file (Windows server or Drive 8)
- `F5` — Browse server directory
- `F7` — Cycle wrap mode (Horizontal Scroll / Soft Wrap / Word Wrap)
- `F8` — New document
- `C=+8` (`Tab+8`) — Cycle 40 / 64 / 80-column display mode

### Navigation & Editing
- `PgUp` / `PgDn` (`Tab+Up` / `Tab+Dn`) — Page Up / Down
- `Ctrl+Up` / `Ctrl+Dn` — Jump to top / bottom of document
- `HOME` / `END` (`Ctrl+Left` / `Ctrl+Right`) — Line start / end
- `Ctrl+F` / `Ctrl+G` — Find text / Find next
- `Ctrl+K` / `Ctrl+Y` / `Ctrl+B` — Cut / Copy / Paste line (REU clipboard)
- `C=+1..7` (`Tab+1..7`) — Insert Markdown symbols: `` ` ``, `~`, `_`, `{`, `}`, `|`, `\`
