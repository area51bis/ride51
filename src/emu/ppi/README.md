# emu/ppi — the 8255 PPI

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `ppi_` / `Ppi8255` / `PPI_`.

The Intel 8255 programmable peripheral interface in mode 0, as the
Amstrad CPC (15 §1) and the MSX (16 §1) wire it. The machine says what
drives each input and takes the outputs it needs.

| File | Contents |
|------|----------|
| `ppi8255.h/.c` | The three ports' latches and directions, the mode word, port C's bit set/reset; the 40489 ASIC's mode word that keeps port C |

Limitations:
- Modes 1 and 2 (handshakes) are taken as mode 0: neither machine wires them.
