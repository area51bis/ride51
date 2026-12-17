/// tms_modes.inc — the screen modes a TMS9918's program has (TMS_SCREEN, the one it starts in,
/// and TMS_SCREEN_n for each; TMS_SCREENS, their count: a machine's _modes.inc defines them from
/// its own), as the library's conditions: _MULTI with more than one (tms_set_screen_mode,
/// tms_current_screen_mode), _TEXT_MODES with modes 0 or 1 (text in the names only),
/// _GRAPHICS_MULTI with more than one of the graphics modes (2, 3 and the V9938's 5: each
/// function the mode's), _TMS_SPRITES with modes 1, 2 or 3 (the TMS9918's sprites; mode 5's are
/// the V9938's sprite mode 2)
#ifndef _TMS_MODES_INC
#define _TMS_MODES_INC
#if TMS_SCREENS > 1
#define _MULTI
#endif
#if defined(TMS_SCREEN_0) || defined(TMS_SCREEN_1)
#define _TEXT_MODES
#endif
#if defined(TMS_SCREEN_2) && defined(TMS_SCREEN_3)
#define _GRAPHICS_MULTI
#elif defined(TMS_SCREEN_5) && (defined(TMS_SCREEN_2) || defined(TMS_SCREEN_3))
#define _GRAPHICS_MULTI
#endif
#if defined(TMS_SCREEN_1) || defined(TMS_SCREEN_2) || defined(TMS_SCREEN_3)
#define _TMS_SPRITES
#endif
#endif
