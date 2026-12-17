# Changelog

What changed in each release of RIDE51, for its users. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); each program has its
own version ([Semantic Versioning](https://semver.org/)).

## [0.14.0] - 2026-12-17

ride51 0.14.0, z51c 0.10.0, imgconv 0.2.0, ride-zx 1.3.0, ride-dos 0.12.0, ride-cpc 0.12.0,
ride-msx 0.2.0, ride-sms 0.2.0, ride-nes 0.2.0, ride-c64 0.1.0, ride-snes 0.1.0, ride-md 0.1.0,
ride-atari 0.1.0, ride-gb 0.1.0.

The emulators are now named `ride-zx`, `ride-dos`, `ride-cpc`, `ride-msx`, `ride-sms` and
`ride-nes`.

### New machines

Each has its emulator, a platform in the IDE with source-level debugging, help on its hardware and
examples.

- Mega Drive: `ride-md`; 68000 assembly, C with GCC, and SGDK.
- SNES: `ride-snes` with its coprocessors; ca65, C with PVSnesLib, and Z51.
- Commodore 64: `ride-c64` with tapes and a true 1541; cc65 and Z51.
- Atari 8-bit: `ride-atari`, AltirraOS included; cc65, MADS and Z51.
- Game Boy and Game Boy Color: `ride-gb`; RGBDS and GBDK-2020.
- Game Gear, SG-1000, SC-3000 and ColecoVision: in `ride-sms`.
- ZX81 and ZX80: in `ride-zx`.
- NES: Z51 projects.

### ride51

#### Added
- Trusted projects: a project from elsewhere asks before running anything of its own.
- Code folding in the editor.
- Project resources, with variants by platform and target.
- Spectrum: programs as TZX tapes.
- MS-DOS: MDA and Hercules video cards.
- Z51: included files and doc comment images shown in the editor.
- Assembly: Go to symbol and Go to declaration across the project's sources.
- Help for the new machines' hardware and processors, and new examples.

#### Changed
- Run settings offer every setting of each emulator.
- Better completion of compilers' own headers (z88dk, DJGPP, Open Watcom).

#### Fixed
- Z51 for Master System: T-states' tooltip in the margin.
- Z51: resources' names known to the editor before the first build.

### Emulators

#### Added
- Window drawn by the GPU (OpenGL), and View ▸ Monitor...: monitor types, shaders, colors and
  persistence.
- `--describe` prints an emulator's settings as JSON.
- `ride-sms`: Game Gear, SG-1000, SC-3000 (with its keyboard and tape) and ColecoVision.
- `ride-dos`: MDA, Hercules, CGA composite monitor, border color and snow.

#### Changed
- `ride-sms`: Master System II by default.
- `ride-dos`: 16 MB by default; `--ram` and `--mhz` take listed values.

#### Fixed
- An emulator that cannot start says why in its window.

### z51c

#### Added
- New machines: `gg`, `sg1000`, `sc3000`, `coleco`, `nes`, `c64`, `snes`, `atari`, `gb` and `zx81`,
  each with its library and the common layer.
- Banked programs on Master System, Game Gear, MSX, NES, SNES and Game Boy.
- More hardware: SNES mode 7, HDMA and sound, raster interrupts, hardware scroll.
- `copy(a, b)` for arrays and structs; `CODE_IN_ROM`.

#### Changed
- A line break ends a statement only where it could end.
- `=` no longer copies arrays (`copy(a, b)`).
- Commands' outputs: `#include output "cmd"` and `embed output "cmd"`.
- MSX: screen, text, graphics and sprites named as TMS9918's (`tms_`).
- Start-ups set no colors: palettes are the program's.

#### Fixed
- A runtime routine that only a bank's code calls is in the program.
- A global named `LOW` or `HIGH` read with an offset.
- `#if` computes its operators as the language does.
- A function both the program and the interrupt call is no longer refused.
- SG-1000 and ColecoVision: common sprites, lines and circles; division and square root in ROM code.

### imgconv

#### Added
- Game Gear, SG-1000, SC-3000, ColecoVision, NES, C64, SNES, Game Boy and Atari.
- Sprite sheets, background tiles, palette files, several files in one run, `--preview`.

#### Changed
- One image by its path, `imgconv MACHINE FILE.png`; no standard input.

## [0.13.0] - 2026-12-10

ride51 0.13.0, z51c 0.9.0, msx51 0.1.0, sms51 0.1.0, nes51 0.1.0, imgconv 0.1.0,
zx51 1.2.0, cpc51 0.11.0, dos51 0.11.0.

**Security**: a Z51 file's external commands (`embed "f" | "cmd"`,
`#include "f" | "cmd"`) run when the file is opened and when it is
built: open only projects you trust.

### ride51

#### Added
- macOS: RIDE51 and all its programs on macOS 10.13 or later (Intel) and
  11 or later (Apple silicon); shortcuts with ⌘.
- MSX platform: cartridges with SjASMPlus and z88dk, tapes with
  z88dk, Z51 projects; run and debugged in msx51.
- Master System platform: cartridges with SjASMPlus and z88dk, Z51
  projects (the code in the ROM or the RAM); run and debugged in sms51.
- NES platform: cartridges with cc65 and asm6f; run and debugged in
  nes51, banked code included.
- 6502 assembly in the editor; help on the 6502, NES
  hardware, asm6f and ca65.
- Examples for MSX, Master System and NES.
- File ▸ Recent projects.
- Window ▸ Toolbar.
- Help: MSX, MSX2 and Master System hardware.

#### Changed
- The Z51 examples build for every machine.
- The debugger tells banked code apart: breakpoints and lines in the
  bank they are in (128K and CPC banks, cartridges' ROM banks).
- The toolbar in the retro style, with the run configuration list.
- Copy and Cut without a selection take the current line.
- Home alternates the line's first character and column 0; Shift+Tab
  goes to the previous indent level; Extend selection knows `#if` blocks.
- F1 prefers the project's machine.
- Compilers, assemblers and libraries are described by files (the
  catalog, `data/catalog/`); your own go in `config/ride51/catalog/`.
- Libraries (Allegro, JGMOD, MikMod) are chosen in the project's
  **Libraries**, with those they need.
- Build, Run and Debug need a project; a file opened alone is only
  edited.
- New, Open and Close project are in the File menu; Open project is
  Ctrl+Shift+O.
- The Project panel keeps the build configuration and target lists.
- Run and Debug start the program again while it runs; Rerun is gone.
- The Open dialog's filter of the editor's files is "Supported files".
- The IDE opens maximized the first time; the Settings dialog is smaller.

#### Fixed
- Scrolling sideways with the wheel or the touchpad went the other way.
- The Breakpoints panel's hint names the key the keymap gives.
- The editor finds z88dk's `<sms.h>` and `<zx.h>`; z88dk's help has the
  Master System's functions.
- F1 and tooltips no longer show another compiler's or machine's help.
- The Open dialog's Sources lists Z51 sources and every other file the
  editor knows.

### msx51 (new)

#### Added
- MSX1 and MSX2 emulator, with C-BIOS (MSX1 and MSX2) included; the
  Philips VG 8020 and NMS 8245 with your own ROMs, recognized by their
  SHA-1.
- Cartridges with or without a mapper (ASCII8, ASCII16, ASCII16-X,
  Konami, Konami SCC), guessed or chosen.
- Tapes (CAS, TSX, TZX) with fast load, auto-load and saving; disks with
  the Philips NMS 1200 interface.
- MSX-MUSIC (Cartridge ▸ Slot 2).
- The VDP's undocumented modes; the V9938's interlace and R18.
- Joysticks 1 and 2 from gamepads or keys (Options ▸ Input...); Japanese,
  Spanish, French, German and British keyboards.
- Debugging from RIDE51.

### sms51 (new)

#### Added
- Master System emulator: cartridges (no mapper, Sega, Codemasters,
  Korean; guessed or chosen) and cards, `.bin` ROMs with a Master System
  header; booting through your own BIOS.
- Cartridge saves, kept in `config/sms51/saves`.
- The Japanese Master System's FM sound unit.
- Pads 1 and 2 and pause from gamepads or keys (Options ▸ Input...); the
  Light Phaser, aimed with the mouse.
- Debugging from RIDE51.

### nes51 (new)

#### Added
- NES and Famicom emulator: NTSC, PAL, Famicom and Dendy; iNES and
  NES 2.0 cartridges with the mappers NROM, MMC1-5, UxROM, CNROM, AxROM,
  Konami's VRCs, Sunsoft's FME-7 and Namco's 163, and their sound chips.
- Famicom Disk System, with your own BIOS; disks kept as written.
- Battery saves, kept in `config/nes51/saves`.
- Pads 1 and 2 and Famicom microphone from gamepads or keys
  (Options ▸ Input...).
- Debugging from RIDE51.

### zx51

#### Added
- Gamepads and keys of your choice as the Kempston, Sinclair and cursor
  joysticks (Options ▸ Input...).

### cpc51

#### Added
- Gamepads and keys of your choice as joysticks 1 and 2 (Options ▸
  Input...).

### dos51

#### Added
- The game port: two joysticks from gamepads or keys (Options ▸
  Input...).

### z51c

#### Added
- MSX (`--machine msx1`, `msx2`): cartridges (up to 32 KB) or tapes;
  SCREEN 0, 1, 2, 3 and 5, the BIOS's routines, sprites.
- Master System (`--machine sms`): cartridges, the code in the ROM
  or the RAM; screen, tiles, sprites, text, pads and the PSG.
- The common modules `screen`, `text`, `graphics`, `keys`, `sound`,
  `sprites` and `input`, the same on every machine.
- `print_tall` and `print_big` on Master System.
- The screen mode changed as the program runs (`set_screen_mode`), on
  CPC and MSX.
- Spectrum and CPC sprites.
- Files through external commands: `embed "f" | "cmd"` and
  `#include "f" | "cmd"`.
- `imgconv`: PNG images made a machine's sprites, tiles and palette
  (`set_palette`).
- `cpc_get_cell_addr`; `RECT_BYTES`, the buffer `save_rect` needs.

#### Changed
- Struct literals without the type's name, typed by where they go.
- Smaller and faster code; identical strings stored once.
- 0.12.0's programs need changing: a machine's library module is
  imported with its folder (`import "zx/screen"`), and its names have
  the machine's prefix (`zx_print`, `cpc_set_pen`).
- 0.12.0's programs need changing: Spectrum `sound` is `zx/beeper`.

#### Fixed
- A call through a pointer from code in the ROM.
- A word expression computed twice in a row.
- A value loaded into HL before a block output.
- `--memory` with an interrupt fn on MSX.

## [0.12.0] - 2026-12-04

ride51 0.12.0, cpc51 0.10.0, z51c 0.8.0, zx51 1.1.0, dos51 0.10.0.

### ride51

#### Added
- Targets: a project can be built for several machines (Spectrum and CPC
  from one Z51 source), each with its own settings.
- More examples: DOS in C (video modes, mouse, Sound Blaster, Allegro),
  Spectrum and CPC in SjASMPlus, and Z51 examples for both machines
  from one source.
- Instant tape loading on the CPC too, optional on both machines (Run
  setting **Fast tape loading**, on by default).
- Help (F1): the languages, libraries, instructions and hardware of each
  platform, with an index and the video modes explained.
- The debugger: a value's context menu (View as, Show in Memory, Copy...)
  and tracepoints (a breakpoint's Log message, without stopping).
- Clear All in the Output, Find and Run panels.

#### Changed
- Set value edits in place, and takes any number or expression.
- The toolbar's buttons change with the state (Build/Cancel,
  Run/Rerun, Debug/Pause/Resume); F9 starts debugging.
- Smaller changes to the Project panel's menu, the settings dialogs,
  the T-states margin and the status bar.

#### Fixed
- Several fixes in the debugger's values and dialogs, and in the panels'
  tabs and resizing.

### cpc51

#### Added
- Instant tape loading (`--fast-load`).

#### Changed
- Faster typing.

### z51c

#### Changed
- The library's color and clearing functions are the same on both
  machines; `colour` is `color`; `random` is `get_random`; `Px` is
  `ScreenX`.
- Faster drawing on the CPC.

#### Fixed
- A comparison assigned to a `bits` field; long `///` comments.

### dos51

#### Added
- Tracepoints.
- More VGA and VESA modes (including VESA's text modes) and smooth text
  scrolling.

#### Fixed
- INT 10h AH=1Bh.

### zx51

#### Added
- Tracepoints.

#### Changed
- Tapes load normally unless `--fast-load` is given (`--slow-load` is
  gone).
- Faster typing.

## [0.11.0] - 2026-12-01

ride51 0.11.0, cpc51 0.9.0 (new), z51c 0.7.0, zx51 1.0.1, dos51 0.9.0.

### ride51

#### Added
- Amstrad CPC as a platform: projects for the CPC 464 and 6128 with
  Z51, SjASMPlus or z88dk; their tapes (`.cdt`), snapshots (`.sna`) and
  AMSDOS disks (`.dsk`); Run and Debug in cpc51, its picture in the
  Screen panel and the Gate Array's registers in the CPU panel. A tape's
  or a disk's program starts at once.
- Document tabs are reordered by dragging them along the row (Esc
  cancels).
- A group of panels whose tabs do not fit has a list button [▼] to reach
  them.
- The lines an `#if` leaves out are shown in grey.
- Help ▸ About RIDE51: its version and licence.

#### Changed
- The settings' choices have plain labels ("Default", `.CDT (tape)`...).

### cpc51

The new Amstrad CPC emulator.

#### Added
- CPC 464 and 6128 with their ROMs, the five CRTC types (`--crtc`),
  the color and green monitors.
- Tapes (`.cdt`, `.tzx`), disks (`.dsk`: the 3" drives, or a 3.5" one for
  disks of 80 tracks), snapshots (`.sna`) and ZIP archives of them;
  `--auto-load` starts a tape's or a disk's program at once.
- Debugging from RIDE51, and CSL scripts (`--csl`) for testing.

### z51c

#### Added
- Amstrad CPC 464 and 6128 (`--machine cpc464`, `cpc6128`): the
  library's screen, text, graphics, sprites, keys and sound on the CPC,
  `import "rom"` to keep its firmware, and `bank 4..7 { }` on the 6128.
- Sound: notes and tunes, 128K AY.
- `sin`, `cos` and `sqrt` at run time in fixed point; `random(n)` and
  `get_random_word(n)`.

#### Changed
- The library's functions are named with a verb (`set_border`,
  `is_key_down`, `get_random`, `draw_pixel`, `draw_line`...): programs
  using the old names must be changed.
- A function that makes no code (all left out by `#if`) costs nothing.

### dos51

#### Changed
- File ▸ Open program... (and `--open`) runs the program at once, without
  typing `C:`, `CD` and its name at the prompt.

### zx51

#### Changed
- No change in what it does: its chips (Z80, AY, disks, tapes) are now
  shared with cpc51.

## [0.10.0] - 2026-11-29

ride51 0.10.0, zx51 1.0.0, dos51 0.9.0 (unchanged), z51 0.6.0.

### ride51

#### Added
- ZX Spectrum +2A and +3 as machines of a project or a file, with
  their ROMs; +3 disk (`.dsk`) as an output, made from the
  toolchain's tape and booted when the program runs.
- Search ▸ Recent files (Ctrl+E): the files you were in, the last one
  first.
- Files changed by another program are read again when you come back to
  RIDE51 or show their tab, and File ▸ Reload all from disk (Ctrl+Alt+Y);
  Undo brings back the text before. With changes of your own it asks
  which to keep, and it asks before saving over a file changed outside.
- Edit ▸ Extend selection (Ctrl+W) and Shrink selection (Ctrl+Shift+W):
  the word, the call, the string, the line, the whole function or block...
- The Structure panel (Alt+7): the current file's declarations as a tree.

#### Changed
- The breakpoints and watches of files without a project are kept in
  `config/ride51/workspace.json` (with the recent files); those in the old
  `config/ride51/debugger.json` are not read.

#### Fixed
- The icons are no longer damaged when the source is checked out on
  Windows.

### zx51

#### Added
- ZX Spectrum +2A and +3 (`--machine plus2a`, `plus3`): port 1FFDh's
  paging, the gate array's timing, the ROMs 4.0, 4.1 and Spanish
  (`--roms plus3`, `plus3-41`, `plus3-spanish`).
- +3 disk drives and `.dsk` images (standard and extended);
  `--auto-load` boots a disk; Z80 and SZX snapshots of both machines.

### z51

#### Added
- `for ... in ... by n`: arrays and slices backwards or every n-th element.
- `x in [values, ranges]` in conditions and as a `when`'s case.
- `#assert condition`, checked while compiling.
- `#optimize speed | size | balanced` for the function on the next line.

#### Changed
- Smaller and faster code: globals kept in registers where safe, loops
  over arrays walked with pointers, divisions and shifts by constants
  inline, calls that set their arguments without the stack, a last call
  as a jump, and a better peephole.
