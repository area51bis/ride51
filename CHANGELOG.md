# Changelog

What changed in each release of RIDE51, for its users. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); each program has its
own version ([Semantic Versioning](https://semver.org/)).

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
- The Amstrad CPC as a platform: projects for the CPC 464 and 6128 with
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
- The CPC 464 and 6128 with their ROMs, the five CRTC types (`--crtc`),
  the color and green monitors.
- Tapes (`.cdt`, `.tzx`), disks (`.dsk`: the 3" drives, or a 3.5" one for
  disks of 80 tracks), snapshots (`.sna`) and ZIP archives of them;
  `--auto-load` starts a tape's or a disk's program at once.
- Debugging from RIDE51, and CSL scripts (`--csl`) for testing.

### z51c

#### Added
- The Amstrad CPC 464 and 6128 (`--machine cpc464`, `cpc6128`): the
  library's screen, text, graphics, sprites, keys and sound on the CPC,
  `import "rom"` to keep its firmware, and `bank 4..7 { }` on the 6128.
- Sound: notes and tunes, the 128K's AY.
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
- The ZX Spectrum +2A and +3 as machines of a project or a file, with
  their ROMs; the +3's disk (`.dsk`) as an output, made from the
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
- The ZX Spectrum +2A and +3 (`--machine plus2a`, `plus3`): port 1FFDh's
  paging, the gate array's timing, the ROMs 4.0, 4.1 and Spanish
  (`--roms plus3`, `plus3-41`, `plus3-spanish`).
- The +3's disk drives and `.dsk` images (standard and extended);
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
