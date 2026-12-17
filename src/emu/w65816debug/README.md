# emu/w65816debug — a 65816 machine's debug target, the 65816's part

Library `w65816debug`. C99 (D-017). Prefix (D-030): `w65816_debug_` / `W65816Debug` / `W65816_DEBUG_`.

On `cpudebug` (the part every CPU shares), as `m6502debug` is for the 6502 (20 §2).

| File | Contents |
|------|----------|
| `w65816_debug.h/.c` | The 65816's registers (A, X, Y, S, D, DB, P, E, PC with its bank), P's flags and E, the PC, stack and direct page pointers, disassembly by `w65816isa` with the widths P has now, the goals' 65816 part (JSR, JSL, BRK and COP stepped over, RTS, RTL and RTI returns, WAI waiting), interrupt breakpoints by their vectors' addresses; 24-bit code addresses |

Limitations:
- An instruction is disassembled with the widths P has when the debugger
  asks: code ahead that runs with other widths (after a REP or SEP) shows
  its immediates at P's.
