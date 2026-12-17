# ride-sms manual

This manual describes ride-sms 0.2.0, the emulator of Sega's 8-bit machines
(Master System, Game Gear, SG-1000 and SC-3000) and of the ColecoVision,
which has the SG-1000's chips. It runs on its own, and
RIDE51 runs and debugs Master System, Game Gear, SG-1000 and ColecoVision
programs in it.

## Starting ride-sms

```
ride-sms [options] [FILE]
```

Without a file, ride-sms opens its window with a Master System II switched
on and nothing in it. With a file (a ROM: `.sms`, `.gg`, `.sg`, `.sc`, `.col`, or `.bin`
when it has a Master System's or Game Gear's header, "TMR SEGA"; or a ZIP
archive holding one) the machine starts it: as a **cartridge**, or with
`--card` as a **card** in the card slot (the first Master System's:
`--machine sms`).

A cartridge for another machine switches to it: a Game Gear cartridge
(`.gg`, or a `.bin` whose header says Game Gear) makes the machine a Game
Gear of the same region (Japanese or not); an SG-1000 cartridge (`.sg`) an
SG-1000, unless it is an SC-3000, which runs them too; an SC-3000 cartridge
(`.sc`) an SC-3000; a ColecoVision cartridge (`.col`) a ColecoVision; a
Master System cartridge on an SG-1000, SC-3000 or ColecoVision a Master
System II. A Game Gear runs a Master System cartridge in its Master
System mode.

```
ride-sms game.sms                        the cartridge, its mapper guessed
ride-sms --mapper codemasters game.sms   with the mapper you say
ride-sms --machine sms-pal game.zip      a PAL machine, from a ZIP archive
ride-sms --machine sms --card game.sms   a card
ride-sms game.gg                         a Game Gear cartridge
ride-sms basic3.sc                       the SC-3000's BASIC Level 3
ride-sms --sgm game.col                  a ColecoVision game with the Super Game Module
```

`ride-sms --version` prints its version; `ride-sms --describe` its settings as JSON
(what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| Master System | `sms` | The first model, NTSC (60 Hz): the 315-5124 VDP, the card slot, the reset button |
| Master System (PAL) | `sms-pal` | The same at 50 Hz |
| Master System II | `sms2` (default) | The 315-5246 VDP (224 and 240 lines too), no card slot, no reset button |
| Master System II (PAL) | `sms2-pal` | The same at 50 Hz |
| Master System (Japan) | `sms-jp` | A Japanese machine, as games that check the region see it; its FM sound unit (Yamaha's YM2413), which games with FM music use |
| Game Gear | `gg` | The handheld: its 160 × 144 screen, 4096 colors, stereo sound, the Start button; one pad, no card slot |
| Game Gear (Japan) | `gg-jp` | A Japanese Game Gear |
| SG-1000 | `sg1000` | Sega's first console: the TMS9918A VDP (its 16 colors and modes), 1 KB of RAM, two joysticks, the Pause button |
| SC-3000 | `sc3000` | The computer: the SG-1000 with a keyboard and 2 KB of RAM; it runs SG-1000 cartridges too |
| SC-3000 (PAL) | `sc3000-pal` | The same at 50 Hz (a TMS9929A) |
| ColecoVision | `coleco` | Coleco's console: the SG-1000's chips (a TMS9928A, the SN76489A), 1 KB of RAM, its BIOS, two controllers with a keypad each |
| ColecoVision (PAL) | `coleco-pal` | The same at 50 Hz (a TMS9929A) |

By default there is no BIOS: the machine starts the cartridge (or, with
none, the card) at once, as the BIOS would have left it, without its
logo. A cartridge's header (`TMR SEGA`) is not needed. The SG-1000 and the
SC-3000 have no BIOS: their cartridge starts at once (the SC-3000's BASIC
is a cartridge). The ColecoVision always looks for its BIOS (below).

## The BIOS

The BIOS is copyrighted and does not come with ride-sms. If you have your
own, put it in `config/ride-sms/roms/` beside ride-sms, with any name, and use
`--bios` (or **Machine ▸ BIOS**): the machine boots through it, with its
logo and its checks (the export BIOS refuses a cartridge whose header is
missing or wrong, as the real one). ride-sms knows each model's BIOSes by
their SHA-1 (the dumps MAME lists) and takes the first file, by name,
that is one of them:

| Model | BIOSes |
|-------|--------|
| Master System | v1.3; v2.4 with Hang On and Safari Hunt; v3.4 with Hang On; v4.4 with Missile Defense 3-D; the v1.0 and M404 prototypes |
| Master System (PAL) | v1.3; v2.0; v2.4, v3.4, v4.4 as above |
| Master System II | With Alex Kidd in Miracle World |
| Master System II (PAL) | With Alex Kidd; with Sonic the Hedgehog |
| Master System (Japan) | Japanese v2.1 |
| Game Gear | Majesco's (the Japanese Game Gear had none) |

All eleven boot in ride-sms: with no cartridge each Master System BIOS shows
its logo or plays its game, and each starts a cartridge whose header is
right. The Game Gear's shows its licence notice before it starts a
cartridge, and with none it leaves the screen off, as the real one. The M404
prototype looks for the older header instead, `COPYRIGHT SEGA` at 7FE0h,
and starts only a cartridge that has it.

`--rom-dir DIR` looks for it in another folder.

The ColecoVision's games call its BIOS (OS 7), so ride-sms always looks for it
there (its two dumps MAME lists: the first, and the later one with thicker
characters); with it the machine shows Coleco's title before the game, as
the real one. Without it ride-sms starts the cartridge itself (at the address
its header gives, with the BIOS's interrupt vectors, and RIDE51's own
characters where the BIOS has its font, at 15A3h): enough for programs that
do not call the BIOS, as RIDE51's own; most games need the real one.

## Cartridges and cards

A cartridge's **mapper** (how a ROM bigger than 48 KB is seen) is
guessed: Codemasters by its header, Korean by its code, Sega for the
rest above 48 KB, none up to it. The window's title says it, and whether
it was guessed. If a game does not start, choose another with
`--mapper` or **Cartridge ▸ Mapper**: none, Sega, Codemasters, Korean.
The 512 bytes some copiers put before a ROM are skipped.

Some SG-1000 and SC-3000 cartridges have RAM of their own, and these are
mappers too (`--mapper`, guessed as MAME does):

| Mapper | `--mapper` | Its RAM |
|--------|-----------|---------|
| The Castle | `castle` | 8 KB at 8000h-9FFFh (guessed by its text) |
| Othello | `othello` | 2 KB at 8000h-9FFFh, seen four times (never guessed: choose it) |
| BASIC Level 3 | `basic` | 32 KB: 8000h-BFFFh and C000h-FFFFh, over the machine's (guessed) |
| Music Editor | `music` | 8 KB at 8000h-9FFFh, 2 KB at C000h-FFFFh (guessed) |
| Dahjee A | `dahjee-a` | 8 KB at 2000h-3FFFh, 1 KB at C000h-FFFFh (Taiwanese; guessed by its code) |
| Dahjee B | `dahjee-b` | 8 KB at C000h-FFFFh (Taiwanese; guessed by its code) |

Their RAM has no battery: it is not kept.

A ColecoVision cartridge over 32 KB is a **MegaCart** (`megacart`, guessed
by its size): its last 16 KB at 8000h and another 16 KB at C000h, chosen
by the game.

The ColecoVision's **Super Game Module** (Opcode's: an AY-3-8910 sound
chip and 32 KB more of RAM, which many homebrew games use) is plugged in
with `--sgm` or **Machine ▸ Super Game Module**.

A cartridge's **RAM** (the games that keep their saves on a battery) is
kept in `config/ride-sms/saves/` beside ride-sms, a file named after the ROM
(`game.sav` for `game.sms`): read when the cartridge is inserted, written
when it is taken out and when ride-sms ends.

A **card** is up to 32 KB, without a mapper; only the models with the
card slot take one.

## The SC-3000's tape

The SC-3000 loads and saves programs on tape (BASIC's `LOAD` and `SAVE`).
A tape is a `.bit` file (the tape's bits as text, as MAME has them) or a
`.tzx`; opening one (or **Tape ▸ Insert...**) puts it in the deck, the
machine made an SC-3000 if it was not one. The deck has no motor control:
type `LOAD` and then press **Tape ▸ Play**, as on the real one;
**Rewind** and **Browse...** choose where it goes on from.

What the SC-3000 saves goes on a `.bit` tape after what it holds, and back
to its file when the tape is taken out and when ride-sms ends.
**Tape ▸ New...** makes a blank tape (an empty `.bit` file) to save on, and
**Save as...** writes the tape to another file. A `.tzx` tape is only
played.

## The window

The window shows the whole picture, border included; a Game Gear's,
its screen's 160 × 144.

| Your keyboard | Master System |
|---------------|-------------------|
| Arrow keys | Pad 1's directions |
| Z; X | Pad 1's buttons 1 and 2 |
| The keypad's 8, 2, 4, 6 | Pad 2's directions |
| The keypad's 0; . | Pad 2's buttons 1 and 2 |
| Enter | The pause button (a Game Gear's Start) |
| 0-9; -; = | A ColecoVision's keypad 1: its keys, * and # |

By default the first gamepad is pad 1 and the second pad 2 (D-pad or
left stick; A and B buttons 1 and 2), and either's Start is the pause
button. A Game Gear has only pad 1. On a ColecoVision button 1 is a
controller's left button and button 2 its right; keypad 2 has no keys of
its own until you give it some (**Options ▸ Input...**); it has no pause
button.

On an SC-3000 your keyboard is its keyboard, by position (a US
keyboard's): the letters, the digits and the signs where they are; Enter
CR; Backspace, Delete and Insert INS/DEL; Home CLR/HOME; Esc BREAK; Tab
FUNC; Left Alt GRAPH; Right Alt ENG/KANA (DIER'S); Ctrl and the Shift
keys; ` ¥; F10 its RESET key (which pauses its games). The pads then take
only the gamepads, unless **Machine ▸ Joystick** (`--joystick`) gives
pad 1 and pad 2 their keys again, before the keyboard's.

**Options ▸ Input...** chooses what moves each controller: a tab a
controller, and each direction and button takes up to three of your keys
or a gamepad's controls (its D-pad, sticks, buttons and triggers; up to
four gamepads). Click a box and press the key or the control (Esc: none);
Delete clears it; **Default** puts the controller's own back. A key
given to a controller no longer reaches the Master System's keyboard. The choice is
kept in `config/ride-sms/input.json`.

**Machine ▸ Light Phaser** (`--phaser 1` or `2`) puts the Light Phaser
in controller port 1 or 2 instead of a pad: the mouse aims at the
picture and its left button is the trigger. It sees light where the
picture is bright at the aim (a white or light target), as the real one
does with the beam. A Game Gear, an SG-1000, an SC-3000 and a ColecoVision
have none.

**Right Ctrl** opens the menus (Esc gives the keyboard back).
**Ctrl+Alt+G** captures the keyboard; Ctrl+Alt+G again or Right Ctrl
releases it.

| Menu | Items |
|------|-------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model; BIOS; Light Phaser; Joystick; Super Game Module |
| Cartridge | Insert..., Eject; Mapper |
| Card | Insert..., Eject |
| Tape | New..., Insert..., Play, Rewind, Browse..., Save as..., Eject |
| Options | Sound, Full speed; Input... |
| View | Style (retro or modern), Theme, Zoom, Font, Font Size and Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back) |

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
| `--machine ID` | The model (default sms2; see Machines) |
| `--mapper ID` | The cartridge's mapper (default `auto`: guessed; see Cartridges and cards) |
| `--card` | The file is a card |
| `--bios` | Boot through the model's BIOS (yours, in `config/ride-sms/roms`) |
| `--rom-dir DIR` | Where the BIOS is (default `config/ride-sms/roms`) |
| `--phaser none\|1\|2` | The Light Phaser in controller port 1 or 2 (default none) |
| `--joystick` | An SC-3000's pads on your keys too |
| `--sgm` | A ColecoVision's Super Game Module plugged in |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when ride-sms
cannot run (the reason is printed).

## Debugging with RIDE51

RIDE51 runs and debugs Master System programs in ride-sms: it starts it with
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
- The Game Gear's link cable is not emulated.
- The ColecoVision's Roller Controller and Super Action Controllers are
  not emulated, nor the ADAM.
- The SC-3000's printer is not emulated yet; nor the SF-7000 disk unit,
  the Terebi Oekaki tablet and the SC-3000 multicarts. Tapes as WAV files
  are not read.
