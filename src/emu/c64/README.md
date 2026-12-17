# emu/c64 — the Commodore 64

Library `c64core`. C99 (D-017). Prefix (D-030): `c64_` / `C64` / `C64_`. Design: [19-emulator-c64.md](../../../docs/19-emulator-c64.md) (D-137).

| File | Contents |
|------|----------|
| `c64_model.h/.c` | The models as data (PAL, NTSC, C64C), the firmware's dumps |
| `c64_machine.h/.c` | The PLA's map, the 6510's port, the keyboard and joysticks on CIA 1, the run, reset and power |
| `c64_vic.h/.c` | The VIC-II by the cycle |
| `c64_color.h/.c` | The VIC-II's palette |
| `c64_prg.h/.c` | PRG files put in memory, keys typed into the KERNAL's buffer |
| `c64_tape.h/.c` | Fast load and save: the KERNAL's tape blocks read and written at once |
| `c64_t64.h/.c` | T64 archives' first file as a PRG |
| `c64_drive.h/.c` | A true 1541 (its 6502, two VIAs, the serial bus, the head and stepper, GCR read and written by the bit) |
| `c64_disk.h/.c` | D64 images as GCR tracks and back, error bytes as faults, the DOS's file lookup |
| `c64_disk_load.h/.c` | Fast load from a disk: LOAD's file put in memory at once |
| `c64_cart.h/.c` | Cartridges: CRT files read and made again, the banks, flash (AM29F040) |
| `c64_cart_internal.h` | What the kinds share: the modes, the banks' helpers |
| `c64_cart_types.c` | The games' and banked kinds, a row each (Normal, Simons' BASIC, Ocean, Fun Play, Super Games, Epyx FastLoad, Westermann, Rex, C64 Game System, Warp Speed, Dinamic, Zaxxon, Magic Desk, Comal-80, Structured BASIC, Ross, EasyFlash, MACH 5) |
| `c64_debug.h/.c` | The debug target (D-050): registers, spaces and their translations, on m6502debug |
| `c64_cart_freezers.c` | The freezers and utilities (Action Replay 3, 4, 4.2-6, Atomic Power, Retro Replay, Final Cartridge I and III, KCS, Super Snapshot V5) |

Pending (19 §11): the IDE's platform; the light pen's latches; the CRT's rarer cartridge kinds.

Limitations (19 §10):
- The CPU's halted read cycles before the VIC-II takes the bus read once.
