# emu/bios — the HLE BIOS

Part of `pccore` (D-011). C99 (D-017). Prefix (D-030): `bios_` / `Bios` / `BIOS_`.

Our own BIOS (07 §7, D-004, D-005, D-048 step 2), written in C behind a ROM
of trap stubs at the IBM AT's entry points.

| File | Contents |
|------|----------|
| `bios.h/.c` | The object, trap dispatch (tables), POST and the AT's shutdown codes |
| `bios_rom.c` | The ROM image: service stubs, interrupt handlers in x86 around their traps, tables, the IVT |
| `bios_video.c` | INT 10h of the machine's adapter (SVGA, VGA, EGA, CGA): modes, cursor, text services, fonts, palette, state |
| `bios_vbe.c` | VBE 2.0 of the SVGA (S3 Trio64): VESA's modes from standard timings, 4F00h-4F09h, the window function |
| `bios_modes.h/.c` | The video modes of each adapter's BIOS: the registers a mode set programs |
| `bios_mouse.c` | The pointing device: EBDA, INT 15h/C2h, INT 74h (IRQ 12) |
| `bios_graphics.c` | INT 10h in graphics modes: pixels, characters, scrolling, the 256-colour palette |
| `bios_keyboard.c` | INT 09h's scan code translation by the layout loaded, INT 16h, typing by the layout's keys |
| `bios_layouts.c` | The keyboard layouts KEYB loads (US, UK, SP, LA, FR, GR, IT, PO) as data, their dead keys |
| `bios_time.c` | INT 08h, INT 1Ah, INT 70h, the waits of INT 15h |
| `bios_system.c` | INT 05h, 11h-15h, 17h-19h, unexpected interrupts |
| `bios_internal.h` | Shared internals: registers, the data area, trap numbers |

Design notes:
- The IVT is real, so programs hook and chain vectors as on a PC. As the
  AT's POST, it points vectors 00h-77h into the ROM (60h-67h, the user
  vectors, and the table pointers aside) and leaves 78h up 0000:0000:
  DOS/4GW takes that value as "unused" (it then points INT 67h, when it
  holds it, at its own IRET before asking for VCPI).
- A service that waits returns BIOS_WAIT: its stub halts with interrupts
  on and calls it again after each interrupt, so the machine keeps time
  while a program waits for a key or a delay.
- The BIOS reaches the chipset only through its ports and keeps the data
  area exact, so programs that bypass it see the same state.
