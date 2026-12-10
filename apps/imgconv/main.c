/*
 * apps/imgconv/main.c - RIDE51's tool of images (D-102): a PNG, or a
 * folder's (an atlas), made the data of a machine's sprites, as Z51 source,
 * for a program's
 *     #include "res/ship.png" | "imgconv {machine} SHIP"
 *     #include "res/sprites" | "imgconv {machine} {file} --palette"
 *
 * Usage: imgconv MACHINE NAME [options] < FILE.png
 *        imgconv MACHINE FOLDER [options]
 *        imgconv --version
 *   MACHINE      zx48, zx128, cpc464, cpc6128, msx1, msx2 or sms
 *   NAME         the image's name: NAME (an Image of the common sprites,
 *                which the program imports) and NAME_DATA (its bytes; on the
 *                MSX NAME_COLORS, its layers' colors)
 *   FOLDER       (a folder there) its .png files, by name, each an image named
 *                as its file (ship_1.png: SHIP_1), their patterns or tiles one
 *                after another
 *   --mode N     the CPC's mode (default 1)
 *   --piece 16   the MSX's pieces 16 x 16, the Master System's 8 x 16
 *                (default: 8 x 8)
 *   --first N    the MSX's first pattern, the Master System's first sprite
 *                tile (default 0)
 *   --palette    the images' colors made the program's palette: X_PALETTE, a
 *                Palette of the common screen (X the NAME, or the FOLDER's
 *                name), for set_palette
 *
 * Without --palette each pixel is the machine's nearest color: the CPC's pens
 * as the start-up gives them, the TMS9918's 15 colors, the Master System's
 * sprites' palette as the start-up gives it. With it (the CPC, the MSX2, the
 * Master System), a pixel's color is its index in the PNG's palette (all the
 * folder's PNGs of one palette), or, a PNG without one, the colors in the
 * order they come (files by name, from the top left), from 1. The Spectrum
 * and the MSX1 have no palette: --palette makes an empty one. The Spectrum: a
 * dark pixel (no gun at 40h) is paper, any other ink. A pixel of alpha under
 * 128 is transparent (where a masked image shows the screen, a hardware
 * sprite's color 0; the MSX2's and the Master System's color 0 is too). An
 * image is made a whole number of bytes or pieces, the rest transparent.
 */
#include "app/version.h"
#include "core/alloc.h"
#include "core/array.h"
#include "core/path.h"
#include "core/png.h"
#include "core/str.h"
#include "emu/cpc/cpc_ga.h"
#include "emu/tms9918/tms9918.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "z51/z51.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* An image to make: its picture, each pixel's color (the machine's: a pen, a TMS9918's color,
 * a palette's; -1 transparent), its name, and what the command line says; `taken` the patterns
 * or tiles it took (the next image's first after them). */
typedef struct {
    const CorePicture *pic;
    const int16_t *color;
    const char *name, *file;   /* file: the PNG's in a folder, or NULL (the standard input) */
    int mode, piece, first, taken;
} Job;

typedef bool (*Maker)(Job *job, CoreStrBuf *out);

/* An input: its name (the image's), its file (in a folder; NULL: the standard input), its
 * picture, its PNG's palette and each pixel's color. */
typedef struct {
    char *name, *file;
    CorePicture pic;
    CorePngPalette png;
    int16_t *color;
} Input;

/* the documentation of the image the job makes, before its declaration (the editor's tooltip) */
static void put_doc(const Job *job, CoreStrBuf *out)
{
    if (job->file) {
        core_strbuf_append_fmt(out, "/// The image %s, %d x %d pixels.\n", job->file,
                               job->pic->width, job->pic->height);
    } else {
        core_strbuf_append_fmt(out, "/// An image of %d x %d pixels.\n", job->pic->width,
                               job->pic->height);
    }
}

static bool fail(const char *message, const char *what)
{
    fprintf(stderr, "imgconv: %s%s\n", message, what ? what : "");
    return false;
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
static int nearest(uint32_t rgb, const uint32_t *rgbs, int n)
{
    long best = -1;
    int found = 0;
    for (int i = 0; i < n; i++) {
        long d = 0;
        for (int shift = 0; shift < 24; shift += 8) {
            long g = (long)(rgb >> shift & 0xFFu) - (long)(rgbs[i] >> shift & 0xFFu);
            d += g * g;
        }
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

static int up(int n, int step)
{
    return (n + step - 1) / step * step;
}

/* a bitmap's image (the Spectrum's, the CPC's): w bytes by h lines of its graphic and its mask,
 * each byte's mask then its graphic when masked */
static void put_bitmap(const Job *job, CoreStrBuf *out, int w, int h, const uint8_t *gfx,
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
    core_strbuf_append_fmt(out, "var %s = Image { w: %d, h: %d, masked: %s, data: %s_DATA }\n",
                           job->name, w, h, masked ? "true" : "false", job->name);
    core_free(data);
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
    core_strbuf_append_fmt(out,
                           "var %s = Image { w: %d, h: %d, layers: %d, pattern: %d,"
                           " colors: %s_COLORS, data: %s_DATA }\n",
                           job->name, cols, rows, layers, job->first, job->name, job->name);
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
    core_strbuf_append_fmt(out, "var %s = Image { w: %d, h: %d, tile: %d, data: %s_DATA }\n",
                           job->name, cols, rows, job->first, job->name);
    job->taken = (int)(n / 32);
    core_free(data);
    return true;
}

/* ---- Each family's maker; the machines' palettes */

/* a family's maker, and its patterns or tiles for sprites (0: none, the image drawn from the
 * RAM) and what it calls them; by Z51Family */
static const struct {
    Maker make;
    int units;
    const char *what;
} FAMILIES[] = {
    { make_zx, 0, NULL },
    { make_cpc, 0, NULL },
    { make_msx, 256, "patterns" },
    { make_sms, 256, "sprite tiles" },
};

/* A machine's palette: the colors it has, where a Palette's colors start (its `first` for color
 * 0), each color's RGB and its bytes in the program; `rgb` NULL: none (the Spectrum, the
 * MSX1). */
typedef struct {
    int colors, first;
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

static PaletteForm palette_form(const char *machine, Z51Family family)
{
    static const PaletteForm NONE = { 0, 0, NULL, NULL }, CPC = { 27, 0, cpc_rgb, byte_of },
                             SEGA = { 64, 16, sega_rgb, byte_of },
                             V9938 = { 512, 0, v9938_rgb, v9938_bytes };
    return family == Z51_CPC             ? CPC
           : family == Z51_MASTER_SYSTEM ? SEGA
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
            rgbs[p] = cpc_color_rgb(z51_cpc_start_inks[p]);
        }
    } else if (family != Z51_SPECTRUM) {   /* colors 1-15 */
        n = 15, base = 1;
        for (int c = 0; c < 15; c++) {
            rgbs[c] = family == Z51_MSX ? tms_tms9918_rgb((unsigned)c + 1u)
                                         : tms_sega_rgb(z51_sms_start_palette[c + 1]);
        }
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

/* X_PALETTE: colors from..count - 1 of pal, each the machine's nearest (none: empty) */
static void put_palette(CoreStrBuf *out, const char *name, const PaletteForm *form,
                        const uint32_t *pal, int from, int count)
{
    if (form->rgb == NULL) {
        core_strbuf_append_fmt(out,
                               "var %s_PALETTE = Palette { first: 0, n: 0, colors: (*byte)0 }\n",
                               name);
        return;
    }
    uint32_t rgbs[512];
    CoreStrBuf bytes;
    core_strbuf_init(&bytes);
    for (int c = 0; c < form->colors; c++) {
        rgbs[c] = form->rgb(c);
    }
    for (int i = from; i < count; i++) {
        form->bytes(nearest(pal[i], rgbs, form->colors), &bytes);
    }
    put_bytes(out, name, "_PALETTE_COLORS", (const uint8_t *)bytes.data, bytes.len);
    core_strbuf_append_fmt(out,
                           "var %s_PALETTE = Palette { first: %d, n: %d,"
                           " colors: %s_PALETTE_COLORS }\n",
                           name, form->first + from, count - from, name);
    core_strbuf_fini(&bytes);
}

/* the inputs made images, one after another from job->first, and (palette) their palette */
static bool make_all(Job *job, const char *machine, Input *in, size_t n, bool palette,
                     const char *palette_name, CoreStrBuf *out)
{
    Z51Machine m;
    z51_machine_named(machine, &m);
    Z51Family family = z51_profile(m)->family;
    PaletteForm form = palette_form(machine, family);
    uint32_t pal[16];
    int from = 0, count = 0;
    if (palette && form.rgb) {
        int most = family == Z51_CPC ? CPC_MODES[job->mode].pens : 16;
        if (!colors_palette(in, n, most, pal, &from, &count)) {
            return false;
        }
    } else {
        for (size_t k = 0; k < n; k++) {
            colors_nearest(family, job, &in[k]);
        }
    }
    if (palette) {
        put_palette(out, palette_name, &form, pal, from, count);
    }
    for (size_t k = 0; k < n; k++) {
        job->pic = &in[k].pic;
        job->color = in[k].color;
        job->name = in[k].name;
        job->file = in[k].file;
        job->taken = 0;
        if (n > 1) {
            core_strbuf_append_fmt(out, "// %s\n", in[k].name);
        }
        if (!FAMILIES[family].make(job, out)) {
            return false;
        }
        if (FAMILIES[family].units && job->first + job->taken > FAMILIES[family].units) {
            fprintf(stderr, "imgconv: %s: %d %s from %d, past the %d there are\n", job->name,
                    job->taken, FAMILIES[family].what, job->first, FAMILIES[family].units);
            return false;
        }
        job->first += job->taken;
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

/* a PNG's bytes read into an input named `name`, from `file` (both taken; file NULL: the standard
 * input) */
static bool read_input(CoreArray *inputs, char *name, char *file, const char *png, size_t size)
{
    Input *in = core_array_push(inputs);
    CoreError err;
    memset(in, 0, sizeof *in);
    in->name = name;
    in->file = file;
    if (core_png_decode_palette((const uint8_t *)png, size, &in->pic, &in->png, &err) !=
        CORE_STATUS_OK) {
        fprintf(stderr, "imgconv: %s: not a PNG it reads: %s\n", name, err.message);
        return false;
    }
    in->color = core_alloc(sizeof(int16_t) * (size_t)in->pic.width * (size_t)in->pic.height);
    return true;
}

/* every .png of `folder`, by name, as inputs */
static bool read_folder(CoreArray *inputs, const char *folder)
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
            read = read_input(inputs, name, file, png, size);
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
    fprintf(stderr, "usage: imgconv MACHINE NAME [options] < FILE.png\n"
                    "       imgconv MACHINE FOLDER [options]\n"
                    "  MACHINE: zx48, zx128, cpc464, cpc6128, msx1, msx2 or sms\n"
                    "  options: --mode N, --piece 16, --first N, --palette\n");
    return 2;
}

int main(int argc, char **argv)
{
    Job job = { NULL, NULL, NULL, NULL, 1, 8, 0, 0 };
    int palette = 0;
    const struct {
        const char *name;
        int *value;
        bool flag;   /* no value: set to 1 */
    } OPTIONS[] = { { "--mode", &job.mode, false }, { "--piece", &job.piece, false },
                    { "--first", &job.first, false }, { "--palette", &palette, true } };
    Z51Machine machine;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_IMGCONV, argc, argv)) {
        return 0;
    }
    if (argc < 3 || !z51_machine_named(argv[1], &machine)) {
        return usage();
    }
    for (int i = 3; i < argc; i++) {
        size_t o = 0;
        while (o < CORE_ARRAY_COUNT(OPTIONS) && strcmp(argv[i], OPTIONS[o].name) != 0) {
            o++;
        }
        if (o == CORE_ARRAY_COUNT(OPTIONS) || (!OPTIONS[o].flag && i + 1 >= argc)) {
            return usage();
        }
        *OPTIONS[o].value = OPTIONS[o].flag ? 1 : atoi(argv[++i]);
    }
    if (job.piece != 8 && job.piece != 16) {
        fail("--piece: 8 or 16", NULL);
        return 1;
    }
    if (job.mode < 0 || job.mode > 2) {
        fail("--mode: 0, 1 or 2", NULL);
        return 1;
    }

    CoreArray inputs;
    CoreStrBuf out;
    PlatFileInfo info;
    char *palette_name;
    bool made;
    if (plat_file_info(argv[2], &info, NULL) != CORE_STATUS_OK || !info.is_dir) {
        if (!is_name(argv[2])) {
            return usage();
        }
        info.is_dir = false;
    }
    core_array_init(&inputs, sizeof(Input));
    core_strbuf_init(&out);
    core_strbuf_append_fmt(&out, "// %s, made by imgconv for the %s\n", argv[2], argv[1]);
    if (info.is_dir) {
        CoreStr base = core_path_filename(core_str_from_cstr(argv[2]));
        palette_name = program_name(base.ptr, base.len);
        made = !palette || is_name(palette_name)
                   ? read_folder(&inputs, argv[2])
                   : fail("not a name for a palette: ", argv[2]);
    } else {
        CoreStrBuf in;
        char buf[4096];
        size_t got;
        core_strbuf_init(&in);
        while ((got = fread(buf, 1, sizeof buf, stdin)) > 0) {
            core_strbuf_append(&in, buf, got);
        }
        palette_name = core_str_dup(argv[2]);
        made = read_input(&inputs, core_str_dup(argv[2]), NULL, core_strbuf_cstr(&in), in.len);
        core_strbuf_fini(&in);
    }
    made = made && make_all(&job, argv[1], (Input *)inputs.data, inputs.count, palette != 0,
                            palette_name, &out);
    if (made) {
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
    core_array_fini(&inputs);
    core_strbuf_fini(&out);
    core_free(palette_name);
    return made ? 0 : 1;
}
