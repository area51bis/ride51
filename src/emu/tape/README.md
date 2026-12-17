# emu/tape — the tape player

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `tape_` / `Tape` / `TAPE_`.

TAP and TZX files (the Amstrad CPC's CDT is a TZX), and the C64's TAP
files, played as pulses on any machine's clock (06 §1, D-052 step 2b,
D-083, 19 §9).

| File | Contents |
|------|----------|
| `tape.h/.c` | Tapes indexed and played as edges computed on demand; the standard block for a ROM's fast load; a block's bytes and the quiet blocks, for a front end that reads a tape's files; blocks described (TZX's names) and sought, for a tape browser |
| `tape_c64.h/.c` | The C64's TAP files: their header, pulses read and sought, the KERNAL's blocks read, written and indexed (named for the browser), pulses recorded |

Design notes:
- TZX durations are a 3.5 MHz Spectrum's T-states, a C64 TAP's the
  cycles of the C64 its header names; the tape keeps its own time in them
  and converts to the machine's clock by exact fractions.
- A playing tape costs nothing per T-state: the level is computed when
  a port read samples it.

Limitations: see tape.h (blocks read and skipped). When a tape starts and
stops is the machine's (the Spectrum's: emu/zx's README).
