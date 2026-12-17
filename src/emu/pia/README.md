# emu/pia — the 6520 PIA

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `pia_` / `Pia6520` / `PIA_`.

The MOS 6520 peripheral interface adapter (the Motorola 6821's), as the
Atari 8-bit computers wire it (22 §1, D-148): port A the joysticks, port
B the XL/XE's memory, CA2 the tape's motor, CB2 the serial bus's command
line, CA1 and CB1 its PROCEED and INTERRUPT lines. The machine says what
drives the pins and takes the outputs it needs.

| File | Contents |
|------|----------|
| `pia6520.h/.c` | The two sides' output registers, directions and control registers; C1's and C2's edges and flags; C2 as an output held, in the handshake or as a one-cycle pulse; /IRQA and /IRQB |
