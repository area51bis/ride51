/// _modes.inc — the SCREEN modes the program has (MSX_SCREEN, the one it starts in, and
/// MSX_SCREEN_n for each, MSX_SCREENS their count) as the TMS9918's library has them (TMS_SCREEN,
/// TMS_SCREEN_n, TMS_SCREENS: tms_modes.inc)
#ifndef _MODES_INC
#define _MODES_INC
#if defined(MSX_SCREEN_0)
#define TMS_SCREEN_0
#endif
#if defined(MSX_SCREEN_1)
#define TMS_SCREEN_1
#endif
#if defined(MSX_SCREEN_2)
#define TMS_SCREEN_2
#endif
#if defined(MSX_SCREEN_3)
#define TMS_SCREEN_3
#endif
#if defined(MSX_SCREEN_4)
#define TMS_SCREEN_4
#endif
#if defined(MSX_SCREEN_5)
#define TMS_SCREEN_5
#endif
#if MSX_SCREEN == 0
#define TMS_SCREEN 0
#elif MSX_SCREEN == 1
#define TMS_SCREEN 1
#elif MSX_SCREEN == 2
#define TMS_SCREEN 2
#elif MSX_SCREEN == 3
#define TMS_SCREEN 3
#elif MSX_SCREEN == 4
#define TMS_SCREEN 4
#elif MSX_SCREEN == 5
#define TMS_SCREEN 5
#endif
#if MSX_SCREENS == 1
#define TMS_SCREENS 1
#elif MSX_SCREENS == 2
#define TMS_SCREENS 2
#elif MSX_SCREENS == 3
#define TMS_SCREENS 3
#elif MSX_SCREENS == 4
#define TMS_SCREENS 4
#elif MSX_SCREENS == 5
#define TMS_SCREENS 5
#endif
#include "tms_modes.inc"
#endif
