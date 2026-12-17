/*
 * emu/sms/sms_tape_rec.h - What the SC-3000 saves to a tape (D-122): its
 * tape output's signal (the 8255's port C bit 4) as a BIT file's bits
 * (fileformat/sms/fmt_sc_bit), after the tape's own.
 *
 * Each edge ends a half cycle: a long one (a 0's, 1200 Hz) or a short one
 * (a 1's, 2400 Hz), told apart halfway between; two long ones make a '0',
 * four short ones a '1'. A half cycle longer than four 0's is silence: a
 * ' ' for each 0's time it lasted, the bit being read dropped. Saved bits
 * always go after the tape's last, wherever the tape is.
 *
 * Ownership: the recorder owns its BIT file. Thread-safety: none.
 */
#ifndef EMU_SMS_SMS_TAPE_REC_H
#define EMU_SMS_SMS_TAPE_REC_H

#include "core/str.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

typedef struct SmsTapeRec {
    CoreStrBuf bits;       /* the BIT file: the tape's, then the saved bits */
    bool       changed;    /* bits saved since sms_tape_rec_take_changed */
    uint32_t   hz;         /* the machine's clock */
    bool       edged;      /* an edge seen: `last` is one */
    EmuTime    last;       /* the last edge */
    uint8_t    longs;      /* the bit being read: its long and short half cycles */
    uint8_t    shorts;
} SmsTapeRec;

/* A recorder whose tape is BIT file `data` (`size` 0: a blank tape), on a clock of `hz`. */
void sms_tape_rec_init(SmsTapeRec *rec, const uint8_t *data, size_t size, uint32_t hz);
void sms_tape_rec_fini(SmsTapeRec *rec);

/* An edge of the tape output at `now`. */
void sms_tape_rec_edge(SmsTapeRec *rec, EmuTime now);

/* Whether bits were saved since the last call (then false until more are). */
bool sms_tape_rec_take_changed(SmsTapeRec *rec);

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_TAPE_REC_H */
