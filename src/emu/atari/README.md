# emu/atari — the Atari 8-bit computers

Library `ataricore` (D-148). C99 (D-017). Prefix (D-030): `atari_` / `Atari` / `ATARI_`.
Design: [docs/22-emulator-atari.md](../../../docs/22-emulator-atari.md).

| File | Contents |
|------|----------|
| `atari_model.h/.c` | The models as data: the 800XL, 130XE, 65XE, XEGS, 800 and 400; the firmware's good dumps; Altirra's files |
| `atari_machine.h/.c` | The machine: the 6502C, the map of 2 KB pages PORTB chooses (a table of areas), the 130XE's banks for the CPU and ANTIC, the I/O's decoding by a table, the PIA's joysticks, ANTIC's HALT and WSYNC on the CPU, the run |
| `atari_antic.h/.c` | ANTIC by the cycle: the display list, the modes 2-F, the scrolls, each line's table of DMA cycles and refreshes, WSYNC, the NMIs, VCOUNT, P/M DMA, the codes GTIA draws from |
| `atari_gtia.h/.c` | GTIA: players and missiles, the priority logic as a table, collisions, the GTIA modes, its writes queued for their color clock, triggers, CONSOL, the picture |
| `atari_color.h/.c` | The NTSC and PAL palettes |
| `atari_sio.h/.c` | The serial bus's device side: the command frame, the answers and their times, POKEY's bytes; SIO's calls done at once (fast load) |
| `atari_disk.h/.c` | A disk drive and its disk: ATR images, the 1050's commands with PERCOM as a table, its head's and disk's timing |
| `atari_cart.h/.c` | Cartridges: CAR files and raw ROMs, the kinds as a table (CAR's type, size, which accesses of D500h switch, a select and a layout function), the pages they show at 8000h-BFFFh |
| `atari_cas.h/.c` | The program recorder's tape: CAS files, played as the line's bits and bytes at their rate, recorded from POKEY's output, records read or written at once (fast load) |
| `atari_xex.h/.c` | XEX programs: their segments (the machine loads them as the OS boots) |
| `atari_debug.h/.c` | The debug target (D-050): registers, spaces and their translations, on m6502debug |

Pending (22 §12): the debug target.
