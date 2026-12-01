# Getting started

Part of the [RIDE51 manual](README.md).

## What RIDE51 is

An IDE for writing programs for MS-DOS, the ZX Spectrum and the Amstrad
CPC on a modern computer: it edits, builds with the platform's compilers
and assemblers, and runs and debugs the program in its own emulators,
dos51, zx51 and cpc51.
It looks like the IDEs of the time (a text-mode style, or a modern one)
and works like today's.

## Installing

RIDE51 is portable: unpack the archive anywhere and run `ride51` (on
Windows, `ride51.exe`) from that folder. Everything it keeps (settings,
installed tools) stays inside that folder; nothing is written elsewhere,
so it can live on a USB stick, and removing the folder removes RIDE51.

| In the folder | What it is |
|---------------|------------|
| `ride51` | The IDE |
| `zx51`, `cpc51`, `dos51` | The emulators (they also run on their own) |
| `z51c` | The Z51 compiler |
| `data/` | Z51's library, the Spectrum's and the CPC's ROMs |
| `examples/` | Example projects |
| `manual/` | This manual and the others |
| `config/`, `tools/` | Created by RIDE51: your settings, the tools it installs |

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
| ZX Spectrum | Z51 (included); SjASMPlus; z88dk |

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
SjASMPlus and z88dk for Linux, which their authors do not build, come
from RIDE51's own repository, built from their official source. The
system's `curl` makes the downloads (Linux and Windows 10 have it).

## A first program

1. Open an example: **Project ▸ Open project...** and an example's
   `ride51.json` (`examples/README.md` lists them).
1. Install its tool if RIDE51 asks.
1. **Run ▸ Run** (Shift+F10) builds it and runs it in its emulator; its
   screen appears in the Screen panel.
1. **Run ▸ Debug** (Shift+F9) runs it under the debugger: set a
   breakpoint first with a click left of a line's number.

F10 opens the menus.
