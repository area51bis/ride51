# ride-md manual

This manual describes ride-md 0.1.0, the Mega Drive emulator: the
picture (modes 5 and 4), the sound (the YM2612 and the PSG), the pads,
the TMSS; RIDE51 builds its programs (68000 assembly and C, SGDK) and
debugs them in it, the 68000 and the Z80.

## Starting ride-md

```
ride-md [options] [FILE]
```

Without a file, ride-md opens its window with a Genesis switched on and
nothing in it. With a file (a cartridge: `.md`, `.bin`, `.gen` or a
Super Magic Drive's `.smd`, with or without a copier's 512-byte header;
or a ZIP archive holding one) the machine starts it.

```
ride-md game.md                     the cartridge, on a Genesis (NTSC)
ride-md --machine pal game.zip      a PAL Mega Drive, from a ZIP archive
```

`ride-md --version` prints its version; `ride-md --describe` its settings
as JSON (what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| Genesis (NTSC) | `genesis` (default) | The American Genesis, 60 Hz |
| Mega Drive (PAL) | `pal` | The European Mega Drive, 50 Hz |
| Mega Drive (Japan) | `japan` | The Japanese Mega Drive, 60 Hz |

The cartridge's header says which regions the game is for; when the
model's is not one of them, the window's title says so ("for Japan").

Machine ▸ TMSS (or `--tmss`) gives any model the TMSS of the later
consoles: a cartridge must write "SEGA" to it before it uses the VDP, or
the console locks up, as the real one does with games older than 1990.
With the TMSS's ROM (Sega's, not included: put your dump, whatever its
name, in `config/ride-md/roms/` beside ride-md, or give `--rom-dir DIR`)
Sega's screen shows first ("Produced by or under license from Sega
Enterprises Ltd."); without it the cartridge starts at once.

## Cartridges

The window's title says the cartridge's file and the name in its header.
A game with battery-backed SRAM or a serial EEPROM (as its header says,
or known by its serial: the EEPROM games of Sega, EA, Acclaim and
Codemasters, a few whose header leaves the SRAM out) keeps it in
`config/ride-md/saves/` beside ride-md, named as the ROM's file with
`.srm`: read when the cartridge goes in, written when it comes out and
when ride-md ends. Games larger than 4 MB use Sega's mapper.

## Pads

Each control port holds a 3-button pad (the default), a 6-button pad or
nothing: Machine ▸ Port 1 and Port 2, or `--pad1` and `--pad2` (`three`,
`six`, `none`). Options ▸ Input... maps the host's keys and gamepads to
each pad's buttons; by default:

| Pad 1 | Keys | Gamepad 1 |
|-------|------|-----------|
| Up, Down, Left, Right | arrows | D-pad, left stick |
| A, B, C | A, S, D | A, B, RB |
| X, Y, Z | Q, W, E | X, Y, LB |
| Start, Mode | Return, F | Start, Back |

Pad 2 is on gamepad 2 (the same buttons) and has no keys until mapped.
Pads 3 and 4, on gamepads 3 and 4, are the J-Cart's: Codemasters'
cartridges with two more pad ports (Micro Machines 2, Military and '96,
Pete Sampras Tennis, Super Skidmarks); they answer while one is in.
The mappings are kept in `config/ride-md/input.json`.

## Menus

| Menu | Commands |
|------|----------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset, Model, TMSS, Port 1, Port 2 |
| Cartridge | Insert..., Eject |
| Options | Sound, Full speed, Input... |
| View | Style, Theme, Shader... |

## Headless

`--headless` runs without a window for `--seconds N` (10 by default) and
prints what is in; `--screenshot FILE` saves the picture as a PNG
(`--screenshot-at SECONDS` says when).

## Debugging

ride-md is debugged through a debugging port (`--debug-port N`,
`--debug-token TEXT`, `--entry ADDR`, `--screen`: used by RIDE51): while
a debugger drives the machine, what would switch it on again or make it
anew (Open, the cartridge's commands, Model) and Reset and Pause are the
debugger's. The debugger shows the 68000's registers (D0-D7, A0-A7, USP,
SSP, PC, SR with its flags) and, besides them, the VDP's MODE1-MODE4 and
where the machine is (CYCLE, FRAME, LINE); its memory views reach what
the 68000 sees (24 bits), the work RAM, the ROM and the SRAM by their
offsets, VRAM, CRAM, VSRAM and the Z80's RAM. Breakpoints stop on
execution, on reads and writes of memory (not on the program's own
reads; the work RAM's bytes in each of its mirrors) and on exceptions by
their vector numbers (30 VINT, 28 HINT, 32-47 TRAP #0-#15).

The Z80 is debugged too: the CPU panel's view chooses the 68000 or the
Z80 (its registers and flags), and the memory views have the space `z80`,
what the Z80 sees. Breakpoints in the Z80's code stop the machine there,
and the steps then step the Z80; a step of the Z80 while it is held in
reset or without its bus ends when it runs again. Breakpoints on the
Z80's reads and writes (its space's addresses) and its interrupts stop
the machine after the instruction, the Z80 selected.

## Limitations

