# ride-gb manual

This manual describes ride-gb 0.1.0, the Game Boy emulator:
the Game Boy, the Game Boy Pocket and the Game Boy Color,
cartridges with their saves and clocks, the picture, the sound, the pad,
the user's boot ROMs, the debugger.

## Starting ride-gb

```
ride-gb [options] [FILE]
```

Without a file, ride-gb opens its window with a Game Boy switched on and
nothing in it. With a file (a cartridge, `.gb` or `.gbc`, or a ZIP archive holding
one) the machine starts it.

```
ride-gb game.gb                     the cartridge, on a Game Boy
ride-gb --machine mgb game.zip      a Game Boy Pocket, from a ZIP archive
ride-gb --machine cgb game.gbc      a Game Boy Color
```

`ride-gb --version` prints its version; `ride-gb --describe` its settings
as JSON (what the IDE reads to offer them).

## Machines

| Model | `--machine` | What it is |
|-------|-------------|------------|
| Game Boy | `dmg` (default) | The first Game Boy, its green screen |
| Game Boy Pocket | `mgb` | The Pocket, its grey screen |
| Game Boy Color | `cgb` | The Color: its own cartridges in color, the others as its DMG mode colors them |

The Color plays the monochrome cartridges as the console does: their
shades in colors its boot ROM chooses. Cartridges for the Color only
show their own message on the other models.

Without a boot ROM the machine starts the cartridge at once, in the
state Nintendo's boot ROM leaves. With one (Nintendo's, not included:
put your dump, whatever its name, in `config/ride-gb/roms/` beside
ride-gb, or give `--rom-dir DIR`) the Nintendo logo shows first, as on
the console.

## Cartridges

The window's title says the cartridge's file, the title in its header
and its controller (ROM, MBC1, MBC2, MBC3, MBC5). A game with
battery-backed RAM keeps it in `config/ride-gb/saves/` beside ride-gb,
named as the ROM's file with `.sav`: read when the cartridge goes in,
written when it comes out and when ride-gb ends. The MBC3's clock is kept
after the RAM, in the format other emulators use (BGB, VBA-M), and goes
on while ride-gb is closed.

## The pad

Options ▸ Input... maps the host's keys and gamepads to the pad's
buttons; by default:

| Pad | Keys | Gamepad 1 |
|-----|------|-----------|
| Up, Down, Left, Right | arrows | D-pad, left stick |
| A, B | X, Z | A, X |
| Select, Start | Backspace, Return | Back, Start |

The mappings are kept in `config/ride-gb/input.json`.

## Menus

| Menu | Commands |
|------|----------|
| File | Open..., Exit |
| Machine | Capture keyboard, Pause, Reset, Model |
| Cartridge | Insert..., Eject |
| Options | Sound, Full speed, Input... |
| View | Style, Theme, Zoom, Font, Font Size and Monitor... (as [ride-zx's](../ride-zx/README.md); Default: an LCD) |

Machine ▸ Reset switches the Game Boy off and on (it has no reset
button); the cartridge's battery RAM stays.

## Headless

`--headless` runs without a window for `--seconds N` (10 by default) and
prints what is in; `--screenshot FILE` saves the picture as a PNG
(`--screenshot-at SECONDS` says when).

## Debugging

ride-gb is debugged through a debugging port (`--debug-port N`,
`--debug-token TEXT`, `--entry ADDR`, `--screen`: used by RIDE51): with
`--entry`, the cartridge starts as when opened, and the debugger takes it
at that address once the boot ROM is gone. The debugger shows the SM83's
registers (AF, BC, DE, HL, SP, PC, IME) and, besides them, the PPU's line
and dot (LIN, DOT), the banks (ROMB, RAMB, VBK, SVBK) and where the
machine is (CYCLE in dots, FRAME); its memory views reach the cartridge's
ROM and RAM, VRAM, the work RAM (the Color's banks too), OAM, high RAM and
the boot ROM. Writing to the ROM's addresses patches the ROM. Breakpoints
stop on execution, on reads and writes of memory (by address, or by the
work RAM's byte, wherever its bank is) and on interrupts by their vectors
(40h VBlank, 48h STAT, 50h the timer, 58h serial, 60h the pad).

## Limitations

- The Color without its boot ROM colors every monochrome cartridge with
  the boot's palettes for unknown titles; with the boot ROM, Nintendo's
  own games get the palettes it chooses for them.
- The Super Game Boy is not emulated.
- No link cable: the serial port sends to nothing and receives FFh.
