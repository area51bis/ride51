# sms51 manual

This manual describes sms51 0.1.0, the Sega Master System emulator. It
runs on its own, and RIDE51 runs and debugs Master System programs in it.

## Starting sms51

```
sms51 [options] [FILE]
```

Without a file, sms51 opens its window with a Master System switched on
and nothing in it. With a file (a ROM: `.sms`, or `.bin` when it has a
Master System's header, "TMR SEGA"; or a ZIP archive holding one) the
machine starts it: as a **cartridge**, or with `--card` as a
**card** in the card slot.

```
sms51 game.sms                        the cartridge, its mapper guessed
sms51 --mapper codemasters game.sms   with the mapper you say
sms51 --machine sms-pal game.zip      a PAL machine, from a ZIP archive
sms51 --card game.sms                 a card
```

`sms51 --version` prints its version.

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| Master System | `sms` (default) | The first model, NTSC (60 Hz): the 315-5124 VDP, the card slot, the reset button |
| Master System (PAL) | `sms-pal` | The same at 50 Hz |
| Master System II | `sms2` | The 315-5246 VDP (224 and 240 lines too), no card slot, no reset button |
| Master System II (PAL) | `sms2-pal` | The same at 50 Hz |
| Master System (Japan) | `sms-jp` | A Japanese machine, as games that check the region see it; its FM sound unit (Yamaha's YM2413), which games with FM music use |

By default there is no BIOS: the machine starts the cartridge (or, with
none, the card) at once, as the BIOS would have left it, without its
logo. A cartridge's header (`TMR SEGA`) is not needed.

## The BIOS

The BIOS is copyrighted and does not come with sms51. If you have your
own, put it in `config/sms51/roms/` beside sms51, with any name, and use
`--bios` (or **Machine ▸ BIOS**): the machine boots through it, with its
logo and its checks (the export BIOS refuses a cartridge whose header is
missing or wrong, as the real one). sms51 knows each model's BIOSes by
their SHA-1 (the dumps MAME lists) and takes the first file, by name,
that is one of them:

| Model | BIOSes |
|-------|--------|
| Master System | v1.3; v2.4 with Hang On and Safari Hunt; v3.4 with Hang On; v4.4 with Missile Defense 3-D; the v1.0 and M404 prototypes |
| Master System (PAL) | v1.3; v2.0; v2.4, v3.4, v4.4 as above |
| Master System II | With Alex Kidd in Miracle World |
| Master System II (PAL) | With Alex Kidd; with Sonic the Hedgehog |
| Master System (Japan) | Japanese v2.1 |

All ten boot in sms51: with no cartridge each shows its logo or plays
its game, and each starts a cartridge whose header is right. The M404
prototype looks for the older header instead, `COPYRIGHT SEGA` at 7FE0h,
and starts only a cartridge that has it.

`--rom-dir DIR` looks for it in another folder.

## Cartridges and cards

A cartridge's **mapper** (how a ROM bigger than 48 KB is seen) is
guessed: Codemasters by its header, Korean by its code, Sega for the
rest above 48 KB, none up to it. The window's title says it, and whether
it was guessed. If a game does not start, choose another with
`--mapper` or **Cartridge ▸ Mapper**: none, Sega, Codemasters, Korean.
The 512 bytes some copiers put before a ROM are skipped.

A cartridge's **RAM** (the games that keep their saves on a battery) is
kept in `config/sms51/saves/` beside sms51, a file named after the ROM
(`game.sav` for `game.sms`): read when the cartridge is inserted, written
when it is taken out and when sms51 ends.

A **card** is up to 32 KB, without a mapper; only the models with the
card slot take one.

## The window

The window shows the whole picture, border included.

| Your keyboard | The Master System |
|---------------|-------------------|
| Arrow keys | Pad 1's directions |
| Z; X | Pad 1's buttons 1 and 2 |
| The keypad's 8, 2, 4, 6 | Pad 2's directions |
| The keypad's 0; . | Pad 2's buttons 1 and 2 |
| Enter | The pause button |

By default the first gamepad is pad 1 and the second pad 2 (D-pad or
left stick; A and B buttons 1 and 2), and either's Start is the pause
button.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the Master System's keyboard. The choice is
kept in `config/sms51/input.json`.

**Machine ▸ Light Phaser** (`--phaser 1` or `2`) puts the Light Phaser
in controller port 1 or 2 instead of a pad: the mouse aims at the
picture and its left button is the trigger. It sees light where the
picture is bright at the aim (a white or light target), as the real one
does with the beam.

**Right Ctrl** opens the menus (Esc gives the keyboard back).
**Ctrl+Alt+G** captures the keyboard; Ctrl+Alt+G again or Right Ctrl
releases it.

| Menu | Items |
|------|-------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model; BIOS; Light Phaser |
| Cartridge | Insert..., Eject; Mapper |
| Card | Insert..., Eject |
| Options | Sound, Full speed; Input... |
| View | Style (retro or modern), Theme, Zoom, Font and Font Size |

Each change of a cartridge or card, of the model and of BIOS switches the
machine on again.

## Without a window

`--headless` runs without a window and prints at the end what is in (the
title's text, and the cartridge's header: its region and whether its
checksum is right). It runs `--seconds N` emulated seconds (10 by
default) and stops after `--timeout N` seconds of real time (60).
`--screenshot FILE` saves a PNG after `--screenshot-at` emulated seconds
(2 by default) and ends.

## Command line reference

| Option | Meaning |
|--------|---------|
| `--machine ID` | The model (default sms; see Machines) |
| `--mapper none\|sega\|codemasters\|korean` | The cartridge's mapper (default: guessed) |
| `--card` | The file is a card |
| `--bios` | Boot through the model's BIOS (yours, in `config/sms51/roms`) |
| `--rom-dir DIR` | Where the BIOS is (default `config/sms51/roms`) |
| `--phaser 1\|2` | The Light Phaser in controller port 1 or 2 |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |
| `--version` | The version |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when sms51
cannot run (the reason is printed).

## Debugging with RIDE51

RIDE51 runs and debugs Master System programs in sms51: it starts it with
a debugging port, and while it drives the machine, what would switch it
on again (Open, the cartridge's and the card's commands, Model, BIOS,
Mapper) and Reset and Pause are the debugger's. The debugger shows the
Z80's registers and, besides them, the memory control (MC), the I/O
control (IOC), the VDP's status (VDPS) and the banks the mapper shows at
0000h, 4000h and 8000h (BANK0-2); its memory views reach the RAM, the
VRAM, the palette (CRAM), the VDP's and the PSG's registers and the
cartridge's RAM. See the RIDE51 manual, *Running and debugging*.

## Limits

- The Light Phaser sees light on the 3 lines above and below its aim,
  from its column to the line's end, where the aimed pixel is bright: an
  approximation of the real one's eye, not measured.
- The state the machine starts in without a BIOS has not been checked
  against a real machine.
- No Game Gear or SG-1000 yet.
