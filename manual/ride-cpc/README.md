# ride-cpc manual

This manual describes ride-cpc 0.12.0, the Amstrad CPC emulator. RIDE51 runs
and debugs CPC programs in it; it also runs on its own.

## Starting ride-cpc

```
ride-cpc [options] [FILE]
```

Without a file, ride-cpc opens its window with a CPC 6128 switched on at
BASIC. With a file it starts with that file:

- a **snapshot** (`.sna`, versions 1 to 3) is loaded at once, on the
  model and CRTC type it was saved from;
- a **tape** (`.cdt`, `.tzx`) is put in the tape deck with PLAY down: it
  turns when the firmware starts the motor (`RUN"`; on the 6128 after
  `|TAPE`). With `--auto-load` its program runs at once: a binary file is
  put in memory and started as `RUN"` would once it had loaded it (any
  other file is loaded by `RUN"`, typed for you); the files the program
  loads itself afterwards come from the tape at its own speed;
- a **disk** (`.dsk`, standard or extended) is put in drive A (a 464 is
  made a 6128 for it). `--auto-load` runs its program: `DISC` (the
  commercial disks' convention), or the first program on the disk when it
  has no DISC; binary code starts at once, BASIC by `RUN"` typed for you;
- a **ZIP archive** holding any of them: the first snapshot, tape or disk
  in it (a disk from an archive is not written back).

Examples:

```
ride-cpc game.cdt --auto-load            the tape's program, run at once
ride-cpc --machine 464 game.sna          a snapshot (its own model wins)
ride-cpc demo.dsk --auto-load --crtc 0   a disk, on a CRTC of type 0
```

`ride-cpc --version` prints its version; `ride-cpc --describe` its settings as JSON
(what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| Amstrad CPC 464 | `464` | 64 KB, the tape deck, OS 1.0 and BASIC 1.0 |
| Amstrad CPC 6128 | `6128` (default) | 128 KB (the extra 64 KB in banks), the 3" disk drive with AMSDOS, OS 3.0 and BASIC 1.1 |

The timing is exact to the T-state: the Gate Array lets the processor
use the bus once every microsecond, so every instruction takes the time
it takes on the machine; the picture is drawn a character (a microsecond)
at a time, with the CRTC's and the Gate Array's registers as they are at
that moment, so raster effects, split screens and overscan show as on
the real machine.

### The CRTC

CPCs were made with five different CRTC chips, and programs that change
the CRTC's registers as the picture is drawn behave differently on each.
`--crtc` (Machine ▸ CRTC) chooses one; by default (`model`) the model's (type 0 on
the 464, type 1 on the 6128):

| Type | Chip |
|------|------|
| 0 | Hitachi HD6845S, UMC UM6845 |
| 1 | UMC UM6845R |
| 2 | Motorola MC6845 |
| 3 | Amstrad AMS40489 (the CPC Plus's ASIC; here on a classic CPC) |
| 4 | Amstrad AMS40226 (the late CPCs' pre-ASIC) |

Each follows Longshot's *Amstrad CPC CRTC Compendium*: its counters,
its last line and vertical adjust, its VSYNC and HSYNC, the interlace
modes, the registers it reads back.

The green monitor (GT65): View ▸ Monitor... (CRT, Green).

Fields interlaced by the CRTC (R8) are drawn half a line apart, each over the other's lines.

## ROMs

ride-cpc reads the ROMs from `data/cpc/` beside the program (or the folder
`--rom-dir` names): `cpc464.rom` (the 464's OS and BASIC), `cpc6128.rom`
(the 6128's) and `amsdos.rom` (the disk system). See `THIRD-PARTY.md` for
whose they are and on what terms they are there.

## Snapshots, tapes and disks

**File ▸ Open...** opens a snapshot, a tape or a disk (or a ZIP archive:
with several files in it, ride-cpc asks which). **File ▸ Save
snapshot...** saves the machine as an `.sna` (version 3).

**Tapes.** Opening a tape puts it in the deck with PLAY down, as one
does before typing `RUN"`; the firmware's motor control starts and stops
it. The Tape menu has Play, Rewind, Browse... (the tape's blocks: loading
goes on from the one you pick), Eject and Fast load.

- **Fast load** (off by default, as on the machine; `--fast-load` turns
  it on, and the IDE's Run does unless its Fast load is off):
  each record the firmware reads (headers and data, BASIC and binary
  files, what a program loads through the firmware) goes to memory at
  once; the machine runs at full speed while the program is typed in and
  while the tape turns, so a custom loader's blocks are quick too.

**Disks** (the 6128's drive, and drive B, an FD-1; either is a 3.5"
drive for a disk of 80 tracks or two sides): the Disk menu
chooses the drive, and has Insert... (a `.dsk`, or one in a ZIP
archive), Eject, Save as... and Write protect. Inserting a disk on a 464
makes the 6128. What the CPC writes goes back to the disk's file when it
is ejected or ride-cpc ends (not to a ZIP archive: Save as... keeps it).

## The window

The window shows the whole picture, border included, each line twice as
the monitor shows it. Every key goes to the CPC by its position on the
keyboard, whatever your keyboard's layout:

| Your keyboard | CPC |
|---------------|---------|
| Letters, digits, Space, the keys around them | The same keys, where the CPC has them (`- ^ @ [ : ; ] , . / \`) |
| Enter; the keypad's Enter | RETURN; ENTER |
| Either Shift; Left Ctrl | SHIFT; CONTROL |
| Caps Lock, Tab, Esc | CAPS LOCK, TAB, ESC |
| Backspace; Delete | DEL; CLR |
| Insert, Left Alt | COPY |
| Arrow keys | The cursor keys |
| The keypad's digits and point | f0 to f9 and f. |
| F1 to F9, F10 | f1 to f9, f0 (as the games' "press F1") |

**Right Ctrl** opens the menus (Esc gives the keyboard back to the CPC).
**Ctrl+Alt+G** captures the keyboard: then every key goes to the CPC,
even those your desktop keeps; Ctrl+Alt+G again or Right Ctrl releases
it.

| Menu | Items |
|------|-------|
| File | Open..., Save snapshot..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model; CRTC |
| Tape | Play, Rewind, Browse..., Eject; Fast load |
| Disk | Drive; Insert..., Eject, Save as...; Write protect |
| Options | Sound, Full speed; Monitor; Input... |
| View | Style (retro or modern), Theme, Zoom, Font, Font Size and Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back) |

**Joysticks**: joystick 1 in the CPC's joystick port, and joystick 2
plugged through it (the keys 6, 5, R, T, F and G, as on the machine): up,
down, left, right and fire 1 and 2. By default the first gamepad is
joystick 1 and the second joystick 2.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the CPC's keyboard. The choice is
kept in `config/ride-cpc/input.json`.

Choosing another model or CRTC type switches the machine on again with
it. The window's style, theme and zoom are kept in
`config/ride-cpc/settings.json` beside the program.

## Debugging with RIDE51

RIDE51 runs and debugs CPC programs in ride-cpc: it starts it with a
debugging port, and while it drives the machine, Open, Model, CRTC, Reset
and Pause are the debugger's (and a disk goes in only on the 6128). The
debugger shows the Z80's registers and, besides them, the Gate Array's
mode register (RMR: the screen mode, the ROMs enabled), the RAM
configuration (RAM) and the upper ROM selected (ROM); its memory views
reach the RAM banks, the CRTC's and the AY's registers and the inks. See
the RIDE51 manual, *Running and debugging*.

## Without a window

`--headless` runs without a window and prints the screen's text at the
end: useful for tests and scripts. It runs `--seconds N` emulated seconds
(10 by default) and stops after `--timeout N` seconds of real time (60).
`--input TEXT` types keys when BASIC is ready: each character as the
keys that give it (capitals and the symbols above the keys with SHIFT,
`\n` is RETURN). `--screenshot FILE` saves a PNG after `--screenshot-at`
emulated seconds (2 by default) and ends.

**CSL scripts** (`--csl FILE`, headless): ride-cpc runs scripts in
Longshot's CPC Script Language 1.5, the language of the Shaker test
suite: keys, waits (emulated microseconds, the drive's motor, VSYNC, the
SSM codes a program sends), tapes, disks and snapshots, resets, CRTC
types and models, screenshots. A program asks for a screenshot with an
SSM code (`ED LL ED HH`, two of the Z80's instructions that do nothing):
it is saved as `RIDE_CPC_<CRTC>_<HHLL>.png`. `--csl-screenshots DIR` says
where the screenshots go.

## Command line reference

| Option | Meaning |
|--------|---------|
| `--machine 464\|6128` | The model (default 6128; a snapshot's own wins) |
| `--crtc model\|0-4` | The CRTC's type (default `model`: the model's) |
| `--rom-dir DIR` | Where the ROMs are (default `data/cpc` beside ride-cpc) |
| `--auto-load` | A tape: start its program (a binary at once, else `RUN"` typed); a disk: run its program |
| `--fast-load` | Tapes load at once (each record the firmware reads, the rest at full speed) |
| `--input TEXT` | Keys typed when BASIC is ready |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--csl FILE`, `--csl-screenshots DIR` | Run a CSL script (headless) |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when ride-cpc
cannot run (the reason is printed), or a CSL script fails.

## Limits

- Models: the 464 and the 6128 only (no 664, no CPC Plus or GX4000, no
  memory expansions, no other ROMs). Type 3 is the Plus's CRTC on a
  classic CPC: the rest of its ASIC is not there.
- The monitor follows each line's sync at once: a picture with two
  HSYNCs in a line, or lines much shorter than 64 µs, is placed
  differently from a real CTM's, which settles over several lines.
- SAVE to tape writes nothing, and the tape is not heard.
- Disks: DSK images only; the drive is the one the disk is for (3", or
  3.5" for 80 tracks or two sides), not chosen.
- Snapshots: version 3's extra chunks are not read.
