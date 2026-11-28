/*
 * emu/zx/zx_text.c - The screen read back as text (see zx_text.h).
 */
#include "emu/zx/zx_text.h"

#define CHARS 23606u   /* system variable: the character set's address minus 256 */

/* The bitmap's offset of line `line` (0-191), column `column`. */
static unsigned bitmap_offset(unsigned line, unsigned column)
{
    return ((line & 0xC0u) << 5) | ((line & 7u) << 8) | ((line & 0x38u) << 2) | column;
}

/* A byte of the character set: in the 48K BASIC's ROM when CHARS points
 * into a ROM (the 128K's editor prints with it while its own ROM is
 * paged in), else as the CPU sees it. */
static uint8_t charset_byte(const ZxMachine *m, uint16_t address)
{
    if (address < ZX_PAGE_SIZE) {
        return m->rom[(size_t)m->model->tape_rom * ZX_PAGE_SIZE + address];
    }
    return zx_machine_peek(m, address);
}

void zx_text_row(const ZxMachine *m, unsigned row, char out[ZX_TEXT_COLUMNS + 1])
{
    const uint8_t *screen = zx_machine_bank(m, m->screen_bank);   /* the one shown */
    uint16_t charset = (uint16_t)(zx_machine_peek(m, CHARS) |
                                  (zx_machine_peek(m, CHARS + 1u) << 8));
    unsigned column, line, c;
    charset = (uint16_t)(charset + 256u);   /* character 32's glyph */
    for (column = 0; column < ZX_TEXT_COLUMNS; column++) {
        uint8_t cell[8];
        out[column] = '?';
        for (line = 0; line < 8; line++) {
            cell[line] = screen[bitmap_offset(row * 8u + line, column)];
        }
        for (c = 32; c < 128; c++) {
            unsigned i;
            for (i = 0; i < 8; i++) {
                uint8_t glyph = charset_byte(m, (uint16_t)(charset + (c - 32u) * 8u + i));
                uint8_t inverse = (uint8_t)~glyph;   /* INVERSE 1 */
                if (cell[i] != glyph && cell[i] != inverse) {
                    break;
                }
            }
            if (i == 8) {
                out[column] = (char)c;
                break;
            }
        }
    }
    out[ZX_TEXT_COLUMNS] = '\0';
}
