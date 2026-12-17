# emu/sid — the SID 6581 and 8580

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `sid_` / `Sid` / `SID_`.

MOS Technology's Sound Interface Device, the Commodore 64's sound (19 §4a,
D-137): the 6581 of the first C64s and the 8580 of the C64C, by the cycle.

| File | Contents |
|------|----------|
| `sid.h/.c` | The registers, the voices (accumulators, waveforms, the noise's two-phase shift and write-back, the test bit's filling, the floating output's fade, sync and ring modulation), the envelopes, the output (a cascade of integrators and combs, then a windowed sinc to 48 kHz) |
| `sid_analog.h/.c` | The analog side: the DACs as R-2R ladders, the combined waveforms' pull-down model, the voices' levels, the filter's op-amp stages and integrators (the 6581's VCR, the 8580's DAC transistors), the C64 board's filters; each model's tables, built once (about 6 MB) |

The chips' measured values (the op-amps' curves, the transistors' sizes,
the voltages, the combined waveforms' fitted parameters, the fades' and
resets' timings) are those published with libsidplayfp's reSIDfp, from
Dag Lem's and its authors' measurements of real chips; the code is our own.

Limitations:
- One 6581 (R3 and R4's measurements) and one 8580 (R5): real chips
  differ, the 6581's filters widely; the timings are a warm chip's.
- The first `sid_analog()` of each model builds its tables (about a
  quarter of a second) and must not race another thread's.
