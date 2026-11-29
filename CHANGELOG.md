# Changelog

What changed in each release of RIDE51, for its users. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); each program has its
own version ([Semantic Versioning](https://semver.org/)).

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
