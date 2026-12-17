# emu/pokey — Atari's POKEY

Part of `emuchips`. C99 (D-017). Prefix (D-030): `pokey_` / `Pokey` / `POKEY_`.
Design: [docs/22-emulator-atari.md](../../../docs/22-emulator-atari.md) §5.

| File | Contents |
|------|----------|
| `pokey.h/.c` | The chip: four channels (timers, 1.79 MHz / 64 kHz / 15 kHz, linked pairs, the noises, the high-pass), the sound, the IRQs and when the next comes, the serial output and input, the keyboard's scan, the paddles, RANDOM |
