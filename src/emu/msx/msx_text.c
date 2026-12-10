/*
 * emu/msx/msx_text.c - The screen's text (see msx_text.h).
 */
#include "emu/msx/msx_text.h"

#define TEXT_ROWS 24u

/* The mode's columns: text 2 80, text 40, graphics 1 32, the others none. */
unsigned msx_text_columns(const MsxMachine *m)
{
    const Tms9918 *v = &m->vdp;
    if (tms_text2(v)) {
        return 80u;
    }
    if ((v->reg[1] & TMS_R1_M1) && !(v->reg[0] & (TMS_R0_M4 | TMS_R0_M5))) {
        return 40u;
    }
    return (v->reg[1] & TMS_R1_M2) || (v->reg[0] & TMS_R0_M3) ? 0u : 32u;
}

unsigned msx_text_rows(const MsxMachine *m)
{
    return msx_text_columns(m) != 0 ? TEXT_ROWS : 0u;
}

void msx_text_row(const MsxMachine *m, unsigned row, char *line)
{
    unsigned columns = msx_text_columns(m), i;
    for (i = 0; i < columns; i++) {
        uint8_t c = m->vdp.vram[tms_name_address(&m->vdp, row * columns + i)];
        line[i] = c >= 0x20u && c < 0x7Fu ? (char)c : ' ';
    }
    line[columns] = '\0';
}
