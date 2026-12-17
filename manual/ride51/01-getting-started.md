# Getting started

Part of the [RIDE51 manual](README.md).

## What RIDE51 is

An IDE for writing programs for MS-DOS and the classic 8 and 16-bit
computers and consoles on a modern computer: it edits, builds with the
platform's compilers and assemblers, and runs and debugs the program in its
own emulators (the list is in the [README](../../README.md)).
It looks like the IDEs of the time (a text-mode style, or a modern one)
and works like today's.

## Installing

RIDE51 is portable: unpack the archive anywhere and run `ride51` (on
Windows, `ride51.exe`) from that folder. Everything it keeps (settings,
installed tools) stays inside that folder; nothing is written elsewhere,
so it can live on a USB stick, and removing the folder removes RIDE51.

On macOS the programs are not signed, and the system will not run a
program downloaded from the web until it is told to: once, in Terminal,
`xattr -dr com.apple.quarantine` and the folder (drag it onto the
window). The shortcuts are shown and pressed with ⌘ where the other
systems use Ctrl.

| In the folder | What it is |
|---------------|------------|
| `ride51` | The IDE |
| `ride-dos`, `ride-zx`, `ride-cpc`, ... | One emulator for each machine, named `ride-` and a short name (they also run on their own) |
| `z51c` | The Z51 compiler |
| `data/` | Z51's library, the ROMs that ship with RIDE51, the catalog of tools and libraries |
| `examples/` | Example projects |
| `manual/` | This manual and the others |
| `tools/` | `imgconv`, Z51's image converter (PNG to sprites, tiles and palettes), and the tools RIDE51 installs |
| `config/` | Created by RIDE51: your settings |

```
ride51 [--style retro|modern] [FILE...]
```

The files given open in the editor; a `ride51.json` opens its project.

## Compilers and assemblers

RIDE51 does not include compilers (Z51's, `z51c`, apart). **Tools ▸
Platforms and tools...** lists each platform's compilers and tools, and
below them its libraries; the one chosen shows its description, version,
licence, what it works with, and whether and where it is installed.

| Platform | Tools |
|----------|-------|
| MS-DOS | NASM; Open Watcom C/C++ (real mode, and 32-bit with DOS/4GW); DJGPP (32-bit, with its DPMI); the libraries Allegro, JGMOD and MikMod |
| ZX Spectrum, Amstrad CPC, MSX, Master System, Game Gear, SG-1000, ColecoVision | Z51 (included); SjASMPlus; z88dk |
| ZX81, ZX80 | SjASMPlus; z88dk |
| NES | Z51 (included); cc65; asm6f |
| Commodore 64 | Z51 (included); cc65 |
| Mega Drive | GCC for the 68000 (m68k-elf) |
| Game Boy | Z51 (included); RGBDS, GBDK-2020 |
| Atari 8-bit | Z51 (included); cc65; MADS |

- **Install** shows the tool's licence, downloads it and checks it
  against its known SHA-256 before installing it in `tools/` (inside
  RIDE51's folder, as everything else). The progress shows below, and
  Cancel stops it. A library that needs another one not installed offers
  it next.
- **Update** replaces an installed tool with the version offered;
  **Uninstall** removes it (files you added to its folder stay).
- **Locate...** uses a tool you already have instead, wherever it is;
  **Forget my path** goes back to RIDE51's own.

Building something that needs a tool not installed offers to install it.
The downloads are the tools' own builds, from their authors; NASM,
SjASMPlus, z88dk and the others their authors do not build for Linux or
macOS come from RIDE51's own repository, built from their official
source. The system's `curl` makes the downloads (Linux, macOS and
Windows 10 have it).

### Your own compilers and libraries

Every compiler, assembler and library RIDE51 knows is a file of its
catalog, `data/catalog/`; another one, or a change to one of RIDE51's, is
a file of your own in `config/ride51/catalog/`: see
[Your own compilers and libraries](06-catalog.md).

## A first program

1. Open an example: **File ▸ Open project...** (Ctrl+Shift+O) and an example's
   `ride51.json` (`examples/README.md` lists them).
1. Install its tool if RIDE51 asks.
1. **Run ▸ Run** (Shift+F10) builds it and runs it in its emulator; its
   screen appears in the Screen panel.
1. **Run ▸ Debug** (Shift+F9) runs it under the debugger: set a
   breakpoint first with a click left of a line's number.

F10 opens the menus.
