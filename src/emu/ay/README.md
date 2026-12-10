# emu/ay — the AY-3-8912 and the YM2149

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `ay_` / `Ay` / `AY_`.

The General Instrument AY-3-8912 sound chip, as the Spectrum 128K, the
Pentagon (two, Turbo Sound) and the Amstrad CPC have it (06 §1, D-060,
D-083), and Yamaha's YM2149 as the Sunsoft 5B has it (the NES's
cartridges, D-111: a 32-step envelope, levels 1.5 dB apart). The machine wires its ports: which addresses select a register
and write it, and what drives its I/O port A.

| File | Contents |
|------|----------|
| `ay.h/.c` | Tones, noise, envelope, mixer, logarithmic volumes, rendered lazily and averaged per output frame; mono or ABC/ACB; chips sharing the output; the AY or the YM2149 (its envelope and volumes as data) |

Design notes:
- The output is the mean of the generators' steps in each output frame;
  it renders only before a register write and at a flush, and nothing at
  all while the sound is off.
- Port A reads, from the chip's side, the register while it is an output
  and FFh while it is an input (`ay_port_a`); the machine ANDs that with
  what its own sockets drive.

Limitations: the AY-3-8910's second I/O port (B) is not there (the 8912
has none).
