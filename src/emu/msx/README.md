# emu/msx — the MSX1 and MSX2

Library `msxcore` (D-011, D-098, D-100). C99 (D-017). Prefix (D-030): `msx_` / `Msx` / `MSX_`.

The MSX1 and MSX2 (16): the Z80 with the M1 wait state, the slots and
secondary slots, cartridges with their mappers, the VDP (emu/tms9918:
the TMS9918 family, the V9938), the PPI (emu/ppi), the AY (emu/ay), the
keyboard, the key click, the tape (emu/tape), the disk (emu/disk's
WD1793); the MSX2's memory mapper and clock (emu/rp5c01).

| File | Contents |
|------|----------|
| `msx_model.h/.c` | Models as data: what each slot and secondary slot holds (ROM files, the user's with their SHA-1 or a part of a whole dump, RAM, the mapper's, cartridge slots, a disk interface built in), the VDP, the clock, the S-3527's port mirrors; C-BIOS's MSX1s and MSX2s, the Philips VG 8020 and the other keyboards' MSX1s, the Philips NMS 8245 |
| `msx_slot.h/.c` | What a slot holds as the CPU sees it: 8 KB halves read and written, the device's accesses |
| `msx_cart.h/.c` | Cartridges: plain ROMs placed by size and header; ASCII8, ASCII16, Konami, ASCII16-X and Konami SCC (its registers to emu/scc) as rows of a table; the mapper's guess |
| `msx_cas.h/.c` | CAS files (fileformat/msx's marks and file types) as TZX 4Bh blocks (1200 baud, the header tones); the files a tape holds (BASIC, text, binary) |
| `msx_tape_rec.h/.c` | What the MSX saves to tape: the output's half cycles decoded (KCS, 1200 or 2400 baud) or TAPOUT's bytes, as CAS blocks after the tape's |
| `msx_debug.h/.c` | The debug target (D-050) on z80debug: SLOT and the VDP's status after the Z80's registers; memory, ports, the RAM by its own addresses (memory and RAM breakpoints), VRAM, the VDP's and the AY's registers |
| `msx_disk.h/.c` | The Philips disk interface (the WD2793 at the end of page 1, and 2 on the NMS 8245, with its ROM, side and drive registers, READY from the drive; the NMS 1200's two drives, the NMS 8245's one), raw images (320 to 720 KB) and CPC DSKs, blank disks as MSX-DOS formats them |
| `msx_text.h/.c` | The screen's text (text and graphics 1 modes), for headless runs and tests |
| `msx_keys.h/.c` | The 88 keys of the international matrix, their names, the characters they type |
| `msx_machine.h/.c` | The machine: the memory map looked up per access, the secondary slot register, the ports' table, the interrupt, the run; the tape deck (motor, signal, fast load's TAPION, TAPIN, TAPOON, TAPOUT and TAPOOF as a table, saving, a binary file started at once) |

Design notes:
- Every page is hooked: the access callback adds the M1 wait and puts
  the 8 KB half's memory where the Z80 core reads and writes it, so a
  mapper's 8 KB banks and a device's registers in memory need nothing
  more (a device's byte is put in a scratch page for that access).
- The VDP is lazy: brought up to the CPU at its ports and each run's end;
  a run stops when its F flag rises.

Limitations:
- The real machines (their ROMs the user's): the Philips VG 8020 and
  the other keyboards' MSX1s, the Philips NMS 8245; C-BIOS has no
  MSX-BASIC, so on it a tape's binary file runs only started at once.
  The other keyboards' boot time (when --input and --auto-load act) is
  the VG 8020's, measured on its ROM.
- Saving goes only on a CAS tape or a blank one (not a TSX or TZX), and
  always after the tape's last block, wherever the tape is.
- The disk interfaces are Philips's: the NMS 1200 (its ROM the user's) in
  slot 2, which needs MSX-BASIC (a real machine's ROM), and the NMS
  8245's own.
- The RAM is 0 at power on (openMSX fills the NMS 8245's with its
  pattern).
- No SCC+ or FM-PAC, no printer; ASCII16-X's flash
  is not written (a game's saves there are lost).
- Joysticks: ride-msx maps keys to joystick 1 only (--joystick).
