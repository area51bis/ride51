# emu/ym2612 — Yamaha's YM2612 (OPN2)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `ym2612_` / `Ym2612` / `YM2612_`.

The Mega Drive's FM sound chip (D-149), in the Z80's space (4000h-4003h;
the 68000's A04000h). The machine wires its ports and gives its clock.

| File | Contents |
|------|----------|
| `ym2612.h/.c` | Six four-operator channels, their eight algorithms (S1's feedback; the connections a sample late as the chip makes them), channel 6's DAC; per operator the phase (F-number, block, detune, multiplier, the LFO's vibrato), the log-sine and exponential ROMs (`emu_fm.h`, the YM2413's), the 10-bit envelope (attack, two decays, release, key scaling, SSG-EG) with the total level and the tremolo; channel 3's operators' own frequencies and CSM; timers A and B, their flags, the busy flag; the DAC's multiplexed output with the ladder; a sample every 144 clocks, each output frame their mean; silent at no cost |

Sources: the YM2608's and YM2612's manuals (registers, algorithms,
timers); Nemesis's and Eke's hardware tests (SpritesMind: the ladder,
SSG-EG, the timers, the busy flag); Nuke.YKT's die analysis (the detune,
the vibrato's shifts, the envelope's steps, the LFO's rates).

Limitations:
- The chip's own per-slot timing is not kept: a sample's operators are
  computed together (a register written mid-sample takes effect at the
  next), and the busy flag lasts a fixed 32 cycles.
- Timer B's 16-sample divider runs free from the chip's start.
- The test registers (21h, 2Ch) do nothing.
- The YM3438 (the later consoles' chip, without the ladder) is not a
  variant yet.
