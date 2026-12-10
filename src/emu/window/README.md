# emu/window — the emulators' window

Library `emuwindow`. C++98 subset with the ui library (D-017, D-051).

`EmuWindow`: the application every emulator program is when it runs
standalone (`dos51`, `zx51`): the machine's screen (`UIPictureView`) with
the focus, the common commands (Capture, Pause, Sound, Full speed, Exit,
Right Ctrl for the menus), the helpers that place them in menus and the
status bar, and the turns that run the machine paced to real time or
serve the debugger. An emulator subclasses it with its machine's time,
running, picture, keys and its own menus.

| File | Contents |
|------|----------|
| `EmuWindow.h/.cpp` | The base application |
| `EmuWindowTape.cpp` | Browse tape (its blocks in a list), apart: only the emulators with tapes link the player |

Limitations: the integrated mode (the screen in an IDE panel through
shared memory, D-051) is not done yet.
