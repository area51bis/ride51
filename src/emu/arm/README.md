# emu/arm — an ARM60 (ARMv3) in ARM mode

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `arm_` / `Arm` / `ARM_`.

The processor of Seta's ST018, the SNES cartridges' coprocessor (20 §9, D-138), on its
board (`emu/snes/snes_st018`).

| File | Contents |
|------|----------|
| `arm.h/.c` | The registers and each mode's banks, CPSR and the SPSRs, the instructions by bits 27-25 (a table): data processing with the barrel shifter, MRS and MSR, MUL and MLA, LDR and STR (bytes, words rotated when unaligned), LDM and STM (USR's registers, the SPSR back), SWP, B and BL, SWI, the undefined trap; the bus as eight regions of memory or the owner's functions |

Design notes:
- The instructions, their flags and their times as ares's ARM7TDMI runs
  the ST018 (in ARM mode): a bus access 1 clock, the fetch too; an
  internal cycle 1 (a shift by a register, a load's last, the
  multiplier's steps); a jump refills the pipeline with two fetches.
- R15 reads 8 bytes ahead of the instruction (12 in a shift by a register
  and a stored R15).
- ARMv4's instructions (halfword transfers, long multiplies, BX) and the
  coprocessors' are undefined: the ARM60 has none.
- The 26-bit modes, IRQ and FIQ (the ST018 wires none) are not
  emulated.
