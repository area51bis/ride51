/*
 * emu/sms/sms_tape_rec.c - What the SC-3000 saves to a tape (see sms_tape_rec.h).
 */
#include "emu/sms/sms_tape_rec.h"

#include "fileformat/sms/fmt_sc_bit.h"

#include <string.h>

#define SILENCE_HALVES 8u      /* a 0's half cycles a silence is longer than */

void sms_tape_rec_init(SmsTapeRec *rec, const uint8_t *data, size_t size, uint32_t hz)
{
    memset(rec, 0, sizeof *rec);
    core_strbuf_init(&rec->bits);
    core_strbuf_append(&rec->bits, (const char *)data, size);
    rec->hz = hz;
}

void sms_tape_rec_fini(SmsTapeRec *rec)
{
    core_strbuf_fini(&rec->bits);
    memset(rec, 0, sizeof *rec);
}

/* A bit or a space saved. */
static void put(SmsTapeRec *rec, char c)
{
    core_strbuf_append(&rec->bits, &c, 1);
    rec->changed = true;
}

void sms_tape_rec_edge(SmsTapeRec *rec, EmuTime now)
{
    uint64_t half = now - rec->last;
    uint64_t zero = rec->hz / (2u * FMT_SC_BIT_HZ);          /* a 0's half cycle */
    bool edged = rec->edged;
    rec->edged = true;
    rec->last = now;
    if (!edged) {
        return;
    }
    if (half > SILENCE_HALVES * zero) {
        uint64_t spaces = (half + zero) / (2u * zero);
        rec->longs = rec->shorts = 0;
        while (spaces-- > 0) {
            put(rec, ' ');
        }
        return;
    }
    if (4u * half > 3u * zero) {      /* nearer a 0's half cycle than a 1's */
        rec->shorts = 0;
        if (++rec->longs == 2) {
            rec->longs = 0;
            put(rec, '0');
        }
    } else {
        rec->longs = 0;
        if (++rec->shorts == 4) {
            rec->shorts = 0;
            put(rec, '1');
        }
    }
}

bool sms_tape_rec_take_changed(SmsTapeRec *rec)
{
    bool changed = rec->changed;
    rec->changed = false;
    return changed;
}
