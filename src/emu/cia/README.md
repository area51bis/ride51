# emu/cia — the CIA 6526 and 8521

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `cia_` / `Cia` / `CIA_`.

The MOS 6526 Complex Interface Adapter and the 8521, as the Commodore 64
has two (19 §1, D-137); later the Amiga's 8520. The machine says what
drives the ports' pins and gives the CPU the chip's /IRQ ahead
(cia_irq_at).

| File | Contents |
|------|----------|
| `cia.h/.c` | Ports and directions, the two timers' pipelines, the interrupt control register with each model's delay, the time of day with its latch and alarm, the serial port |

Limitations:
- The serial port's CNT edges are not given to the machine (the C64 wires
  them to the user port only).
- PB6 and PB7 as the timers' outputs are seen through cia_port_out; a
  pulse or a toggle does not call CiaBus.out.
