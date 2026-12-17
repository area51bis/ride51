/*
 * apps/imgconv/main.c - RIDE51's tool of images (D-102): a PNG, or a
 * folder's (an atlas), made the data of a machine's sprites, as Z51 source,
 * for a program's (D-133)
 *     #include output "imgconv {machine} res/ship.png"
 *     #include output "imgconv {machine} res/sprites --palette"
 *
 * Usage: imgconv MACHINE FILE.png [--name NAME] [options]
 *        imgconv MACHINE FOLDER [options]
 *        imgconv --version
 *   MACHINE      zx48, zx128, cpc464, cpc6128, msx1, msx2, sms, gg, sg1000, sc3000,
 *                coleco, nes, c64, snes, atari or gb
 *   FILE.png     one image, named as its file (logo.png: LOGO) or NAME: NAME
 *                (an Image of the common sprites, which the program imports)
 *                and NAME_DATA (its bytes; on the MSX NAME_COLORS, its layers'
 *                colors)
 *   FOLDER       its .png files, by name, each an image named as its file
 *                (ship_1.png: SHIP_1), their patterns or tiles one after
 *                another
 *   --screen-mode N  the machine's screen mode: the CPC's (CPC_MODE, default 1); the
 *                C64's bitmap (C64_SCREEN): 3 a graphic of its bitmap, 4 of its
 *                multicolor bitmap (default: sprites' shapes); the Atari's
 *                (ATARI_SCREEN): 2 of its bitmap, 3 of its multicolor bitmap
 *                (default: players); --tiles' mode:
 *                the TMS9918's 1 or 2 (default), the C64's text 0 (default)
 *                or its multicolor text 1
 *   --piece 16   the MSX's and the SNES's pieces 16 x 16, the Master System's,
 *                the Game Gear's and the NES's 8 x 16 (default: 8 x 8)
 *   --first N    the MSX's first pattern, the Master System's, the Game
 *                Gear's, the NES's and the SNES's first sprite tile (default
 *                0; the SNES's of 16 x 16 with bits 0 and 4 clear), the C64's
 *                first shape block (default 64: D000h, clear of the bitmap)
 *   --palette    the images' colors made the program's palette: X_PALETTE, a
 *                Palette of the common screen (X the image's name, or the
 *                FOLDER's), for set_palette
 *   --background the SNES's: the image a background's tiles and map, not a
 *                sprite: NAME_TILES (each tile once, a mirror of another's
 *                too), NAME_MAP (a cell a word: its tile from --first, its
 *                palette, its mirrors' bits; a row after another), NAME_W x
 *                NAME_H cells, for snes_put_bg_map
 *   --bpp N      a background's tiles' bits: 2, 4 (default) or 8
 *   --cell-palette N  a background's cells' palette, 0-7 (default 0;
 *                --palette's colors there: N x 4 with 2 bits, N x 16 with 4)
 *   --cell WxH   the image cut in cells of W x H pixels, a row after another,
 *                each an image (D-144): NAME_FRAMES (each an Image) and
 *                NAME_COUNT
 *   --tiles      a background's tiles (not the Spectrum's or the CPC's; the
 *                SNES's by --bpp), its cells' (--cell, 8 x 8 by default) in
 *                their order, repeated ones kept, for a program's map:
 *                NAME_TILES (*_set_tiles' bytes), NAME_TILE their first (the
 *                backgrounds' tiles counted from --first, default 0),
 *                NAME_CELL a cell's tiles, NAME_COUNT the cells (the NES's
 *                NAME_ATTRIBUTES); the TMS9918's and the C64's NAME_COLORS
 *                (mode 2: a byte a line; mode 1: a tile's group's; the C64's a
 *                tile's color, X_TILE_COLORS the background colors they share;
 *                the Atari's X_TILE_COLORS its pens')
 *   --preview    the first image as the machine shows it, a PNG on the
 *                standard output (its colors, as wide as the machine's pixel),
 *                the warnings on the standard error (the IDE's Properties)
 *   --set-name NAME  what the images share named so (NAME_SPRITE_COLORS,
 *                NAME_PENS; default the file's or folder's, IMAGES of more)
 * Several files are converted together, each with the options after it, their
 * patterns or tiles one after another (D-144). A palette file (.gpl, .pal;
 * palette_file.h) is a Palette, NAME (its only option --name), its colors
 * from the machine's color 0, each its nearest; empty where it has none.
 *
 * On a machine of palettes (the CPC, the MSX2, the Master System, the Game
 * Gear, the NES, the SNES) a PNG with a palette keeps its indexes, and with
 * --palette-file FILE (a palette file) each pixel is the index of the
 * nearest of its colors, each of one of the machine's palettes
 * (colors_indexed). Otherwise, without --palette, each pixel is the
 * machine's nearest color: the CPC's pens
 * as the firmware leaves them, the TMS9918's 15 colors, the Master System's
 * and the Game Gear's sprites' palette as sms_set_tms_palette gives it, the
 * C64's 16 colors; the NES and the SNES have no colors of their own: the
 * image's are indexes in the order they come, as with --palette (which
 * writes them as a palette too). A C64 image of
 * one color is a hires sprite's; of more, multicolor (24 pixels across, a
 * pair's left one taken): the two colors all the folder's multicolor images
 * have most are those they share (X_SPRITE_COLORS, for c64_set_mob_colors:
 * the pairs 01 and 11), and the one more an image may have its own (10). With
 * it (the CPC, the MSX2, the Master
 * System, the Game Gear, the NES: 3 colors, the sprites' palette 0's 1-3, the
 * SNES: 15, the sprites' palette 0's 1-15), a
 * pixel's color is its
 * index in the PNG's palette (all the folder's PNGs of one palette), or, a
 * PNG without one, the colors in the order they come (files by name, from
 * the top left), from 1. The Spectrum,
 * the MSX1 and the C64 have no palette: --palette makes an empty one. The Spectrum: a
 * dark pixel (no gun at 40h) is paper, any other ink. A pixel of alpha under
 * 128 is transparent (where a masked image shows the screen, a hardware
 * sprite's color 0; the MSX2's, the Master System's and the Game Gear's color
 * 0 is too). An
 * image is made a whole number of bytes or pieces, the rest transparent.
 *
 * A C64 bitmap's graphic (--screen-mode 3, 4; the Atari's 2, 3) is NAME_DATA,
 * NAME_W bytes by NAME_H lines (each byte's mask then its graphic when
 * NAME_MASKED: a pixel is transparent), for draw_or and draw_mask. The
 * bitmap's: black 0, any other color 1. The multicolor bitmap's (pixels twice
 * as wide, 4 a byte): black pen 0, the other colors (3 at most, all the
 * images') pens 1-3, the most used first: X_PENS, their colors, for
 * c64_set_pen_color (atari_set_pen_color).
 *
 * An Atari image is of players (8 pixels across each, a pixel a color clock:
 * two of the screen's), as many side by side as its width takes, as tall as
 * it is; each pixel GTIA's nearest color (PAL's), the image's color its most
 * used (a player is of one). Its tiles (--tiles: ANTIC's mode 4, ATARI_SCREEN
 * 1) are characters of 8 x 8 pixels, a pair one (its left pixel's color, as
 * the C64's multicolor ones), in 4 pens all the tiles share: the colors their
 * pairs have most (X_TILE_COLORS: COLBK, COLPF0-2, for atari_set_pen_color),
 * the most used pen 0.
 */
#include "app/version.h"
#include "core/alloc.h"
#include "core/array.h"
#include "core/path.h"
#include "core/png.h"
#include "core/str.h"
#include "emu/atari/atari_color.h"
#include "emu/c64/c64_color.h"
#include "emu/cpc/cpc_ga.h"
#include "emu/nes/nes_ppu.h"
#include "emu/tms9918/tms9918.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "palette_file.h"
#include "z51/z51.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* An image to make: its picture, each pixel's color (the machine's: a pen, a TMS9918's color,
 * a palette's; -1 transparent), its name, and what the command line says; `taken` the patterns
 * or tiles it took (the next image's first after them); the NES's its sprites' palette; the
 * C64's colors its multicolor images share (pairs 01 and 11). */
typedef struct {
    const CorePicture *pic;
    const int16_t *color;
    const char *name, *file;   /* file: the PNG's name in its folder */
    int mode, piece, first, taken, palette;
    int shared[2];
    int pen_of[256];   /* a multicolor bitmap's (the C64's, the Atari's): each color's pen */
    int background, bpp, cell_palette;   /* --background: tiles and a map; their bits, palette */
    int tiles;   /* --tiles: a background's tiles in their order, no map */
    CoreStrBuf *frames;   /* --cell: where each cell's Image goes (NULL: a var of its own) */
    int line_sprites;     /* the TMS9918's sprites a line shows (4; the MSX2's 8) */
    int tile_shared[4];   /* the C64's tiles: the background's colors they share (BGCOL0-2); the
                           * Atari's: the pens' (COLBK, COLPF0-2) */
} Job;

typedef bool (*Maker)(Job *job, CoreStrBuf *out);

/* What the command line says of an image, or of a folder's images: the options after it. */
typedef struct {
    const char *name;   /* --name; NULL: its file's */
    int mode, piece, palette, background, bpp, cell_palette, tiles;
    int cell_w, cell_h;   /* --cell WxH: its cells', each an image (0: the whole image) */
    const char *palette_file;   /* --palette-file: its colors' indexes the pixels' */
} Options;

/* An input: its name (the image's), its file's name in its folder, its picture, its PNG's
 * palette and each pixel's color; the NES's: the sprites' palette of them; its options, the
 * group of its file or folder (one palette: a folder's images share it) and whether its
 * colors are its palette's (`colored`). */
typedef struct {
    char *name, *file;
    CorePicture pic;
    CorePngPalette png;
    int16_t *color;
    int palette;
    Options opt;
    size_t group;
    bool colored;
    uint32_t shown[256];   /* each color's RGB as the machine shows it (D-144) */
    bool attributes;       /* the Spectrum's: ink and paper, the program's, not shown[] */
} Input;

/* A file or folder of the command line: its name (a palette's, a folder's), whether its
 * colors are made a palette (and the palette written: --palette), and its inputs (`start`,
 * `count`). */
typedef struct {
    char *name;
    bool palette, put;
    size_t start, count;
} Group;

/* the documentation of the image the job makes, before its declaration (the editor's tooltip):
 * its words and the image (D-123: beside the input file, or in the input folder) */
static void put_doc(const Job *job, CoreStrBuf *out)
{
    if (job->frames) {
        return;   /* (a cell's: the frames' has it) */
    }
    core_strbuf_append_fmt(out, "/// The image %s, %d x %d pixels.\n", job->file,
                           job->pic->width, job->pic->height);
    core_strbuf_append_fmt(out, strchr(job->file, ' ') ? "/// \\image \"%s\"\n"
                                                       : "/// \\image %s\n",
                           job->file);
}

static bool fail(const char *message, const char *what)
{
    fprintf(stderr, "imgconv: %s%s\n", message, what ? what : "");
    return false;
}

/* A warning in the output (D-144): Z51's #warning, which z51c tells at the #include output that
 * made it, from the cache too; --preview's on the standard error. */
static void warn(CoreStrBuf *out, const char *fmt, ...)
{
    va_list ap;
    core_strbuf_append_cstr(out, "#warning \"");
    va_start(ap, fmt);
    core_strbuf_append_vfmt(out, fmt, ap);
    va_end(ap);
    core_strbuf_append_cstr(out, "\"\n");
}

/* pixel (x, y)'s color: -1 transparent or outside the picture */
static int color_at(const Job *job, int x, int y)
{
    if (x >= job->pic->width || y >= job->pic->height) {
        return -1;
    }
    return job->color[y * job->pic->width + x];
}

/* the color of `rgbs` (n of them) nearest to rgb */
/* how far apart two colors are: the squares of their channels' differences */
static long distance(uint32_t a, uint32_t b)
{
    long d = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        long g = (long)(a >> shift & 0xFFu) - (long)(b >> shift & 0xFFu);
        d += g * g;
    }
    return d;
}

static int nearest(uint32_t rgb, const uint32_t *rgbs, int n)
{
    long best = -1;
    int found = 0;
    for (int i = 0; i < n; i++) {
        long d = distance(rgb, rgbs[i]);
        if (best < 0 || d < best) {
            best = d;
            found = i;
        }
    }
    return found;
}

/* `n` bytes as a constant NAME<suffix>: byte[n] = [...] */
static void put_bytes(CoreStrBuf *out, const char *name, const char *suffix, const uint8_t *b,
                      size_t n)
{
    core_strbuf_append_fmt(out, "const %s%s: byte[%u] = [", name, suffix, (unsigned)n);
    for (size_t i = 0; i < n; i++) {
        core_strbuf_append_fmt(out, "%s0x%02X", i % 16 ? ", " : i ? ",\n    " : "\n    ", b[i]);
    }
    core_strbuf_append_cstr(out, "\n]\n");
}

/* the job's Image, `fmt` its literal ("Image { ... }"): a var named as the job, or (a cell's)
 * the next of the frames */
static void put_image(const Job *job, CoreStrBuf *out, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    if (job->frames) {
        core_strbuf_append_cstr(job->frames, "    ");
        core_strbuf_append_vfmt(job->frames, fmt, args);
        core_strbuf_append_cstr(job->frames, ",\n");
    } else {
        core_strbuf_append_fmt(out, "var %s = ", job->name);
        core_strbuf_append_vfmt(out, fmt, args);
        core_strbuf_append_char(out, '\n');
    }
    va_end(args);
}

static int up(int n, int step)
{
    return (n + step - 1) / step * step;
}

/* a bitmap's graphic: w bytes by h lines of its graphic and its mask as NAME_DATA, each byte's
 * mask then its graphic when masked */
static void put_graphic(const Job *job, CoreStrBuf *out, int w, int h, const uint8_t *gfx,
                        const uint8_t *mask, bool masked)
{
    size_t n = (size_t)w * h * (masked ? 2u : 1u);
    uint8_t *data = core_alloc_zero(n);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        if (masked) {
            data[2 * i] = mask[i];
            data[2 * i + 1] = gfx[i];
        } else {
            data[i] = gfx[i];
        }
    }
    put_bytes(out, job->name, "_DATA", data, n);
    put_doc(job, out);
    core_free(data);
}

/* a bitmap's image (the Spectrum's, the CPC's): its graphic, an Image of the common sprites */
static void put_bitmap(const Job *job, CoreStrBuf *out, int w, int h, const uint8_t *gfx,
                       const uint8_t *mask, bool masked)
{
    put_graphic(job, out, w, h, gfx, mask, masked);
    put_image(job, out, "Image { w: %d, h: %d, masked: %s, data: %s_DATA }", w, h,
              masked ? "true" : "false", job->name);
}

/* ---- The Spectrum: bit rows (color 1 ink), masked when a pixel is transparent */

static bool make_zx(Job *job, CoreStrBuf *out)
{
    int w = up(job->pic->width, 8) / 8, h = job->pic->height;
    bool masked = false;
    uint8_t *gfx = core_alloc_zero((size_t)w * h), *mask = core_alloc_zero((size_t)w * h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w * 8; x++) {
            int c = color_at(job, x, y);
            uint8_t bit = (uint8_t)(0x80u >> (x & 7));
            if (c < 0) {
                masked = true;
                continue;
            }
            mask[y * w + x / 8] |= bit;
            if (c) {
                gfx[y * w + x / 8] |= bit;
            }
        }
    }
    put_bitmap(job, out, w, h, gfx, mask, masked);
    core_free(gfx);
    core_free(mask);
    return true;
}

/* ---- The CPC: the mode's own bytes, a color a pen */

/* each mode's pixels a byte, pens, and the bits of pen bit b of a byte's pixel i */
static const struct {
    int per_byte, pens;
    uint8_t bits[8][4];
} CPC_MODES[3] = {
    { 2, 16, { { 0x80, 0x08, 0x20, 0x02 }, { 0x40, 0x04, 0x10, 0x01 } } },
    { 4, 4, { { 0x80, 0x08 }, { 0x40, 0x04 }, { 0x20, 0x02 }, { 0x10, 0x01 } } },
    { 8, 2, { { 0x80 }, { 0x40 }, { 0x20 }, { 0x10 }, { 0x08 }, { 0x04 }, { 0x02 }, { 0x01 } } },
};

static bool make_cpc(Job *job, CoreStrBuf *out)
{
    int per = CPC_MODES[job->mode].per_byte, pens = CPC_MODES[job->mode].pens;
    int w = up(job->pic->width, per) / per, h = job->pic->height;
    bool masked = false;
    uint8_t *gfx = core_alloc_zero((size_t)w * h), *mask = core_alloc_zero((size_t)w * h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w * per; x++) {
            int pen = color_at(job, x, y);
            const uint8_t *bits = CPC_MODES[job->mode].bits[x % per];
            size_t at = (size_t)y * w + x / per;
            if (pen < 0) {
                masked = true;
                continue;
            }
            for (int b = 0; (1 << b) < pens; b++) {
                mask[at] |= bits[b];
                if (pen >> b & 1) {
                    gfx[at] |= bits[b];
                }
            }
        }
    }
    put_bitmap(job, out, w, h, gfx, mask, masked);
    core_free(gfx);
    core_free(mask);
    return true;
}

/* ---- The MSX: a layer of patterns for each color (1-15) */

static bool make_msx(Job *job, CoreStrBuf *out)
{
    const CorePicture *pic = job->pic;
    int piece = job->piece, cols = up(pic->width, piece) / piece;
    int rows = up(pic->height, piece) / piece, bytes = piece == 16 ? 32 : 8;
    bool used[16] = { false };
    uint8_t colors[16];
    int layers = 0;
    for (int y = 0; y < pic->height; y++) {
        for (int x = 0; x < pic->width; x++) {
            int c = color_at(job, x, y);
            if (c > 0) {
                used[c] = true;
            }
        }
    }
    for (int c = 1; c < 16; c++) {
        if (used[c]) {
            colors[layers++] = (uint8_t)c;
        }
    }
    if (layers == 0) {
        return fail("the image has no pixel that is not transparent: ", job->name);
    }
    if (layers * cols > job->line_sprites) {   /* a sprite a color, side by side */
        warn(out, "%s: %d sprites on a line (%d colors, %d across); %d a line are shown",
             job->file, layers * cols, layers, cols, job->line_sprites);
    }
    size_t n = (size_t)layers * rows * cols * bytes;
    uint8_t *data = core_alloc_zero(n), *d = data;
    for (int l = 0; l < layers; l++) {
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++, d += bytes) {
                /* a 16 x 16's quarters: top left, bottom left, top right, bottom right */
                for (int i = 0; i < bytes; i++) {
                    int y = r * piece + i % 16, x0 = c * piece + i / 16 * 8;
                    for (int k = 0; k < 8; k++) {
                        if (color_at(job, x0 + k, y) == colors[l]) {
                            d[i] |= (uint8_t)(0x80u >> k);
                        }
                    }
                }
            }
        }
    }
    put_bytes(out, job->name, "_COLORS", colors, (size_t)layers);
    put_bytes(out, job->name, "_DATA", data, n);
    put_doc(job, out);
    put_image(job, out,
              "Image { w: %d, h: %d, layers: %d, pattern: %d, colors: %s_COLORS, data: %s_DATA }",
              cols, rows, layers, job->first, job->name, job->name);
    job->taken = (int)(n / 8);
    core_free(data);
    return true;
}

/* ---- The Master System: tiles of the sprites' palette (colors 1-15) */

static bool make_sms(Job *job, CoreStrBuf *out)
{
    const CorePicture *pic = job->pic;
    int ph = job->piece == 16 ? 16 : 8, cols = up(pic->width, 8) / 8;
    int rows = up(pic->height, ph) / ph;
    size_t n = (size_t)rows * cols * ph * 4;
    uint8_t *data = core_alloc_zero(n), *d = data;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            for (int line = 0; line < ph; line++, d += 4) {  /* 8 x 16: tile n above n + 1 */
                for (int k = 0; k < 8; k++) {
                    int color = color_at(job, c * 8 + k, r * ph + line);
                    for (int b = 0; color > 0 && b < 4; b++) {
                        if (color >> b & 1) {
                            d[b] |= (uint8_t)(0x80u >> k);
                        }
                    }
                }
            }
        }
    }
    put_bytes(out, job->name, "_DATA", data, n);
    put_doc(job, out);
    put_image(job, out, "Image { w: %d, h: %d, tile: %d, data: %s_DATA }", cols, rows,
              job->first, job->name);
    job->taken = (int)(n / 32);
    core_free(data);
    return true;
}

/* ---- The NES and the Game Boy: tiles of a sprites' palette (colors 1-3), the NES's bit 0's 8
 * lines then bit 1's, the Game Boy's each line's bits 0 and 1 (`line_bytes` 2: where bit b of a
 * line is, b * 8 or b); 8 x 16, tile n above n + 1 */

static bool make_two_bits(Job *job, CoreStrBuf *out, bool line_bytes)
{
    const CorePicture *pic = job->pic;
    int ph = job->piece == 16 ? 16 : 8, cols = up(pic->width, 8) / 8;
    int rows = up(pic->height, ph) / ph;
    size_t n = (size_t)rows * cols * ph * 2;
    uint8_t *data = core_alloc_zero(n), *d = data;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            for (int line = 0; line < ph; line++) {
                uint8_t *t = d + (line / 8) * 16 + (line % 8) * (line_bytes ? 2 : 1);
                for (int k = 0; k < 8; k++) {
                    int color = color_at(job, c * 8 + k, r * ph + line);
                    for (int b = 0; color > 0 && b < 2; b++) {
                        if (color >> b & 1) {
                            t[line_bytes ? b : b * 8] |= (uint8_t)(0x80u >> k);
                        }
                    }
                }
            }
            d += ph * 2;
        }
    }
    put_bytes(out, job->name, "_DATA", data, n);
    put_doc(job, out);
    put_image(job, out, "Image { w: %d, h: %d, tile: %d, data: %s_DATA, attributes: %d }", cols,
              rows, job->first, job->name, job->palette);
    job->taken = (int)(n / 16);
    core_free(data);
    return true;
}

static bool make_nes(Job *job, CoreStrBuf *out)
{
    return make_two_bits(job, out, false);
}

static bool make_gb(Job *job, CoreStrBuf *out)
{
    return make_two_bits(job, out, true);
}

/* ---- The SNES: tiles of a sprites' palette (colors 1-15), 8 x 8: each line's bits 0 and 1,
 * then each line's bits 2 and 3. Pieces of 16 x 16 (lib/snes's SNES_IMAGE_LARGE): each its four
 * tiles, top left, top right, bottom left, bottom right; in the VRAM tiles n, n + 1, n + 16 and
 * n + 17, the next piece n + 2, or n + 18 past the tiles' row of 16 */

enum { SNES_IMAGE_LARGE = 0x08 };

static bool make_snes(Job *job, CoreStrBuf *out)
{
    const CorePicture *pic = job->pic;
    int piece = job->piece, cols = up(pic->width, piece) / piece;
    int rows = up(pic->height, piece) / piece, tiles = piece / 8 * (piece / 8);
    size_t n = (size_t)rows * cols * tiles * 32;
    if (piece == 16 && (job->first & 0x11) != 0) {
        return fail("--first: a piece of 16 x 16's first tile (its bits 0 and 4 clear)", NULL);
    }
    uint8_t *data = core_alloc_zero(n), *d = data;
    for (int p = 0; p < rows * cols * tiles; p++, d += 32) {
        int cell = p / tiles, quarter = p % tiles;
        int x0 = cell % cols * piece + quarter % 2 * 8, y0 = cell / cols * piece + quarter / 2 * 8;
        for (int line = 0; line < 8; line++) {
            for (int k = 0; k < 8; k++) {
                int color = color_at(job, x0 + k, y0 + line);
                for (int b = 0; color > 0 && b < 4; b++) {
                    if (color >> b & 1) {
                        d[(b >> 1) * 16 + line * 2 + (b & 1)] |= (uint8_t)(0x80u >> k);
                    }
                }
            }
        }
    }
    put_bytes(out, job->name, "_DATA", data, n);
    put_doc(job, out);
    put_image(job, out, "Image { w: %d, h: %d, tile: %d, data: %s_DATA, attributes: %d }", cols,
              rows, job->first, job->name, piece == 16 ? SNES_IMAGE_LARGE : 0);
    /* the tiles to the next piece's first (each piece's from the tile after its last 8 x 8) */
    int next = job->first;
    for (int c = 0; piece == 16 && c < rows * cols; c++) {
        next += (next + 2) % 16 == 0 ? 18 : 2;
    }
    job->taken = piece == 16 ? next - job->first : (int)(n / 32);
    core_free(data);
    return true;
}

/* ---- The SNES's backgrounds: the image cut in cells of 8 x 8, each a tile of `bpp` bits (2, 4
 * or 8: each line's bits 0 and 1, then 2 and 3...), a tile the same as another's or its
 * mirror's (across, down, both) not repeated; the map a cell a word (its tile from `first`, its
 * palette, its mirrors), a row after another */

enum { SNES_TILES = 1024, SNES_FLIP_X = 0x4000, SNES_FLIP_Y = 0x8000 };

/* cell (cx, cy)'s pixels' colors (0 transparent), mirrored by flip's SNES_FLIP_ bits */
static void snes_cell(const Job *job, int cx, int cy, int flip, uint8_t px[64])
{
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int c = color_at(job, cx * 8 + (flip & SNES_FLIP_X ? 7 - x : x),
                             cy * 8 + (flip & SNES_FLIP_Y ? 7 - y : y));
            px[y * 8 + x] = (uint8_t)(c > 0 ? c : 0);
        }
    }
}

static bool make_snes_background(Job *job, CoreStrBuf *out)
{
    static const int FLIPS[] = { 0, SNES_FLIP_X, SNES_FLIP_Y, SNES_FLIP_X | SNES_FLIP_Y };
    int cols = up(job->pic->width, 8) / 8, rows = up(job->pic->height, 8) / 8, size = 8 * job->bpp;
    uint8_t(*tiles)[64] = core_alloc(sizeof *tiles * (size_t)cols * (size_t)rows);
    uint16_t *map = core_alloc(sizeof *map * (size_t)cols * (size_t)rows);
    int n = 0;
    for (int cell = 0; cell < cols * rows; cell++) {
        uint8_t px[64];
        int t = n, flip = 0;
        for (size_t f = 0; f < CORE_ARRAY_COUNT(FLIPS) && t == n; f++) {
            snes_cell(job, cell % cols, cell / cols, FLIPS[f], px);
            for (t = 0; t < n && memcmp(tiles[t], px, 64) != 0; t++) {
            }
            flip = FLIPS[f];
        }
        if (t == n) {   /* (a new one: as it is) */
            snes_cell(job, cell % cols, cell / cols, 0, tiles[n++]);
            flip = 0;
        }
        map[cell] = (uint16_t)((job->first + t) | job->cell_palette << 10 | flip);
    }
    if (job->first + n > SNES_TILES) {
        fprintf(stderr, "imgconv: %s: %d tiles from %d, past the %d there are\n", job->name, n,
                job->first, SNES_TILES);
        core_free(tiles), core_free(map);
        return false;
    }
    uint8_t *data = core_alloc_zero((size_t)n * (size_t)size);
    for (int t = 0; t < n; t++) {
        for (int i = 0; i < 64; i++) {
            for (int b = 0; b < job->bpp; b++) {
                if (tiles[t][i] >> b & 1) {
                    data[t * size + (b >> 1) * 16 + i / 8 * 2 + (b & 1)] |=
                        (uint8_t)(0x80u >> (i % 8));
                }
            }
        }
    }
    put_bytes(out, job->name, "_TILES", data, (size_t)n * (size_t)size);
    put_doc(job, out);
    core_strbuf_append_fmt(out, "const %s_MAP: word[%d] = [", job->name, cols * rows);
    for (int i = 0; i < cols * rows; i++) {
        core_strbuf_append_fmt(out, "%s0x%04X", i % 8 ? ", " : i ? ",\n    " : "\n    ", map[i]);
    }
    core_strbuf_append_cstr(out, "\n]\n");
    core_strbuf_append_fmt(out, "const %s_W = %d\nconst %s_H = %d\n", job->name, cols, job->name,
                           rows);
    job->taken = n;
    core_free(tiles), core_free(map), core_free(data);
    return true;
}

/* ---- The C64: shapes of 24 x 21 pixels, 64 bytes each (63 and one unused), by rows of the
 * image's pieces; hires (one color) or multicolor (pairs: 01 and 11 the shared colors, 10 its
 * own) */

/* the distinct colors of an image's pixels, a bit each; *n how many */
static unsigned c64_colors_of(const Job *job, int *n)
{
    unsigned set = 0;
    for (int y = 0; y < job->pic->height; y++) {
        for (int x = 0; x < job->pic->width; x++) {
            int c = color_at(job, x, y);
            set |= c >= 0 ? 1u << c : 0u;
        }
    }
    *n = 0;
    for (int c = 0; c < (int)C64_COLORS; c++) {
        *n += (int)(set >> c & 1u);
    }
    return set;
}

/* a multicolor pair's color: its left pixel's, or its right one's when that is transparent */
static int c64_pair(const Job *job, int x, int y)
{
    int c = color_at(job, x, y);
    return c >= 0 ? c : color_at(job, x + 1, y);
}

/* a graphic of a bitmap (`hires`: a bit a pixel, black 0) or of a multicolor one (two bits, each
 * color's pen): the C64's (--screen-mode 3, 4), the Atari's (2, 3) */
static bool make_bitmap(Job *job, CoreStrBuf *out, bool hires)
{
    int per = hires ? 8 : 4, bits = 8 / per;
    int w = up(job->pic->width, per) / per, h = job->pic->height;
    bool masked = false;
    uint8_t *gfx = core_alloc_zero((size_t)w * h), *mask = core_alloc_zero((size_t)w * h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w * per; x++) {
            int c = color_at(job, x, y), shift = 8 - bits * (x % per + 1);
            size_t at = (size_t)y * w + x / per;
            if (c < 0) {
                masked = true;
                continue;
            }
            mask[at] |= (uint8_t)(((1 << bits) - 1) << shift);
            gfx[at] |= (uint8_t)((per == 8 ? c != 0 : job->pen_of[c]) << shift);
        }
    }
    put_graphic(job, out, w, h, gfx, mask, masked);
    core_strbuf_append_fmt(out, "const %s_W = %d\nconst %s_H = %d\nconst %s_MASKED = %s\n",
                           job->name, w, job->name, h, job->name, masked ? "true" : "false");
    core_free(gfx);
    core_free(mask);
    return true;
}

static bool make_c64(Job *job, CoreStrBuf *out)
{
    if (job->mode >= 3) {
        return make_bitmap(job, out, job->mode == 3);
    }
    const CorePicture *pic = job->pic;
    int cols = up(pic->width, 24) / 24, rows = up(pic->height, 21) / 21, n, own = -1;
    unsigned set = c64_colors_of(job, &n);
    bool multi = n > 1;
    for (int c = 0; c < (int)C64_COLORS; c++) {
        if (set >> c & 1u && (!multi || (c != job->shared[0] && c != job->shared[1]))) {
            if (multi && own >= 0) {
                return fail("more colors than a multicolor sprite has (its own and the two "
                            "shared): ", job->name);
            }
            own = c;
        }
    }
    own = own < 0 ? 0 : own;
    if (multi) {   /* a pair one pixel: its right one's color, where it differs, lost */
        int lost = 0;
        for (int y = 0; y < pic->height; y++) {
            for (int x = 0; x + 1 < pic->width; x += 2) {
                int a = color_at(job, x, y), b = color_at(job, x + 1, y);
                lost += a >= 0 && b >= 0 && a != b;
            }
        }
        if (lost) {
            warn(out, "%s: %d pairs of pixels of two colors; a multicolor pixel is 2 wide, its "
                      "left one's color", job->file, lost);
        }
    }
    size_t size = (size_t)rows * cols * 64;
    uint8_t *data = core_alloc_zero(size), *d = data;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++, d += 64) {
            for (int line = 0; line < 21; line++) {
                for (int k = 0; k < 24; k += multi ? 2 : 1) {
                    int x = c * 24 + k, y = r * 21 + line, bits = 0;
                    if (!multi) {
                        bits = color_at(job, x, y) >= 0;
                    } else {
                        int p = c64_pair(job, x, y);
                        bits = p < 0 ? 0 : p == job->shared[0] ? 1 : p == job->shared[1] ? 3 : 2;
                    }
                    d[line * 3 + k / 8] |= (uint8_t)(bits << (multi ? 6 - k % 8 : 7 - k % 8));
                }
            }
        }
    }
    put_bytes(out, job->name, "_DATA", data, size);
    put_doc(job, out);
    put_image(job, out,
              "Image { w: %d, h: %d, block: %d, data: %s_DATA, color: %d, multicolor: %s }",
              cols, rows, job->first, job->name, own, multi ? "true" : "false");
    job->taken = rows * cols;
    core_free(data);
    return true;
}

/* A machine's colors: `n` of them (RGB), color k the machine's k * step (the Atari's even
 * ones: GTIA's luma's bit 0 shows nothing), its functions' prefix. */
typedef struct {
    const uint32_t *rgb;
    int n, step;
    const char *prefix;
} Colors;

static const Colors C64_COLORS_OF = { C64_PALETTE, (int)C64_COLORS, 1, "c64" };

/* each pixel of the inputs the nearest of the machine's colors (its number) */
static void colors_nearest_of(const Colors *cs, Input *in, size_t n)
{
    for (size_t k = 0; k < n; k++) {
        int size = in[k].pic.width * in[k].pic.height;
        for (int i = 0; i < size; i++) {
            uint32_t p = in[k].pic.pixels[i];
            in[k].color[i] = (p >> 24) < 0x80u
                                 ? -1
                                 : (int16_t)(nearest(p & 0xFFFFFFu, cs->rgb, cs->n) * cs->step);
        }
    }
}

/* a bitmap's colors (the C64's, the Atari's): each pixel the nearest of the machine's; on the
 * multicolor bitmap (not `hires`) black pen 0, the other colors of all the images pens 1-3 by how
 * many pixels have them (X_PENS); false, said, with more */
static bool colors_bitmap(Job *job, const Colors *cs, bool hires, Input *in, size_t n,
                          const char *name, CoreStrBuf *out)
{
    long count[256] = { 0 };
    int pens[3] = { 0, 0, 0 }, used = 0;
    colors_nearest_of(cs, in, n);
    if (hires) {
        return true;
    }
    for (size_t k = 0; k < n; k++) {
        int size = in[k].pic.width * in[k].pic.height;
        for (int i = 0; i < size; i++) {
            count[in[k].color[i] > 0 ? in[k].color[i] : 0] += in[k].color[i] > 0;
        }
    }
    memset(job->pen_of, 0, sizeof job->pen_of);
    for (;;) {
        int most = 0;
        for (int c = 1; c < 256; c++) {
            most = count[c] > count[most] ? c : most;
        }
        if (count[most] == 0) {
            break;
        }
        if (used == 3) {
            return fail("more colors than the multicolor bitmap's pens (black and 3 others): ",
                        name);
        }
        job->pen_of[most] = used + 1;
        pens[used++] = most;
        count[most] = 0;
    }
    core_strbuf_append_fmt(out, "/// the colors of pens 1-3: %s_set_pen_color(1, %s_PENS[0])...\n"
                                "const %s_PENS: byte[3] = [%d, %d, %d]\n",
                           cs->prefix, name, name, pens[0], pens[1], pens[2]);
    return true;
}

/* the C64's colors: each pixel the nearest of the 16; the two colors all the multicolor images'
 * pairs have most, shared (job->shared), as X_SPRITE_COLORS when there are such images */
static void colors_c64(Job *job, Input *in, size_t n, const char *name, CoreStrBuf *out)
{
    long count[C64_COLORS] = { 0 };
    bool any = false;
    for (size_t k = 0; k < n; k++) {
        int used;
        colors_nearest_of(&C64_COLORS_OF, &in[k], 1);
        job->pic = &in[k].pic;
        job->color = in[k].color;
        c64_colors_of(job, &used);
        if (used < 2) {
            continue;
        }
        any = true;
        for (int y = 0; y < job->pic->height; y++) {
            for (int x = 0; x < job->pic->width; x += 2) {
                int c = c64_pair(job, x, y);
                count[c >= 0 ? c : 0] += c >= 0;
            }
        }
    }
    for (int s = 0; s < 2; s++) {
        job->shared[s] = -1;
        for (int c = 0; c < (int)C64_COLORS; c++) {
            if (c != job->shared[0] && (job->shared[s] < 0 || count[c] > count[job->shared[s]])) {
                job->shared[s] = c;
            }
        }
    }
    if (any) {
        core_strbuf_append_fmt(out, "/// the colors the multicolor images share: "
                                    "c64_set_mob_colors(%s_SPRITE_COLORS[0], "
                                    "%s_SPRITE_COLORS[1])\n",
                               name, name);
        core_strbuf_append_fmt(out, "const %s_SPRITE_COLORS: byte[2] = [%d, %d]\n", name,
                               job->shared[0], job->shared[1]);
    }
}

/* ---- The Atari: images of players, 8 pixels (color clocks) a byte, a byte a line of each,
 * one color; or a bitmap's graphic (--screen-mode 2, 3) */

static bool make_atari(Job *job, CoreStrBuf *out)
{
    if (job->mode >= 2) {
        return make_bitmap(job, out, job->mode == 2);
    }
    const CorePicture *pic = job->pic;
    int w = up(pic->width, 8) / 8, h = pic->height, colors = 0, own = 0;
    long count[256] = { 0 };
    uint8_t *data = core_alloc_zero((size_t)w * (size_t)h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < pic->width; x++) {
            int c = color_at(job, x, y);
            if (c >= 0) {
                colors += count[c]++ == 0;
                own = count[c] > count[own] ? c : own;
                data[y * w + x / 8] |= (uint8_t)(0x80u >> (x % 8));
            }
        }
    }
    if (colors > 1) {
        warn(out, "%s: %d colors; a player is of one, the most used", job->file, colors);
    }
    put_bytes(out, job->name, "_DATA", data, (size_t)w * (size_t)h);
    put_doc(job, out);
    put_image(job, out, "Image { w: %d, h: %d, data: %s_DATA, color: %d }", w, h, job->name,
              own);
    core_free(data);
    return true;
}

/* ---- Each family's maker; the machines' palettes */

/* How a background's tile of 8 x 8 is kept (--tiles): its pixels' bits (0: by --bpp) and
 * where bit b of line y goes in its bytes. */
typedef enum {
    TILES_NONE,
    TILES_MODE4,
    TILES_NES,
    TILES_SNES,
    TILES_GB,
    TILES_TMS,
    TILES_C64,
    TILES_ATARI
} TileForm;

/* a family's maker, and its patterns or tiles for sprites (0: none, the image drawn from the
 * RAM), what it calls them and the first by default; its backgrounds' maker (--background; NULL
 * none yet) and the bits of their tiles it takes (--bpp; 0: none to choose); its background
 * tiles' form (--tiles) and how many there are; its bitmap's graphics' --screen-mode (its
 * multicolor bitmap's the next; 0 none); by Z51Family */
static const struct {
    Maker make;
    int units;
    const char *what;
    int first;
    Maker background;
    uint16_t bpps;   /* bit n: n bits a pixel */
    TileForm tiles;
    int tile_units;
    int bitmap;
} FAMILIES[] = {
    { make_zx, 0, NULL, 0, NULL, 0, TILES_NONE, 0, 0 },
    { make_cpc, 0, NULL, 0, NULL, 0, TILES_NONE, 0, 0 },
    { make_msx, 256, "patterns", 0, NULL, 0, TILES_TMS, 256, 0 },
    { make_sms, 256, "sprite tiles", 0, NULL, 0, TILES_MODE4, 448, 0 },
    { make_sms, 256, "sprite tiles", 0, NULL, 0, TILES_MODE4, 448, 0 },   /* the Game Gear's */
    { make_msx, 256, "patterns", 0, NULL, 0, TILES_TMS, 256, 0 },   /* the SG-1000's: TMS9918 */
    { make_msx, 256, "patterns", 0, NULL, 0, TILES_TMS, 256, 0 },   /* the ColecoVision's too */
    { make_nes, 256, "sprite tiles", 0, NULL, 0, TILES_NES, 256, 0 },
    { make_c64, 255, "shape blocks", 64, NULL, 0, TILES_C64, 256, 3 },   /* D000h on */
    { make_snes, 512, "sprite tiles", 0, make_snes_background, 1 << 2 | 1 << 4 | 1 << 8,
      TILES_SNES, SNES_TILES, 0 },
    { NULL, 0, NULL, 0, NULL, 0, TILES_NONE, 0, 0 },   /* the ZX81: no images (blocks of text) */
    { make_atari, 0, NULL, 0, NULL, 0, TILES_ATARI, 128, 2 },   /* players: drawn from the RAM */
    { make_gb, 256, "sprite tiles", 0, NULL, 0, TILES_GB, 256, 0 },
};

CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(FAMILIES) == Z51_FAMILY_COUNT, families_by_family);

/* A machine's palette: the colors it has, where a Palette's colors start (its `first` for color
 * 0), each color's RGB and its bytes in the program; `rgb` NULL: none (the Spectrum, the
 * MSX1); how many of its colors a palette file's set from 0 (a Palette's n a byte: the SNES's
 * 256 but one). */
typedef struct {
    int colors, first, slots;
    uint32_t (*rgb)(int c);
    void (*bytes)(int c, CoreStrBuf *out);
} PaletteForm;

static uint32_t cpc_rgb(int c)
{
    return cpc_color_rgb(cpc_firmware_colors[c]);
}

static uint32_t sega_rgb(int c)
{
    return tms_sega_rgb((unsigned)c);
}

static void byte_of(int c, CoreStrBuf *out)   /* the CPC's 0-26, the Master System's BBGGRR */
{
    core_strbuf_append_char(out, (char)c);
}

static uint32_t gg_rgb(int c)
{
    return tms_gg_rgb((unsigned)c);
}

static void gg_bytes(int c, CoreStrBuf *out)   /* GGGGRRRR, then 0000BBBB */
{
    core_strbuf_append_char(out, (char)(c & 0xFF));
    core_strbuf_append_char(out, (char)(c >> 8));
}

static uint32_t v9938_rgb(int c)   /* GGGRRRBBB, the levels evenly apart */
{
    uint32_t r = (uint32_t)(c >> 3 & 7) * 255u / 7u, g = (uint32_t)(c >> 6 & 7) * 255u / 7u;
    return r << 16 | g << 8 | (uint32_t)(c & 7) * 255u / 7u;
}

static void v9938_bytes(int c, CoreStrBuf *out)   /* 0RRR0BBB, then 00000GGG */
{
    core_strbuf_append_char(out, (char)((c >> 3 & 7) << 4 | (c & 7)));
    core_strbuf_append_char(out, (char)(c >> 6 & 7));
}

static uint32_t nes_rgb(int c)   /* the NTSC PPU's, as ride-nes shows it */
{
    static uint32_t rgb[NES_COLORS];
    if (rgb[0x30] == 0) {
        nes_color_table(&nes_ppu_2c02, rgb);
    }
    return rgb[c];
}

static void nes_byte(int c, CoreStrBuf *out)   /* a black always 0Fh (0Dh upsets some TVs) */
{
    core_strbuf_append_char(out, (char)(nes_rgb(c) == nes_rgb(0x0F) ? 0x0F : c));
}

static uint32_t snes_rgb(int c)   /* 15 bits: blue, green, red; each level of 31 */
{
    uint32_t r = (uint32_t)(c & 31) * 255u / 31u, g = (uint32_t)(c >> 5 & 31) * 255u / 31u;
    return r << 16 | g << 8 | (uint32_t)(c >> 10 & 31) * 255u / 31u;
}

static void snes_bytes(int c, CoreStrBuf *out)   /* its low byte, then its high */
{
    core_strbuf_append_char(out, (char)(c & 0xFF));
    core_strbuf_append_char(out, (char)(c >> 8));
}

static PaletteForm palette_form(const char *machine, Z51Family family)
{
    static const PaletteForm NONE = { 0, 0, 0, NULL, NULL },
                             CPC = { 27, 0, 16, cpc_rgb, byte_of },
                             SEGA = { 64, 16, 32, sega_rgb, byte_of },
                             GG = { 4096, 16, 32, gg_rgb, gg_bytes },
                             V9938 = { 512, 0, 16, v9938_rgb, v9938_bytes },
                             NES = { 64, 16, 32, nes_rgb, nes_byte },
                             SNES = { 32768, 128, 255, snes_rgb, snes_bytes },
                             GB = { 32768, 32, 64, snes_rgb, snes_bytes };   /* the Color's */
    return family == Z51_CPC             ? CPC
           : family == Z51_MASTER_SYSTEM ? SEGA
           : family == Z51_GAME_GEAR     ? GG
           : family == Z51_NES_FAMILY    ? NES
           : family == Z51_SNES_FAMILY   ? SNES
           : family == Z51_GAME_BOY      ? GB
           : strcmp(machine, "msx2") == 0 ? V9938
                                          : NONE;
}

/* an input's colors without a palette asked for: each pixel the machine's nearest */
static void colors_nearest(Z51Family family, const Job *job, Input *in)
{
    uint32_t rgbs[16];
    int n = 0, base = 0, size = in->pic.width * in->pic.height;
    if (family == Z51_CPC) {
        n = CPC_MODES[job->mode].pens;
        for (int p = 0; p < n; p++) {
            rgbs[p] = cpc_color_rgb(z51_cpc_firmware_inks[p]);
        }
    } else if (family == Z51_GAME_BOY) {   /* its 4 shades (a sprite's 1-3: 0 is transparent) */
        static const uint16_t SHADES[4] = { 0x7FFF, 0x56B5, 0x294A, 0x0000 };
        base = job->tiles ? 0 : 1, n = 4 - base;
        for (int c = 0; c < n; c++) {
            rgbs[c] = snes_rgb(SHADES[base + c]);
        }
    } else if (family != Z51_SPECTRUM) {   /* colors 1-15 (a background's tiles' 1-3 of 2 bits) */
        n = (job->background || job->tiles) && job->bpp == 2 ? 3 : 15, base = 1;
        for (int c = 0; c < n; c++) {
            rgbs[c] = FAMILIES[family].make == make_msx   /* a TMS9918's */
                          ? tms_tms9918_rgb((unsigned)c + 1u)
                      : family == Z51_GAME_GEAR ? tms_gg_rgb(z51_gg_tms_color(c + 1))
                                                  : tms_sega_rgb(z51_sms_tms_palette[c + 1]);
        }
    }
    for (int c = 0; c < n; c++) {
        in->shown[base + c] = rgbs[c];
    }
    if (family == Z51_SPECTRUM) {   /* (shown white on black) */
        in->attributes = true;
        in->shown[1] = 0xFFFFFFu;
    }
    for (int i = 0; i < size; i++) {
        uint32_t p = in->pic.pixels[i];
        if ((p >> 24) < 0x80u) {
            in->color[i] = -1;
        } else if (family == Z51_SPECTRUM) {
            in->color[i] = (p >> 16 & 0xFF) >= 0x40 || (p >> 8 & 0xFF) >= 0x40 ||
                           (p & 0xFF) >= 0x40;
        } else {
            in->color[i] = (int16_t)(base + nearest(p & 0xFFFFFFu, rgbs, n));
        }
    }
}

/* rgb as a machine of palettes shows it: the nearest of its colors */
static uint32_t machine_rgb(const PaletteForm *form, uint32_t rgb)
{
    uint32_t best = 0;
    long d = -1;
    for (int c = 0; c < form->colors; c++) {
        uint32_t m = form->rgb(c);
        long e = distance(rgb, m);
        if (d < 0 || e < d) {
            d = e, best = m;
        }
    }
    return best;
}

/* An image of indexes on a machine of palettes (D-144): each pixel's color the index of its
 * PNG's palette, or of the nearest of a palette file's colors, as a set_palette of those
 * colors shows it. A tile's colors are one of the machine's palettes of `per`: the Master
 * System's and the Game Gear's 2 of 16, the NES's 8 of 4 (a sprite's its attributes), the Game
 * Boy Color's 16 of 4 (its attributes), the SNES's of 4, 16 or 256; the CPC's pens and the
 * MSX2's 16 colors one. */
static int colors_per_palette(Z51Family family, const Job *job)
{
    return family == Z51_CPC                                          ? CPC_MODES[job->mode].pens
           : family == Z51_NES_FAMILY || family == Z51_GAME_BOY        ? 4
           : family == Z51_SNES_FAMILY && (job->background || job->tiles) ? 1 << job->bpp
                                                                      : 16;
}

/* input `in`'s colors as indexes: its PNG's, or (rgb: n colors) each pixel's nearest of them;
 * false, said, when they are of two of the machine's palettes, or past its one */
static bool colors_indexed(Z51Family family, const PaletteForm *form, const Job *job, Input *in,
                           const uint32_t *rgb, int n)
{
    int per = colors_per_palette(family, job), bank = -1, size = in->pic.width * in->pic.height;
    bool banks = family == Z51_MASTER_SYSTEM || family == Z51_GAME_GEAR ||
                 family == Z51_NES_FAMILY || family == Z51_SNES_FAMILY ||
                 family == Z51_GAME_BOY;
    for (int i = 0; i < size; i++) {
        uint32_t p = in->pic.pixels[i];
        if ((p >> 24) < 0x80u) {
            in->color[i] = -1;
            continue;
        }
        int index = rgb ? nearest(p & 0xFFFFFFu, rgb, n) : in->png.indices[i];
        if (!banks && index >= per) {
            fprintf(stderr, "imgconv: %s: color %d, past the %d there are\n", in->name, index,
                    per);
            return false;
        }
        if (index % per != 0) {   /* (color 0 of every palette alike: the transparent) */
            if (bank >= 0 && index / per != bank) {
                fprintf(stderr, "imgconv: %s: colors of two palettes of %d (%d and %d)\n",
                        in->name, per, bank * per, index / per * per);
                return false;
            }
            bank = index / per;
        }
        in->color[i] = (int16_t)(index % per);
    }
    if (family == Z51_NES_FAMILY || family == Z51_GAME_BOY) {   /* (the Color's 8 of each) */
        in->palette = bank < 0 ? 0 : bank & (family == Z51_NES_FAMILY ? 3 : 7);
    }
    for (int v = 0; v < per && v < 256; v++) {   /* as set_palette of those colors shows them */
        int index = (bank < 0 ? 0 : bank) * per + v;
        uint32_t c = rgb ? (index < n ? rgb[index] : 0) : in->png.colors[index & 255];
        in->shown[v] = machine_rgb(form, c & 0xFFFFFFu);
    }
    return true;
}

/* input `in`'s colors as indexes: its palette file's (--palette-file), else its PNG's */
static bool colors_indexed_of(Z51Family family, const PaletteForm *form, const Job *job,
                              Input *in)
{
    static uint32_t rgb[256];
    char *text = NULL;
    size_t size = 0;
    int n = 0;
    bool made;
    if (!in->opt.palette_file) {
        return colors_indexed(family, form, job, in, NULL, 0);
    }
    if (plat_file_read_all(in->opt.palette_file, &text, &size, NULL) != CORE_STATUS_OK) {
        return fail("cannot read ", in->opt.palette_file);
    }
    const char *why = palette_file_read(text, size, rgb, 256, &n);
    core_free(text);
    if (why) {
        fprintf(stderr, "imgconv: %s: %s\n", in->opt.palette_file, why);
        return false;
    }
    made = colors_indexed(family, form, job, in, rgb, n);
    return made;
}

/* How far a color may be from the one shown before it is told (D-144): 48 a channel. */
enum { SHOWN_FAR = 3 * 48 * 48, TOLD = 3 };

/* input `in`'s colors told where the machine does not show them as drawn (D-144): those it has
 * not (shown as its nearest, far from it) and those made one (two colors of the image the same
 * color of the machine's: the Spectrum's ink or paper, a pen, the sprites' palette's), each said
 * at most TOLD times */
static void check_colors(const Input *in, CoreStrBuf *out)
{
    enum { SEEN = 256 };
    uint32_t rgb[SEEN];
    int16_t color[SEEN];
    int seen = 0, size = in->pic.width * in->pic.height, far = 0, joined = 0;
    CoreStrBuf list;
    for (int i = 0; i < size && seen < SEEN; i++) {   /* its colors, each the machine's it is */
        uint32_t p = in->pic.pixels[i];
        int k = 0;
        if (in->color[i] < 0 || (p >> 24) < 0x80u) {
            continue;
        }
        while (k < seen && rgb[k] != (p & 0xFFFFFFu)) {
            k++;
        }
        if (k == seen) {
            rgb[seen] = p & 0xFFFFFFu, color[seen++] = in->color[i];
        }
    }
    core_strbuf_init(&list);
    for (int k = 0; k < seen && !in->attributes; k++) {
        uint32_t shown = in->shown[color[k] & 255];
        if (distance(rgb[k], shown) > SHOWN_FAR && far++ < TOLD) {
            core_strbuf_append_fmt(&list, "%s#%06X as #%06X", far > 1 ? ", " : "",
                                   (unsigned)rgb[k], (unsigned)shown);
        }
    }
    if (far) {
        warn(out, "%s: colors the machine has not, shown as its nearest: %s%s", in->file,
             list.data, far > TOLD ? ", ..." : "");
    }
    for (int k = 0; k < seen; k++) {
        for (int j = 0; j < k; j++) {
            if (color[j] != color[k]) {
                continue;
            }
            if (joined++ < TOLD) {
                if (in->attributes) {
                    warn(out, "%s: #%06X and #%06X both %s (a sprite's one color)", in->file,
                         (unsigned)rgb[j], (unsigned)rgb[k], color[k] ? "ink" : "paper");
                } else {
                    warn(out, "%s: #%06X and #%06X both shown as #%06X", in->file,
                         (unsigned)rgb[j], (unsigned)rgb[k], (unsigned)in->shown[color[k] & 255]);
                }
            }
            break;
        }
    }
    core_strbuf_fini(&list);
}

/* the inputs' colors made one palette (pal[c] color c's RGB, *count of them, the program's from
 * *from): their PNGs' indices, or the colors as they come, from 1; false past `most` */
static bool colors_palette(Input *in, size_t n, int most, uint32_t *pal, int *from, int *count)
{
    bool indexed = in[0].png.count > 0;
    *from = indexed ? 0 : 1;
    *count = *from;
    for (size_t k = 0; k < n; k++) {
        int size = in[k].pic.width * in[k].pic.height;
        if ((in[k].png.count > 0) != indexed) {
            return fail("all the PNGs with a palette, or none: ", in[k].name);
        }
        for (int i = 0; i < size; i++) {
            uint32_t p = in[k].pic.pixels[i], rgb = p & 0xFFFFFFu;
            int c;
            if ((p >> 24) < 0x80u) {
                in[k].color[i] = -1;
                continue;
            }
            if (indexed) {
                c = in[k].png.indices[i];
                if (c < *count && pal[c] != rgb) {
                    return fail("its palette is not the others': ", in[k].name);
                }
                for (int j = *count; j <= c && j < most; j++) {
                    pal[j] = in[k].png.colors[j] & 0xFFFFFFu;
                }
            } else {
                for (c = 1; c < *count && pal[c] != rgb; c++) {
                }
                if (c < most) {
                    pal[c] = rgb;
                }
            }
            if (c >= most) {
                fprintf(stderr, "imgconv: %s: more colors than the %d there are\n", in[k].name,
                        most);
                return false;
            }
            *count = c + 1 > *count ? c + 1 : *count;
            in[k].color[i] = (int16_t)c;
        }
    }
    return true;
}

/* NAME, a Palette (and NAME_COLORS, its bytes): colors from..count - 1 of pal, each the
 * machine's nearest (none: empty) */
static void put_palette(CoreStrBuf *out, const char *name, const PaletteForm *form,
                        const uint32_t *pal, int from, int count)
{
    if (form->rgb == NULL) {
        core_strbuf_append_fmt(out, "var %s = Palette { first: 0, n: 0, colors: (*byte)0 }\n",
                               name);
        return;
    }
    static uint32_t rgbs[32768];   /* (the SNES's every color) */
    CoreStrBuf bytes;
    core_strbuf_init(&bytes);
    for (int c = 0; c < form->colors; c++) {
        rgbs[c] = form->rgb(c);
    }
    for (int i = from; i < count; i++) {
        form->bytes(nearest(pal[i], rgbs, form->colors), &bytes);
    }
    put_bytes(out, name, "_COLORS", (const uint8_t *)bytes.data, bytes.len);
    core_strbuf_append_fmt(out, "var %s = Palette { first: %d, n: %d, colors: %s_COLORS }\n",
                           name, form->first + from, count - from, name);
    core_strbuf_fini(&bytes);
}

/* the job made of input `in`: its picture, its colors, its names and its options */
static void job_take(Job *job, const Input *in)
{
    job->pic = &in->pic;
    job->color = in->color;
    job->name = in->name;
    job->file = in->file;
    job->palette = in->palette;
    job->mode = in->opt.mode;
    job->piece = in->opt.piece;
    job->background = in->opt.background;
    job->bpp = in->opt.bpp;
    job->cell_palette = in->opt.cell_palette;
    job->tiles = in->opt.tiles;
}

/* the C64's tiles' colors: each pixel the nearest of the 16; the background's colors (BGCOL0,
 * and multicolor's BGCOL1 and BGCOL2) those all the tiles' pixels (multicolor: their pairs'
 * left ones) have most, a transparent pixel black: job->tile_shared, X_TILE_COLORS */
static void colors_c64_tiles(Job *job, Input *in, size_t n, const char *name, CoreStrBuf *out)
{
    long count[C64_COLORS] = { 0 };
    int shared = 0;
    for (size_t k = 0; k < n; k++) {
        int size = in[k].pic.width * in[k].pic.height;
        if (!in[k].opt.tiles || in[k].colored) {
            continue;
        }
        shared = in[k].opt.mode == 1 ? 3 : 1;
        colors_nearest_of(&C64_COLORS_OF, &in[k], 1);
        for (int i = 0; i < size; i += shared == 3 ? 2 : 1) {
            int c = in[k].color[i];
            if (shared == 3 && c < 0 && (i + 1) % in[k].pic.width != 0) {
                c = in[k].color[i + 1];
            }
            count[c < 0 ? 0 : c]++;
        }
    }
    if (shared == 0) {
        return;
    }
    for (int s = 0; s < 3; s++) {
        int most = -1;
        for (int c = 0; c < (int)C64_COLORS && s < shared; c++) {
            bool taken = (s > 0 && c == job->tile_shared[0]) || (s > 1 && c == job->tile_shared[1]);
            if (!taken && (most < 0 || count[c] > count[most])) {
                most = c;
            }
        }
        job->tile_shared[s] = most < 0 ? 0 : most;
    }
    core_strbuf_append_fmt(out, "/// the background's colors the tiles share: "
                                "c64_set_background(%s_TILE_COLORS[0])%s\n",
                           name, shared == 3 ? ", c64_set_background_color(1, ...[1]), (2, ...[2])"
                                             : "");
    put_bytes(out, name, "_TILE_COLORS", (const uint8_t[]){ (uint8_t)job->tile_shared[0],
                                                           (uint8_t)job->tile_shared[1],
                                                           (uint8_t)job->tile_shared[2] },
              (size_t)shared);
}

/* The Atari's tiles' colors: each pixel GTIA's nearest; the pens' (COLBK, COLPF0-2) the four
 * all the tiles' pairs (their left pixels; a transparent one black) have most, the most used
 * pen 0: job->tile_shared, X_TILE_COLORS */
static void colors_atari_tiles(Job *job, const Colors *cs, Input *in, size_t n, const char *name,
                               CoreStrBuf *out)
{
    long count[256] = { 0 };
    bool any = false;
    for (size_t k = 0; k < n; k++) {
        int size = in[k].pic.width * in[k].pic.height;
        if (!in[k].opt.tiles || in[k].colored) {
            continue;
        }
        any = true;
        colors_nearest_of(cs, &in[k], 1);
        for (int i = 0; i < size; i += 2) {
            int c = in[k].color[i];
            if (c < 0 && (i + 1) % in[k].pic.width != 0) {
                c = in[k].color[i + 1];
            }
            count[c < 0 ? 0 : c]++;
        }
    }
    if (!any) {
        return;
    }
    for (int s = 0; s < 4; s++) {
        int most = -1;
        for (int c = 0; c < 256; c++) {
            bool taken = false;
            for (int k = 0; k < s; k++) {
                taken = taken || c == job->tile_shared[k];
            }
            if (!taken && (most < 0 || count[c] > count[most])) {
                most = c;
            }
        }
        job->tile_shared[s] = most;
    }
    core_strbuf_append_fmt(out, "/// the pens' colors the tiles share: atari_set_pen_color(0, "
                                "%s_TILE_COLORS[0]) to (3, ...[3])\n",
                           name);
    put_bytes(out, name, "_TILE_COLORS", (const uint8_t[]){ (uint8_t)job->tile_shared[0],
                                                           (uint8_t)job->tile_shared[1],
                                                           (uint8_t)job->tile_shared[2],
                                                           (uint8_t)job->tile_shared[3] },
              4);
}

/* The Atari's colors: GTIA's 128 (PAL's), its luma's even steps. */
static uint32_t atari_rgb[ATARI_COLORS / 2];
static const Colors ATARI_COLORS_OF = { atari_rgb, (int)ATARI_COLORS / 2, 2, "atari" };

/* the C64's or the Atari's colors of the inputs not colored by a palette: their bitmaps'
 * (`bitmap`) or their sprites', together (the pens, the C64's shared colors: of all of them,
 * named `name`); the Atari's players' each pixel the nearest of its colors */
static bool colors_of(Job *job, Z51Family family, Input *in, size_t n, bool bitmap,
                      const char *name, CoreStrBuf *out)
{
    CoreArray some;
    bool done = true;
    int from = FAMILIES[family].bitmap;
    const Colors *cs = family == Z51_C64_FAMILY ? &C64_COLORS_OF : &ATARI_COLORS_OF;
    core_array_init(&some, sizeof(Input));
    for (size_t k = 0; k < n; k++) {
        if (!in[k].colored && !in[k].opt.tiles && (in[k].opt.mode >= from) == bitmap) {
            *(Input *)core_array_push(&some) = in[k];   /* (its colors through its pointer) */
            job->mode = in[k].opt.mode;
        }
    }
    if (some.count > 0) {
        if (bitmap) {
            done = colors_bitmap(job, cs, job->mode == from, (Input *)some.data, some.count,
                                 name, out);
        } else if (family != Z51_C64_FAMILY) {
            colors_nearest_of(cs, (Input *)some.data, some.count);
        } else {
            colors_c64(job, (Input *)some.data, some.count, name, out);
        }
    }
    core_array_fini(&some);
    return done;
}

/* the tile of 8 x 8 at (x0, y0) of the job's picture in `form` (`bits` a pixel) into `d` */
static void put_tile(const Job *job, TileForm form, int bits, int x0, int y0, uint8_t *d)
{
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int c = color_at(job, x0 + x, y0 + y);
            for (int b = 0; c > 0 && b < bits; b++) {
                if (c >> b & 1) {
                    int at = form == TILES_MODE4 ? y * 4 + b       /* each line's 4 bits */
                             : form == TILES_NES ? b * 8 + y       /* bit 0's lines, bit 1's */
                                                 : (b >> 1) * 16 + y * 2 + (b & 1);   /* (GB) */
                    d[at] |= (uint8_t)(0x80u >> x);
                }
            }
        }
    }
}

/* ---- The TMS9918's and the C64's tiles: characters of 8 x 8, a bit a pixel (the C64's
 * multicolor ones two bits a pair), and their colors */

/* the color of `a` and `b` nearer to color c as the input shows them */
static int nearer(const Input *in, int c, int a, int b)
{
    return distance(in->shown[c & 255], in->shown[a & 255]) <=
                   distance(in->shown[c & 255], in->shown[b & 255])
               ? a
               : b;
}

/* pixel (x, y)'s color for a character, `none` where it is transparent */
static int char_color(const Input *in, int x, int y, int none)
{
    int c = x < in->pic.width && y < in->pic.height ? in->color[y * in->pic.width + x] : -1;
    return c < 0 ? none : c;
}

/* pixel (x, y)'s color made c (0 the TMS9918's transparent one: shown so) */
static void char_set(Input *in, int x, int y, int c, bool tms)
{
    if (x < in->pic.width && y < in->pic.height) {
        in->color[y * in->pic.width + x] = (int16_t)(tms && c == 0 ? -1 : c);
    }
}

/* The TMS9918's two colors of the pixels from (x0, y0), 8 across and `h` down (a line in mode
 * 2, a tile in mode 1): the most used and the next (0, the transparent one, the 0s' where it
 * is one); another's pixels the nearer of the two, which `extra` counts. Their pattern's lines
 * into `pattern`, the pixels made those colors; the colors' byte (the 1s' high nibble). */
static uint8_t tms_char(Input *in, int x0, int y0, int h, uint8_t *pattern, int *extra)
{
    int count[16] = { 0 }, a = -1, b = -1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < 8; x++) {
            count[char_color(in, x0 + x, y0 + y, 0) & 15]++;
        }
    }
    for (int c = 0; c < 16; c++) {
        if (count[c] && (a < 0 || count[c] > count[a])) {
            a = c;
        }
    }
    for (int c = 0; c < 16; c++) {
        if (count[c] && c != a && (b < 0 || count[c] > count[b])) {
            b = c;
        }
    }
    int fg = b < 0 ? a : b, bg = b < 0 ? 0 : a;
    if (fg == 0) {   /* (the transparent one the 0s') */
        fg = bg, bg = 0;
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < 8; x++) {
            int c = char_color(in, x0 + x, y0 + y, 0);
            if (c != fg && c != bg) {
                ++*extra;
                c = nearer(in, c, fg, bg);
            }
            if (c == fg && fg != bg) {
                pattern[y] |= (uint8_t)(0x80u >> x);
            }
            char_set(in, x0 + x, y0 + y, c, true);
        }
    }
    return (uint8_t)(fg << 4 | bg);
}

/* The C64's character from (x0, y0): its own color besides those it shares (job->tile_shared:
 * the background's; multicolor's 3), the most used other; another's pixels the nearer of them,
 * which `extra` counts. Multicolor (pairs, the left pixel's color): bits 00 the background,
 * 01 and 10 the shared 1 and 2, 11 its own, one of the first 8 (the color RAM's 8-15 say a
 * multicolor cell). Its lines into `pattern`, the pixels made those colors; its color RAM's. */
static uint8_t c64_char(const Job *job, Input *in, int x0, int y0, uint8_t *pattern, int *extra)
{
    bool multi = job->mode == 1;
    int step = multi ? 2 : 1, shared = multi ? 3 : 1, count[C64_COLORS] = { 0 }, own = -1;
    const int *s = job->tile_shared;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x += step) {
            int c = char_color(in, x0 + x, y0 + y, s[0]);
            if (multi && char_color(in, x0 + x, y0 + y, -1) < 0) {   /* (as c64_pair) */
                c = char_color(in, x0 + x + 1, y0 + y, s[0]);
            }
            count[c]++;
        }
    }
    for (int c = 0; c < (int)C64_COLORS; c++) {
        bool common = c == s[0] || (multi && (c == s[1] || c == s[2]));
        if (!common && count[c] && (own < 0 || count[c] > count[own])) {
            own = c;
        }
    }
    if (own < 0) {
        own = multi ? 0 : s[0];
    } else if (multi && own >= 8) {   /* the nearest of the first 8 */
        long best = -1;
        int to = 0;
        for (int c = 0; c < 8; c++) {
            long d = distance(C64_PALETTE[own], C64_PALETTE[c]);
            if (best < 0 || d < best) {
                best = d, to = c;
            }
        }
        *extra += count[own];
        count[to] += count[own];
        own = to;
    }
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x += step) {
            int c = char_color(in, x0 + x, y0 + y, s[0]), bits = -1;
            if (multi && char_color(in, x0 + x, y0 + y, -1) < 0) {
                c = char_color(in, x0 + x + 1, y0 + y, s[0]);
            }
            for (int k = 0; k <= shared && bits < 0; k++) {
                bits = (k < shared ? s[k] : own) == c ? (k < shared ? k : 3) : -1;
            }
            if (bits < 0) {   /* the nearest of those it can show */
                long best = -1;
                ++*extra;
                for (int k = 0; k <= shared; k++) {
                    long d = distance(C64_PALETTE[c], C64_PALETTE[k < shared ? s[k] : own]);
                    if (best < 0 || d < best) {
                        best = d, bits = k < shared ? k : 3;
                    }
                }
            }
            c = bits == 3 ? own : s[bits];
            pattern[y] |= (uint8_t)(multi ? bits << (6 - x) : (bits != 0) << (7 - x));
            for (int k = 0; k < step; k++) {
                char_set(in, x0 + x + k, y0 + y, c, false);
            }
        }
    }
    return (uint8_t)(multi ? 8 | own : own);
}

/* The Atari's character (ANTIC's mode 4) from (x0, y0): pairs (the left pixel's color, as the
 * C64's multicolor ones), bits 00-11 the pens the tiles share (job->tile_shared: COLBK,
 * COLPF0-2); another color's pixels the nearest of them, which `extra` counts. Its lines into
 * `pattern`, the pixels made those colors. */
static void atari_char(const Job *job, Input *in, int x0, int y0, uint8_t *pattern, int *extra)
{
    const int *s = job->tile_shared;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x += 2) {
            int c = char_color(in, x0 + x, y0 + y, -1), bits = -1;
            c = c < 0 ? char_color(in, x0 + x + 1, y0 + y, s[0]) : c;
            for (int k = 0; k < 4 && bits < 0; k++) {
                bits = s[k] == c ? k : -1;
            }
            if (bits < 0) {
                long best = -1;
                ++*extra;
                for (int k = 0; k < 4; k++) {
                    long d = distance(in->shown[c & 255], in->shown[s[k] & 255]);
                    if (best < 0 || d < best) {
                        best = d, bits = k;
                    }
                }
            }
            pattern[y] |= (uint8_t)(bits << (6 - x));
            char_set(in, x0 + x, y0 + y, s[bits], false);
            char_set(in, x0 + x + 1, y0 + y, s[bits], false);
        }
    }
}

/* input `in`'s tiles of 8 x 8 (`n`, `per` a cell of `cols` across, cw x ch pixels) as the
 * TMS9918's, the C64's or the Atari's characters, from *next: NAME_TILES (8 bytes each) and
 * NAME_COLORS (the TMS9918's mode 2: a byte a line; its mode 1 and the C64: a byte a tile; the
 * Atari: none, its pens shared); warned where the machine cannot show them as drawn (`in` made
 * what it shows) */
static void make_char_tiles(Job *job, TileForm form, Input *in, int n, int per, int cols, int cw,
                            int ch, int first, CoreStrBuf *out)
{
    bool lines = form == TILES_TMS && job->mode == 2;
    int extra = 0, mixed = -1;
    uint8_t *data = core_alloc_zero((size_t)n * 8), *colors = core_alloc((size_t)n * 8);
    int group[32];
    for (int g = 0; g < 32; g++) {
        group[g] = -1;
    }
    for (int t = 0; t < n; t++) {
        int cell = t / per, k = t % per;
        int x0 = cell % cols * cw + k % (cw / 8) * 8, y0 = cell / cols * ch + k / (cw / 8) * 8;
        if (form == TILES_C64) {
            colors[t] = c64_char(job, in, x0, y0, &data[t * 8], &extra);
        } else if (form == TILES_ATARI) {
            atari_char(job, in, x0, y0, &data[t * 8], &extra);
        } else if (lines) {
            for (int y = 0; y < 8; y++) {
                colors[t * 8 + y] = tms_char(in, x0, y0 + y, 1, &data[t * 8 + y], &extra);
            }
        } else {   /* mode 1: a color byte a group of 8 tiles */
            int g = (first + t) >> 3;
            colors[t] = tms_char(in, x0, y0, 8, &data[t * 8], &extra);
            if (group[g] >= 0 && group[g] != colors[t] && mixed < 0) {
                mixed = first + t;
            }
            group[g] = colors[t];
        }
    }
    if (extra) {
        const char *what = form == TILES_C64     ? "C64's characters"
                           : form == TILES_ATARI ? "Atari's tiles (4 pens)"
                           : lines               ? "TMS9918's lines of 8"
                                                 : "TMS9918's mode 1";
        warn(out, "%s: %d pixels of colors the %s cannot show there, shown as the nearest",
             in->file, extra, what);
    }
    if (mixed >= 0) {
        warn(out, "%s: tile %d's colors differ from its group's (mode 1: tiles %d-%d share theirs)",
             in->file, mixed, mixed & ~7, (mixed & ~7) + 7);
    }
    put_bytes(out, in->name, "_TILES", data, (size_t)n * 8);
    if (form != TILES_ATARI) {
        put_bytes(out, in->name, "_COLORS", colors, (size_t)n * (lines ? 8 : 1));
    }
    core_free(data);
    core_free(colors);
}

/* input `in` made a background's tiles (--tiles): its cells (--cell, 8 x 8 by default), a row
 * after another, each its tiles of 8 x 8 a row after another, from *next of the background's
 * tiles (moved past them): NAME_TILES, NAME_TILE the first, NAME_CELL a cell's tiles,
 * NAME_COUNT the cells; the NES's NAME_ATTRIBUTES, its palette */
static bool make_tiles(Job *job, Z51Family family, Input *in, int *next, CoreStrBuf *out)
{
    TileForm form = FAMILIES[family].tiles;
    int cw = in->opt.cell_w ? in->opt.cell_w : 8, ch = in->opt.cell_h ? in->opt.cell_h : 8;
    if (cw % 8 || ch % 8) {
        return fail("--cell: whole tiles of 8 x 8 with --tiles: ", in->name);
    }
    job_take(job, in);
    int bits = form == TILES_MODE4                    ? 4
               : form == TILES_NES || form == TILES_GB ? 2
                                                       : job->bpp,
        size = 8 * bits;
    int cols = up(in->pic.width, cw) / cw, rows = up(in->pic.height, ch) / ch;
    int per = cw / 8 * (ch / 8), n = cols * rows * per;
    if (*next + n > FAMILIES[family].tile_units) {
        fprintf(stderr, "imgconv: %s: %d tiles from %d, past the %d there are\n", in->name, n,
                *next, FAMILIES[family].tile_units);
        return false;
    }
    if (form == TILES_TMS || form == TILES_C64 || form == TILES_ATARI) {
        make_char_tiles(job, form, in, n, per, cols, cw, ch, *next, out);
    } else {
        uint8_t *data = core_alloc_zero((size_t)n * (size_t)size), *d = data;
        for (int cell = 0; cell < cols * rows; cell++) {
            for (int t = 0; t < per; t++, d += size) {
                put_tile(job, form, bits, cell % cols * cw + t % (cw / 8) * 8,
                         cell / cols * ch + t / (cw / 8) * 8, d);
            }
        }
        put_bytes(out, in->name, "_TILES", data, (size_t)n * (size_t)size);
        core_free(data);
    }
    put_doc(job, out);
    core_strbuf_append_fmt(out, "const %s_TILE = %d\nconst %s_CELL = %d\nconst %s_COUNT = %d\n",
                           in->name, *next, in->name, per, in->name, cols * rows);
    if (form == TILES_NES || form == TILES_GB) {
        core_strbuf_append_fmt(out, "const %s_ATTRIBUTES = %d\n", in->name, in->palette);
    }
    *next += n;
    return true;
}
/* input `in` made the job's image, from *next (moved past what it took) */
static bool make_one(Job *job, Z51Family family, const Input *in, int *next, CoreStrBuf *out)
{
    job_take(job, in);
    job->first = *next;
    job->taken = 0;
    if (!(job->background ? FAMILIES[family].background : FAMILIES[family].make)(job, out)) {
        return false;
    }
    if (!job->background && FAMILIES[family].units &&
        job->first + job->taken > FAMILIES[family].units) {
        fprintf(stderr, "imgconv: %s: %d %s from %d, past the %d there are\n", job->name,
                job->taken, FAMILIES[family].what, job->first, FAMILIES[family].units);
        return false;
    }
    *next += job->taken;
    return true;
}

/* input `in` cut in its cells (--cell), a row after another, each an image NAME_<i> of the
 * frames: NAME_FRAMES and NAME_COUNT */
static bool make_cells(Job *job, Z51Family family, const Input *in, int *next, CoreStrBuf *out)
{
    int cw = in->opt.cell_w, ch = in->opt.cell_h;
    int cols = up(in->pic.width, cw) / cw, rows = up(in->pic.height, ch) / ch;
    CoreStrBuf frames, name;
    Input cell = *in;
    bool made = true;
    core_strbuf_init(&frames);
    core_strbuf_init(&name);
    cell.pic.width = cw;
    cell.pic.height = ch;
    cell.pic.pixels = core_alloc(sizeof(uint32_t) * (size_t)cw * ch);
    cell.color = core_alloc(sizeof(int16_t) * (size_t)cw * ch);
    for (int i = 0; made && i < cols * rows; i++) {
        int x0 = i % cols * cw, y0 = i / cols * ch;
        for (int y = 0; y < ch; y++) {
            for (int x = 0; x < cw; x++) {
                bool inside = x0 + x < in->pic.width && y0 + y < in->pic.height;
                size_t at = (size_t)(y0 + y) * in->pic.width + x0 + x;
                cell.pic.pixels[y * cw + x] = inside ? in->pic.pixels[at] : 0;
                cell.color[y * cw + x] = inside ? in->color[at] : -1;
            }
        }
        core_strbuf_clear(&name);
        core_strbuf_append_fmt(&name, "%s_%d", in->name, i);
        cell.name = name.data;
        job->frames = &frames;
        made = make_one(job, family, &cell, next, out);
        job->frames = NULL;
    }
    if (made) {
        job_take(job, in);   /* the whole image's documentation */
        put_doc(job, out);
        core_strbuf_append_fmt(out, "var %s_FRAMES: Image[%d] = [\n%s]\nconst %s_COUNT = %d\n",
                               in->name, cols * rows, frames.data, in->name, cols * rows);
    }
    core_free(cell.pic.pixels);
    core_free(cell.color);
    core_strbuf_fini(&frames);
    core_strbuf_fini(&name);
    return made;
}

/* the inputs made images, one after another from job->first (the sprites' patterns or tiles,
 * and apart the backgrounds' tiles); the groups' palettes; what they share named `set` */
static bool make_all(Job *job, const char *machine, Input *in, size_t n, const Group *groups,
                     size_t ngroups, const char *set, CoreStrBuf *out)
{
    Z51Machine m;
    z51_machine_named(machine, &m);
    Z51Family family = z51_profile(m)->family;
    PaletteForm form = palette_form(machine, family);
    static uint32_t pal[256];
    /* the sprites', from the family's first by default; the backgrounds', from 0 */
    int first[2] = { job->first >= 0 ? job->first : FAMILIES[family].first,
                     job->first >= 0 ? job->first : 0 };
    for (size_t g = 0; g < ngroups; g++) {
        PaletteForm own = form;
        int from = 0, count = 0;
        const Input *f = &in[groups[g].start];
        if (!groups[g].palette) {
            continue;
        }
        if (form.rgb) {
            /* (a background's cells' palette: 2 bits' 4 colors each, 4 bits' 16; 8's all) */
            int most = f->opt.background || (f->opt.tiles && family == Z51_SNES_FAMILY)
                           ? 1 << f->opt.bpp
                       : family == Z51_CPC        ? CPC_MODES[f->opt.mode].pens
                       : family == Z51_NES_FAMILY || family == Z51_GAME_BOY ? 4
                                                  : 16;
            if (f->opt.background) {
                own.first = f->opt.bpp == 8 ? 0 : f->opt.cell_palette << f->opt.bpp;
            } else if (f->opt.tiles) {
                own.first = 0;   /* the background's palette 0 */
            }
            if (!colors_palette(&in[groups[g].start], groups[g].count, most, pal, &from,
                                &count)) {
                return false;
            }
            for (size_t k = 0; k < groups[g].count; k++) {
                Input *e = &in[groups[g].start + k];
                e->colored = true;
                for (int c = from; c < count; c++) {
                    e->shown[c] = machine_rgb(&form, pal[c]);
                }
            }
        }
        if (!groups[g].put) {
            continue;
        }
        char *name = core_alloc(strlen(groups[g].name) + sizeof "_PALETTE");
        sprintf(name, "%s_PALETTE", groups[g].name);
        put_palette(out, name, &own, pal, from, count);
        core_free(name);
    }
    job->line_sprites = strcmp(machine, "msx2") == 0 ? 8 : 4;
    if (family == Z51_C64_FAMILY) {
        for (size_t k = 0; k < n; k++) {   /* (its colors its 16's indexes) */
            memcpy(in[k].shown, C64_PALETTE, sizeof C64_PALETTE);
        }
        if (!colors_of(job, family, in, n, true, set, out) ||
            !colors_of(job, family, in, n, false, set, out)) {
            return false;
        }
        colors_c64_tiles(job, in, n, set, out);
    } else if (family == Z51_ATARI_FAMILY) {
        uint32_t all[ATARI_COLORS];
        atari_color_palette(true, all);
        for (size_t c = 0; c < CORE_ARRAY_COUNT(atari_rgb); c++) {
            atari_rgb[c] = all[2 * c];
        }
        for (size_t k = 0; k < n; k++) {   /* (its colors GTIA's) */
            memcpy(in[k].shown, all, sizeof all);
        }
        if (!colors_of(job, family, in, n, true, set, out) ||
            !colors_of(job, family, in, n, false, set, out)) {
            return false;
        }
        colors_atari_tiles(job, &ATARI_COLORS_OF, in, n, set, out);
    } else {
        for (size_t k = 0; k < n; k++) {
            if (in[k].colored) {
                continue;
            }
            job_take(job, &in[k]);
            if (form.rgb && (in[k].opt.palette_file || in[k].png.count > 0)) {
                if (!colors_indexed_of(family, &form, job, &in[k])) {
                    return false;
                }
            } else {
                colors_nearest(family, job, &in[k]);
            }
        }
    }
    for (size_t k = 0; k < n; k++) {
        check_colors(&in[k], out);
    }
    for (size_t k = 0; k < n; k++) {
        int *next = &first[in[k].opt.background || in[k].opt.tiles];
        if (n > 1) {
            core_strbuf_append_fmt(out, "// %s\n", in[k].name);
        }
        if (!(in[k].opt.tiles    ? make_tiles(job, family, &in[k], next, out)
              : in[k].opt.cell_w ? make_cells(job, family, &in[k], next, out)
                                 : make_one(job, family, &in[k], next, out))) {
            return false;
        }
    }
    return true;
}

/* ---- The inputs */

static bool is_name(const char *s)
{
    if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || *s == '_')) {
        return false;
    }
    for (s++; *s; s++) {
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || *s == '_' ||
              (*s >= '0' && *s <= '9'))) {
            return false;
        }
    }
    return true;
}

static bool list_png(const char *name, bool is_dir, void *user)
{
    size_t n = strlen(name);
    if (!is_dir && n > 4 &&
        core_str_eq_nocase(core_str_from_cstr(name + n - 4), core_str_from_cstr(".png"))) {
        *(char **)core_array_push((CoreArray *)user) = core_str_dup(name);
    }
    return true;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* n characters of a file's or folder's name made a name of the program's: in capitals, any
 * other character '_' */
static char *program_name(const char *file, size_t n)
{
    char *name = core_alloc(n + 1);
    for (size_t i = 0; i < n; i++) {
        char c = file[i];
        name[i] = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A')
                  : (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
    }
    name[n] = '\0';
    return name;
}

/* a PNG's bytes read into an input named `name`, from `file` (its name in its folder; both
 * taken), with `opt` of group `group` */
static bool read_input(CoreArray *inputs, char *name, char *file, const char *png, size_t size,
                       const Options *opt, size_t group)
{
    Input *in = core_array_push(inputs);
    CoreError err;
    memset(in, 0, sizeof *in);
    in->name = name;
    in->file = file;
    in->opt = *opt;
    in->group = group;
    if (core_png_decode_palette((const uint8_t *)png, size, &in->pic, &in->png, &err) !=
        CORE_STATUS_OK) {
        fprintf(stderr, "imgconv: %s: not a PNG it reads: %s\n", name, err.message);
        return false;
    }
    in->color = core_alloc(sizeof(int16_t) * (size_t)in->pic.width * (size_t)in->pic.height);
    return true;
}

/* every .png of `folder`, by name, as inputs with `opt` of group `group` */
static bool read_folder(CoreArray *inputs, const char *folder, const Options *opt, size_t group)
{
    CoreArray files;
    CoreStrBuf path;
    CoreError err;
    bool read = true;
    core_array_init(&files, sizeof(char *));
    core_strbuf_init(&path);
    if (plat_dir_list(folder, list_png, &files, &err) != CORE_STATUS_OK) {
        read = fail("cannot read the folder: ", err.message);
    } else if (files.count == 0) {
        read = fail("no .png in ", folder);
    }
    qsort(files.data, files.count, sizeof(char *), by_name);
    for (size_t i = 0; i < files.count; i++) {
        char *file = *CORE_ARRAY_AT(&files, char *, i);
        char *name = program_name(file, strlen(file) - 4), *png = NULL;
        size_t size = 0;
        core_strbuf_clear(&path);
        core_strbuf_append_cstr(&path, folder);
        core_path_append(&path, core_str_from_cstr(file));
        if (!read) {
            core_free(name);
        } else if (!is_name(name)) {
            read = fail("not a name for an image: ", file);
            core_free(name);
        } else if (plat_file_read_all(core_strbuf_cstr(&path), &png, &size, &err) !=
                   CORE_STATUS_OK) {
            read = fail("cannot read ", file);
            core_free(name);
        } else {
            read = read_input(inputs, name, file, png, size, opt, group);
            file = NULL;   /* (the input's) */
        }
        core_free(png);
        core_free(file);
    }
    core_array_fini(&files);
    core_strbuf_fini(&path);
    return read;
}

static int usage(void)
{
    fprintf(stderr, "usage: imgconv MACHINE FILE.png [--name NAME] [options] [FILE.png ...]\n"
                    "       imgconv MACHINE FILE.gpl|FILE.pal [--name NAME] ...\n"
                    "       imgconv MACHINE FOLDER [options]\n"
                    "  MACHINE: zx48, zx128, cpc464, cpc6128, msx1, msx2, sms, gg, sg1000,\n"
                    "           sc3000, coleco, nes, c64, snes, atari or gb\n"
                    "  options: --screen-mode N, --piece 16, --first N, --palette,\n"
                    "           --background, --bpp N, --cell-palette N, --cell WxH, --tiles,\n"
                    "           --palette-file FILE, --set-name NAME, --preview\n");
    return 2;
}

/* ---- --preview: the first image as the machine shows it (D-144) */

/* input `in` (its colors made) as a PNG into `png`: each pixel its color as the machine shows
 * it (shown[]; the Spectrum's white on black), transparent where it is; as wide as the
 * machine's pixel (the CPC's mode 0, the C64's multicolor bitmap, the Atari's players and its
 * multicolor bitmap twice as wide, the CPC's mode 2 twice as tall; the Atari's tiles as their
 * pairs make them); a C64 multicolor sprite's
 * pairs one pixel, its left one's */
static void preview(Z51Family family, const Input *in, CoreStrBuf *png)
{
    const CorePicture *pic = &in->pic;
    int mode = in->opt.mode, colors = 0;
    unsigned used = 0;
    for (int i = 0; i < pic->width * pic->height; i++) {
        used |= in->color[i] >= 0 && in->color[i] < 32 ? 1u << in->color[i] : 0u;
    }
    for (int c = 0; c < 32; c++) {
        colors += (int)(used >> c & 1u);
    }
    bool pairs = family == Z51_C64_FAMILY && !in->opt.tiles && mode < 3 && colors > 1;
    int wide = (family == Z51_CPC && mode == 0) || (family == Z51_C64_FAMILY && mode == 4) ||
                       (family == Z51_ATARI_FAMILY && mode != 2 && !in->opt.tiles)
                   ? 2
                   : 1;
    int tall = family == Z51_CPC && mode == 2 ? 2 : 1;
    int w = pic->width * wide, h = pic->height * tall;
    uint32_t *px = core_alloc(sizeof *px * (size_t)w * (size_t)h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int sx = x / wide, sy = y / tall;
            int c = in->color[sy * pic->width + (pairs ? sx & ~1 : sx)];
            if (pairs && c < 0 && (sx | 1) < pic->width) {   /* (as c64_pair) */
                c = in->color[sy * pic->width + (sx | 1)];
            }
            px[y * w + x] = c < 0 ? 0 : 0xFF000000u | in->shown[c & 255];
        }
    }
    core_png_encode_rgba(px, w, w, h, png);
    core_free(px);
}

/* A file or folder of the command line, and its options. */
typedef struct {
    const char *path;
    Options opt;
} Spec;

/* `o`'s options checked for `family`, their defaults given; false, said, when wrong */
static bool check_options(Options *o, Z51Family family)
{
    if (o->piece != 8 && o->piece != 16) {
        return fail("--piece: 8 or 16", NULL);
    }
    if (o->palette && o->palette_file) {
        return fail("--palette, --palette-file: one or the other", NULL);
    }
    if (o->background && (o->cell_w || o->tiles)) {
        return fail(o->tiles ? "--tiles: not a --background's" : "--cell: a sprite's", NULL);
    }
    if (o->tiles && !FAMILIES[family].tiles) {
        return fail("--tiles: not the Spectrum's or the CPC's (no tiles)", NULL);
    }
    if (o->tiles && o->piece != 8) {
        return fail("--piece: a sprite's", NULL);
    }
    if (o->background && !FAMILIES[family].background) {
        return fail("--background: the SNES's", NULL);
    }
    if (!o->background && (o->cell_palette || (o->bpp >= 0 && !o->tiles))) {
        return fail("--bpp, --cell-palette: a background's (--background)", NULL);
    }
    if (o->tiles && o->bpp >= 0 && family != Z51_SNES_FAMILY) {
        return fail("--bpp: the SNES's tiles'", NULL);
    }
    if (o->tiles && family == Z51_SNES_FAMILY) {
        o->bpp = o->bpp < 0 ? 4 : o->bpp;
        if (o->bpp > 8 || !(FAMILIES[family].bpps >> o->bpp & 1)) {
            return fail("--bpp: 2, 4 or 8", NULL);
        }
    }
    if (o->background) {
        o->bpp = o->bpp < 0 ? 4 : o->bpp;
        if (o->bpp > 8 || !(FAMILIES[family].bpps >> o->bpp & 1)) {
            return fail("--bpp: 2, 4 or 8", NULL);
        }
        if (o->cell_palette < 0 || o->cell_palette > 7 || o->piece != 8) {
            return fail(o->piece != 8 ? "--piece: a sprite's" : "--cell-palette: 0-7", NULL);
        }
    }
    TileForm form = FAMILIES[family].tiles;
    if (o->tiles && (form == TILES_TMS || form == TILES_C64)) {   /* the screen's of characters */
        bool tms = form == TILES_TMS;
        o->mode = o->mode < 0 ? (tms ? 2 : 0) : o->mode;
        if (tms ? o->mode != 1 && o->mode != 2 : o->mode != 0 && o->mode != 1) {
            return fail(tms ? "--screen-mode: the TMS9918's tiles' 1 or 2"
                            : "--screen-mode: the C64's tiles' 0 or 1 (multicolor text)",
                        NULL);
        }
    } else if (family == Z51_CPC) {
        o->mode = o->mode < 0 ? 1 : o->mode;
        if (o->mode > 2) {
            return fail("--screen-mode: the CPC's 0, 1 or 2", NULL);
        }
    } else if (o->mode >= 0 && (!FAMILIES[family].bitmap || o->mode < FAMILIES[family].bitmap ||
                                o->mode > FAMILIES[family].bitmap + 1)) {
        return fail("--screen-mode: a bitmap's graphic's (the C64's 3 or 4, the Atari's 2 or 3), "
                    "the CPC's",
                    NULL);
    }
    return true;
}

/* the specs' modes one screen's: the CPC's all one, the C64's and the Atari's bitmaps' all one,
 * the tiles' of the TMS9918 and the C64 all one */
static bool one_screen(const Spec *specs, size_t n, Z51Family family)
{
    int mode = -1, tiles = -1;
    for (size_t i = 0; i < n; i++) {
        int m = specs[i].opt.mode;
        bool chars = specs[i].opt.tiles && family != Z51_CPC;
        int from = FAMILIES[family].bitmap;
        bool screen = family == Z51_CPC || (from && m >= from);
        if (chars ? tiles >= 0 && m != tiles : screen && mode >= 0 && m != mode) {
            return fail("--screen-mode: one screen's for all the images", NULL);
        }
        tiles = chars ? m : tiles;
        mode = !chars && screen ? m : mode;
    }
    return true;
}

/* whether two images' options are the same (field by field: a struct's padding is not its
 * value) */
static bool same_options(const Options *a, const Options *b)
{
    return a->name == b->name && a->mode == b->mode && a->piece == b->piece &&
           a->palette == b->palette && a->background == b->background && a->bpp == b->bpp &&
           a->cell_palette == b->cell_palette && a->tiles == b->tiles && a->cell_w == b->cell_w &&
           a->cell_h == b->cell_h && a->palette_file == b->palette_file;
}

/* palette file `spec` made a Palette (D-144): its colors from the machine's color 0, each the
 * nearest it has; named as its file (game.gpl: GAME) or --name; empty where the machine has
 * no palette (the Spectrum, the MSX1, the C64); false, said, when it cannot */
static bool make_palette_file(const Spec *spec, const char *machine, Z51Family family,
                              CoreStrBuf *out)
{
    static const Options DEFAULTS = { NULL, -1, 8, 0, 0, -1, 0, 0, 0, 0, NULL };
    Options o = spec->opt;
    PaletteForm form = palette_form(machine, family);
    CoreStr base = core_path_filename(core_str_from_cstr(spec->path));
    static uint32_t rgb[256];
    char *text = NULL, *name;
    size_t size = 0;
    int count = 0;
    bool made = false;
    o.name = NULL;
    if (!same_options(&o, &DEFAULTS)) {
        return fail("a palette file's only option is --name: ", spec->path);
    }
    name = spec->opt.name ? core_str_dup(spec->opt.name) : program_name(base.ptr, base.len - 4);
    if (!is_name(name)) {
        fail("not a name for a palette: ", name);
    } else if (plat_file_read_all(spec->path, &text, &size, NULL) != CORE_STATUS_OK) {
        fail("cannot read ", spec->path);
    } else {
        const char *why = palette_file_read(text, size, rgb, form.rgb ? form.slots : 256, &count);
        if (why) {
            fprintf(stderr, "imgconv: %s: %s\n", spec->path, why);
        } else {
            form.first = 0;
            put_palette(out, name, &form, rgb, 0, count);
            made = true;
        }
    }
    core_free(text);
    core_free(name);
    return made;
}

/* Whether an image's colors are indexes in the order they come without --palette (which writes
 * them as a palette too): the NES's and the SNES's, which have no colors of their own (none a
 * palette file's indexes) */
static bool own_colors(Z51Family family, const Options *opt)
{
    return (family == Z51_NES_FAMILY || family == Z51_SNES_FAMILY) && !opt->palette_file;
}

/* spec `spec` (group `g`) read: its inputs, its group's name; false, said, when it cannot */
static bool read_spec(const Spec *spec, Z51Family family, size_t g, CoreArray *inputs,
                      Group *group)
{
    PlatFileInfo info;
    CoreStr base = core_path_filename(core_str_from_cstr(spec->path));
    group->put = spec->opt.palette != 0;
    group->palette = group->put || own_colors(family, &spec->opt);
    group->start = inputs->count;
    if (plat_file_info(spec->path, &info, NULL) != CORE_STATUS_OK) {
        return fail("cannot read ", spec->path);
    }
    if (info.is_dir) {
        if (spec->opt.name != NULL) {
            return fail("--name: a folder's images are named as their files", NULL);
        }
        group->name = program_name(base.ptr, base.len);
        return !group->put || is_name(group->name)
                   ? read_folder(inputs, spec->path, &spec->opt, g)
                   : fail("not a name for a palette: ", spec->path);
    }
    char *png = NULL;
    size_t size = 0;
    bool ext = base.len > 4 && core_str_eq_nocase(core_str_make(base.ptr + base.len - 4, 4),
                                                  CORE_STR_LIT(".png"));
    bool read;
    group->name = spec->opt.name ? core_str_dup(spec->opt.name)
                                 : program_name(base.ptr, ext ? base.len - 4 : base.len);
    if (!is_name(group->name)) {
        read = fail("not a name for an image: ", group->name);
    } else if (plat_file_read_all(spec->path, &png, &size, NULL) != CORE_STATUS_OK) {
        read = fail("cannot read ", spec->path);
    } else {
        char *file = core_alloc(base.len + 1);
        memcpy(file, base.ptr, base.len);
        file[base.len] = '\0';
        read = read_input(inputs, core_str_dup(group->name), file, png, size, &spec->opt, g);
    }
    core_free(png);
    return read;
}

int main(int argc, char **argv)
{
    static const Options DEFAULTS = { NULL, -1, 8, 0, 0, -1, 0, 0, 0, 0, NULL };
    static const struct {
        const char *name;
        size_t at;   /* in Options */
        bool flag;   /* no value: set to 1 */
    } OPTIONS[] = { { "--screen-mode", offsetof(Options, mode), false },
                    { "--piece", offsetof(Options, piece), false },
                    { "--palette", offsetof(Options, palette), true },
                    { "--background", offsetof(Options, background), true },
                    { "--bpp", offsetof(Options, bpp), false },
                    { "--cell-palette", offsetof(Options, cell_palette), false },
                    { "--tiles", offsetof(Options, tiles), true } };
    Job job = { NULL, NULL, NULL, NULL, -1, 8, -1, 0, 0, { 0, 0 }, { 0 } };
    const char *set = NULL;   /* --set-name's */
    bool show = false;        /* --preview */
    CoreArray specs;
    Z51Machine machine;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_IMGCONV, argc, argv)) {
        return 0;
    }
    if (argc < 3 || !z51_machine_named(argv[1], &machine)) {
        return usage();
    }
    if (!FAMILIES[z51_profile(machine)->family].make) {
        fprintf(stderr, "imgconv: %s has no images: its graphics are the characters' blocks\n",
                argv[1]);
        return 2;
    }
    core_array_init(&specs, sizeof(Spec));
    for (int i = 2; i < argc; i++) {
        Spec *spec = specs.count ? CORE_ARRAY_AT(&specs, Spec, specs.count - 1) : NULL;
        size_t o = 0;
        if (strncmp(argv[i], "--", 2) != 0) {   /* a file or a folder */
            spec = core_array_push(&specs);
            spec->path = argv[i];
            spec->opt = DEFAULTS;
            continue;
        }
        if (strcmp(argv[i], "--preview") == 0) {   /* all the images' */
            show = true;
            continue;
        }
        if (i + 1 < argc && (strcmp(argv[i], "--first") == 0 ||
                             strcmp(argv[i], "--set-name") == 0)) {   /* all the images' */
            if (argv[i][2] == 'f') {
                job.first = atoi(argv[++i]);
            } else {
                set = argv[++i];
            }
            continue;
        }
        if (spec && strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            spec->opt.name = argv[++i];
            continue;
        }
        if (spec && strcmp(argv[i], "--palette-file") == 0 && i + 1 < argc) {
            spec->opt.palette_file = argv[++i];
            continue;
        }
        if (spec && strcmp(argv[i], "--cell") == 0 && i + 1 < argc) {
            char x;
            if (sscanf(argv[++i], "%d%c%d", &spec->opt.cell_w, &x, &spec->opt.cell_h) != 3 ||
                x != 'x' || spec->opt.cell_w <= 0 || spec->opt.cell_h <= 0) {
                core_array_fini(&specs);
                fail("--cell: W x H pixels (16x16): ", argv[i]);
                return 1;
            }
            continue;
        }
        while (o < CORE_ARRAY_COUNT(OPTIONS) && strcmp(argv[i], OPTIONS[o].name) != 0) {
            o++;
        }
        if (o == CORE_ARRAY_COUNT(OPTIONS) || (!OPTIONS[o].flag && i + 1 >= argc)) {
            core_array_fini(&specs);
            return usage();
        }
        if (!spec) {
            core_array_fini(&specs);
            fail("an image's option after its file or folder: ", argv[i]);
            return 1;
        }
        int value = OPTIONS[o].flag ? 1 : atoi(argv[++i]);
        memcpy((char *)&spec->opt + OPTIONS[o].at, &value, sizeof value);
    }
    if (specs.count == 0) {
        core_array_fini(&specs);
        return usage();
    }
    Z51Family family = z51_profile(machine)->family;
    CoreStrBuf out;
    core_strbuf_init(&out);
    if (specs.count == 1) {
        core_strbuf_append_fmt(&out, "// %s, made by imgconv for the %s\n", argv[2], argv[1]);
    } else {
        core_strbuf_append_fmt(&out, "// %d files, made by imgconv for the %s\n",
                               (int)specs.count, argv[1]);
    }
    bool made = set == NULL || is_name(set) || fail("not a name for a set: ", set);
    size_t images = 0;   /* the palette files made, the images' specs kept, in their order */
    for (size_t i = 0; i < specs.count; i++) {
        const Spec *spec = CORE_ARRAY_AT(&specs, Spec, i);
        if (!palette_file_named(spec->path)) {
            *CORE_ARRAY_AT(&specs, Spec, images++) = *spec;
        } else if (made) {
            made = make_palette_file(spec, argv[1], family, &out);
        }
    }
    specs.count = images;
    for (size_t i = 0; made && i < specs.count; i++) {
        made = check_options(&CORE_ARRAY_AT(&specs, Spec, i)->opt, family);
    }
    made = made && one_screen((const Spec *)specs.data, specs.count, family);

    CoreArray inputs;
    Group *groups = core_alloc_zero(sizeof(Group) * (specs.count ? specs.count : 1));
    core_array_init(&inputs, sizeof(Input));
    for (size_t i = 0; made && i < specs.count; i++) {
        const Spec *spec = CORE_ARRAY_AT(&specs, Spec, i);
        made = read_spec(spec, family, i, &inputs, &groups[i]);
        groups[i].count = inputs.count - groups[i].start;
    }
    if (made && specs.count) {
        if (set == NULL) {
            set = specs.count == 1 ? groups[0].name : "IMAGES";
        }
        made = make_all(&job, argv[1], (Input *)inputs.data, inputs.count, groups,
                        specs.count, set, &out);
    }
    if (made && show) {   /* the warnings told, the first image's picture written */
        CoreStrBuf png;
        core_strbuf_init(&png);
        for (const char *w = strstr(out.data, "#warning \""); w; w = strstr(w, "#warning \"")) {
            const char *end = strchr(w, '\n');
            w += 10;
            fprintf(stderr, "imgconv: warning: %.*s\n", (int)(end - w - 1), w);
        }
        if (specs.count) {
            preview(family, (const Input *)inputs.data, &png);
            fwrite(png.data, 1, png.len, stdout);
        }
        core_strbuf_fini(&png);
    } else if (made) {
        fwrite(core_strbuf_cstr(&out), 1, out.len, stdout);
    }
    for (size_t k = 0; k < inputs.count; k++) {
        Input *in = CORE_ARRAY_AT(&inputs, Input, k);
        core_free(in->name);
        core_free(in->file);
        core_free(in->pic.pixels);
        core_free(in->png.indices);
        core_free(in->color);
    }
    for (size_t i = 0; i < specs.count; i++) {
        core_free(groups[i].name);
    }
    core_free(groups);
    core_array_fini(&inputs);
    core_array_fini(&specs);
    core_strbuf_fini(&out);
    return made ? 0 : 1;
}
