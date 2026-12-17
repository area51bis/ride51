# w65816isa — the 65816's instruction set as data

A library of its own (20 §11 step 7, D-138): the SNES's debugger shares it,
and later the IDE and Z51's 65816 backend (D-129), so there is one
description of the 65816, as `m6502isa` is the 6502's. C99 (D-017). Prefix
(D-030): `w65816isa_` / `W65816Isa` / `W65816ISA_`.

| File | Contents |
|------|----------|
| `w65816isa.h` | The public API: instructions as data, decode, text |
| `w65816isa.c` | Every operation (name, flow) and every opcode (operation, addressing mode); decoding, the immediates' widths by M and X; the text in ca65's syntax |

Design notes:
- The opcode table is the one place where encodings are written.
- The executor checks the data (test_w65816, suite `w65816_isa`): every
  opcode's length and fixed target, in emulation mode and native with each
  width of M and X.

Limitations:
- No encoder or effects yet: Z51's 65816 backend will add them (D-129).
- No cycles: the executor's are checked against SingleStepTests' instead.
