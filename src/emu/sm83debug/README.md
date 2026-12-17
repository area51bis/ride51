# emu/sm83debug — an SM83 machine's debug target, the SM83's part

Library `sm83debug`. C99 (D-017). Prefix (D-030): `sm83_debug_` / `Sm83Debug` / `SM83_DEBUG_`.

On `cpudebug` (the part every CPU shares), as `z80debug` is for the Z80 (23 §2).

| File | Contents |
|------|----------|
| `sm83_debug.h/.c` | The SM83's registers (AF, BC, DE, HL, SP, PC, IME), their halves and F's flags, the PC, SP, HL, DE and BC pointers, disassembly by `sm83isa`, the goals' SM83 part (CALL and RST stepped over, RET and RETI returns, HALT and STOP waited out), interrupt breakpoints by their vectors' addresses |
