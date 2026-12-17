/*
 * emu/c64/c64_drive.c - A true 1541 (see c64_drive.h).
 */
#include "emu/c64/c64_drive.h"

#include "core/str.h"

#include <string.h>

#define NEVER        EMU_TIME_NEVER
#define SLICE_CYCLES 0x10000u     /* the CPU's cycles are rebased this often ... */
#define REBASE_KEEP  0x400u       /* ... but for these */
#define IRQ_VIA1     0u
#define IRQ_VIA2     1u
#define SYNC_ONES    10u
#define SENSING      (C64_DRIVE_HZ / 2u)   /* the write protect at 0 as a disk moves */
#define HEAD_START   35u        /* between tracks 18 and 19, lined up with phase 3 (the
                                 * port's inputs) */

/* VIA 1's port B. */
#define BUS_DATA_IN  0x01u
#define BUS_DATA_OUT 0x02u
#define BUS_CLK_IN   0x04u
#define BUS_CLK_OUT  0x08u
#define BUS_ATNA     0x10u
#define BUS_ATN_IN   0x80u
/* VIA 2's port B. */
#define MECH_STEPPER 0x03u
#define MECH_MOTOR   0x04u
#define MECH_LED     0x08u
#define MECH_WP      0x10u
#define MECH_SYNC    0x80u

/* id, name; the DOS's dumps (MAME's): 325302-01 + 901229-05, 251968-03. */
const C64DriveModel c64_drive_1541 = {
    "1541", "1541", "ab16f56989b27d89babe5f89c5a8cb3da71a82f0",
};
const C64DriveModel c64_drive_1541ii = {
    "1541-ii", "1541-II", "d3b78c3dbac55f5199f33f3fe0036439811f7fb3",
};

static const C64DriveModel *const MODELS[] = { &c64_drive_1541, &c64_drive_1541ii };

const C64DriveModel *c64_drive_model_find(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const C64DriveModel *c64_drive_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}

/* ---- Time ------------------------------------------------------------------------ */

static uint32_t cpu_cycle(const C64Drive *d, EmuTime cycle)
{
    if (cycle == NEVER) {
        return M6502_NEVER;
    }
    return cycle > d->slice_start ? (uint32_t)(cycle - d->slice_start) : 0u;
}

static void follow_irq(C64Drive *d, unsigned source, const Via *via)
{
    m6502_set_irq(&d->cpu, source, cpu_cycle(d, via_irq_at(via)));
}

/* ---- The head ------------------------------------------------------------------- */

static bool motor_on(const C64Drive *d)
{
    return (d->pb & MECH_MOTOR) != 0;
}

static bool writing(const C64Drive *d)
{
    return !d->via2.out2[1];             /* CB2 low */
}

/* The head's state, stepped a bit at a time (on the drive, or a copy foreseeing). */
typedef struct Head {
    uint32_t bit, bits;
    unsigned ones, count;
    uint8_t  shift;
} Head;

static unsigned read_bit(const C64Drive *d, uint32_t bit)
{
    const uint8_t *ring = d->disk.gcr[d->half_track];
    return ring != NULL ? (ring[bit >> 3] >> (7u - (bit & 7u))) & 1u : 0u;
}

static uint32_t ring_bits(const C64Drive *d)
{
    return (d->disk.gcr[d->half_track] != NULL ? d->disk.bytes[d->half_track]
                                                : c64_disk_ring_bytes(d->half_track)) * 8u;
}

/* One bit under the head (read, or written from `shift` when `out`): true at a BYTE READY. */
static bool step(const C64Drive *d, Head *h, bool out)
{
    bool ready = false;
    if (out) {
        h->ones = 0;
        h->shift = (uint8_t)(h->shift << 1);
        ready = ++h->count == 8u;
    } else {
        unsigned b = read_bit(d, h->bit);
        h->ones = b ? h->ones + 1u : 0u;
        if (h->ones >= SYNC_ONES) {
            h->count = 0;                  /* the counter held while SYNC lasts */
        } else {
            h->shift = (uint8_t)(h->shift << 1 | b);
            ready = ++h->count == 8u;
        }
    }
    if (ready) {
        h->count = 0;
    }
    h->bit = h->bit + 1u < h->bits ? h->bit + 1u : 0u;
    return ready;
}

static void head_load(const C64Drive *d, Head *h)
{
    h->bit = d->bit;
    h->bits = ring_bits(d);
    h->ones = d->ones;
    h->count = d->count;
    h->shift = d->shift;
}

static unsigned cell_quarters(const C64Drive *d)
{
    return 16u - ((d->pb >> 5) & 3u);
}

/* The next BYTE READY foreseen, given to the CPU as SO's fall while SOE is high. */
static void foresee(C64Drive *d)
{
    EmuTime at = NEVER;
    if (motor_on(d)) {
        Head h;
        uint64_t q = d->head_q;
        unsigned cell = cell_quarters(d), n;
        bool out = writing(d);
        head_load(d, &h);
        for (n = 0; n <= h.bits; n++) {
            q += cell;
            if (step(d, &h, out)) {
                at = q / 4u;
                break;
            }
        }
    }
    d->ready_at = at;
    m6502_set_overflow(&d->cpu, d->via2.out2[0] ? cpu_cycle(d, at) : M6502_NEVER);
}

/* The head run up to cycle `until`: each bit read or written, each BYTE READY latched and on
 * CA1. */
static void head_run(C64Drive *d, EmuTime until)
{
    uint64_t end = until * 4u;
    unsigned cell = cell_quarters(d);
    bool out = writing(d), any = false;
    Head h;
    if (!motor_on(d) || d->head_q + cell > end) {
        if (!motor_on(d)) {
            d->head_q = end;
        }
        return;
    }
    head_load(d, &h);
    while (d->head_q + cell <= end) {
        bool ready;
        d->head_q += cell;
        if (out) {
            if (h.count == 0) {
                h.shift = via_port_out(&d->via2, 0);
            }
            {
                uint8_t *ring = c64_disk_ring_written(&d->disk, d->half_track);
                uint8_t mask = (uint8_t)(0x80u >> (h.bit & 7u));
                ring[h.bit >> 3] = (h.shift & 0x80u) ? (uint8_t)(ring[h.bit >> 3] | mask)
                                                     : (uint8_t)(ring[h.bit >> 3] & ~mask);
                h.bits = ring_bits(d);
                d->written = true;
            }
        }
        ready = step(d, &h, out);
        if (ready) {
            EmuTime at = d->head_q / 4u;
            if (!out) {
                d->data = h.shift;
            }
            via_set_line(&d->via2, VIA_CA1, false, at);
            via_set_line(&d->via2, VIA_CA1, true, at);
            any = true;
        }
    }
    d->bit = h.bit;
    d->ones = h.ones;
    d->count = h.count;
    d->shift = h.shift;
    if (any) {
        follow_irq(d, IRQ_VIA2, &d->via2);
        foresee(d);
    }
}

/* ---- The VIAs' ports ------------------------------------------------------------ */

static bool atn_low(const C64Drive *d)
{
    return (d->c64_pulls & C64_LINE_ATN) != 0;
}

uint8_t c64_drive_lines(const C64Drive *d)
{
    uint8_t pb = via_port_out(&d->via1, 1), lines = d->c64_pulls;
    if ((pb & BUS_CLK_OUT) != 0) {
        lines |= C64_LINE_CLK;
    }
    if ((pb & BUS_DATA_OUT) != 0 || atn_low(d) != ((pb & BUS_ATNA) != 0)) {
        lines |= C64_LINE_DATA;
    }
    return lines;
}

static uint8_t via1_in(void *user, unsigned port, uint8_t driven)
{
    C64Drive *d = (C64Drive *)user;
    uint8_t lines, v;
    if (port == 0) {
        return driven;
    }
    lines = c64_drive_lines(d);
    v = (uint8_t)(driven & (uint8_t)~(BUS_DATA_IN | BUS_CLK_IN | BUS_ATN_IN | 0x60u));
    v |= (uint8_t)(((d->device - 8u) & 3u) << 5);
    v |= (lines & C64_LINE_DATA) ? BUS_DATA_IN : 0u;
    v |= (lines & C64_LINE_CLK) ? BUS_CLK_IN : 0u;
    v |= (lines & C64_LINE_ATN) ? BUS_ATN_IN : 0u;
    return v;
}

static uint8_t via2_in(void *user, unsigned port, uint8_t driven)
{
    C64Drive *d = (C64Drive *)user;
    uint8_t v;
    if (port == 0) {
        return (uint8_t)(driven & d->data);
    }
    v = (uint8_t)(driven & (uint8_t)~(MECH_WP | MECH_SYNC));
    if (!(d->disk.loaded && d->disk.write_protected) && c64_drive_now(d) >= d->sensing_until) {
        v |= MECH_WP;
    }
    if (!(motor_on(d) && !writing(d) && d->ones >= SYNC_ONES)) {
        v |= MECH_SYNC;
    }
    return v;
}

/* VIA 2's port B: the stepper's phase (a half track in or out), the motor, the density. */
static void via2_out(void *user, unsigned port, uint8_t driven)
{
    C64Drive *d = (C64Drive *)user;
    unsigned turn;
    if (port == 0) {
        return;
    }
    /* the energized phase pulls the head to the nearest half track that lines up with it
     * (half track & 3); the opposite phase holds it */
    turn = (unsigned)((driven & MECH_STEPPER) - d->half_track) & MECH_STEPPER;
    if (turn == 1u || turn == 3u) {
        uint32_t before = ring_bits(d);
        unsigned h = d->half_track;
        if (turn == 1u && h + 1u < C64_DISK_HALF_TRACKS) {
            h++;
        } else if (turn == 3u && h > 0u) {
            h--;
        }
        d->half_track = h;
        d->bit = (uint32_t)((uint64_t)d->bit * ring_bits(d) / before);
    }
    d->pb = driven;
    foresee(d);
}

/* CA2 (SOE) or CB2 (read or write) changed: the next BYTE READY foreseen again. */
static void via2_control(void *user, unsigned line, bool high)
{
    CORE_UNUSED(line);
    CORE_UNUSED(high);
    foresee((C64Drive *)user);
}

/* ---- The bus -------------------------------------------------------------------- */

static uint8_t on_read(void *user, M6502 *c, uint16_t address)
{
    C64Drive *d = (C64Drive *)user;
    EmuTime now = c64_drive_now(d);
    uint8_t value;
    if (((address >> 11) & 3u) != 3u) {
        return c->data;                             /* nothing at 0800h-17FFh */
    }
    if ((address & 0x400u) == 0) {
        value = via_read(&d->via1, address & 15u, now);
        follow_irq(d, IRQ_VIA1, &d->via1);
    } else {
        head_run(d, now);
        value = via_read(&d->via2, address & 15u, now);
        follow_irq(d, IRQ_VIA2, &d->via2);
    }
    return value;
}

static void on_write(void *user, M6502 *c, uint16_t address, uint8_t value)
{
    C64Drive *d = (C64Drive *)user;
    EmuTime now = c64_drive_now(d);
    CORE_UNUSED(c);
    if (address >= 0x8000u || ((address >> 11) & 3u) != 3u) {
        return;
    }
    if ((address & 0x400u) == 0) {
        via_write(&d->via1, address & 15u, value, now);
        follow_irq(d, IRQ_VIA1, &d->via1);
    } else {
        head_run(d, now);
        via_write(&d->via2, address & 15u, value, now);
        follow_irq(d, IRQ_VIA2, &d->via2);
    }
}

/* ---- API ------------------------------------------------------------------------ */

void c64_drive_init(C64Drive *d, const C64DriveModel *model, const uint8_t *rom,
                    unsigned device)
{
    M6502Bus bus;
    ViaBus via1, via2;
    unsigned p;
    memset(d, 0, sizeof *d);
    d->model = model;
    d->device = device;
    memcpy(d->rom, rom, C64_DRIVE_ROM_SIZE);
    memset(&bus, 0, sizeof bus);
    bus.user = d;
    bus.read = on_read;
    bus.write = on_write;
    m6502_init(&d->cpu, &m6502_nmos, &bus);
    for (p = 0; p < M6502_PAGE_COUNT; p++) {
        if (p >= 16u) {
            m6502_map(&d->cpu, p, d->rom + ((p - 16u) & 7u) * M6502_PAGE_SIZE, NULL);
        } else if ((p & 3u) == 0) {
            m6502_map(&d->cpu, p, d->ram, d->ram);
        } else {
            m6502_map(&d->cpu, p, NULL, NULL);
        }
    }
    memset(&via1, 0, sizeof via1);
    via1.user = d;
    via1.in = via1_in;
    via_init(&d->via1, &via1);
    memset(&via2, 0, sizeof via2);
    via2.user = d;
    via2.in = via2_in;
    via2.out = via2_out;
    via2.control = via2_control;
    via_init(&d->via2, &via2);
    d->ready_at = NEVER;
    d->half_track = HEAD_START;
    d->pb = via_port_out(&d->via2, 1);
    c64_drive_reset(d);
}

void c64_drive_fini(C64Drive *d)
{
    c64_disk_close(&d->disk);
}

void c64_drive_reset(C64Drive *d)
{
    EmuTime now = c64_drive_now(d);
    head_run(d, now);
    m6502_reset(&d->cpu);
    via_reset(&d->via1, now);
    via_reset(&d->via2, now);
    follow_irq(d, IRQ_VIA1, &d->via1);
    follow_irq(d, IRQ_VIA2, &d->via2);
}

static void rebase(C64Drive *d)
{
    uint32_t done = d->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    m6502_rebase(&d->cpu, done);
    d->slice_start += done;
}

void c64_drive_run(C64Drive *d, EmuTime until)
{
    while (c64_drive_now(d) < until) {
        EmuTime end = CORE_MIN(until, d->slice_start + 2u * SLICE_CYCLES);
        if (d->ready_at != NEVER) {
            end = CORE_MIN(end, d->ready_at + 1u);
        }
        m6502_run(&d->cpu, cpu_cycle(d, end));
        if (d->ready_at != NEVER && c64_drive_now(d) > d->ready_at) {
            head_run(d, c64_drive_now(d));
        }
        rebase(d);
    }
}

void c64_drive_set_c64_lines(C64Drive *d, uint8_t pulls)
{
    EmuTime now = c64_drive_now(d);
    bool atn = (pulls & C64_LINE_ATN) != 0;
    if (atn_low(d) != atn) {
        via_set_line(&d->via1, VIA_CA1, atn, now);   /* CA1 is ATN in: high while ATN is low */
        follow_irq(d, IRQ_VIA1, &d->via1);
    }
    d->c64_pulls = pulls;
}

void c64_drive_insert(C64Drive *d, C64Disk *disk)
{
    EmuTime now = c64_drive_now(d);
    head_run(d, now);
    c64_disk_close(&d->disk);
    if (disk != NULL) {
        d->disk = *disk;
        memset(disk, 0, sizeof *disk);
    }
    d->sensing_until = now + SENSING;
    d->bit %= ring_bits(d);
    d->written = false;
    foresee(d);
}

bool c64_drive_motor(const C64Drive *d)
{
    return motor_on(d);
}

bool c64_drive_led(const C64Drive *d)
{
    return (d->pb & MECH_LED) != 0;
}

bool c64_drive_disk_saved(C64Drive *d)
{
    bool written = d->written;
    d->written = false;
    return written;
}
