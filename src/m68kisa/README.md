# m68kisa — the 68000's instruction set as data

A library of its own (21 §10 step 7, D-149): the debuggers of the 68000
machines (the Mega Drive; later the Atari ST and the Amiga 500) share it,
and later the IDE, so there is one description of the 68000, as
`w65816isa` is the 65816's. C99 (D-017). Prefix (D-030): `m68kisa_` /
`M68kIsa` / `M68KISA_`.

| File | Contents |
|------|----------|
| `m68kisa.h` | The public API: instructions as data (operation, condition, size, operands, length, flow, a fixed target, its form), decode, text, cycles, the forms and the exceptions' cycles for the help |
| `m68kisa.c` | Every operation (name, flow) and every encoding (a table of masks, the effective addresses allowed, the operands); decoding; the cycles and flags (a table by operation and operands, each with how it counts); the text in Motorola's syntax as GNU as takes it |

Design notes:
- The encodings' table is the one place where they are written, in the
  order the core's decode table has them (the first that matches).
- The core checks the data (test_m68k, suite `m68k_isa`): each of the
  65536 opcodes is an instruction exactly when the core runs one, its
  length and its fixed target are where the core's PC goes; its cycles
  are the core's, and the flags it keeps, clears or sets are as its form
  says (with CCR 0 and 1Fh). The core's cycles are a real 68000's, so
  where they differ from Motorola's tables (ADDQ and SUBQ to An: 8 for
  .w, 6 for .l) these are too.

Limitations:
- Exceptions' cycles are not given (TRAP's and ILLEGAL's aside).
- No encoder: there is no 68000 backend in Z51 (D-108).
