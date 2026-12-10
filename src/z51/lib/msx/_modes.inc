/// _modes.inc — the SCREEN modes the program has (MSX_SCREEN, the one it starts in, and
/// MSX_SCREEN_n for each), as the MSX's library's conditions: _MULTI with more than one
/// (msx_set_screen_mode, msx_current_screen_mode), _TEXT_MODES with SCREEN 0 or 1 (text in the
/// names only), _GRAPHICS_MULTI with more than one of the graphics modes (SCREEN 2, 3 and the
/// MSX2's 5: each function the mode's), _TMS_SPRITES with SCREEN 1, 2 or 3 (the TMS9918's
/// sprites; SCREEN 5's are the V9938's sprite mode 2)
#ifndef _MODES_INC
#define _MODES_INC
#if MSX_SCREENS > 1
#define _MULTI
#endif
#if defined(MSX_SCREEN_0) || defined(MSX_SCREEN_1)
#define _TEXT_MODES
#endif
#if defined(MSX_SCREEN_2) && defined(MSX_SCREEN_3)
#define _GRAPHICS_MULTI
#elif defined(MSX_SCREEN_5) && (defined(MSX_SCREEN_2) || defined(MSX_SCREEN_3))
#define _GRAPHICS_MULTI
#endif
#if defined(MSX_SCREEN_1) || defined(MSX_SCREEN_2) || defined(MSX_SCREEN_3)
#define _TMS_SPRITES
#endif
#endif
