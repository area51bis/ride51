/*
 * font/faces.h - The project's own bitmap fonts (D-005, D-078): 8 pixels
 * wide, 8, 14 and 16 high.
 *
 * Each is a file of the programs' own in data/fonts (PSF2, the Linux
 * console's format: a bit per pixel, with the code points of each glyph),
 * loaded once when a program starts (app_fonts_load reads them;
 * font_face_load takes a file's bytes); drawing before is a programming
 * error.
 *
 * 8x16 is the UI's font (both styles) and the VGA's text font (03 §3); it
 * covers ASCII, Latin-1, U+2500-U+259F (box drawing, blocks, shades) and
 * the symbols the UI uses (arrows, triangles, bullets, check mark, €, …).
 * Its metrics (rows 0-15, columns 0-7, bit 7 of each row byte = column 0):
 *   capitals            rows 3-12 (baseline row 12)
 *   lowercase x-height  rows 6-12, ascenders from row 3
 *   descenders          rows 13-15
 *   accents             rows 0-1 over capitals, rows 3-4 over lowercase
 *   box drawing         lines through the cell centre, reaching every edge,
 *                       so adjacent cells join without gaps
 * 8x14 and 8x8 are the PC's other sizes, as a VGA BIOS has them (EGA text
 * and 640x350; CGA text, 320x200 and 640x200, 43 and 50 lines): code page
 * 437's 256 characters, each size drawn as such (8x8 by hand; 8x14 the
 * 8x16 glyphs fitted in two rows less).
 * U+FFFD is each one's replacement glyph (a hollow box), for the others.
 *
 * Thread-safety: loaded before any thread draws; read-only after.
 */
#ifndef FONT_FACES_H
#define FONT_FACES_H

#include "core/defs.h"
#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FONT_FACE_WIDTH 8

typedef enum FontFace { FONT_8X8, FONT_8X14, FONT_8X16, FONT_FACE_COUNT } FontFace;
enum { FONT_8X8_HEIGHT = 8, FONT_8X14_HEIGHT = 14, FONT_8X16_HEIGHT = 16 };

/* Its rows (FONT_<size>_HEIGHT) and its file, in the programs' fonts directory
 * (APP_DIR_FONTS): "ride51-8x16.psf"... */
int         font_face_height(FontFace face);
const char *font_face_file(FontFace face);

/* Makes `face` of a PSF2 file's bytes (copied): 8-pixel-wide glyphs of its height with a table
 * of their code points, U+FFFD among them. Replaces the one there was; on failure nothing
 * changes. */
CoreStatus font_face_load(FontFace face, const uint8_t *psf, size_t size, CoreError *err);
bool       font_face_loaded(FontFace face);

/* Renders `cp` into `rows` (font_face_height bytes). Returns false if the face has no glyph
 * for it; `rows` then holds the replacement glyph. */
bool font_face_glyph(FontFace face, uint32_t cp, uint8_t *rows);

/* Writes the covered code points in ascending order (up to `capacity`) and
 * returns how many the face covers in total. */
size_t font_face_codepoints(FontFace face, uint32_t *out, size_t capacity);

CORE_EXTERN_C_END

#endif /* FONT_FACES_H */
