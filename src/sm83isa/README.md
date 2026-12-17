# sm83isa — the SM83's instruction set as data

A library of its own (23 §2, D-147): the Game Boy's debugger, the IDE's
help and later Z51's SM83 backend share it, so there is one description
of the SM83, as `z80isa` is the Z80's. C99 (D-017). Prefix (D-030):
`sm83isa_` / `Sm83Isa` / `SM83ISA_`.

| File | Contents |
|------|----------|
| `sm83isa.h` | The public API: instructions as data, decode, text, encode, effects |
| `sm83isa_internal.h`, `sm83isa_ops.c` | Every operation (name, flow, its operands' roles, effects) |
| `sm83isa_decode.c` | Bytes to instructions: the forms outside 40h-BFh as a table, LD r,r', the ALU and CB by their bit fields; machine cycles |
| `sm83isa_text.c` | Names; an instruction's text in RGBDS's syntax |
| `sm83isa_encode.c` | Instructions to bytes: the decoder inverted once |
| `sm83isa_effects.c` | Registers, flags, IME and memory read and written |

Design notes:
- The forms are the one place where encodings are written: the encoder
  decodes every opcode once when it is created.
- The executor checks the data (test_sm83, suite `sm83_isa`): length,
  cycles (a condition met or not) and flow of every opcode, and effects
  by running each opcode from random states: what changed must be
  declared written, and changing what is not declared read must not
  change the result. test_sm83isa checks the text and that every opcode
  encodes back to its bytes.
- STOP is one byte, as emu/sm83 runs it (RGBDS writes `stop` as 10h 00h:
  the 00h then shows as the `nop` it is).

Limitations:
- Effects are per instruction, not per path: a conditional jump counts
  as reading its flag whether it is taken or not.
