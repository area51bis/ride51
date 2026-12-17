# emu/upd7725 — NEC's µPD7725 and µPD96050

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `upd7725_` / `Upd7725` / `UPD7725_`.

An interpreter of NEC's µPD77C25 signal processors (20 §9, D-138): the
SNES cartridges' DSP-1 to DSP-4 (µPD7725) and ST010, ST011 (µPD96050),
on their boards (`emu/snes/snes_necdsp`).

| File | Contents |
|------|----------|
| `upd7725.h/.c` | The two chips as revisions (data: the pointers' widths, the memories' sizes), the program decoded once, OP, RT, JP and LD, the multiplier, DR, SR and RQM from the host, the data RAM |

Design notes:
- The instruction set as ares's uPD96050: the flags (OV1 and S1 kept
  across an overflow), the DP modifiers, SBB's and ADC's carry from the
  other accumulator's flags.
- Each 24-bit word is decoded when the program is loaded (its fields,
  its moves' registers); the registers are an array, so OP's and LD's
  plain moves are an index.
- Each ALU operation is a small function of its own (chosen when the
  word is decoded) setting only its flags; DP's and RP's changes are
  precomputed masks, applied without branches.
- The product (K x L) is computed when M or N is read: it is the
  previous instruction's, as the chip has it after each.
- A wait for the host (JRQM or JNRQM to itself while it holds) ends the
  run at once: only the host changes RQM.
- The data RAM is little-endian bytes, the board's when it keeps it (the
  ST010's battery).

Limitations:
- The serial ports and their acknowledges are not wired on the SNES's
  boards: SI reads 0, SIACK and SOACK read 0; interrupts and DMA (not
  wired either) are not modelled.
