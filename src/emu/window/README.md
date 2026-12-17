# emu/window — the emulators' window

Library `emuwindow`. C++98 subset with the ui library (D-017, D-051).

`EmuWindow`: the application every emulator program is when it runs
standalone (`ride-dos`, `ride-zx`): the machine's screen (`UIPictureView`) with
the focus, the common commands (Capture, Pause, Sound, Full speed, Exit,
Right Ctrl for the menus), the helpers that place them in menus and the
status bar; for an emulator described (D-135), its menus, status bar,
commands' labels and file dialogs from its description, the code binding
each command (`bind`, `bindFile`) and the settings (`settingValue`,
`settingChoose`), and the turns that run the machine paced to real time or
serve the debugger. An emulator subclasses it with its machine's time,
running, picture, keys and its own menus.

| File | Contents |
|------|----------|
| `EmuWindow.h/.cpp` | The base application |
| `EmuWindowScreen.cpp` | Its screen (D-135): the monitor's type and color, the tube, the shader and its parameters, each system's, kept in the settings file; View ▸ Monitor... |
| `EmuMonitorDialog.h/.cpp` | View ▸ Monitor...: the type, the color, the persistence, the shader and its parameters (sliders, lists), modeless |
| `EmuInputDialog.h/.cpp` | Options ▸ Input...: the controllers' mappings |
| `emu_window_fail.h`, `EmuWindowFail.cpp` | A failure before the machine runs (a ROM missing, a file that does not open): on stderr and, in window mode, in a message box of the program's window (C, for the emulators' `main`) |
| `EmuWindowTape.cpp` | Browse tape (its blocks in a list), apart: only the emulators with tapes link the player |

Limitations: the integrated mode (the screen in an IDE panel through
shared memory, D-051) is not done yet.
