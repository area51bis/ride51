# m6502isa — the 6502's instruction set as data

A library of its own (18 §2, D-109): the 6502 machines' debuggers, the IDE
and later Z51's 6502 backend share it, so there is one description of the
6502, as `z80isa` is the Z80's. C99 (D-017). Prefix (D-030): `m6502isa_` /
`M6502Isa` / `M6502ISA_`.

| File | Contents |
|------|----------|
| `m6502isa.h` | The public API: instructions as data, decode, text, encode, effects |
| `m6502isa_internal.h`, `m6502isa_ops.c` | Every operation (name, flow, effects) and every opcode (operation, mode, cycles) |
| `m6502isa_decode.c` | Bytes to instructions; the addressing modes' operands |
| `m6502isa_text.c` | Names of operations; an instruction's text in ca65's syntax |
| `m6502isa_encode.c` | Instructions to bytes: the decoder's table inverted once |
| `m6502isa_effects.c` | Registers, flags and memory read and written |

Design notes:
- The opcode table is the one place where encodings are written; its
  cycles are SingleStepTests' counts. The encoder inverts it when it is
  created: the documented opcode wins, then the lowest (`nop` is EAh,
  `sbc #` E9h, `anc #` 0Bh, as ca65 encodes them).
- The executor checks the data (test_m6502, suite `m6502_isa`): length,
  cycles (with and without a page crossed or a branch taken) and flow of
  every opcode, and effects by running each opcode from random states:
  what changed must be declared written, and changing what is not
  declared read must not change the result. test_m6502isa checks that
  every opcode encodes back to its bytes and its text.

Limitations:
- The NMOS 6502 only; the 65C02 and the 65816 (D-108) will be tables of
  their own.
- Effects are per instruction, not per path: a branch counts as reading
  its flag whether it is taken or not.
