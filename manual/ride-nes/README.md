# ride-nes manual

This manual describes ride-nes 0.2.0, the NES and Famicom emulator. It runs
on its own, and RIDE51 runs and debugs NES programs in it.

## Starting ride-nes

```
ride-nes [options] [FILE]
```

Without a file, ride-nes opens its window with a NES switched on and
nothing in it. With a file (a cartridge: `.nes`, iNES or NES 2.0; a disk
of the Famicom Disk System: `.fds`; or a ZIP archive holding one) the
machine starts it.

```
ride-nes game.nes                  the cartridge, on a NES (NTSC)
ride-nes --machine pal game.zip    a PAL NES, from a ZIP archive
ride-nes --machine famicom game.fds   a disk, in the Famicom Disk System
```

`ride-nes --version` prints its version; `ride-nes --describe` its settings as JSON
(what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| NES (NTSC) | `ntsc` (default) | The American and Japanese NES, 60 Hz: the 2A03 and the 2C02 |
| NES (PAL) | `pal` | The European NES, 50 Hz: the 2A07 and the 2C07 |
| Famicom | `famicom` | The Japanese Famicom: as the NTSC NES; its second pad has a microphone and no Select or Start |
| Dendy | `dendy` | The Russian Famicom clone, 50 Hz with the NTSC's speed of play |

A NES 2.0 file says which machine the game is for; when it is not the
one running, the window's title says so ("for PAL").

## Cartridges

The window's title says the cartridge and its **mapper** (the chip that
switches its banks). ride-nes knows those that most games use:

| Mapper | Name | Games |
|--------|------|-------|
| 0 | NROM | the first games: 16 or 32 KB, no banks |
| 1 | MMC1 | Nintendo's boards with battery saves and larger games |
| 2 | UxROM | 16 KB banks of program |
| 3 | CNROM | 8 KB banks of graphics |
| 4 | MMC3 | the later games: banks of both, and an interrupt at a line |
| 5 | MMC5 | Castlevania III, Just Breed, Koei's games; with its own sound |
| 7 | AxROM | 32 KB banks, one screen |
| 9 | MMC2 | Punch-Out!! |
| 10 | MMC4 | Fire Emblem, Famicom Wars |
| 21, 22, 23, 25 | VRC2, VRC4 | Konami's: Contra, Gradius II, Ganbare Goemon |
| 24, 26 | VRC6 | Konami's, with its own sound: Akumajou Densetsu, Madara, Esper Dream 2 |
| 19 | Namco 163 | Namco's, most with its own sound: Megami Tensei II, King of Kings, Rolling Thunder |
| 69 | FME-7, 5B | Sunsoft's: Batman: Return of the Joker, Hebereke; Gimmick! with the 5B's sound |

A cartridge with another mapper is refused with its number, and so is a
NES 2.0 file whose submapper is another chip (mapper 4's MMC6).

A cartridge's **battery RAM** (the games that keep their saves; with a
Namco 163, the chip's own 128 bytes too) is kept
in `config/ride-nes/saves/` beside ride-nes, a file named after the ROM
(`game.sav` for `game.nes`): read when the cartridge is inserted, written
when it is taken out and when ride-nes ends.

## Famicom Disk System

A disk (`.fds`: its sides, with fwNES's 16-byte header or without) goes
in the Disk System's RAM adapter, which ride-nes puts in the cartridge slot;
the window's title says "(FDS)". The adapter needs its BIOS, which is
Nintendo's and not shipped: put your dump in `config/ride-nes/roms/` beside
ride-nes (any name; ride-nes knows MAME's three dumps, RP2C33-01, RP2C33A-01A
and the Twin Famicom's RP2C33A-02, by their contents), or say where it is
with `--rom-dir DIR`.

The disk starts with side 1A in. When a game asks for another side, take
it from the **Disk** menu (Disk 1 Side A to Disk 2 Side B, or Switch
side): ride-nes takes the disk out and puts the side in a moment later, as
the game expects. Eject leaves the drive empty.

What a game writes on its disk is kept in `config/ride-nes/saves/` (a file
named after the disk, `game.fds`, its sides as a `.fds` without header):
the next time the disk is opened, its sides are read from there.

## The window

The window shows the whole picture, 256 × 240 pixels.

| Your keyboard | NES |
|---------------|---------|
| Arrow keys | Pad 1's directions |
| X; Z | Pad 1's A and B |
| Right Shift; Enter | Pad 1's Select and Start |
| The keypad's 8, 2, 4, 6 | Pad 2's directions |
| The keypad's .; 0 | Pad 2's A and B |
| The keypad's +; Enter | Pad 2's Select and Start |
| M | Famicom microphone (held: blowing into it) |

**Right Ctrl** opens the menus (Esc gives the keyboard back).
**Ctrl+Alt+G** captures the keyboard; Ctrl+Alt+G again or Right Ctrl
releases it.

| Menu | Items |
|------|-------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset; Model |
| Cartridge | Insert..., Eject |
| Disk | Disk 1 Side A to Disk 2 Side B, Switch side, Eject |
| Options | Sound, Full speed |
| View | Style (retro or modern), Theme, Zoom, Font, Font Size and Monitor... (where the GPU draws the window; a dialog that stays open, each change seen at once: the type, Default (the machine's own screen), CRT, LCD (TFT), LCD (STN: its slow pixels' trail), Pixel perfect (each pixel sharp, no shader) or Custom; the color, any type's: color, or a monochrome tube, white, green or amber; with Custom, the persistence (how much of the picture before stays) and the shader: Sharp, Smooth with its sharpness, CRT with its scan lines, beam width, phosphor mask with its strength and size, curvature, glow and brightness, or LCD with its pixel grid and brightness, Default putting them back) |

Each change of the cartridge and of the model switches the machine on
again.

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
| `--rom-dir DIR` | Where the Disk System's BIOS is (default config/ride-nes/roms) |
| `--mute`, `--unlimited` | No sound; full speed |
| `--style retro\|modern` | The window's style |
| `--headless`, `--seconds N`, `--timeout N` | Without a window |
| `--screenshot FILE`, `--screenshot-at SECONDS` | Save the picture and end |
| `--debug-port N`, `--debug-token TEXT`, `--entry ADDR`, `--screen` | Used by RIDE51 to debug |
| `--version` | The version |
| `--describe` | The settings, as JSON (for the IDE) |

Exit status: 0; 124 when `--timeout` ends a headless run; 125 when ride-nes
cannot run (the reason is printed).

## Debugging

ride-nes is debugged through a debugging port: while a debugger drives the
machine, what would switch it on again or make it anew (Open, the
cartridge's commands, Model) and Reset and Pause are the debugger's. The
debugger shows the 6502's registers and, besides them, the PPU's
(PPUCTRL, PPUMASK, PPUSTATUS, OAMADDR, its address V and latch T, its
fine X and write toggle W), the banks the mapper shows (PRG0-3 at
8000h-FFFFh, CHR0-7 in the PPU's pattern tables) and where the machine
is (CYCLE, FRAME, LINE, DOT); its memory views reach the RAM, the PRG
ROM and the CHR, the cartridge's RAM, the PPU's memory, OAM and the
registers at 4000h-4017h as last written (the APU's can only be
written). Breakpoints stop on execution, on reads and writes of memory
(not on the reads of an instruction's own bytes) and on interrupts by
their vectors (FFFAh the NMI, FFFEh an IRQ or a BRK).

## Limits

- Only the mappers above. An iNES file cannot say that its MMC3 is
  an MMC6 or the first MMC3 (the MMC3A); it runs as the later MMC3.
- Only the standard pads and the Famicom's microphone: no Zapper, Four
  Score or keyboards.
- Famicom Disk System: the CRCs on the disk are not checked, and a
  disk is never write-protected.
- The Namco 163's channels sound mixed: with 8 of them the whine of the
  real chip is not heard.
- The MMC5's vertical split (only Uchuu Keibitai SDF uses it) and the
  reading mode of its sound's DAC are not made.
- The Sunsoft 5B's sound is clean: the distortion of its amplifier at
  high levels is not there.
- The sound of a cartridge's own chips (the Disk System's) is heard on
  every model, the NES's too (whose cartridge slot has no such pins).
