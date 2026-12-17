# ride-snes manual

This manual describes ride-snes 0.1.0, the Super Nintendo emulator. It
shows the picture, plays the sound, takes two pads and runs the
coprocessors' games on its own, and RIDE51 runs and debugs SNES programs
in it.

## Starting ride-snes

```
ride-snes [options] [FILE]
```

Without a file, ride-snes opens its window with a SNES switched on and
nothing in it. With a file (a cartridge: `.sfc` or `.smc`, with or
without a copier's 512-byte header; or a ZIP archive holding one) the
machine starts it.

The SNES's sound chip starts from a small ROM, its IPL (64 bytes).
ride-snes has its own, which loads games as Nintendo's does. If you have
Nintendo's dump, put it in `config/ride-snes/roms/` beside ride-snes (any
name; ride-snes knows it by its contents, the dump MAME calls
`spc700.rom`), or say where it is with `--rom-dir DIR`, and ride-snes uses
it instead.

```
ride-snes game.sfc                  the cartridge, on a SNES (NTSC)
ride-snes --machine pal game.zip    a PAL SNES, from a ZIP archive
```

`ride-snes --version` prints its version; `ride-snes --describe` its
settings as JSON (what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| SNES (NTSC) | `ntsc` (default) | The American SNES and the Japanese Super Famicom, 60 Hz |
| SNES (PAL) | `pal` | The European SNES, 50 Hz |

The cartridge's header says which region the game is for; when it is not
the one running, the window's title says so ("for PAL").

## Cartridges

The window's title says the cartridge, its map (LoROM, HiROM or ExHiROM,
found from the header) and its coprocessor.

Games with one of NEC's DSPs (Super Mario Kart, Pilotwings, Top Gear
3000, F1 ROC II, ...), the Cx4 (Mega Man X2, X3) or the ST018 need the chip's firmware, Nintendo's or Seta's and
not shipped, in `config/ride-snes/roms/` (any name; known by its
contents):

| Chip | Usual file | Games |
|------|------------|-------|
| DSP-1, DSP-1B | `dsp1.rom`, `dsp1b.rom` | Pilotwings (DSP-1), Super Mario Kart and most others (DSP-1B) |
| DSP-2 | `dsp2.rom` | Dungeon Master |
| DSP-3 | `dsp3.rom` | SD Gundam GX |
| DSP-4 | `dsp4.rom` | Top Gear 3000 |
| ST010 | `st010.rom` | F1 ROC II, Exhaust Heat II |
| ST011 | `st011.rom` | 2-Dan Morita Shougi |
| Cx4 | `cx4.rom` | Mega Man X2, Mega Man X3 |
| ST018 | `st018.rom` | Hayazashi Nidan Morita Shougi 2 |

A dump with the firmware appended to the game's ROM needs no file. A
game whose firmware is missing is refused, naming the file. The ST010's
RAM is its battery's: kept like the SRAM.

Super FX games (Star Fox, Stunt Race FX, Yoshi's Island, ...) need no
file; their RAM is kept like the SRAM when they have a battery. So do SA-1
games (Super Mario RPG, Kirby Super Star, ...), the OBC1's (Metal Combat),
the S-DD1's (Star Ocean, Street Fighter Alpha 2), the SPC7110's (Far East
of Eden Zero with its clock, Momotarou Dentetsu Happy) and those with
Sharp's clock.

A cartridge's **battery SRAM** (the games that keep their saves) is kept
in `config/ride-snes/saves/` beside ride-snes, a file named after the ROM
(`game.srm` for `game.sfc`): read when the cartridge is inserted, written
when it is taken out and when ride-snes ends. A cartridge with a clock
keeps it beside (`game.rtc`); it starts at the computer's local time and
runs on while ride-snes is closed.

## The window

The window shows the picture, 256 × 224 pixels (239 lines with the
overscan; hi-res and interlaced pictures at 512 × 448).

**Right Ctrl** opens the menus (Esc gives the keyboard back).
**Ctrl+Alt+G** captures the keyboard; Ctrl+Alt+G again or Right Ctrl
releases it.

| Menu | Items |
|------|-------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model |
| Cartridge | Insert..., Eject |
| Options | Sound, Full speed, Input... |
| View | Style (retro or modern), Theme, Zoom, Font, Font Size and Monitor... (the type, the color, the shader) |

Each change of the cartridge and of the model switches the machine on
again.

## The pads

Two SNES pads, on the keyboard (by the keys' places) and on gamepads;
**Options ▸ Input...** changes them (kept in `config/ride-snes/input.json`).

| Pad button | Pad 1 | Pad 2 | Gamepad (the first for pad 1, the second for pad 2) |
|------------|-------|-------|---------|
| Up, Down, Left, Right | the arrows | keypad 8, 2, 4, 6 | D-pad, left stick |
| B, A | C, V | keypad 0, . | A, B |
| Y, X | X, D | keypad 1, 5 | X, Y |
| L, R | A, S | keypad 7, 9 | LB, RB |
| Select, Start | Space, Enter | keypad +, Enter | Back, Start |

The gamepad's buttons are where the SNES pad's are. With both of a pair
of opposite directions held, the pad gives the one pressed last.

## Without a window

`--headless` runs without a window and prints at the end what is in (the
title's text). It runs `--seconds N` emulated seconds (10 by default)
and stops after `--timeout N` seconds of real time (60).
`--screenshot FILE` saves a PNG after `--screenshot-at` emulated seconds
(2 by default) and ends.

## Command line reference

| Option | Meaning |
|--------|---------|
| `--machine ID` | The model (default ntsc; see Machines) |
| `--rom-dir DIR` | Where Nintendo's IPL ROM and the coprocessors' firmware are (default config/ride-snes/roms) |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when
ride-snes cannot run (the reason is printed and shown in its window: a
file it does not open, a coprocessor's firmware missing).

## Debugging

ride-snes is debugged through a debugging port: while a debugger drives
the machine, what would switch it on again or make it anew (Open, the
cartridge's commands, Model) and Reset and Pause are the debugger's. The
debugger shows the 65816's registers (A, X, Y, S, D, DB, P, E, PC with
its bank) and, besides them, INIDISP, BGMODE, TM, NMITIMEN and HDMAEN as
last written, and where the machine is (CYCLE, FRAME, LINE, DOT); its
memory views reach what the CPU sees (24 bits), the work RAM, the ROM
and the cartridge's RAM by their offsets, VRAM, CGRAM, OAM and the APU's
RAM. Breakpoints stop on execution, on reads and writes of memory (not
on the reads of an instruction's own bytes; the work RAM's bytes wherever
the CPU sees them) and on interrupts by their vectors (FFEAh the native
NMI, FFEEh the native IRQ). Only the console's 65816 is debugged, not the
coprocessors' CPUs.

## Pending

- The mouse, the multitap and the Super Scope.
