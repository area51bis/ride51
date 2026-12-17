# emu/md — the Mega Drive

Library `mdcore` (D-011). C99 (D-017). Prefix (D-030): `md_` / `Md` / `MD_`.
Design: [21-emulator-md.md](../../../docs/21-emulator-md.md) (D-149).

| File | Contents |
|------|----------|
| `md_model.h/.c` | The models as data: Genesis (NTSC), Mega Drive (PAL), Mega Drive (Japan): master clock, lines, the version register's region and standard |
| `md_cart.h/.c` | ROM files: raw, a copier's header, a Super Magic Drive's interleaving; the header's titles, regions, checksum and SRAM (its bytes on the bus, its battery); the boards known by the game's serial: serial EEPROMs (the chip, `emu/eeprom24`, and its board's lines) and SRAM the header leaves out |
| `md_vdp.h/.c` | The VDP: its ports, VRAM, CRAM, VSRAM; the FIFO (writes landing in the access slots, the CPU held when it is full); mode 5's lines made lazily as their first pixel is due, their colors by the dot; planes, window, sprites, priority, shadow and highlight, interlace mode 2; the line's timing (H32, H40), the HV counter, HINT and VINT; DMA in the access slots |
| `md_z80.h/.c` | The Z80 (`emu/z80`) at a fifteenth of the master clock, caught up to the 68000's time; BUSREQ, BUSACK at its instruction's end, RESET; its space (RAM, the bank register and its window on the 68000's space, the VDP's ports, the YM2612 (`emu/ym2612`, reset with it)); VINT's /INT |
| `md_pad.h/.c` | The pads in ports 1 and 2: three and six buttons by TH, the six-button pad's count of TH's changes and its 1.5 ms |
| `md_debug.h/.c` | The debug target (D-050): the 68000's part (`m68kdebug`) and the Z80's (`z80debug`) as its second CPU, the VDP's mode registers, the counters; the spaces (memory, the work RAM, the ROM and the SRAM by their offsets, VRAM, CRAM, VSRAM, the Z80's RAM, what the Z80 sees), translations to and from the ROM through the mapper and the work RAM's mirrors |
| `md_machine.h/.c` | The machine: the 68000 (`emu/m68k`) on 4 KB pages, the cartridge's ROM through Sega's mapper, its SRAM switched and protected by A130F1h, a serial EEPROM on its board's lines, the work RAM mirrored; the rest of the bus as tables of handlers (by the address's top byte, A1xxxxh's by the next): the Z80's space with BUSREQ, RESET and the bank register, the I/O registers; the frame's time; breakpoints (the CPU's marks) and watches (the pages with watched memory through the bus) |

Design notes:
- Time is the master clock (53.69 MHz NTSC); the 68000's cycle 7 of it.
- Open bus is the word the 68000 prefetched last (IRC), as the data bus
  last carried it in most cases.
- The SRAM is mapped while A130F1h's bit 0 is set, or always when it is
  past the ROM's end (the games with 2 MB or less never set it).

Limitations:
- The VDP's access slots: the picture's lines' at the slot map's places,
  the other lines' spread evenly (the hardware's all but the refresh's
  five); a read waits for the FIFO but takes no slot of its own. The leftmost partial column's vertical
  scroll is a Mega Drive 2's (Genesis Plus GX's note: the Genesis 3's
  differs). The 128 KB mode: its writes as BlastEm makes them; its VRAM
  reads and its picture as in 64 KB (not documented).
- The Z80 and the 68000 meet once a 68000 instruction (not a bus
  cycle): a Z80 read of the 68000's RAM may see a write up to an
  instruction early; a window access costs the 68000 a fixed 11 cycles
  (the hardware's 9-11 vary with what the 68000 is doing). A design
  choice (the user's, 2026-12-14): an exact bus-cycle meeting would make
  each window access stop both CPUs.
- The sound: the FM chip's and the PSG's levels balanced by an estimate (no
  measurement of the console's mixer found); the output's low-pass is a
  Model 1's (3390 Hz, BlastEm's) on every model.
- Only pads in the ports: no light gun, mouse or multitap (TH's
  interrupt unused); the extension port's pins read pulled up.
- Boards the header does not describe only when their game is in the
  table (`md_cart.c`); the J-Cart's pads are three-button ones.
