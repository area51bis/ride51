# emu/eeprom24 — serial EEPROMs (I2C)

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `ee24_` / `Ee24` / `EE24_`.

The two-wire EEPROMs cartridges keep their saves in: Xicor's X24C01
(its 7-bit "mode 1") and X24C02, and the 24C01-24C512 family. The
machine wires SCL and SDA to its bus and gives the bytes (a save).

| File | Contents |
|------|----------|
| `eeprom24.h/.c` | Start and stop; bytes sampled as SCL rises, acknowledged on the ninth clock; the device code and the block bits (to 24C16) or one or two address bytes (24C32 on); writes within a page, reads over the array till the machine's acknowledge is left out; the type's size, page and addressing as data |

Sources: Xicor's X24C01 and Microchip's 24C02/24C16/24C65 data sheets.

Limitations:
- No write time: a byte is stored at once and the chip acknowledges
  at once after a write (the chips are busy for some milliseconds).
- The chip-select pins (A2-A0) are not compared: one chip on the bus.
