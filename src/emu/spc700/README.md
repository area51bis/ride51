# emu/spc700 — the SPC700's CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `spc700_` / `Spc700` / `SPC700_`.

An interpreter of Sony's SPC700 (20 §6, D-138): the SNES's sound CPU, on
the S-SMP's board (`emu/snes/snes_apu`).

| File | Contents |
|------|----------|
| `spc700.h/.c` | The CPU: registers, every opcode with its cycles and accesses, SLEEP and STOP, the reset; plain RAM and trapped pages |

Design notes:
- Each cycle is an access or an idle cycle (nothing on the bus), as
  SingleStepTests' vectors log them (test_spc700, suite
  `spc700_vectors`: 256,000 states); a dummy read of PC is a read.
- Memory is the board's 64 KB read inline; a page whose `trap_read` or
  `trap_write` is set (SPC700_TRAP_PAGE, or only its I/O at F0h-FFh, or
  its ROM at C0h-FFh) goes through the bus, whose handlers add their
  access's length to `t`. Plain accesses add `ram_cycle`, idle cycles
  `idle_cycle`: the board's wait states.
- The decoder is the opcode map's columns (the ALU's rows, the bit
  operations, the shifts) and a switch for the rest.
- SLEEP and STOP hold until a reset (the S-SMP has no interrupts).
