# emu/gsu — the Super FX (GSU)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `gsu_` / `Gsu` / `GSU_`.

An interpreter of the Super FX, the SNES cartridges' RISC chip (MARIO
chip, GSU-1, GSU-2; 20 §9, D-138), on its board (`emu/snes/snes_superfx`).

| File | Contents |
|------|----------|
| `gsu.h/.c` | The sixteen registers, the prefixes (ALT1-3, WITH, FROM, TO) as SFR's bits, the instructions by opcode ranges (a table), the 512-byte cache, the ROM buffer (R14, GETB, GETC) and the RAM buffer, PLOT and RPIX with their two pixel caches, the registers from the CPU's side (3000h-32FFh) |

Design notes:
- The instructions, their flags and their times as ares's GSU and
  SuperFX: a byte from the cache 1 clock (2 at 10.7 MHz), from the ROM or
  RAM 5 (6); MULT's and FMULT's extra clocks by CFGR's MS0.
- The prefetched byte is the delay slot: a branch's or LOOP's next byte
  runs before its target.
- The cache's hit (the next byte's line filled) is inlined in the run;
  a line is filled 16 bytes at once when first run.
- The ROM buffer's byte is read when R14 or ROMBR changes, ready a byte's
  time later; a RAM store lands a byte's time later; the next access
  waits for either.
- Time counts the chip's clocks; a run without GO idles to its end.

Pending:
- Reading the ROM or the RAM while the CPU has them (SCMR's RON or RAN
  clear) does not wait for them (pending: the data is the same, the time
  earlier).
