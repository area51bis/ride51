/*
 * emu/msx/msx_tape_rec.c - What the MSX saves to a tape (see msx_tape_rec.h).
 */
#include "emu/msx/msx_tape_rec.h"

#include "core/alloc.h"
#include "fileformat/msx/fmt_msx_cas.h"

#include <string.h>

/* A tone's half cycles, in T-states: from 4800 Hz (2400 baud's high, 373) to 1200 Hz (1491),
 * with room; a block's tone is at least this many of them (the BIOS's shortest: 4000). */
#define TONE_SHORTEST   150u
#define TONE_LONGEST    2000u
#define TONE_HALVES     256u
/* High half cycles between two bytes past which a new block begins (the two stop bits are 8). */
#define IDLE_HALVES     64u
/* A pause longer than this many high half cycles ends the block. */
#define GAP_HALVES      8u

/* `count` bytes at the CAS's end: `bytes`, or zeros. */
static void put(MsxTapeRec *rec, const uint8_t *bytes, size_t count)
{
    if (count == 0) {
        return;
    }
    if (rec->size + count > rec->cap) {
        rec->cap = (rec->size + count) * 2u + 256u;
        rec->cas = (uint8_t *)core_realloc(rec->cas, rec->cap);
    }
    if (bytes != NULL) {
        memcpy(rec->cas + rec->size, bytes, count);
    } else {
        memset(rec->cas + rec->size, 0, count);
    }
    rec->size += count;
    rec->changed = true;
}

void msx_tape_rec_init(MsxTapeRec *rec, const uint8_t *cas, size_t size)
{
    memset(rec, 0, sizeof *rec);
    rec->cap = size + 256u;               /* a blank tape has its CAS too */
    rec->cas = (uint8_t *)core_alloc(rec->cap);
    put(rec, cas, size);
    rec->changed = false;
}

void msx_tape_rec_fini(MsxTapeRec *rec)
{
    core_free(rec->cas);
    memset(rec, 0, sizeof *rec);
}

void msx_tape_rec_block(MsxTapeRec *rec)
{
    put(rec, NULL, (FMT_MSX_CAS_MARK - rec->size % FMT_MSX_CAS_MARK) % FMT_MSX_CAS_MARK);
    put(rec, fmt_msx_cas_mark, FMT_MSX_CAS_MARK);
}

void msx_tape_rec_byte(MsxTapeRec *rec, uint8_t byte)
{
    put(rec, &byte, 1);
}

bool msx_tape_rec_take_changed(MsxTapeRec *rec)
{
    bool changed = rec->changed;
    rec->changed = false;
    return changed;
}

/* Waiting for a tone again (the block, if any, has ended). */
static void lost(MsxTapeRec *rec)
{
    rec->decoding = false;
    rec->tone = 0;
    rec->tone_sum = 0;
}

void msx_tape_rec_stop(MsxTapeRec *rec)
{
    lost(rec);
}

/* A bit of the frame read: the start bit (a new block first after a tone), the data's, the
 * stop bits (a 0 there: the signal is lost). */
static void bit_read(MsxTapeRec *rec, unsigned value)
{
    rec->highs = 0;
    rec->lows = 0;
    if (rec->bit == 0) {
        if (rec->idle >= IDLE_HALVES) {
            msx_tape_rec_block(rec);
        }
        rec->idle = 0;
        rec->byte = 0;
    } else if (rec->bit <= 8) {
        rec->byte |= (uint8_t)(value << (rec->bit - 1u));
        if (rec->bit == 8) {
            msx_tape_rec_byte(rec, rec->byte);
        }
    } else if (value == 0) {
        lost(rec);
        return;
    }
    rec->bit = (uint8_t)(rec->bit == 10 ? 0 : rec->bit + 1);
}

/* A half cycle in a block: a 0 is two low ones, a 1 four high ones; high ones before a start
 * bit are the line idle. */
static void data_half(MsxTapeRec *rec, bool low)
{
    if (low) {
        if (rec->highs != 0) {
            lost(rec);
        } else if (++rec->lows == 2) {
            bit_read(rec, 0);
        }
    } else if (rec->lows != 0) {
        lost(rec);
    } else if (rec->bit == 0) {
        rec->idle++;
    } else if (++rec->highs == 4) {
        bit_read(rec, 1);
    }
}

/* A half cycle while waiting: the tone's, or after a long enough tone the start bit's first
 * (twice as long), which begins a block. */
static void tone_half(MsxTapeRec *rec, uint32_t length)
{
    uint32_t average = rec->tone != 0 ? (uint32_t)(rec->tone_sum / rec->tone) : 0;
    if (rec->tone >= TONE_HALVES && length * 2u > average * 3u && length < average * 3u) {
        msx_tape_rec_block(rec);
        rec->decoding = true;
        rec->half = average;
        rec->bit = 0;
        rec->idle = 0;
        rec->highs = 0;
        rec->lows = 1;
        return;
    }
    if (rec->tone != 0 && (length * 4u < average * 3u || length * 4u > average * 5u)) {
        rec->tone = 0;
        rec->tone_sum = 0;
    }
    if (length >= TONE_SHORTEST && length <= TONE_LONGEST) {
        rec->tone++;
        rec->tone_sum += length;
    }
}

void msx_tape_rec_signal(MsxTapeRec *rec, EmuTime now, bool level)
{
    EmuTime length = now - rec->last;
    if (level == rec->level) {
        return;
    }
    rec->level = level;
    rec->last = now;
    if (!rec->decoding) {
        tone_half(rec, length > TONE_LONGEST * 4u ? TONE_LONGEST * 4u : (uint32_t)length);
    } else if (length > (EmuTime)rec->half * GAP_HALVES) {
        lost(rec);
    } else {
        data_half(rec, length * 2u > (EmuTime)rec->half * 3u);
    }
}
