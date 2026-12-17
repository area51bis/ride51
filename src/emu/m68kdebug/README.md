# emu/m68kdebug — a 68000 machine's debug target, the 68000's part

Library `m68kdebug`. C99 (D-017). Prefix (D-030): `m68k_debug_` / `M68kDebug` / `M68K_DEBUG_`.

On `cpudebug` (the part every CPU shares), as `w65816debug` is for the 65816 (21 §10).

| File | Contents |
|------|----------|
| `m68k_debug.h/.c` | The 68000's registers (D0-D7, A0-A7, USP, SSP, PC, SR), SR's flags (T, S, the interrupt mask, X N Z V C), the PC and SP pointers, disassembly by `m68kisa`, the goals' 68000 part (BSR, JSR and TRAP stepped over, RTS, RTR and RTE returns, STOP waiting), exception breakpoints by their vector numbers; 24-bit code addresses |

Design notes:
- The stack's mark is the supervisor's or the user's stack (S) and A7:
  stepping over a TRAP from user mode comes back to the same stack.
- Stopped by STOP, the CPU stands past it (PC reads as the instruction
  after STOP, where the interrupt returns), as a 65816 after WAI.
