/*
 * emu/cpc/cpc_text.c - The screen as text (see cpc_text.h).
 */
#include "emu/cpc/cpc_text.h"

#define FONT 0x3800u   /* the font in the lower ROM: 256 characters of 8 rows */

/* Bytes of a text cell (8 pixels) in `mode`. */
static unsigned cell_bytes(unsigned mode)
{
    return (mode & 3u) == 2 ? 1u : (mode & 3u) == 1 ? 2u : 4u;
}

unsigned cpc_text_rows(const CpcMachine *m)
{
    return m->crtc.regs[6];
}

unsigned cpc_text_columns(const CpcMachine *m)
{
    unsigned columns = m->crtc.regs[1] * 2u / cell_bytes(m->ga.mode);
    return columns < CPC_TEXT_MAX_COLUMNS ? columns : CPC_TEXT_MAX_COLUMNS;
}

/* The byte at CRTC address `ma` (a character), its byte `which`, raster `ra`. */
static uint8_t screen_byte(const CpcMachine *m, unsigned ma, unsigned which, unsigned ra)
{
    size_t address = ((size_t)(ma & 0x3000u) << 2) | ((size_t)(ra & 7u) << 11) |
                     ((size_t)(ma & 0x03FFu) << 1) | (which & 1u);
    return m->ram[address];
}

/* The cell's 8 rows, a bit set for each pixel not of pen 0. */
static void cell(const CpcMachine *m, unsigned row, unsigned column, uint8_t rows[8])
{
    unsigned base = ((unsigned)m->crtc.regs[12] << 8) | m->crtc.regs[13];
    unsigned bytes = cell_bytes(m->ga.mode), ra, j, i;
    for (ra = 0; ra < 8; ra++) {
        uint8_t bits = 0;
        for (j = 0; j < bytes; j++) {
            unsigned k = column * bytes + j;
            uint8_t pens[8];
            unsigned count = cpc_ga_pens(m->ga.mode, screen_byte(m, base + row * m->crtc.regs[1] +
                                                                        k / 2u, k, ra),
                                         pens);
            for (i = 0; i < count; i++) {
                bits = (uint8_t)(bits << 1 | (pens[i] != 0 ? 1u : 0u));
            }
        }
        rows[ra] = bits;
    }
}

/* Whether the cell is character `c` of the font, as it is or inverted. */
static bool is_char(const uint8_t *font, const uint8_t rows[8], unsigned c)
{
    bool same = true, inverse = true;
    unsigned y;
    for (y = 0; y < 8; y++) {
        uint8_t inverted = (uint8_t)~font[c * 8u + y];   /* a variable: GCC 8's sign-compare */
        same = same && rows[y] == font[c * 8u + y];
        inverse = inverse && rows[y] == inverted;
    }
    return same || inverse;
}

static char match(const CpcMachine *m, const uint8_t rows[8])
{
    const uint8_t *font = m->rom + (size_t)CPC_ROM_LOWER * CPC_PAGE_SIZE + FONT;
    unsigned c, y, blank = 0;
    for (y = 0; y < 8; y++) {
        blank |= rows[y];
    }
    if (blank == 0) {
        return ' ';
    }
    for (c = 32; c < 127; c++) {
        if (is_char(font, rows, c)) {
            return (char)c;
        }
    }
    return is_char(font, rows, CPC_TEXT_COPYRIGHT) ? (char)CPC_TEXT_COPYRIGHT : '?';
}

void cpc_text_row(const CpcMachine *m, unsigned row, char out[CPC_TEXT_MAX_COLUMNS + 1])
{
    unsigned columns = cpc_text_columns(m), column;
    for (column = 0; column < columns; column++) {
        uint8_t rows[8];
        cell(m, row, column, rows);
        out[column] = match(m, rows);
    }
    out[columns] = '\0';
}
