# emu/via — the VIA 6522

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `via_` / `Via` / `VIA_`.

The MOS 6522 Versatile Interface Adapter, as the 1541 has two (19 §8b,
D-137); later the Vic-20's, the BBC Micro's and the Oric's. Lazy as the
CIA: its timers are worked out when read or written, and the machine
gives the CPU the chip's /IRQ ahead (via_irq_at).

| File | Contents |
|------|----------|
| `via.h/.c` | Ports and directions, input latching, timer 1 (one-shot and free-run, PB7), timer 2 (one-shot and PB6's falls), CA1/CA2/CB1/CB2 (edges, handshake, pulse, low, high), IFR and IER |

Pending: the shift register's shifting (its register is read and written;
the 1541 does not use it).
