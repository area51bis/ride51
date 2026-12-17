# ride-msx manual

This manual describes ride-msx 0.2.0, the MSX1 and MSX2 emulator. It runs on its own,
and RIDE51 runs and debugs MSX programs in it.

## Starting ride-msx

```
ride-msx [options] [FILE]
```

Without a file, ride-msx opens its window with an MSX1 switched on with
C-BIOS, which shows its logo and says it found no cartridge. With a file:

- a **cartridge** (a ROM: `.rom`, `.mx1`, `.mx2`) is in slot 1, and the
  BIOS starts it;
- a **tape** (`.cas`, `.tsx`, `.tzx`) is in the tape deck with PLAY
  down: it turns when the BIOS starts the motor. With `--auto-load` its
  first program runs: a binary file is put in memory and started at once
  (on any model, C-BIOS too), a BASIC program is loaded by `CLOAD` and
  `RUN`, or `RUN"CAS:"`, typed for you (on a model with MSX-BASIC);
- a **disk** (`.dsk`) is put in drive A, the disk interface plugged in
  unless the machine has a drive of its own (it needs a model with
  MSX-BASIC and the interface's ROM, see ROMs):
  Disk BASIC starts its `AUTOEXEC.BAS`, or MSX-DOS, by itself;
- a **ZIP archive** holding any of them.

```
ride-msx game.rom                        the cartridge, its mapper guessed
ride-msx --mapper konami game.rom        with the mapper you say
ride-msx --machine cbios-eu game.zip     at 50 Hz, from a ZIP archive
ride-msx game.cas --auto-load            a tape's binary program, at once
ride-msx --machine vg8020 prog.cas --auto-load --fast-load
                                      a BASIC program, with MSX-BASIC
```

`ride-msx --version` prints its version; `ride-msx --describe` its settings as JSON
(what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| C-BIOS MSX1 | `cbios` (default) | 64 KB of RAM, the TMS9918A (60 Hz), international keyboard |
| C-BIOS MSX1 (50 Hz) | `cbios-eu` | The same with the TMS9929A (50 Hz) |
| C-BIOS MSX1 (Brazil) | `cbios-br` | The Brazilian C-BIOS (60 Hz) |
| C-BIOS MSX1 (Japan) | `cbios-jp` | The Japanese C-BIOS (60 Hz), Japanese keyboard |
| C-BIOS MSX2 | `cbios-msx2` | An MSX2: 512 KB of RAM, the V9938 (60 Hz), the clock, international keyboard |
| C-BIOS MSX2 (50 Hz) | `cbios-msx2-eu` | The same at 50 Hz |
| C-BIOS MSX2 (Brazil) | `cbios-msx2-br` | The Brazilian C-BIOS MSX2 (60 Hz) |
| C-BIOS MSX2 (Japan) | `cbios-msx2-jp` | The Japanese C-BIOS MSX2 (60 Hz), Japanese keyboard |
| Philips VG 8020/00 | `vg8020` | 64 KB of RAM, the TMS9929A (50 Hz), MSX-BASIC 1.0; its ROM is yours (see ROMs) |
| Philips NMS 8245 | `nms8245` | An MSX2: 128 KB of RAM, the V9938 (50 Hz), the clock, MSX-BASIC 2.1 and Disk BASIC, a disk drive, international keyboard; its ROMs are yours |
| Spectravideo SVI-728 (Spain) | `svi728-es` | As the VG 8020, Spanish keyboard |
| Canon V-20 (France) | `v20-fr` | As the VG 8020, French keyboard (AZERTY) |
| Panasonic CF-2700 (Germany) | `cf2700-de` | As the VG 8020, German keyboard (QWERTZ) |
| Panasonic CF-2700 (UK) | `cf2700-gb` | As the VG 8020, British keyboard |

The timing is exact to the T-state: the processor waits one T-state on
every instruction fetch, as the MSX's does; the video processor gives
the processor its video memory only at its own access times, so a
program that writes too fast loses bytes as on the machine; the picture
is drawn as it goes, so a register changed in the middle of the picture
changes it from that pixel.

## ROMs

ride-msx reads C-BIOS from `data/msx/` beside the program (or the folder
`--rom-dir` names): C-BIOS 0.29a's `cbios_main_msx1.rom`,
`cbios_main_msx1_eu.rom`, `cbios_main_msx1_br.rom`,
`cbios_main_msx1_jp.rom` and `cbios_logo_msx1.rom`. C-BIOS is free
(see `THIRD-PARTY.md`); it starts
cartridges, but it has no MSX-BASIC, so BASIC programs on tape need a
real machine's ROM.

A real machine's ROM is copyrighted, so it does not come with ride-msx: put
your own in `config/ride-msx/roms/` beside the program (or the folder
`--rom-dir` names), with any name: ride-msx knows it by its SHA-1, the one
openMSX lists, and says which it wants if none is there. The file names
are openMSX's:

| Model | openMSX's file | SHA-1 |
|-------|------|-------|
| Philips VG 8020 | `vg8020_basic-bios1.rom` (32 KB) | `829c00c3114f25b3dae5157c0a238b52a3ac37db` |
| Spectravideo SVI-728 (Spain) | `svi-728es_basic-bios1.rom` (32 KB) | `82415ee031721d1954bfa42e1c6dd79d71c692d6` |
| Canon V-20 (France) | `v-20fr_basic-bios1.rom` (32 KB) | `d3af963e2529662eae63f04a2530454685a1989f` |
| Panasonic CF-2700 (Germany) | `cf-2700_basic-bios1_german.rom` (32 KB) | `69bf27b610e11437dad1f7a1c37a63179a293d12` |
| Panasonic CF-2700 (UK) | `cf-2700_basic-bios1_gb.rom` (32 KB) | `5e6b1306a30bbb46af61487d1a3cc1b0a69004c3` |
| Philips NMS 8245 | `nms8245_basic-bios2.rom` (32 KB), `nms8245_msx2sub.rom` (16 KB), `nms8245_disk.rom` (16 KB); or the three in one, `NMS8245SystemROM1.08.bin` (64 KB) | `6103b39f1e38d1aa2d84b1c3219c44f1abb5436e`; `5c1f9c7fb655e43d38e5dd1fcc6b942b2ff68b02` or `e7905d16d2ccd57a013c122dc432106cd59ef52c`; `6acd4261795b6ce5f6a5ea432610d1d1d1d8b091`, `c3f3ca454d66a0bc791f1d4b60e6857b44eb8755` or `58ba1887e8fd21c912b6859cae6514bd874ffcca`; the three in one: `cc57c1dcd7249ea9f8e2547244592e7d97308ed0` (1.08) or `b746192dc333eaf2a725a44777303808a3649d63` (1.06) |
| Philips NMS 1200 (the disk interface) | `nms1200_6.rom` (16 KB) | `f0e0447a0872a2f09d7b28d9599fdd183acb5cb2` (version 6) or `0b63e9cf99bc2a3d7f21cabf1cb668a6ca71ad2d` (version 4) |

## Cartridges

**File ▸ Open...** puts a cartridge in slot 1; **Cartridge ▸ Slot 1** and
**Slot 2** each have Insert... and Eject. Every change switches the
machine on again, as one must with a real MSX.

A cartridge without a mapper (up to 64 KB) is placed by its size and its
header. Bigger ones have a **mapper**, which switches their banks:
ASCII8, ASCII16, Konami, Konami SCC (with its sound chip) or ASCII16-X
(its flash not written). ride-msx guesses it from the writes the program makes to the
mappers' registers (ASCII16-X by its signature); the title says the
mapper and whether it was guessed. If the guess is wrong, **Cartridge ▸
Mapper** (or `--mapper`) says which: Automatic (the guess), Plain,
ASCII8, ASCII16, Konami, ASCII16-X, Konami SCC.

**Cartridge ▸ Slot 2 ▸ MSX-MUSIC** (`--msx-music`) puts MSX-MUSIC in
slot 2: the FM sound (Yamaha's YM2413) that games with FM music look for,
with C-BIOS's ROM. Clicked again it is taken out. Slot 2 must not hold
the disk interface.

## Tapes

**File ▸ Open...** or **Tape ▸ Insert...** puts a tape in the deck with
PLAY down, as one does before typing `CLOAD`, `BLOAD"CAS:"` or
`RUN"CAS:"`; the BIOS starts and stops the motor. The Tape menu has
New..., Insert..., Rewind, Browse... (the tape's blocks: loading goes on
from the one you pick), Save as..., Eject and Fast load.

What the MSX saves (`CSAVE`, `SAVE"CAS:"`, `BSAVE"CAS:"`) goes on the
tape after its last file, and loads back after Rewind. **Tape ▸ New...**
puts a blank tape in the deck (an empty `.cas` file). A `.cas` tape is
written back to its file when it is ejected or ride-msx ends; **Save
as...** writes it elsewhere (a tape from a ZIP archive keeps what was
saved only so). A `.tsx` or `.tzx` tape is only read.

- **Fast load** (off by default, as on the machine; `--fast-load` turns
  it on): each block the BIOS reads (TAPION and TAPIN) or writes (TAPOON,
  TAPOUT) is read or written at once,
  and the machine runs at full speed while the tape turns, so a loader
  of its own is quick too.

## Disks

**Disk ▸ Disk interface** plugs Philips's NMS 1200 into cartridge slot 2
(or takes it out), and the machine starts again; it needs MSX-BASIC, so a
real machine's ROM, and the interface's own ROM. The NMS 8245 has its
own drive instead: one, so drive B is drive A again (Disk BASIC asks you
to put B's disk in it), and only drive A takes a disk. **File ▸
Open...** or **Disk ▸ Insert...** puts a disk in the drive Disk ▸ Drive
chooses (A or B), plugging the interface in if it is not. Images are `.dsk` files:
raw, of 360 or 720 KB (or 320 or 640), or a CPC's DSK. The Disk menu also
has Eject, Save as... and Write protect. What the MSX writes goes back to
the disk's file when it is ejected or ride-msx ends (not to a ZIP archive:
Save as... keeps it).

An MSX1 has no clock, so Disk BASIC asks the date when it starts (unless
the disk has an `AUTOEXEC.BAS`), as the real machine does: Enter leaves
it blank. The NMS 8245 takes about 13 seconds to reach BASIC, as the
machine does: its Disk ROM looks for a second drive.

## The window

The window shows the whole picture, border included. Every key goes to
the MSX by its position on the keyboard, whatever your keyboard's layout
and the model's (on the French MSX your Q's place is its A). The names
below are the international keyboard's:

| Your keyboard | MSX |
|---------------|---------|
| Letters, digits, Space, the keys around them | The same keys (`- = \ [ ] ; ' , . /` and the backquote) |
| Enter, the keypad's Enter | RETURN |
| Either Shift; Left Ctrl | SHIFT; CTRL |
| Left Alt; Right Alt | GRAPH; CODE |
| Caps Lock, Tab, Esc | CAPS, TAB, ESC |
| Backspace; Delete; Insert; Home | BS; DEL; INS; HOME |
| End | SELECT |
| F6, Pause | STOP |
| F1 to F5 | F1 to F5 |
| Arrow keys | The cursor keys |
| The keypad | MSX keypad |

**Joysticks**: joysticks 1 and 2 in the MSX's joystick ports: up,
down, left, right and buttons A and B. By default the first gamepad is
joystick 1 and the second joystick 2. **Machine ▸ Joystick**
(`--joystick`) also gives joystick 1 the arrow keys, Left Alt (button A)
and Right Alt (button B); those keys are then not the cursor keys, GRAPH
and CODE.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the MSX's keyboard. The choice is
kept in `config/ride-msx/input.json`.

**Right Ctrl** opens the menus (Esc gives the keyboard back to the MSX).
**Ctrl+Alt+G** captures the keyboard: then every key goes to the MSX;
Ctrl+Alt+G again or Right Ctrl releases it.

| Menu | Items |
|------|-------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model; Joystick |
| Cartridge | Slot 1, Slot 2 (Insert..., Eject; MSX-MUSIC); Mapper |
| Tape | New..., Insert..., Rewind, Browse..., Save as..., Eject; Fast load |
| Disk | Disk interface; Drive; Insert..., Eject, Save as...; Write protect |
| Options | Sound, Full speed; Input... |
| View | Style (retro or modern), Theme, Zoom, Font, Font Size and Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back) |

## Without a window

`--headless` runs without a window and prints the screen's text at the
end (in the text and graphics 1 modes): useful for tests and scripts. It
runs `--seconds N` emulated seconds (10 by default) and stops after
`--timeout N` seconds of real time (60). `--input TEXT` types keys once
the BIOS reads the keyboard: each character as the keys that give it
on the model's keyboard (with SHIFT, CODE or GRAPH where it needs them;
`\n` is RETURN).
`--screenshot FILE` saves a PNG after `--screenshot-at` emulated seconds
(2 by default) and ends.

## Command line reference

| Option | Meaning |
|--------|---------|
| `--machine ID` | The model (default cbios; see Machines) |
| `--mapper ID` | The cartridge's mapper: auto (the default: guessed), plain, ascii8, ascii16, konami, ascii16x, konamiscc |
| `--rom-dir DIR` | Where the BIOS is (default `data/msx` beside ride-msx for C-BIOS, `config/ride-msx/roms` for a real machine's) |
| `--auto-load` | A tape: run its first program (a binary at once; else `CLOAD`/`RUN` or `RUN"CAS:"` typed) |
| `--fast-load` | Tapes load at once (the BIOS's TAPION and TAPIN), the rest at full speed |
| `--joystick` | The arrows and the Alt keys as joystick 1 |
| `--msx-music` | MSX-MUSIC in cartridge slot 2 |
| `--input TEXT` | Keys typed once the BIOS reads the keyboard |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when ride-msx
cannot run (the reason is printed).

## Debugging with RIDE51

RIDE51 runs and debugs MSX programs in ride-msx: it starts it with a
debugging port, and while it drives the machine, what would switch it on
again (Open, the cartridges, Model, Mapper, the disk interface) and Reset
and Pause are the debugger's. The debugger shows the Z80's registers and,
besides them, the primary slot register (SLOT, a page's slot in each two
bits) and the VDP's status (VDPS); its memory views reach the RAM by its
own addresses whatever is selected, the VRAM, the VDP's and the AY's
registers. See the RIDE51 manual, *Running and debugging*.

## Limits

- The clock keeps the time
  of your computer; its memory is kept in `config/ride-msx/` beside the
  program. The real machines are the Philips VG 8020 (and the other
  keyboards' MSX1s) and the NMS 8245; with C-BIOS there is no
  MSX-BASIC. The other keyboards' start-up time, which `--input` and
  `--auto-load` wait for, is the VG 8020's, an estimate.
- Saving goes after the tape's last file, wherever the tape is; on a
  `.tsx` or `.tzx` tape nothing is saved.
- The disk interfaces are Philips's: the NMS 1200 and the NMS 8245's.
- The Japanese keyboard's kana are not typed by `--input`.
- No sound cartridges other than Konami's SCC games and MSX-MUSIC (no
  SCC+; the FM-PAC's own ROM and its saves are not there), no printer.
