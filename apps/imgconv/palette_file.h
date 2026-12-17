/*
 * apps/imgconv/palette_file.h - A palette file's colors (D-144): GIMP's
 * (.gpl) or JASC's (.pal), the formats drawing programs export (Aseprite,
 * GIMP, Krita, Lospec, Paint Shop Pro).
 *
 *     GIMP Palette          JASC-PAL
 *     Name: game            0100
 *     #                     2
 *       0   0   0 black     0 0 0
 *     255   0   0 red       255 0 0
 *
 * Known by their first line, whatever their extension.
 */
#ifndef IMGCONV_PALETTE_FILE_H
#define IMGCONV_PALETTE_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The colors of the palette file's text `text` (size bytes) into rgb (0xRRGGBB, at most `most`
 * of them), *count how many; NULL, or what is wrong with it ("not a GIMP (.gpl) or JASC (.pal)
 * palette", "more than N colors"...) */
const char *palette_file_read(const char *text, size_t size, uint32_t *rgb, int most,
                              int *count);

/* Whether `path` names a palette file by its extension (.gpl, .pal, any case). */
bool palette_file_named(const char *path);

#endif
