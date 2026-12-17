# emu/hg51b — Hitachi's HG51B S169 (the Cx4)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `hg51b_` / `Hg51b` / `HG51B_`.

An interpreter of the Cx4, the SNES cartridges' DSP (Mega Man X2 and X3; 20 §9, D-138), on its
board (`emu/snes/snes_cx4`).

| File | Contents |
|------|----------|
| `hg51b.h/.c` | The registers (the accumulator, sixteen general, the multiplier, MAR and MDR with their delayed accesses, the data RAM's and ROM's buffers), the instructions by opcode ranges, the two-page program cache, the call stack, DMA, suspend, the interface's registers (7F40h-7FFFh) |

Design notes:
- The instructions, their flags and their times as ares's HG51B: an
  instruction 1 clock, a jump taken 3, a bus access its wait states (the
  ROM's or the RAM's).
- A page of program (256 words) is loaded into the cache page not locked
  when the program bank changes; past both pages it halts.
- Halting raises its IRQ to the CPU while IRQs are on (7F51h clear).
- Time counts the chip's clocks; halted, locked or suspended without end
  it idles to the run's end.
