/*
 * emu/bios/bios_graphics.c - INT 10h in the graphics modes: pixels,
 * characters drawn from the ROM font, scrolling, the default palette.
 *
 * As a VGA BIOS does it: through the graphics controller's registers and
 * video memory (set/reset and the bit mask for a 16-colour pixel, write
 * mode 1 to copy all four planes when scrolling), so what programs find
 * in the registers afterwards is what a real BIOS leaves (all restored to
 * the mode's values). Characters come from the font INT 43h points at
 * (the mode set points it at the ROM font of the mode's height).
 *
 * The CGA's modes (4, 5: 2 bits a pixel; 6: 1 bit) are drawn into
 * B8000h as on a CGA, even scan lines in the first 8 KB and odd ones in
 * the second; characters 80h-FFh come from the font INT 1Fh points at.
 *
 * Limits: one page in graphics modes; AH=08h (read the character at the
 * cursor) gives 0 there.
 */
#include "emu/bios/bios_internal.h"

static bool cga(const Bios *b)
{
    unsigned kind = bios_video_kind(b);
    return kind == BIOS_CGA4 || kind == BIOS_CGA2;
}

/* Bits a pixel of the CGA's modes. */
static unsigned cga_bits(const Bios *b)
{
    return bios_video_kind(b) == BIOS_CGA4 ? 2u : 1u;
}

/* Byte `column` of scan line `y` in the CGA's interleaved memory. */
static uint32_t cga_screen(unsigned column, unsigned y)
{
    return 0xB8000u + (y & 1) * 0x2000u + (y >> 1) * 80u + column;
}

/* ---- Registers ---------------------------------------------------------------- */

static void gc(Bios *b, unsigned index, unsigned value)
{
    bios_out(b, 0x3CE, (uint8_t)index);
    bios_out(b, 0x3CF, (uint8_t)value);
}

static void map_mask(Bios *b, unsigned planes)
{
    bios_out(b, 0x3C4, 2);
    bios_out(b, 0x3C5, (uint8_t)planes);
}

/* The mode's values back: write mode 0, no set/reset, no operation (the
 * CGA's modes are drawn without changing them). */
static void gc_restore(Bios *b)
{
    if (cga(b)) {
        return;
    }
    gc(b, 0, 0x00);
    gc(b, 1, 0x00);
    gc(b, 3, 0x00);
    gc(b, 4, 0x00);
    gc(b, 5, bios_video_kind(b) == BIOS_256 ? 0x40 : 0x00);
    gc(b, 8, 0xFF);
    map_mask(b, 0x0F);
}

static uint32_t screen(unsigned offset)
{
    return 0xA0000u + offset;
}

static unsigned line_bytes(const Bios *b)
{
    return bios_video_kind(b) == BIOS_256 ? 320u : bios_bda16(b, BDA_COLUMNS);
}

/* Writes `color` (bit 7: XOR) to the bits of `mask` of a planar byte. */
static void planar_bits(Bios *b, unsigned offset, uint8_t mask, unsigned color)
{
    gc(b, 0, color & 0x0F);
    gc(b, 1, 0x0F);
    gc(b, 3, (color & 0x80) ? 0x18 : 0x00);
    gc(b, 8, mask);
    (void)x86_cpu_peek8(b->cpu, screen(offset));   /* the latches */
    x86_cpu_poke8(b->cpu, screen(offset), 0xFF);
}

/* ---- Palette ------------------------------------------------------------------- */

/* Mode 13h's palette, laid out as IBM's: the 16 EGA colours, 16 greys,
 * then 9 rings of 24 hues (three intensities, each at three saturations),
 * black at the end. */
void bios_gfx_load_dac256(Bios *b)
{
    static const uint8_t GREYS[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50,
                                       56, 63 };
    static const uint8_t LEVELS[9][5] = {
        { 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 },
        { 0, 7, 14, 21, 28 },  { 14, 17, 21, 24, 28 }, { 20, 22, 24, 26, 28 },
        { 0, 4, 8, 12, 16 },   { 8, 10, 12, 14, 16 },  { 11, 12, 13, 15, 16 },
    };
    /* the hue ring: which level each of R, G, B has at each of 24 steps */
    static const uint8_t RING[24][3] = {
        { 0, 0, 4 }, { 1, 0, 4 }, { 2, 0, 4 }, { 3, 0, 4 }, { 4, 0, 4 }, { 4, 0, 3 },
        { 4, 0, 2 }, { 4, 0, 1 }, { 4, 0, 0 }, { 4, 1, 0 }, { 4, 2, 0 }, { 4, 3, 0 },
        { 4, 4, 0 }, { 3, 4, 0 }, { 2, 4, 0 }, { 1, 4, 0 }, { 0, 4, 0 }, { 0, 4, 1 },
        { 0, 4, 2 }, { 0, 4, 3 }, { 0, 4, 4 }, { 0, 3, 4 }, { 0, 2, 4 }, { 0, 1, 4 },
    };
    unsigned i, k;
    bios_out(b, 0x3C6, 0xFF);
    bios_out(b, 0x3C8, 0);
    for (i = 0; i < 16; i++) {
        unsigned r = ((i >> 2) & 1) * 42 + ((i >> 3) & 1) * 21;
        unsigned g = ((i >> 1) & 1) * 42 + ((i >> 3) & 1) * 21;
        unsigned bl = (i & 1) * 42 + ((i >> 3) & 1) * 21;
        if (i == 6) {
            g = 21;   /* brown */
        }
        bios_out(b, 0x3C9, (uint8_t)r);
        bios_out(b, 0x3C9, (uint8_t)g);
        bios_out(b, 0x3C9, (uint8_t)bl);
    }
    for (i = 0; i < 16; i++) {
        for (k = 0; k < 3; k++) {
            bios_out(b, 0x3C9, GREYS[i]);
        }
    }
    for (i = 0; i < 9 * 24; i++) {
        for (k = 0; k < 3; k++) {
            bios_out(b, 0x3C9, LEVELS[i / 24][RING[i % 24][k]]);
        }
    }
    for (i = 248; i < 256; i++) {
        for (k = 0; k < 3; k++) {
            bios_out(b, 0x3C9, 0);
        }
    }
}

/* ---- Drawing --------------------------------------------------------------------- */

void bios_gfx_clear(Bios *b)
{
    unsigned i, size = bios_video_kind(b) == BIOS_256 ? 64000u : 0x10000u;
    if (cga(b)) {
        for (i = 0; i < 0x4000; i += 2) {
            x86_cpu_poke16(b->cpu, 0xB8000u + i, 0);
        }
        return;
    }
    gc_restore(b);
    for (i = 0; i < size; i += 2) {
        x86_cpu_poke16(b->cpu, screen(i), 0);
    }
}

/* Where pixel x is in its CGA byte: the shift of its bits, and their mask. */
static void cga_pixel(const Bios *b, unsigned x, unsigned *shift, unsigned *mask)
{
    unsigned bits = cga_bits(b);
    *shift = 8 - bits - (x * bits) % 8;
    *mask = (1u << bits) - 1;
}

void bios_gfx_pixel(Bios *b, unsigned x, unsigned y, unsigned color)
{
    if (bios_video_kind(b) == BIOS_VBE) {
        return;   /* the BIOS draws nothing in VBE modes */
    }
    if (cga(b)) {
        unsigned shift, mask;
        uint32_t at = cga_screen(x * cga_bits(b) / 8, y);
        uint8_t old = x86_cpu_peek8(b->cpu, at);
        cga_pixel(b, x, &shift, &mask);
        uint8_t bits = (uint8_t)((color & mask) << shift);
        x86_cpu_poke8(b->cpu, at, (color & 0x80) ? old ^ bits
                                                 : (uint8_t)((old & ~(mask << shift)) | bits));
        return;
    }
    if (bios_video_kind(b) == BIOS_256) {
        /* 8 bits of colour: bit 7 is no XOR here (the VGA BIOS's) */
        x86_cpu_poke8(b->cpu, screen(y * 320u + x), (uint8_t)color);
        return;
    }
    planar_bits(b, y * line_bytes(b) + x / 8, (uint8_t)(0x80 >> (x & 7)), color);
    gc_restore(b);
}

unsigned bios_gfx_read_pixel(Bios *b, unsigned x, unsigned y)
{
    unsigned p, color = 0;
    if (bios_video_kind(b) == BIOS_VBE) {
        return 0;   /* the BIOS draws nothing in VBE modes */
    }
    if (cga(b)) {
        unsigned shift, mask;
        cga_pixel(b, x, &shift, &mask);
        return (x86_cpu_peek8(b->cpu, cga_screen(x * cga_bits(b) / 8, y)) >> shift) & mask;
    }
    if (bios_video_kind(b) == BIOS_256) {
        return x86_cpu_peek8(b->cpu, screen(y * 320u + x));
    }
    for (p = 0; p < 4; p++) {
        gc(b, 4, p);
        if (x86_cpu_peek8(b->cpu, screen(y * line_bytes(b) + x / 8)) & (0x80 >> (x & 7))) {
            color |= 1u << p;
        }
    }
    gc_restore(b);
    return color;
}

/* The font INT 43h points at (in the CGA's modes, INT 1Fh for characters
 * 80h-FFh), glyph line `line` of `ch`. */
static uint8_t glyph(const Bios *b, unsigned ch, unsigned line)
{
    unsigned vector = 0x43;
    uint32_t font;
    if (cga(b) && ch >= 0x80) {
        vector = 0x1F;
        ch -= 0x80;
    }
    font = (uint32_t)x86_cpu_peek16(b->cpu, vector * 4 + 2) * 16u +
           x86_cpu_peek16(b->cpu, vector * 4);
    return x86_cpu_peek8(b->cpu, font + ch * bios_bda16(b, BDA_CHAR_HEIGHT) + line);
}

/* A glyph line in the CGA's modes: its dots in `color`, the rest 0 (or,
 * with bit 7, XORed into what is there). */
static void cga_char_line(Bios *b, unsigned col, unsigned y, uint8_t bits, unsigned color)
{
    unsigned depth = cga_bits(b), bytes = depth, i, dot;
    for (i = 0; i < bytes; i++) {
        uint32_t at = cga_screen(col * bytes + i, y);
        unsigned value = 0, dots = 8 / depth;
        for (dot = 0; dot < dots; dot++) {
            if (bits & (0x80 >> (i * dots + dot))) {
                value |= (color & ((1u << depth) - 1)) << (8 - depth * (dot + 1));
            }
        }
        if (color & 0x80) {
            value ^= x86_cpu_peek8(b->cpu, at);
        }
        x86_cpu_poke8(b->cpu, at, (uint8_t)value);
    }
}

void bios_gfx_char(Bios *b, unsigned row, unsigned col, unsigned ch, unsigned color)
{
    unsigned height = bios_bda16(b, BDA_CHAR_HEIGHT), line, x;
    if (bios_video_kind(b) == BIOS_VBE) {
        return;   /* the BIOS draws nothing in VBE modes */
    }
    for (line = 0; line < height; line++) {
        uint8_t bits = glyph(b, ch, line);
        unsigned y = row * height + line;
        if (cga(b)) {
            cga_char_line(b, col, y, bits, color);
            continue;
        }
        if (bios_video_kind(b) == BIOS_256) {
            for (x = 0; x < 8; x++) {   /* the dots in `color`, the rest 0 */
                bios_gfx_pixel(b, col * 8 + x, y, (bits & (0x80 >> x)) ? color : 0);
            }
            continue;
        }
        planar_bits(b, y * line_bytes(b) + col, bits, color);
        if (!(color & 0x80)) {
            planar_bits(b, y * line_bytes(b) + col, (uint8_t)~bits, 0);   /* black around */
        }
    }
    gc_restore(b);
}

/* Copies a pixel row's bytes for cell columns [left, right]. */
static void copy_line(Bios *b, unsigned from, unsigned to, unsigned left, unsigned right)
{
    unsigned bytes = bios_video_kind(b) == BIOS_256 ? 8u : cga(b) ? cga_bits(b) : 1u, i;
    unsigned first = left * bytes, last = (right + 1) * bytes;
    if (cga(b)) {
        for (i = first; i < last; i++) {
            x86_cpu_poke8(b->cpu, cga_screen(i, to), x86_cpu_peek8(b->cpu, cga_screen(i, from)));
        }
        return;
    }
    for (i = first; i < last; i++) {
        uint8_t v = x86_cpu_peek8(b->cpu, screen(from * line_bytes(b) + i));   /* latches */
        x86_cpu_poke8(b->cpu, screen(to * line_bytes(b) + i), v);
    }
}

static void fill_line(Bios *b, unsigned y, unsigned left, unsigned right, unsigned color)
{
    unsigned i;
    if (cga(b)) {
        unsigned bytes = cga_bits(b);
        uint8_t fill = (uint8_t)(bytes == 2 ? (color & 3) * 0x55u : (color & 1) * 0xFFu);
        for (i = left * bytes; i < (right + 1) * bytes; i++) {
            x86_cpu_poke8(b->cpu, cga_screen(i, y), fill);
        }
        return;
    }
    if (bios_video_kind(b) == BIOS_256) {
        for (i = left * 8; i < (right + 1) * 8; i++) {
            x86_cpu_poke8(b->cpu, screen(y * 320u + i), (uint8_t)color);
        }
        return;
    }
    for (i = left; i <= right; i++) {
        planar_bits(b, y * line_bytes(b) + i, 0xFF, color & 0x0F);
    }
    gc_restore(b);
}

void bios_gfx_scroll(Bios *b, unsigned top, unsigned left, unsigned bottom, unsigned right,
                     unsigned lines, unsigned color, bool up)
{
    unsigned height = bios_bda16(b, BDA_CHAR_HEIGHT);
    unsigned cells = bottom - top + 1, r, line;
    if (bios_video_kind(b) == BIOS_VBE) {
        return;   /* the BIOS draws nothing in VBE modes */
    }
    if (lines == 0 || lines > cells) {
        lines = cells;
    }
    if (bios_video_kind(b) == BIOS_PLANAR) {
        gc(b, 5, 0x01);   /* write mode 1: the latches, all four planes */
    }
    for (r = 0; r < cells; r++) {
        unsigned dst = up ? top + r : bottom - r;
        bool blank = r + lines >= cells;
        unsigned src = up ? dst + lines : dst - lines;
        for (line = 0; line < height && !blank; line++) {
            copy_line(b, src * height + line, dst * height + line, left, right);
        }
    }
    gc_restore(b);
    for (r = 0; r < lines; r++) {
        unsigned dst = up ? bottom - r : top + r;
        for (line = 0; line < height; line++) {
            fill_line(b, dst * height + line, left, right, color);
        }
    }
}
