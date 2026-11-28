# z80isa — the Z80's instruction set as data

A library of its own (14 §A): the emulator's debugger (`emu/zx`), the IDE
and the Z51 assembler and compiler share it, so there is one description of
the Z80. C99 (D-017). Prefix (D-030): `z80isa_` / `Z80Isa` / `Z80ISA_`.

| File | Contents |
|------|----------|
| `z80isa.h` | The public API: instructions as data, decode, text, encode, effects |
| `z80isa_internal.h`, `z80isa_ops.c` | Every operation: its name, flow and effects besides its operands' |
| `z80isa_decode.c` | Bytes to instructions: tables of forms, the regular blocks from their bit fields, DD/FD as substitutions |
| `z80isa_text.c` | Names of operations, registers and conditions; an instruction's text |
| `z80isa_encode.c` | Instructions to bytes: the decoder inverted once, never written by hand |
| `z80isa_effects.c` | Registers, flags, memory and ports read and written |

Design notes:
- The decoder is the one place where encodings are written. The encoder
  decodes every opcode when it is created and looks forms up; the shortest
  wins (`ld hl,(nn)` is 2Ah, not EDh 6Bh), then the documented one (`neg`
  is EDh 44h, `bit 0,(ix+d)` is DDh CBh d 46h), as SjASMPlus encodes them.
- The executor checks the data (test_z80, suite `z80_isa`): lengths,
  T-states and flow of every opcode of every table, and effects by running
  each opcode from random states: what changed must be declared written,
  and changing what is not declared read must not change the result.
  test_z80isa checks that every form encodes back to its bytes.

Limitations:
- The undocumented flags of BIT n,(HL) and of SCF/CCF come from internal
  state (MEMPTR, Q) that is not a unit; they are listed as written, never
  as read from it.
- Effects are per instruction, not per path: a conditional CALL or RET
  counts as writing SP and memory.
