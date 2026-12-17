/// _modes.inc — the screen modes the program has (ATARI_SCREEN, the one it starts in, and
/// ATARI_SCREEN_n for each: 0 the text, 1 the tiles, 2 the bitmap, 3 the multicolor bitmap) as
/// the library's conditions: _ATARI_TEXT_ONLY without a bitmap (cells alone: the text's, the
/// tiles'), _ATARI_BITMAP_ONLY with bitmaps alone, _ATARI_BOTH with cells and a bitmap (each
/// function asks atari_is_bitmap() as it runs); _ATARI_TILES with the tiles (text asks
/// atari_is_tiles()); _ATARI_HIRES with the bitmap, _ATARI_MULTI with the multicolor one,
/// _ATARI_BITMAPS with both (the graphics ask atari_is_multicolor_bitmap() as they run)
#ifndef _ATARI_MODES_INC
#define _ATARI_MODES_INC
#if defined(ATARI_SCREEN_1)
#define _ATARI_TILES
#endif
#if defined(ATARI_SCREEN_2)
#define _ATARI_HIRES
#endif
#if defined(ATARI_SCREEN_3)
#define _ATARI_MULTI
#endif
#if defined(_ATARI_HIRES) && defined(_ATARI_MULTI)
#define _ATARI_BITMAPS
#endif
#if !defined(_ATARI_HIRES) && !defined(_ATARI_MULTI)
#define _ATARI_TEXT_ONLY
#elif !defined(ATARI_SCREEN_0) && !defined(ATARI_SCREEN_1)
#define _ATARI_BITMAP_ONLY
#else
#define _ATARI_BOTH
#endif
#endif
