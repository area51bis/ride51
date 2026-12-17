# emu/m6502 — the 6502 family's CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011, D-050: linked into the emulators and the tests). C99 (D-017). Prefix (D-030): `m6502_` / `M6502` / `M6502_`.

An interpreter of the NMOS 6502 (18 §6, D-109): the NES's 2A03 now, the
C64's and the Atari's later, each a variant as data (`M6502Variant`).

| File | Contents |
|------|----------|
| `m6502.h/.c` | The CPU: registers, the bus (2 KB pages, handlers), interrupt lines with times, RDY, marks, the run loop and every opcode |
| `m6502_watch.h/.c` | The common watches (emu_watch) over the 6502's pages, stopping it; data accesses told from the instruction's own bytes; interrupts by their vectors' addresses |

Design notes:
- Every cycle is a bus access at its own cycle of `t`, as on the chip:
  the dummy reads (an indexed address before its page is fixed, the
  stack before a pull, the byte after an implied opcode, a taken
  branch's next opcode) and read-modify-write's double write. The
  machines' registers act on each of them (the NES's PPUDATA, its pads).
  SingleStepTests' vectors check every access of every opcode
  (test_m6502, suite `m6502_vectors`: 2.56 million states).
- Memory is 32 pages of 2 KB with a read side and a write side: a host
  pointer, or NULL for the machine's handler. A plain access costs a
  pointer and a mask; registers and a mapper's writes call the machine.
- Interrupts are lines with times: an NMI edge's cycle, each IRQ
  source's (8). The CPU polls them at an instruction's next-to-last
  cycle, a taken branch that stays in its page one cycle earlier, CLI,
  SEI and PLP with I as it was; an NMI by a BRK's or IRQ's fourth cycle
  takes its sequence over; on the 6502C one that comes as P is pushed is
  lost (`blocks_nmi`: Altirra's, Acid800's Blocked NMIs; the NES's 2A03
  takes it after BRK, as blargg's cpu_interrupts checks); after a
  sequence one instruction runs. The
  machine sets a line when it knows its time, even ahead: no work per
  cycle.
- RDY is `halt_at`: the first read cycle at or after it calls the
  machine (the NES's DMAs), which adds the halted cycles. The 6502C
  (`m6502_sally`, the Atari's HALT) calls it on write cycles too, with
  `halt_write` set, so the machine lets RDY alone (WSYNC) pass them.
- An NMI given ahead can be taken back before it is taken
  (`m6502_cancel_nmi`: ANTIC's NMIEN cleared in time).
- Undocumented opcodes: all of them; ANE's constant is EEh, as
  SingleStepTests measured; LXA's is the variant's (EEh the NMOS 6502's,
  as SingleStepTests measured; FFh the 2A03's, as blargg's instr_test
  checks on an NES); SHA, SHX, SHY and TAS AND their value
  with the base's high byte plus one, which becomes the address's high
  byte when the index crosses a page; JAM reads FFFFh, FFFEh, FFFEh, then
  FFFFh until a reset.
- Decimal mode (variants with it): the NMOS chip's results and flags
  (Bruce Clark's appendix; ARR's from "No More Secrets").
- Marks (a 64 Kbit map) call the machine before an instruction at a
  marked address: breakpoints and traps cost one test per instruction
  while any exists, nothing when none does.

Limitations:
- The NMOS 6502 only: the 65816 is `emu/w65816` (D-138), the 65C02
  another core when it comes.
- The unstable opcodes' values are one chip's for each variant: other
  chips' constants differ (ANE, LXA), and SHA/SHX/SHY/TAS drop the "+1" when RDY halts
  them in their last cycles, which is not made.
