/*
 * emu/msx/msx_tape_rec.h - What the MSX saves to a tape (16 §6): the
 * blocks it writes, appended to the tape's CAS file.
 *
 * Two ways in. The tape output's signal (the PPI's port C bit 5, while the
 * motor runs), decoded as the BIOS reads a tape: Kansas City Standard at
 * any baud (1200 or 2400), the header tone's half cycles giving it; a 0 is
 * one cycle at the low frequency, a 1 two at the high one; each byte a
 * start bit (0), eight bits from the lowest, two stop bits (1). A header
 * tone (or a pause) between bytes starts a new block. Or the bytes
 * themselves, given by the BIOS's TAPOON, TAPOUT and TAPOOF when fast load
 * answers them.
 *
 * Each block goes on the CAS as BASIC's tapes have them: from a multiple
 * of 8 bytes (zeros before it), its mark, its bytes. Saved blocks always
 * go after the tape's last block, wherever the tape is.
 *
 * Ownership: the recorder owns its CAS. Thread-safety: none.
 */
#ifndef EMU_MSX_MSX_TAPE_REC_H
#define EMU_MSX_MSX_TAPE_REC_H

#include "core/defs.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

typedef struct MsxTapeRec {
    uint8_t *cas;          /* the tape's CAS: its blocks, then the saved ones */
    size_t   size, cap;
    bool     changed;      /* blocks saved since msx_tape_rec_take_changed */
    /* Decoding the signal. */
    bool     level;        /* the output's level since `last` */
    EmuTime  last;         /* its last edge */
    bool     decoding;     /* in a block's bytes (else waiting for a tone) */
    uint32_t tone;         /* half cycles of the tone so far, ... */
    uint64_t tone_sum;     /* ... their length, ... */
    uint32_t half;         /* ... a high half cycle's length when the block began */
    uint32_t idle;         /* high half cycles while waiting for a start bit */
    uint8_t  highs, lows;  /* the bit being read: its half cycles */
    uint8_t  bit;          /* the frame's bit being read: 0 start, 1-8 data, 9-10 stop */
    uint8_t  byte;
} MsxTapeRec;

/* A recorder whose tape holds `size` bytes of CAS (0: a blank tape). */
void msx_tape_rec_init(MsxTapeRec *rec, const uint8_t *cas, size_t size);
void msx_tape_rec_fini(MsxTapeRec *rec);

/* The tape output at `level` from `now` (the motor running). */
void msx_tape_rec_signal(MsxTapeRec *rec, EmuTime now, bool level);

/* The motor stopped: the block being written ends. */
void msx_tape_rec_stop(MsxTapeRec *rec);

/* TAPOON: a new block; TAPOUT: its next byte. */
void msx_tape_rec_block(MsxTapeRec *rec);
void msx_tape_rec_byte(MsxTapeRec *rec, uint8_t byte);

/* Whether blocks were saved since the last call (then false until more are). */
bool msx_tape_rec_take_changed(MsxTapeRec *rec);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_TAPE_REC_H */
