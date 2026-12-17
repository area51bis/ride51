/// _modes.inc — the screen modes the program has (COLECO_SCREEN, the one it starts in, and
/// COLECO_SCREEN_n for each, COLECO_SCREENS their count) as the TMS9918's library has them
/// (TMS_SCREEN, TMS_SCREEN_n, TMS_SCREENS: tms_modes.inc)
#ifndef _MODES_INC
#define _MODES_INC
#if defined(COLECO_SCREEN_0)
#define TMS_SCREEN_0
#endif
#if defined(COLECO_SCREEN_1)
#define TMS_SCREEN_1
#endif
#if defined(COLECO_SCREEN_2)
#define TMS_SCREEN_2
#endif
#if defined(COLECO_SCREEN_3)
#define TMS_SCREEN_3
#endif
#if COLECO_SCREEN == 0
#define TMS_SCREEN 0
#elif COLECO_SCREEN == 1
#define TMS_SCREEN 1
#elif COLECO_SCREEN == 2
#define TMS_SCREEN 2
#elif COLECO_SCREEN == 3
#define TMS_SCREEN 3
#endif
#if COLECO_SCREENS == 1
#define TMS_SCREENS 1
#elif COLECO_SCREENS == 2
#define TMS_SCREENS 2
#elif COLECO_SCREENS == 3
#define TMS_SCREENS 3
#elif COLECO_SCREENS == 4
#define TMS_SCREENS 4
#endif
/// no font in the machine: text.z51 puts its own in the VRAM for modes 0 and 1 (tms_text.inc)
#define _FONT_TO_VRAM
#include "tms_modes.inc"
#endif
