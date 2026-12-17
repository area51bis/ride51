# ride-c64 manual

This manual describes ride-c64 0.1.0, the Commodore 64 emulator. It runs
on its own, and RIDE51 runs and debugs C64 programs in it.

## Starting ride-c64

```
ride-c64 [options] [FILE]
```

Without a file, ride-c64 opens its window with a C64 switched on at BASIC's
READY. With a program (`.prg`, or a ZIP archive holding one) the machine
starts, loads it as LOAD does once BASIC is ready and, if it is a BASIC
program, types RUN. A tape archive (`.t64`) is opened as its first
program. A tape (`.tap`) goes in the datasette: once BASIC is ready PLAY is
pressed and Shift+RUN/STOP typed, so the KERNAL loads the tape's first
program and runs it. A disk (`.d64`) goes in the 1541: once BASIC is ready
LOAD"*",8,1 and RUN are typed. A cartridge (`.crt`) goes in the expansion
port and the machine starts with it.

```
ride-c64 game.prg                  the program, on a PAL C64
ride-c64 --machine ntsc game.zip   an NTSC C64, from a ZIP archive
ride-c64 --fast-load game.tap      a tape, loaded at once
ride-c64 game.d64                  a disk, its first program loaded and run
```

`ride-c64 --version` prints its version; `ride-c64 --describe` its settings as JSON.

## Firmware

The C64's ROMs (BASIC, the KERNAL and the characters) are Commodore's and
are not shipped. Put your dumps in `config/ride-c64/roms/` beside ride-c64
(any names: ride-c64 knows them by their contents), or say where they are
with `--rom-dir DIR`. Without them ride-c64 says which is missing and does
not start. The disk drive needs its DOS too (the 1541's or the 1541-II's,
a 16 KB dump), in the same folder; without it there is no drive.

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| C64 (PAL) | `pal` (default) | The European C64, 50 Hz: the 6569 VIC-II, the 6581 SID |
| C64 (NTSC) | `ntsc` | The American C64, 60 Hz: the 6567 VIC-II, the 6581 SID |
| C64C | `c64c` | The later PAL C64: the 8580 SID, the 8521 CIAs |

The 6581 and the 8580 sound different, as on the real machines: the
6581's filter distorts and its cutoff differs, and samples a program plays
through the volume (speech, drums in some tunes) are loud on the 6581 and
far quieter on the 8580. Real 6581s differ from one another; ride-c64's
is one measured chip.

Machine ▸ Model switches the machine on again as the chosen model.

## Tapes

The Tape menu is the datasette's: New... puts in a blank tape (its file
made), Insert... a `.tap` (or one in a ZIP archive); Play presses or
releases PLAY (the tape turns while the C64 runs its motor), Record
presses RECORD and PLAY (SAVE writes at the tape's end), Rewind releases
the buttons and rewinds; Browse... lists the tape's files (each header
with its name, its data, other loaders' blocks) and goes on from the one
picked; Save as... writes the tape to another file; Eject takes it out.
LOAD finds the next program on the tape; after FOUND the KERNAL waits a
few seconds, or until the Commodore key or Space is pressed. What is
saved goes back to the tape's file when it is taken out, another is put
in, or ride-c64 ends (a tape from a ZIP archive: Save as...).

Fast load (Machine ▸ Fast load, `--fast-load`) puts each block the KERNAL
reads in memory, or writes on the tape, at once, and a file LOAD reads
from a disk; a program's own loader (most games' fast loaders) reads the
tape or the disk as on the machine while ride-c64 runs at full speed,
silent until the tape stops or the drive's motor does. Without fast load
everything loads and saves at the tape's or the drive's speed, as on a
C64.

## Disks

The disk drive is a 1541 (device 8), run as the real one: its own
processor and DOS, the disk turning under its head. Disk ▸ Drive chooses
the 1541, the 1541-II or none (`--drive 1541`, `1541-ii`, `none`); the
machine switches on again.

The Disk menu: New... puts in a blank disk (its file made; format it with
`OPEN15,8,15,"N:NAME,ID"`, as a new disk), Insert... a `.d64` (or one in
a ZIP archive), Eject takes it out, Save as... writes it to another file,
Write protect covers its notch (SAVE then fails with 26, WRITE PROTECT
ON). LOAD"$",8 and LIST show the directory; LOAD"NAME",8 loads a program,
SAVE"NAME",8 saves one. What is written goes back to the disk's file
when it is taken out, another is put in, the drive is changed to none, or
ride-c64 ends (a disk from a ZIP archive: Save as...). Sectors that
cannot be read are kept with their error in the file.

## Cartridges

The Cartridge menu: Insert... puts a `.crt` (or one in a ZIP archive) in
the expansion port and resets the machine, Freeze presses the cartridge's
freeze button, Save as... writes the cartridge to another file, Eject
takes it out (the machine reset). ride-c64 knows plain 8 KB, 16 KB and
Ultimax cartridges; the freezers and utilities Action Replay (3, 4,
4.2-6), Atomic Power, Retro Replay, Final Cartridge (I, II, III), KCS
Power Cartridge and Super Snapshot V5; and Simons' BASIC, Ocean, Fun
Play, Super Games, Epyx FastLoad, Westermann Learning, Rex Utility, C64
Game System, Warp Speed, Dinamic, Zaxxon, Magic Desk, Comal-80,
Structured BASIC, Ross, EasyFlash and MACH 5; another kind is refused,
naming its type. What a program writes on an
EasyFlash goes back to its file when it is taken out, another is put in,
or ride-c64 ends.

## Keys

The keyboard is the C64's, by position: the keys where the C64 has them on
a PC keyboard. Those the PC lacks:

| C64 key | PC key |
|---------|--------|
| RUN/STOP | Escape |
| CTRL | Tab |
| Commodore key | Left Ctrl |
| RESTORE | Page Up |
| CLR/HOME | Home |
| INST/DEL | Backspace |
| £ | Insert |
| ↑ | Delete |
| ← | the key left of 1 |
| + and - | the two keys right of 0 |
| @ and * | the two keys right of P |
| : and ; | the two keys right of L |
| = | the key left of Return (or right of the apostrophe) |
| CRSR | the cursor keys (left and up shifted, as on the C64) |
| F2, F4, F6, F8 | F2, F4, F6, F8 (Shift with F1, F3, F5, F7) |

Right Ctrl is never the C64's: it opens the menu. Joystick 2, the port
most games read, is the keypad (8, 2, 4, 6 and 0 to fire) and the first
gamepad; joystick 1 the second gamepad. Options ▸ Input... changes them.

## Headless

`--headless` runs without a window for `--seconds` (default 10), then
prints the model and the text screen; `--screenshot FILE` saves the
picture (at `--screenshot-at` seconds).

## Debugging

ride-c64 is debugged through a debugging port (`--debug-port N`,
`--debug-token TEXT`, `--entry ADDR`, `--screen`: used by RIDE51): with
`--entry`, a program is loaded and run as when opened, and the debugger
takes it at that address. The debugger shows the 6510's registers and,
besides them, its port (00, 01), the VIC-II's line and cycle (LIN, CYC),
its bank (VBANK), the cartridge's bank (BANK) and where the machine is
(CYCLE, FRAME); its memory views reach the RAM under everything, the
color RAM, BASIC, the KERNAL, the characters' ROM and the cartridge's
ROM. Breakpoints stop on execution, on reads and writes of memory (by
address, or by the RAM's byte: not met where a ROM is read over it) and
on interrupts by their vectors (FFFAh the NMI, FFFEh an IRQ or a BRK).

## Not yet

No paddles.
