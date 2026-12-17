# emu/sm83 — the SM83 CPU core

Part of `emuchips` (the chips machines share, 15 §6; D-011, D-050: linked into the emulators and the tests). C99 (D-017). Prefix (D-030): `sm83_` / `Sm83` / `SM83_`.

An interpreter of the Sharp SM83, the Game Boy's CPU (23 §2.1, D-147).

| File | Contents |
|------|----------|
| `sm83.h/.c` | The CPU: registers, the bus (4 KB pages, handlers), the interrupt controller (IE, IF, IME), HALT, STOP, marks, the run loop and every opcode |
| `sm83_watch.h/.c` | What a debugger watches (emu_watch.h) on an SM83 machine: its pages, the fetches that are not data, interrupts by their vectors |

Design notes:
- Every machine cycle is a read, a write or an internal cycle at its own
  time of `t`, in the chip's order (Gekkio's "Game Boy: Complete
  Technical Reference"). The opcode the chip fetches during an
  instruction's last cycle is counted as the next instruction's first:
  the same time on the bus. SingleStepTests' vectors check every cycle
  of every opcode (test_sm83, suite `sm83_vectors`).
- A machine cycle is `unit` units of `t`: 4 on the Game Boy (`t` counts
  dots), 2 in the Color's double speed.
- Memory is 16 pages of 4 KB with a read side and a write side: a host
  pointer, or NULL for the machine's handler (I/O, VRAM and OAM while
  locked, the MBC's registers).
- The interrupt controller is the CPU's. Sources raise their IF bit at a
  time given ahead (`sm83_raise_at`), so the run looks at nothing per
  cycle; IF's and IE's registers are the machine's handlers calling
  `sm83_if`, `sm83_set_if`, `sm83_set_ie`. The dispatch takes IE as it is
  after the push's high byte and IF after its low byte (SameBoy's order):
  none left cancels it to 0000h.
- HALT skips time to the next interrupt's time by whole machine cycles
  (the cycle that time ends in), then the dispatch or the next
  instruction: mooneye's halt_ime1_timing2-GS and di_timing-GS check the
  wake against the running CPU's sampling. With
  IME clear and an interrupt pending it does not halt and the next fetch
  leaves PC (the HALT bug); a dispatch then pushes the HALT's address, so
  EI before HALT returns to the HALT.
- STOP is the machine's (`Sm83Bus.stop`): the Color's speed switch, DIV's
  reset, the low-power mode (`sm83_set_stopped`, ended by the machine).
- Marks (a 64 Kbit map) call the machine before an instruction at a
  marked address: one test per instruction while any exists, nothing
  when none does.

Pending:
- STOP's second byte is left to the machine: the core runs it as one
  byte, as the chip does in the cases the Game Boy uses (the speed
  switch's skip is the machine's, step 6).
- The IDU's addresses on the bus during internal cycles (the DMG's OAM
  corruption) are not given to the machine yet (the PPU's step).
