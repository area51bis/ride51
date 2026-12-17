# ride-zx manual

This manual describes ride-zx 1.3.0, the ZX Spectrum emulator. RIDE51 runs
and debugs Spectrum programs in it; it also runs on its own.

## Starting ride-zx

```
ride-zx [options] [FILE]
```

Without a file, ride-zx opens its window with a ZX Spectrum 48K switched on
at BASIC. With a file it starts with that file:

- a **snapshot** (`.sna`, `.z80`, `.szx`) is loaded at once, on the model
  it was saved from;
- a **tape** (`.tap`, `.tzx`) is put in the tape player, stopped: it plays
  when the ROM's loader asks for it (`LOAD ""`, or the 128K's Tape Loader).
  `--auto-load` types that for you;
- a **disk** (`.trd`, `.scl`, `.fdi`, `.udi`, `.td0`) is put in drive A of
  the Pentagon's Beta 128 interface (ride-zx switches to the Pentagon for
  it). `--auto-load` starts TR-DOS, which runs the disk's `boot`;
- a **ZIP archive** holding any of them: the first snapshot, tape or disk
  in it.

Examples:

```
ride-zx game.tap --auto-load          the tape, loaded as LOAD "" does
ride-zx --machine 128k game.z80       a snapshot (its own model wins)
ride-zx --machine pentagon demo.trd --auto-load
```

`ride-zx --version` prints its version; `ride-zx --describe` its settings as JSON
(what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| ZX Spectrum 48K | `48k` (default) | 48K, issue 3 board (`--issue2` for an issue 2) |
| ZX Spectrum 128K | `128k` | 128 KB in banks, the AY sound chip, the RS232/MIDI socket. With the +2's ROMs it is the grey +2 |
| ZX Spectrum +2A | `plus2a` | Amstrad's: the 128K's memory with four ROMs, RAM everywhere through port 1FFDh, its own contention and floating bus |
| ZX Spectrum +3 | `plus3` | +2A with its 3" disk drive (+3DOS) |
| Pentagon 128 | `pentagon` | The Russian clone: no contended memory, the Beta 128 disk interface with TR-DOS, Turbo Sound (two AY chips) |
| Inves Spectrum+ | `inves` | Investrónica's Spanish 48K, with its own quirks |
| ZX81 | `zx81` | Sinclair's ZX81 with its 16 KB RAM pack |
| ZX81 (1 KB) | `zx81-1k` | The ZX81 as it came, 1 KB of RAM |
| ZX80 | `zx80` | Sinclair's ZX80 with its 16 KB RAM pack: the picture only while it waits for a key |
| ZX80 (1 KB) | `zx80-1k` | The ZX80 as it came, 1 KB of RAM |
| ZX80 (8 KB ROM) | `zx80-8k` | The ZX80 with the ZX81's ROM Sinclair sold for it: FAST only |

The timing is exact to the T-state: contended memory and I/O, the
floating bus, the ULA's picture as it is drawn, line by line, so border
effects and multicolor programs show as on the real machine.
**Late timings** (`--late-timings`, Machine ▸ Late timings) moves the ULA
one T-state later, as many machines do once warm; some programs are tuned
for one or the other.

A snapshot of another model switches the model. Machine ▸ Model switches
it while running: the tape stays in the player.

## ROMs

ride-zx reads the ROMs from `data/zx/` beside the program (or the folder
`--rom-dir` names). The package includes Amstrad's ROMs (see
`THIRD-PARTY.md`); the others are yours to add:

| `--roms` | Machine ▸ ROMs | Files | Models | Included |
|----------|----------------|-------|--------|----------|
| `sinclair` | Sinclair (English) | `48.rom`; `128-0.rom`, `128-1.rom` | 48K, 128K, Pentagon | Yes |
| `spanish` | Sinclair (Spanish) | `48es.rom`; `128s.rom` | 48K, 128K | Yes |
| `plus2` | +2 (English) | `p2.rom` | 128K | Yes |
| `plus2-spanish` | +2 (Spanish) | `p2s.rom` | 128K | Yes |
| `plus2-french` | +2 (French) | `p2f.rom` | 128K | Yes |
| `pentagon` | Pentagon's (TR-DOS in the menu) | `pentagon.rom` | Pentagon | No |
| `inves` | Investronica's | `inves.rom` | Inves | No |
| `plus3` | +3 v4.0 (English) | `p2a40.rom` | +2A, +3 | Yes |
| `plus3-41` | +3 v4.1 (English) | `p2a41.rom` | +2A, +3 | Yes |
| `plus3-spanish` | +3 (Spanish) | `p2as.rom` | +2A, +3 | Yes |

The Pentagon also needs TR-DOS 5.03 (`trdos.rom`), which is not included
either. Each model starts with the first set it can run.

The ZX81's ROM (`zx81.rom`, 8 KB) and the ZX80's (`zx80.rom`, 4 KB) are yours
to add, in `config/ride-zx/roms/` beside the program (or the folder `--rom-dir`
names). The ZX80 with the 8 KB ROM runs `zx81.rom`.

## Snapshots, tapes and disks

**File ▸ Open...** opens a snapshot, a tape, a ZX81 or ZX80 program or a disk (or a ZIP archive:
with several files in it, ride-zx asks which). **File ▸ Save snapshot...**
saves the machine as `.z80`, `.szx` or `.sna`, by the name's extension.

**Tapes.** Opening a tape puts it in the player, stopped; the ROM's
loader starts it. The Tape menu has Play, Rewind, Browse... (the tape's
blocks: loading goes on from the one you pick) and Eject.

- **Fast load** (off by default, as on the machine; `--fast-load` turns
  it on, and the IDE's Run does unless its Fast load is off):
  standard blocks load at once through the ROM; the machine runs at full
  speed while the program is typed in and while any other block loads.
- **Detect loaders**: a program reading the tape as a custom loader starts
  the tape, and two seconds with nobody reading it stop it.

**ZX81 and ZX80 programs** (`.p`, `.81`; `.o`, `.80`): opening one makes
the machine a ZX81 or a ZX80 and puts the program in the player;
`LOAD ""` (J, then Shift+P twice) loads it on the ZX81, LOAD (W) on the
ZX80; the tape starts as LOAD begins. `--auto-load` types LOAD, and on
the ZX80, whose tapes cannot run their program, RUN as LOAD ends. Their
snapshots are not saved.

**Disks**: the Pentagon's Beta 128 (TR-DOS: `.trd`, `.scl`, `.fdi`,
`.udi`, `.td0`, drives A to D) and the +3's drive (+3DOS: `.dsk`, the
standard and extended formats, drives A and B). The Disk menu chooses
the drive, and has Insert..., Eject, Save as... and Write protect.
Inserting a disk on a model without its drives switches to the model of
its format (the Pentagon, or the +3). What the Spectrum writes goes back
to the disk's file (a `.dsk` is written in the extended format).
`--auto-load` boots the disk: TR-DOS runs its "boot", the +3's Loader
its DISK program. Machine ▸ Reset to TR-DOS starts TR-DOS. The +3 has
no drive B until a disk is put in it (then a reset finds it, as a real
+3 finds one plugged in).

## The window

The window shows the whole picture, border included. Every key goes to
the Spectrum by its position on the keyboard, whatever your keyboard's
layout:

| Your keyboard | Spectrum |
|---------------|--------------|
| Letters, digits, Space, Enter | The same keys |
| Left Shift | CAPS SHIFT |
| Right Shift, Left Ctrl | SYMBOL SHIFT |
| Backspace | DELETE (CAPS SHIFT + 0) |
| Arrow keys | CAPS SHIFT + 5, 6, 7, 8 |

On the ZX81 and the ZX80 both Shifts are their SHIFT, `.` is their `.` key
(where SYMBOL SHIFT is) and `,` is SHIFT + `.`; Left Ctrl does nothing.

**Right Ctrl** opens the menus (Esc gives the keyboard back to the
Spectrum). **Ctrl+Alt+G** captures the keyboard: then every key goes to
the Spectrum, even those your desktop keeps (Alt+Tab); Ctrl+Alt+G again
or Right Ctrl releases it.

| Menu | Items |
|------|-------|
| File | Open..., Save snapshot..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model; ROMs; Late timings; Issue 2 board; Kempston joystick; Reset to TR-DOS |
| Tape | Play, Rewind, Browse..., Eject; Fast load; Detect loaders |
| Disk | Drive; Insert..., Eject, Save as...; Write protect |
| Options | Sound, Full speed; AY stereo; Input... |
| View | Style (retro or modern), Theme, Zoom (Auto: as the desktop says; or 100% to 400%: the window's text and menus that many times as large), Font (the modern style's: System, the emulator's own, or a monospaced font installed in the system) and Font Size (a system font's, 8 to 32); Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back; `--shader`) |

Full speed runs the machine as fast as the computer can (a tape loading
asks for it by itself). The window's style, theme and zoom are kept in
`config/ride-zx/settings.json` beside the program.

## Joysticks, sound and the serial port

**Joysticks**: the Kempston interface on port 1Fh (`--kempston`,
Machine ▸ Kempston joystick), and the joysticks that are keys: Sinclair 1
(6 to 0), Sinclair 2 (1 to 5) and the cursor joystick (5 to 8, and 0). By
default the first gamepad is the Kempston joystick, with the arrow keys
and Left Alt (fire) while the interface is in, and the second gamepad is
Sinclair 1.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the Spectrum's keyboard. The choice is
kept in `config/ride-zx/input.json`.

**Sound**: the beeper on every model; the AY chip on the 128K and the
Pentagon (two with Turbo Sound). **AY stereo** (`--ay-stereo`) is Mono,
ABC (A left, B centre, C right) or ACB. `--mute` starts with the sound
off.

**The 128K's RS232/MIDI socket**: `--serial-out FILE` writes what the
Spectrum sends (LPRINT, LLIST, PLAY's MIDI) to a file; `--serial-in FILE`
sends a file's bytes when the Spectrum reads (`INKEY$ #3`);
`--serial-baud N` sets the speed (9600 by default, as the ROM; 31250 for
MIDI).

## Debugging with RIDE51

RIDE51 runs and debugs Spectrum programs in ride-zx: it starts it with a
debugging port, and while it drives the machine, Open, Model, Reset and
Pause are the debugger's. See the RIDE51 manual, *Running and debugging*.

## Without a window

`--headless` runs without a window and prints the screen's text at the
end: useful for tests and scripts. It runs `--seconds N` emulated seconds
(10 by default) and stops after `--timeout N` seconds of real time (60).
`--input TEXT` types keys: each character as the keys that give it (`j`
is LOAD in K mode, `"` is SYMBOL SHIFT + P, `\n` is ENTER).
`--screenshot FILE` saves a PNG after `--screenshot-at` emulated seconds
(2 by default) and ends: the window, or headless the machine's picture.

## Command line reference

| Option | Meaning |
|--------|---------|
| `--machine MODEL` | The model, by its id in *Machines* (default 48k; a snapshot's own wins) |
| `--roms ROMS` | The ROM set (default `default`: each model's first; see *ROMs*) |
| `--rom-dir DIR` | Where the ROMs are (default `data/zx` beside ride-zx; the ZX81's and the ZX80's `config/ride-zx/roms`) |
| `--auto-load` | A tape: type what loads it (and a ZX80's RUN after it); a disk: boot it (TR-DOS, or the +3's Loader) |
| `--fast-load` | Tapes load at once (standard blocks through the ROM, the rest at full speed) |
| `--late-timings` | The ULA one T-state later |
| `--issue2` | An issue 2 board (some programs of 1982-83 need it) |
| `--kempston` | A Kempston joystick |
| `--ay-stereo mono\|abc\|acb` | The AY's output |
| `--serial-out FILE`, `--serial-in FILE`, `--serial-baud N` | 128K RS232/MIDI socket |
| `--input TEXT` | Keys typed when BASIC is ready |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when ride-zx
cannot run (the reason is printed).

## Limits

- Models: no ZX Printer, Interface 1 or printer on the +2A's and +3's printer
  port (it reads busy).
- The +3's drives are ready as soon as the motor is on (no spin-up).
- The Pentagon's and the Inves's ROMs and TR-DOS are not included.
