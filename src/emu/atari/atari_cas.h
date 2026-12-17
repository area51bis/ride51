/*
 * emu/atari/atari_cas.h - The program recorder (the 1010) and its tape: CAS files (22 §8).
 *
 * A CAS file is chunks: a type (4 characters), a length, an aux word, the bytes. "FUJI" the
 * tape's description; "baud" the rate of the data that follow (600 until one says); "data" a
 * record (aux: the gap before it, in ms; the bytes, as POKEY receives them: a start bit, eight
 * bits from the lowest, a stop bit); "fsk " raw signal (aux: the gap; the bytes, 16-bit
 * lengths in tenths of ms of the line low and high in turn, low first); others (turbo's
 * "pwm" chunks) kept as they are and played as their gap only.
 *
 * Playing (PLAY down and the motor on): the line (the recorder's data in, POKEY's serial
 * input) high through each gap, then the record's bits at its rate; a data record's bytes
 * given whole to POKEY half-way through their stop bit (atari_cas_next, atari_cas_step). Times
 * are exact fractions of the machine's clock from each record's start, so they never drift.
 * Stopped (the motor off, PLAY up), the tape keeps its place inside the record.
 *
 * Recording (RECORD and PLAY down, the motor on): the bytes POKEY sends go at the tape's end,
 * a new data record (at 600 baud) after a pause longer than three bytes, its gap the pause.
 * And a record read or written at once (fast load, atari_cas_read_record,
 * atari_cas_write_record).
 *
 * Ownership: the tape owns its records (atari_cas_close). Thread-safety: none.
 */
#ifndef EMU_ATARI_ATARI_CAS_H
#define EMU_ATARI_ATARI_CAS_H

#include "core/status.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

typedef enum AtariCasKind { ATARI_CAS_DATA, ATARI_CAS_FSK, ATARI_CAS_OTHER } AtariCasKind;

typedef struct AtariCasRecord {
    uint8_t  kind;               /* AtariCasKind */
    char     type[4];            /* an other's chunk type */
    uint16_t baud;               /* a data record's rate */
    uint16_t aux;                /* the gap before it (ms) */
    uint8_t *bytes;
    size_t   size;
} AtariCasRecord;

typedef struct AtariCas {
    AtariCasRecord *records;
    size_t   count, capacity;
    uint8_t *fuji;               /* the description's bytes */
    size_t   fuji_size;
    uint32_t hz;                 /* the machine's clock */
    bool     modified;           /* recorded on since opened or saved */
    /* playing */
    size_t   record;             /* the record playing (count: the end) */
    size_t   step;               /* its next step */
    bool     playing;
    EmuTime  origin;             /* machine time of the record's start, while playing */
    EmuTime  elapsed;            /* time into the record, while stopped */
    bool     level;              /* the line */
    uint32_t fsk_tenths;         /* an FSK record's lengths before its next step */
    /* recording */
    EmuTime  last_byte;          /* when the last byte recorded ended (the tape moving) */
    EmuTime  pause;              /* while stopped: the tape's time since then */
} AtariCas;

/* A CAS file; NULL `data`: a blank tape. False with why in `error`. */
bool atari_cas_open(AtariCas *cas, const uint8_t *data, size_t size, uint32_t hz,
                    CoreError *error);
void atari_cas_close(AtariCas *cas);

/* The tape as a CAS file (core_free it). */
void atari_cas_image(const AtariCas *cas, uint8_t **out, size_t *size);

/* Playing from `now` (where it was), or stopped at `now`. */
void atari_cas_play(AtariCas *cas, EmuTime now);
void atari_cas_stop(AtariCas *cas, EmuTime now);
/* Back to its start (stopped). */
void atari_cas_rewind(AtariCas *cas);

/* When the next step plays (EMU_TIME_NEVER: stopped, or the end), and that step: the line
 * (`level`) set, and a byte (0-255) complete or -1. */
EmuTime atari_cas_next(const AtariCas *cas);
int     atari_cas_step(AtariCas *cas);

/* A byte POKEY sends while recording, its shifting started at `at` (600 baud). */
void atari_cas_record_byte(AtariCas *cas, uint8_t byte, EmuTime at);

/* At `now`, the next data record from where the tape is (a record begun: the next), into
 * `out` (at most `capacity` bytes), the tape past it; false at the end. */
bool atari_cas_read_record(AtariCas *cas, uint8_t *out, size_t capacity, size_t *length,
                           EmuTime now);
/* At `now`, a data record of `size` bytes at the tape's end (600 baud), its gap the tape's
 * time since the last byte (or since it started; at least 250 ms), the tape there. */
void atari_cas_write_record(AtariCas *cas, const uint8_t *bytes, size_t size, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_CAS_H */
