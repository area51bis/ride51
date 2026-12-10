# emu/scc — Konami's SCC (K051649)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `scc_` / `Scc` / `SCC_`.

The wavetable sound chip of Konami's SCC cartridges for the MSX (16 §5).
The cartridge (emu/msx's msx_cart, mapper Konami SCC) shows its
registers at 9800h and passes the writes; the machine owns one chip for
each cartridge slot and mixes it with the AY.

| File | Contents |
|------|----------|
| `scc.h/.c` | Five channels: 32-byte signed waveforms (4 and 5 share one), 12-bit periods (clock / (32 x (period + 1)); 8 or less stops the channel), 4-bit volumes, the output's low 4 bits dropped, the enable bits; the deformation register (the periods' 4 or 8 bits, the waveform restarted, rotating and locked waveforms); each output frame the mean of the chip's clocks in it, rendered in spans between position changes; silent at no cost |

Sources: the K051649's register map as MSX documentation gives it (the
waveforms at 00h-7Fh, periods 80h-89h, volumes 8Ah-8Eh, enable 8Fh,
mirrored at 90h-9Fh); openMSX's SCC.cc for the deformation register,
the stopped periods and the output's bits (measurements on the chip by
Jon De Schrijder and Manuel Pazos).

Limitations:
- The rotation's odd noise with bits 7 and 6 both set (the bus's) is not
  made.
- No SCC+ (the Sound Cartridge's: five separate waveforms, its RAM).
