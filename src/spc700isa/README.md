# spc700isa — the SPC700's instruction set as data

A library of its own (D-141): Z51's assembler (`CPU SPC700`) uses it, and
later the SNES's debugger, so there is one description of the SPC700, as
`w65816isa` is the 65816's. C99 (D-017). Prefix (D-030): `spc700isa_` /
`Spc700Isa` / `SPC700ISA_`.

| File | Contents |
|------|----------|
| `spc700isa.h` | The public API: instructions as data, decode, encode, text |
| `spc700isa.c` | Every operation (name, flow) and every opcode (operation, operands, cycles); decoding, encoding, the text in Sony's syntax |

Design notes:
- The opcode table is the one place where encodings are written: the
  encoder looks the operation and its operands' kinds up in it.
- The executor checks the data (test_spc700, suite `spc700_isa`): every
  opcode's length, fixed target and cycles.

Limitations:
- No flags or effects on registers yet.
