# emu/ym2413 — Yamaha's YM2413 (OPLL)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `ym2413_` / `Ym2413` / `YM2413_`.

The FM sound chip of MSX-MUSIC (ride-msx's cartridge in slot 2, ports
7Ch-7Dh) and of the Japanese Master System's FM unit (ride-sms's `sms-jp`,
ports F0h-F2h); D-105.

| File | Contents |
|------|----------|
| `ym2413.h/.c` | Nine two-operator channels or six and the rhythm's five sounds; the 15 instruments in ROM and the user's (00h-07h); per operator the phase (F-number, block, multiplier, vibrato), the sine or half sine through the log-sine and exponential tables, the envelope (damp, attack, decay, sustain, release; held or decaying instruments; the sustain bit's release) in 0.375 dB steps with the total level, the key scaling and the tremolo; the modulator's feedback; the rhythm's phases from channels 7 and 8 and a noise; a sample every 72 clocks, each output frame their mean; muting (the Master System's audio control); silent at no cost |

Sources: the YM2413's application manual (registers, the rhythm mode,
the multipliers, KSL, the feedback's and the modulation's depths); the
instrument ROM as dumped from the chip (the values emulators use,
emu2413's and openMSX's); the log-sine and exponential tables, the
envelope's rate steps and the rhythm's phase bits as the OPL family's
chips have them (the same design, measured on the YM3812 and the OPLL's
die).

Limitations:
- The envelope is the OPL family's on the OPLL's 7 bits, not the OPLL's
  own measured counters: a note's attack, decay and damping times are
  close to the chip's, not exact to the sample.
- The modulator's and the carrier's damping each end on their own (the
  chip starts both when the carrier's ends); the noise's sequence is the
  OPL's.
- The chip's wait after each write (12 and 84 clocks) is not kept: a
  program writing faster is heard as if it waited.
- The registers 19h-1Fh, 29h-2Fh and 39h-3Fh (the chip's mirrors) and
  the test register (0Fh) do nothing.
