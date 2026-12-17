# emu/sdsp — the S-DSP

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `sdsp_` / `Sdsp` / `SDSP_`.

Sony's S-DSP (20 §6, D-138): the SNES's eight voices, on the S-SMP's
board (`emu/snes/snes_apu`), reading and writing the board's 64 KB.

| File | Contents |
|------|----------|
| `sdsp.h/.c` | The registers, the voices (BRR, gaussian interpolation, ADSR and GAIN envelopes, noise, pitch modulation), echo (FIR, feedback), the sample's 32 steps |

Design notes:
- A sample is 32 steps (two of the board's clocks each), each doing the
  real chip's work of its cycle: the voices' phases at their steps, the
  directory and BRR reads, the echo's reads and writes, the registers
  latched; `sdsp_run` runs any number of steps, so the board can stop at
  any one.
- KON, KOFF, PMON, NON, EON and ENDX are bit masks, latched at their
  steps as the chip does; the rates' counter keeps each rate's remainder
  counting down, never dividing.
- The interpolation table is the chip's (512 entries).
- Each sample goes to an output callback; the board mixes it into the
  machine's sound.
