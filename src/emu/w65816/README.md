# emu/w65816 — the 65816's CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011, D-050: linked into the emulators and the tests). C99 (D-017). Prefix (D-030): `w65816_` / `W65816` / `W65816_`.

An interpreter of the WDC 65816 (20 §6, D-138): the SNES's 5A22 first,
the SA-1 later (20 §9).

| File | Contents |
|------|----------|
| `w65816.h/.c` | The CPU: registers, the bus (4 KB pages with handlers and access times), interrupt lines with times, RDY, WAI and STP, the reset sequence, the run loop |
| `w65816_exec.h` | Every opcode and addressing mode, written once and compiled by `w65816.c` for each mode: emulation, and native with M and X at 8 or 16 bits |
| `w65816_watch.h/.c` | What a debugger watches (`emu_watch.h` over its 4096 pages): data accesses told from the instruction's own fetches, interrupts by their vectors |

Design notes:
- No instruction tests a width or the emulation mode: the run loop picks
  the mode's function from E, M and X before each instruction.
- A cycle is an access (VDA or VPA high) or an internal cycle (both low,
  nothing on the bus: the emulation mode's dummy write of a
  read-modify-write is one). An access lasts its page's `speed`, an
  internal cycle `io_cycles`: the SNES's master cycles, or 1 and 1.
  SingleStepTests' vectors check every access of every opcode in both
  modes (test_w65816, suite `w65816_vectors`: 5.1 million states).
- Memory is 4096 pages of 4 KB with a read side and a write side: a host
  pointer, or NULL for the machine's handler (called with `t` at the
  cycle's start; it may add to `t`).
- Interrupts are lines with times: an NMI edge's, the IRQ line's level
  (the machine joins its sources). They are polled as an instruction's
  last cycle starts, with I as it is then (CLI and SEI poll with the old
  I, RTI with the pulled one); an implied instruction's last cycle reads
  PC instead of idling when one is due. WAI waits for either line, and
  an IRQ with I set ends it without being taken.
- Marks (breakpoints) stop a run before their instruction: a page's bits
  allocated with its first mark, one test an instruction while any mark
  exists, none when none does. The interrupt sequences tell the machine
  their vector (`W65816Bus.interrupt`) for interrupt breakpoints.
- RDY is `halt_at`: the first cycle at or after it calls the machine
  with that cycle's length (the SNES's DMA, resynchronised to it), which
  adds the halted time. `cycles` counts the CPU's cycles (the SNES's
  multiplier steps one a cycle).

Limitations:
- An internal cycle's address is not modelled: no machine sees it.
- ABORT is not wired (nor on the SNES).
- The reset sequence lowers S by 3 as the 6502 does; WDC's datasheet
  leaves S's low byte undefined.

