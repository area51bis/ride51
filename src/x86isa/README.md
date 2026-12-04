# x86isa — the x86's instructions as data

The 386 DX's and the 486 DX's instruction set and models as data (07 §2): the
opcode map (mnemonic, operands in Intel's notation, each model's cycles, the
first model of each instruction) and the models (what the 486 adds, the
costs of protected mode). C99 (D-017). Prefix (D-030): `x86_` / `X86` /
`X86_`, the CPU core's (`emu/x86`), whose data it is.

Shared, as `z80isa` is for the Z80: the CPU core decodes, executes and
disassembles from it (`pccore`), and the IDE's help shows each instruction's
forms and cycles from it (D-090), so they never disagree. Depends on `core`
only.

| File | Contents |
|------|----------|
| `x86_opmap.h/.c` | The opcode map: one-byte and 0F opcodes, the groups |
| `x86_model.h/.c` | The CPU models: what the 486 DX adds to the 386 DX, the costs of protected mode, CPUID's answers |
