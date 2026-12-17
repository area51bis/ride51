# emu/sn76489 — the SN76489

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `sn_` / `Sn` / `SN_`.

Texas Instruments' sound chip: the Master System's, the Game Gear's and
the Mega Drive's (Sega's variant, 17 §1, D-099, D-149), the SG-1000's and
the ColecoVision's (TI's, 17 §9). The machine wires its port and gives
its clock (a divider of its master clock).

| File | Contents |
|------|----------|
| `sn76489.h/.c` | Three tones (10-bit periods, 0 and 1 held high), the noise (rates 16, 32, 64 or tone 3's; white or periodic; the shift register by variant: Sega 16 bits taps 0 and 3, TI 15 bits taps 0 and 1); the latch and data bytes; volumes 2 dB a step; each output frame the mean of the steps in it, rendered in spans between the outputs' changes; silent at no cost; the Game Gear's stereo (`sn_set_stereo`, its port 06h: each channel left, right, both or neither) |

Sources: SMS Power's SN76489 page (Maxim's measurements on the chips).

Limitations:
- The SMS2's clipping of the three loudest levels (SMS Power) is not
  made.
