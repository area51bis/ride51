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

/* ---- The ZX81's and the ZX80's: their display file ----------------------------------- */

#define ZX81_D_FILE   0x400Cu
#define ZX81_NEWLINE  0x76u
#define ZX81_D_FILE_MOST (ZX_TEXT_ROWS * (ZX_TEXT_COLUMNS + 1u) + 1u)

/* Row `row` of the ZX81's display file (D_FILE: a NEWLINE, then each row's
 * characters and its NEWLINE, short rows ending early as a 1 KB ZX81's). */
static void zx81_row(const ZxMachine *m, unsigned row, char out[ZX_TEXT_COLUMNS + 1])
{
    uint16_t at = (uint16_t)(zx_machine_peek(m, ZX81_D_FILE) |
                             (zx_machine_peek(m, ZX81_D_FILE + 1u) << 8));
    uint16_t end = (uint16_t)(at + ZX81_D_FILE_MOST);
    unsigned column = 0;
    at++;                                                   /* its first NEWLINE */
    while (row > 0 && at != end) {
        if (zx_machine_peek(m, at++) == ZX81_NEWLINE) {
            row--;
        }
    }
    for (; column < ZX_TEXT_COLUMNS && at != end; column++) {
        uint8_t c = zx_machine_peek(m, at++);
        if (c == ZX81_NEWLINE) {
            break;
        }
        out[column] = (c & 0x40u) ? '?' : m->model->basic81->chars[c & 0x3Fu];
    }
    for (; column < ZX_TEXT_COLUMNS; column++) {
        out[column] = ' ';
    }
    out[ZX_TEXT_COLUMNS] = '\0';
}

void zx_text_row(const ZxMachine *m, unsigned row, char out[ZX_TEXT_COLUMNS + 1])
{
    const uint8_t *screen = zx_machine_bank(m, m->screen_bank);   /* the one shown */
    uint16_t charset = (uint16_t)(zx_machine_peek(m, CHARS) |
                                  (zx_machine_peek(m, CHARS + 1u) << 8));
    unsigned column, line, c;
    if (m->model->devices & ZX_DEVICE_ULA81) {
        zx81_row(m, row, out);
        return;
    }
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
