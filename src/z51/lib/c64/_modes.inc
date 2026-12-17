/// _modes.inc — the screen modes the program has (C64_SCREEN, the one it starts in, and
/// C64_SCREEN_n for each: 0-2 the text modes, 3 the bitmap, 4 the multicolor bitmap) as the
/// library's conditions: _C64_TEXT_ONLY without a bitmap, _C64_BITMAP_ONLY with bitmaps alone,
/// _C64_BOTH with text and a bitmap (each function asks c64_is_bitmap() as it runs);
/// _C64_HIRES with the bitmap, _C64_MULTI with the multicolor one, _C64_BITMAPS with both (the
/// graphics ask c64_is_multicolor_bitmap() as they run)
#ifndef _C64_MODES_INC
#define _C64_MODES_INC
#if defined(C64_SCREEN_3)
#define _C64_HIRES
#endif
#if defined(C64_SCREEN_4)
#define _C64_MULTI
#endif
#if defined(_C64_HIRES) && defined(_C64_MULTI)
#define _C64_BITMAPS
#endif
#if !defined(_C64_HIRES) && !defined(_C64_MULTI)
#define _C64_TEXT_ONLY
#elif !defined(C64_SCREEN_0) && !defined(C64_SCREEN_1) && !defined(C64_SCREEN_2)
#define _C64_BITMAP_ONLY
#else
#define _C64_BOTH
#endif
#endif
