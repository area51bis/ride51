/*
 * emu/atari/atari_cas.c - The program recorder and its tape (see atari_cas.h).
 */
#include "emu/atari/atari_cas.h"

#include "core/alloc.h"

#include <string.h>

#define CHUNK_HEADER  8u
#define DEFAULT_BAUD  600u
#define BYTE_BITS     10u
#define BYTE_STEPS    11u        /* each bit's level, then the byte given */
#define NEW_RECORD    3u         /* bytes' time of pause that starts a record */
#define WRITTEN_GAP   250u       /* ms: a record written at once at least after the OS's short
                                    gap (else its bytes would follow the last at no time) */

static uint16_t word(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

/* ---- The file ------------------------------------------------------------------------ */

static AtariCasRecord *add_record(AtariCas *c, AtariCasKind kind, const uint8_t *bytes,
                                  size_t size)
{
    AtariCasRecord *r;
    if (c->count == c->capacity) {
        c->capacity = c->capacity == 0 ? 16u : c->capacity * 2u;
        c->records = (AtariCasRecord *)core_realloc(c->records,
                                                    c->capacity * sizeof *c->records);
    }
    r = &c->records[c->count++];
    memset(r, 0, sizeof *r);
    r->kind = (uint8_t)kind;
    r->baud = DEFAULT_BAUD;
    r->bytes = (uint8_t *)core_alloc(size > 0 ? size : 1u);
    if (size > 0) {
        memcpy(r->bytes, bytes, size);
    }
    r->size = size;
    return r;
}

bool atari_cas_open(AtariCas *c, const uint8_t *data, size_t size, uint32_t hz, CoreError *err)
{
    static const uint8_t BLANK[] = "RIDE51";
    size_t pos = 0;
    uint16_t baud = DEFAULT_BAUD;
    memset(c, 0, sizeof *c);
    c->hz = hz;
    c->level = true;
    if (data == NULL) {
        c->fuji = (uint8_t *)core_alloc(sizeof BLANK - 1u);
        memcpy(c->fuji, BLANK, sizeof BLANK - 1u);
        c->fuji_size = sizeof BLANK - 1u;
        return true;
    }
    if (size < CHUNK_HEADER || memcmp(data, "FUJI", 4) != 0) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not an Atari tape (CAS)");
        return false;
    }
    while (pos + CHUNK_HEADER <= size) {
        const uint8_t *chunk = data + pos;
        size_t length = CORE_MIN((size_t)word(chunk + 4), size - pos - CHUNK_HEADER);
        const uint8_t *body = chunk + CHUNK_HEADER;
        AtariCasRecord *r;
        if (memcmp(chunk, "FUJI", 4) == 0) {
            core_free(c->fuji);
            c->fuji = (uint8_t *)core_alloc(length > 0 ? length : 1u);
            memcpy(c->fuji, body, length);
            c->fuji_size = length;
        } else if (memcmp(chunk, "baud", 4) == 0) {
            baud = word(chunk + 6) != 0 ? word(chunk + 6) : DEFAULT_BAUD;
        } else {
            AtariCasKind kind = memcmp(chunk, "data", 4) == 0   ? ATARI_CAS_DATA
                                : memcmp(chunk, "fsk ", 4) == 0 ? ATARI_CAS_FSK
                                                                : ATARI_CAS_OTHER;
            r = add_record(c, kind, body, length);
            memcpy(r->type, chunk, 4);
            r->baud = baud;
            r->aux = word(chunk + 6);
        }
        pos += CHUNK_HEADER + length;
    }
    return true;
}

void atari_cas_close(AtariCas *c)
{
    size_t i;
    for (i = 0; i < c->count; i++) {
        core_free(c->records[i].bytes);
    }
    core_free(c->records);
    core_free(c->fuji);
    memset(c, 0, sizeof *c);
}

static uint8_t *put_chunk(uint8_t *out, const char *type, uint16_t aux, const uint8_t *bytes,
                          size_t size)
{
    memcpy(out, type, 4);
    out[4] = (uint8_t)size;
    out[5] = (uint8_t)(size >> 8);
    out[6] = (uint8_t)aux;
    out[7] = (uint8_t)(aux >> 8);
    if (size > 0) {
        memcpy(out + CHUNK_HEADER, bytes, size);
    }
    return out + CHUNK_HEADER + size;
}

void atari_cas_image(const AtariCas *c, uint8_t **image, size_t *size)
{
    size_t total = CHUNK_HEADER + c->fuji_size, i;
    uint16_t baud = 0;
    uint8_t *out;
    for (i = 0; i < c->count; i++) {
        total += 2u * CHUNK_HEADER + c->records[i].size;      /* a baud chunk at most */
    }
    *image = out = (uint8_t *)core_alloc(total);
    out = put_chunk(out, "FUJI", 0, c->fuji, c->fuji_size);
    for (i = 0; i < c->count; i++) {
        const AtariCasRecord *r = &c->records[i];
        if (r->kind == ATARI_CAS_DATA && r->baud != baud) {
            baud = r->baud;
            out = put_chunk(out, "baud", baud, NULL, 0);
        }
        out = put_chunk(out, r->kind == ATARI_CAS_DATA ? "data" : r->type, r->aux, r->bytes,
                        r->size);
    }
    *size = (size_t)(out - *image);
}

/* ---- Playing ------------------------------------------------------------------------- */

/* A record's time, its gap's and its signal's. */
static EmuTime record_length(const AtariCas *c, const AtariCasRecord *r)
{
    EmuTime gap = (EmuTime)c->hz * r->aux / 1000u, tenths = 0;
    size_t i;
    if (r->kind == ATARI_CAS_DATA) {
        return gap + (EmuTime)r->size * BYTE_BITS * c->hz / r->baud;
    }
    for (i = 0; r->kind == ATARI_CAS_FSK && i < r->size / 2u; i++) {
        tenths += word(r->bytes + 2u * i);
    }
    return gap + tenths * c->hz / 10000u;
}

/* The current step of the current record `r`: its time from the record's start, the line's
 * level, the byte it gives (-1: none); false past its last. */
static bool step_of(const AtariCas *c, const AtariCasRecord *r, EmuTime *at, bool *level,
                    int *byte)
{
    EmuTime gap = (EmuTime)c->hz * r->aux / 1000u;
    size_t step = c->step;
    *byte = -1;
    if (r->kind == ATARI_CAS_DATA) {
        size_t j = step / BYTE_STEPS, k = step % BYTE_STEPS;
        if (j >= r->size) {
            return false;
        }
        if (k < BYTE_BITS) {
            *at = gap + (EmuTime)(j * BYTE_BITS + k) * c->hz / r->baud;
            *level = k == 0 ? false : k == 9u ? true : ((r->bytes[j] >> (k - 1u)) & 1u) != 0;
        } else {
            *at = gap + (EmuTime)((j * BYTE_BITS + 9u) * 2u + 1u) * c->hz / (2u * r->baud);
            *level = true;
            *byte = r->bytes[j];
        }
        return true;
    }
    if (r->kind == ATARI_CAS_FSK) {
        if (step > r->size / 2u) {
            return false;
        }
        *at = gap + (EmuTime)c->fsk_tenths * c->hz / 10000u;
        *level = step == r->size / 2u || step % 2u == 1u;   /* low first; high after */
        return true;
    }
    if (step > 0) {
        return false;
    }
    *at = gap;
    *level = true;
    return true;
}

/* To the start of record `record` (its gap's). */
static void begin(AtariCas *c, size_t record)
{
    c->record = record;
    c->step = 0;
    c->fsk_tenths = 0;
    c->level = true;
}

/* Where the next step is: past a record's end, the next record's start, its origin then. */
static void settle(AtariCas *c)
{
    EmuTime at;
    bool level;
    int byte;
    while (c->record < c->count && !step_of(c, &c->records[c->record], &at, &level, &byte)) {
        c->origin += record_length(c, &c->records[c->record]);
        begin(c, c->record + 1u);
    }
}

void atari_cas_play(AtariCas *c, EmuTime now)
{
    if (!c->playing) {
        c->playing = true;
        c->origin = now - c->elapsed;
        c->last_byte = now - c->pause;
    }
}

void atari_cas_stop(AtariCas *c, EmuTime now)
{
    if (c->playing) {
        c->playing = false;
        c->elapsed = now - c->origin;
        c->pause = now > c->last_byte ? now - c->last_byte : 0;
    }
}

void atari_cas_rewind(AtariCas *c)
{
    c->playing = false;
    c->elapsed = 0;
    begin(c, 0);
}

EmuTime atari_cas_next(const AtariCas *c)
{
    EmuTime at;
    bool level;
    int byte;
    if (!c->playing || c->record >= c->count
        || !step_of(c, &c->records[c->record], &at, &level, &byte)) {
        return EMU_TIME_NEVER;
    }
    return c->origin + at;
}

int atari_cas_step(AtariCas *c)
{
    EmuTime at;
    bool level;
    int byte;
    const AtariCasRecord *r = c->record < c->count ? &c->records[c->record] : NULL;
    if (r == NULL || !step_of(c, r, &at, &level, &byte)) {
        return -1;
    }
    if (r->kind == ATARI_CAS_FSK && c->step < r->size / 2u) {
        c->fsk_tenths += word(r->bytes + 2u * c->step);
    }
    c->level = level;
    c->step++;
    settle(c);
    return byte;
}

/* ---- Recording and fast load ------------------------------------------------------- */

/* The tape at the start of record `record` at `now`. */
static void place(AtariCas *c, size_t record, EmuTime now)
{
    begin(c, record);
    c->elapsed = 0;
    c->origin = now;
}

/* The tape's time since the last byte recorded (or since it started) at `now`, in ms. */
static uint16_t pause_ms(const AtariCas *c, EmuTime now)
{
    EmuTime pause = c->playing ? (now > c->last_byte ? now - c->last_byte : 0) : c->pause;
    return (uint16_t)CORE_MIN(pause * 1000u / c->hz, 0xFFFFu);
}

void atari_cas_record_byte(AtariCas *c, uint8_t byte, EmuTime at)
{
    EmuTime byte_time = (EmuTime)c->hz * BYTE_BITS / DEFAULT_BAUD;
    AtariCasRecord *last = c->count > 0 ? &c->records[c->count - 1u] : NULL;
    if (last == NULL || last->kind != ATARI_CAS_DATA || c->record != c->count
        || at > c->last_byte + NEW_RECORD * byte_time) {
        uint16_t gap = pause_ms(c, at);
        last = add_record(c, ATARI_CAS_DATA, NULL, 0);
        last->aux = gap;
        place(c, c->count, at);
    }
    last->bytes = (uint8_t *)core_realloc(last->bytes, last->size + 1u);
    last->bytes[last->size++] = byte;
    c->last_byte = at + byte_time;
    c->modified = true;
}

bool atari_cas_read_record(AtariCas *c, uint8_t *out, size_t capacity, size_t *length,
                           EmuTime now)
{
    size_t i = c->record + (c->step > 0 ? 1u : 0u);
    while (i < c->count && c->records[i].kind != ATARI_CAS_DATA) {
        i++;
    }
    if (i >= c->count) {
        return false;
    }
    *length = CORE_MIN(c->records[i].size, capacity);
    memcpy(out, c->records[i].bytes, *length);
    place(c, i + 1u, now);
    return true;
}

void atari_cas_write_record(AtariCas *c, const uint8_t *bytes, size_t size, EmuTime now)
{
    uint16_t gap = (uint16_t)CORE_MAX(pause_ms(c, now), WRITTEN_GAP);
    AtariCasRecord *r = add_record(c, ATARI_CAS_DATA, bytes, size);
    r->aux = gap;
    place(c, c->count, now);
    c->last_byte = now;
    c->pause = 0;
    c->modified = true;
}
