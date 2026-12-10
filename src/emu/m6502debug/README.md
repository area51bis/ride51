# emu/m6502debug — a 6502 machine's debug target, the 6502's part

Library `m6502debug`. C99 (D-017). Prefix (D-030): `m6502_debug_` / `M6502Debug` / `M6502_DEBUG_`.

On `cpudebug` (the part every CPU shares), as `z80debug` is for the Z80 (18 §2).

| File | Contents |
|------|----------|
| `m6502_debug.h/.c` | The 6502's registers (A, X, Y, S, P, PC), P's flags, the PC and stack (0100h + S) pointers, disassembly by `m6502isa`, the goals' 6502 part (JSR and BRK stepped over, RTS and RTI returns), interrupt breakpoints by their vectors' addresses |
