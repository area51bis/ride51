# ride-atari manual

This manual describes ride-atari 0.1.0, the Atari 8-bit computers'
emulator; RIDE51 runs and debugs Atari programs in it.

## Starting ride-atari

```
ride-atari [options] [FILE]
```

Without a file, ride-atari opens its window with the machine switched on:
the XL and XE models at BASIC's Ready, the 400 and 800 at the OS's memo
pad. With a program (`.xex`, `.com`, `.obx`) the machine starts and loads
it as the OS boots, as DOS would, and runs it. A disk (`.atr`) goes in D1
and the machine boots from it. A cartridge (`.car`, or a raw `.rom` of 2,
4, 8 or 16 KB) goes in and the machine starts it. A tape (`.cas`) is booted: PLAY pressed,
Start and Space held for the OS until the recorder's motor starts. Any of
them can be in a ZIP archive. BASIC is off then (Option held as the
machine starts).

```
ride-atari                          an 800XL, PAL
ride-atari game.xex                 a program
ride-atari --fast-load disk.atr     a disk, loaded at once
ride-atari --machine 800 --video ntsc   an 800, NTSC
```

`ride-atari --version` prints its version; `ride-atari --describe` its settings as JSON.

## Firmware

ride-atari ships AltirraOS and Altirra BASIC (Avery Lee's, free), so it
starts without Atari's ROMs. A few programs jump into Atari's OS at fixed
places and need Atari's own: put your dumps (the XL/XE OS, the 400/800's
OS-B, Atari BASIC rev. C, the XE Game System's Missile Command) in
`config/ride-atari/roms/` beside ride-atari, any names (ride-atari knows
them by their contents), or say where they are with `--rom-dir DIR`. Each
one found is used in place of Altirra's.

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| 800XL | `800xl` (default) | 64 KB, BASIC built in |
| 130XE | `130xe` | 128 KB: four extended banks, ANTIC's access of its own |
| 65XE | `65xe` | 64 KB, as the 800XL |
| XE Game System | `xegs` | 64 KB, BASIC and Missile Command built in |
| 800 | `800` | 48 KB, four joystick ports |
| 400 | `400` | 16 KB, four joystick ports |

The video standard is PAL (default) or NTSC (`--video pal`, `ntsc`): 50 or
60 frames a second, and its colors. Machine ▸ Model and Machine ▸ Video
standard switch the machine on again.

## Disks

Four drives, D1 to D4, as Atari's 1050: Disk ▸ Drive chooses the one the
other commands act on. New... puts in a blank single density disk (its
file made; format it with DOS), Insert... an `.atr` (or one in a ZIP
archive), Eject takes it out, Save as... writes it to another file, Write
protect covers its notch. ATR images in single (720 sectors), enhanced
(1040) and double density (256-byte sectors) are read and written. What
is written goes back to the disk's file when it is taken out, another is
put in, or ride-atari ends (a disk from a ZIP archive: Save as...).

The drives answer on the serial bus with a 1050's timing: the head's
steps, the disk's turn. Fast load (Machine ▸ Fast load, `--fast-load`)
does the OS's disk and tape calls at once instead; a program's own loader
still reads the drive or the tape at its speed.

## Tapes

The program recorder, as Atari's 1010, plays and records `.cas` tapes:
Tape ▸ New... puts in a blank one (its file made), Insert... a `.cas` (or
one in a ZIP archive), Play and Record press its keys, Rewind takes it to
the start, Save as... writes it to another file, Eject takes it out. The
tape turns while Play is down and the computer runs its motor (for
CLOAD: Play, then a key at the beep; for CSAVE: Record). What is recorded
goes back to the tape's file as a disk's does.

BASIC (Machine ▸ BASIC, `--no-basic` to start without it) is the XL/XE's:
off, ride-atari holds Option as the machine starts.

## Keys

The keyboard is the XL's, by position. Those the PC lacks:

| Atari key | PC key |
|-----------|--------|
| < and > | the two keys right of 0 |
| - and = | the two keys right of P |
| + and * | the two keys right of ; |
| Atari (inverse) | the key left of 1 |
| Esc, Tab, Caps, Delete | Escape, Tab, Caps Lock, Backspace |
| Control | Left Ctrl |
| Arrows | the cursor keys (Control with - = + *) |
| Insert, Delete (a character) | Insert, Delete |
| Clear | Home |
| Start, Select, Option | F2, F3, F4 |
| Reset | F5 |
| Help | F6 |
| Break | F7, Pause |

Hold Option (F4) while the machine starts to start it without BASIC.
Right Ctrl is never the Atari's: it opens the menu. Joystick 1 is the
keypad (8, 2, 4, 6 and 0 to fire) and the first gamepad; joystick 2 the
second gamepad. Machine ▸ Port 1 and Port 2 (`--port1`, `--port2`) put a
pair of paddles in a port instead: paddles 1 and 2 in port 1, 3 and 4 in
port 2, each the left stick of gamepads 1 to 4 (where it is pushed left or
right turns the knob; A its button). Options ▸ Input... changes them.

## Headless

`--headless` runs without a window for `--seconds` (default 10), then
prints the model and the text screen; `--screenshot FILE` saves the
picture (at `--screenshot-at` seconds).

## Cartridges

Cartridge ▸ Insert... puts in a `.car` (or a raw `.rom`, or one in a ZIP
archive) and switches the machine on again; Eject takes it out (the same);
Save as... writes it as a CAR file. CAR files say their kind: the
standard ones, the 800's right slot (8000h-9FFFh, only on the 800), OSS,
XEGS, Williams, Express, Diamond, SpartaDOS X, MegaCart, Atarimax, SIC!,
Atrax (scrambled too), Bounty Bob and others, banked as on the machine. A cartridge hides BASIC.

## Debugging

ride-atari is debugged through a debugging port (`--debug-port N`,
`--debug-token TEXT`, `--entry ADDR`, `--screen`: used by RIDE51): with
`--entry`, a program is loaded and run as when opened, and the debugger
takes it at that address. The debugger shows the 6502C's registers and,
besides them, PORTB, ANTIC's line and cycle (LIN, CYC), the cartridge's
bank (BANK) and where the machine is (CYCLE, FRAME); its memory views
reach the RAM under everything, the 130XE's banks, the OS, BASIC, the
XEGS's game and the cartridge's ROM. Breakpoints stop on execution, on
reads and writes of memory (by address, or by the RAM's byte: not met
where a ROM, I/O or a bank is over it) and on interrupts by their vectors
(FFFAh the NMI, FFFEh an IRQ or a BRK).

## Not yet

The drives at 19 200 baud only;
tapes' turbo blocks are skipped; a few cartridge kinds (AST, The!Cart)
refused; one cartridge at a time.
