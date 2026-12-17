/*
 * emu/window/emu_window_fail.h - A failure before the machine runs, told in the window.
 *
 * emu_window_fail: a failure before the machine runs (a firmware missing, a file that does
 * not open) on stderr, and, when the program would run in its window (emu_windowed), in a
 * message box of its own window, titled with the program's name, in its settings' style and
 * theme (which it does not write); the IDE's runs read stderr.
 *
 * Thread-safety: main thread only.
 */
#ifndef EMU_WINDOW_EMU_WINDOW_FAIL_H
#define EMU_WINDOW_EMU_WINDOW_FAIL_H

#include "emu/front/emu_front.h"

CORE_EXTERN_C_BEGIN

/* "<program>: <message>" on stderr, and in the window if it runs in one; EMU_EXIT_FAILED. */
int emu_window_fail(const EmuOptions *common, const char *program, const char *message);

CORE_EXTERN_C_END

#endif /* EMU_WINDOW_EMU_WINDOW_FAIL_H */
