# emu/sms — the Master System and the Game Gear

Library `smscore` (D-011, D-099). C99 (D-017). Prefix (D-030): `sms_` / `Sms` / `SMS_`.

The Master System (17): the Z80, the VDP (emu/tms9918's Sega chips), the
SN76489 (emu/sn76489), the RAM, the memory control, the cartridge and the
card with their mappers, the controller ports; the Game Gear's models
(17 §9, D-115); the SG-1000's and SC-3000's (D-122) and the ColecoVision's
(D-127: its bus, the VDP's NMI, the MegaCart, the Super Game Module).

| File | Contents |
|------|----------|
| `sms_model.h/.c` | Models as data: the VDP (315-5124, 315-5246, 315-5378; NTSC, PAL) and its clock, the region, the card slot, the reset button, its BIOSes' SHA-1s (MAME's sms.cpp); the Game Gear's ports, its one pad, its BIOS's window over the cartridge, its LCD; the Game Gear of a region |
| `sms_cart.h/.c` | Cartridges and cards: the ROM in 16 KB banks (a copier's header skipped), the mappers as rows of a table (none, Sega, Codemasters, Korean: registers, start-up banks, the fixed first kilobyte, the RAM's control, where and how much), the cartridge's RAM (16 KB windows, or Codemasters' 8 KB at A000h: a slot split in halves), the guess, the header |
| `sms_machine.h/.c` | The machine: the memory map (pages straight at the banks, hooked only where a register is, page 3 the RAM's halves), the memory control (the BIOS, the cartridge, the card: every medium's mapper seeing the writes), the ports' table by A7, A6, A0 (the Game Gear's 00h-06h a ninth row: Start, the region, EXT and serial kept, the stereo), the controllers and the I/O control (TH going high latching the H counter), pause (the Game Gear's Start), the BIOS over the cartridge's first kilobyte, the screen's part of the picture, the start without a BIOS, the run; breakpoints and watches (a page hooked only while it holds watched memory) |
| `sms_debug.h/.c` | The debug target (D-050) on z80debug: the memory control, the I/O control, the VDP's status and the banks after the Z80's registers; memory, ports, the RAM, VRAM, CRAM, the VDP's and the PSG's registers, the cartridge's RAM |

Design notes:
- No wait states: pages 0-2 are plain pointers into the medium's banks;
  the Sega mapper's fixed first kilobyte is a page built when slot 0's
  bank changes (rarely: games keep bank 0 there).
- A slot split in halves (Codemasters' RAM at A000h) is hooked: each
  access maps its half.
- The VDP is lazy: brought up to the CPU at its ports and each run's end;
  a run stops where /INT may rise (F, or each line while the line
  interrupt is on).

Limitations:
- The state the machine starts in without a BIOS (SP, IM, the memory
  control) is the BIOS's as SMS Power describes it, not yet checked
  against a real machine (17 §8). With one, the memory control's power-on
  value (E3h: the BIOS, RAM and I/O) boots the ten dumps MAME lists
  (test_sms sms_machine real_bioses).
- A Japanese machine's TH pins read 0 as outputs (SMS Power's region
  detection); not checked on one.
- The Light Phaser's eye is approximated: lit on the lines within 3 of
  its aim, from its column to the line's end, where the aimed pixel's
  levels sum 6 or more.
- The Sega mapper's bank shift (FFFCh bits 0-1, used by no known game)
  and its RAM at C000h (bit 4) are not made.
