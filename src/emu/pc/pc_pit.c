/*
 * emu/pc/pc_pit.c - The 8254 timer, computed from emulated time.
 *
 * `elapsed` is the number of ticks since the counter was loaded with
 * `count` (N). With M = 65536 (or 10000 in BCD), the counting element
 * holds:
 *   modes 0, 1, 4, 5: (N - elapsed) mod M;
 *   mode 2: N - (elapsed mod N), from N down to 1, output low at 1;
 *   mode 3: two halves of (N+1)/2 and N/2 ticks, output high then low,
 *           counting down by 2 (an odd N starts each half at N, then goes
 *           to N-1 in the high half and to N-3 in the low one).
 */
#include "emu/pc/pc_pit.h"

#include "core/assert.h"

#include <string.h>

#define NEVER UINT64_MAX

static uint32_t modulus(const PcPitCounter *k)
{
    return k->bcd ? 10000u : 65536u;
}

static uint64_t now_ticks(const PcPit *p)
{
    return emu_clock_ticks(&p->clock, emu_sched_now(p->sched));
}

/* Modes 6 and 7 are 2 and 3. */
static unsigned mode_of(const PcPitCounter *k)
{
    return k->mode >= 6 ? k->mode - 4u : k->mode;
}

static bool periodic(const PcPitCounter *k)
{
    return mode_of(k) == 2 || mode_of(k) == 3;
}

/* Takes a pending reload of mode 2 or 3 once its time has come. */
static void advance(PcPitCounter *k, uint64_t tick)
{
    if (k->reload_pending && tick >= k->next_load) {
        k->count = k->next_count;
        k->load = k->next_load;
        k->reload_pending = false;
    }
}

/* Whether the counter is counting at `tick`, and since how many ticks. */
static bool elapsed_at(const PcPitCounter *k, uint64_t tick, uint64_t *elapsed)
{
    unsigned mode = mode_of(k);
    if (!k->started || tick < k->load) {
        return false;
    }
    if ((mode == 1 || mode == 5) && !k->triggered) {
        return false;
    }
    if (k->paused) {
        *elapsed = k->paused_elapsed;
        return true;
    }
    if (periodic(k) && !k->gate) {
        return false;
    }
    *elapsed = tick - k->load;
    return true;
}

/* The counting element and the output at `tick`. */
static void state_at(const PcPitCounter *k, uint64_t tick, uint32_t *value, bool *out)
{
    uint32_t n = k->count, m = modulus(k);
    uint64_t e;
    unsigned mode = mode_of(k);
    if (!elapsed_at(k, tick, &e)) {
        *value = n % m;
        *out = mode != 0;   /* mode 0 starts low, the others high */
        return;
    }
    switch (mode) {
    case 0:
    case 1:
        *value = (uint32_t)((n + m - e % m) % m);
        *out = e >= n;
        break;
    case 4:
    case 5:
        *value = (uint32_t)((n + m - e % m) % m);
        *out = e != n;
        break;
    case 2: {
        uint32_t k2 = (uint32_t)(e % n);
        *value = (n - k2) % m;
        *out = n == 1 || k2 != n - 1;
        break;
    }
    default: {   /* 3 */
        uint32_t high = (n + 1) / 2;
        uint32_t k3 = (uint32_t)(e % n);
        bool odd = (n & 1) != 0;
        if (k3 < high) {
            *value = (k3 == 0 ? n : (odd ? n + 1 - 2 * k3 : n - 2 * k3)) % m;
            *out = true;
        } else {
            uint32_t j = k3 - high;
            *value = (j == 0 ? n : (odd ? n - 1 - 2 * j : n - 2 * j)) % m;
            *out = false;
        }
        break;
    }
    }
}

/* The first tick after `tick` at which the output changes, or NEVER. */
static uint64_t next_change(const PcPitCounter *k, uint64_t tick)
{
    uint32_t n = k->count;
    uint64_t e, at;
    unsigned mode = mode_of(k);
    if (!k->started || k->paused) {
        return NEVER;
    }
    if (tick < k->load) {
        return mode == 2 || mode == 3 || mode == 0 || mode == 4 ? k->load : NEVER;
    }
    if (!elapsed_at(k, tick, &e)) {
        return NEVER;
    }
    switch (mode) {
    case 0:
    case 1:
        at = e < n ? k->load + n : NEVER;
        break;
    case 4:
    case 5:
        at = e < n ? k->load + n : (e == n ? k->load + n + 1 : NEVER);
        break;
    case 2: {
        uint64_t start = k->load + e - e % n;   /* this period */
        if (n == 1) {
            return NEVER;
        }
        at = e % n < n - 1 ? start + n - 1 : start + n;
        break;
    }
    default: {
        uint64_t start = k->load + e - e % n;
        at = e % n < (n + 1) / 2 ? start + (n + 1) / 2 : start + n;
        break;
    }
    }
    if (k->reload_pending && at > k->next_load) {
        at = k->next_load;
    }
    return at;
}

static void schedule0(PcPit *p)
{
    PcPitCounter *k = &p->counter[0];
    uint64_t tick = now_ticks(p);
    uint64_t at;
    uint32_t value;
    bool out;
    advance(k, tick);
    state_at(k, tick, &value, &out);
    p->out0(p->user, out);
    at = next_change(k, tick);
    if (at == NEVER) {
        emu_sched_cancel(p->sched, p->event);
    } else {
        emu_sched_at(p->sched, p->event, emu_clock_time(&p->clock, at));
    }
}

static void edge0(void *user, EmuTime when)
{
    CORE_UNUSED(when);
    schedule0((PcPit *)user);
}

void pc_pit_init(PcPit *p, EmuSched *sched, uint64_t master_hz,
                 void (*out0)(void *user, bool level), void *user)
{
    CORE_ASSERT(out0 != NULL);
    memset(p, 0, sizeof(*p));
    emu_clock_init(&p->clock, PC_PIT_HZ_NUM, PC_PIT_HZ_DEN, master_hz);
    p->sched = sched;
    p->out0 = out0;
    p->user = user;
    p->event = emu_sched_add(sched, "pit0", edge0, p);
    pc_pit_reset(p);
}

void pc_pit_reset(PcPit *p)
{
    unsigned i;
    for (i = 0; i < 3; i++) {
        PcPitCounter *k = &p->counter[i];
        memset(k, 0, sizeof(*k));
        k->access = 3;
        k->count = 65536;
        k->gate = i != 2;   /* counters 0 and 1 have their gate tied high */
    }
    schedule0(p);
}

static uint32_t from_bcd(uint32_t v)
{
    return (v >> 12 & 15) * 1000 + (v >> 8 & 15) * 100 + (v >> 4 & 15) * 10 + (v & 15);
}

static uint16_t to_bcd(uint32_t v)
{
    return (uint16_t)((v / 1000 % 10) << 12 | (v / 100 % 10) << 8 | (v / 10 % 10) << 4 | v % 10);
}

static uint16_t value_now(PcPit *p, unsigned i)
{
    PcPitCounter *k = &p->counter[i];
    uint64_t tick = now_ticks(p);
    uint32_t value;
    bool out;
    advance(k, tick);
    state_at(k, tick, &value, &out);
    return k->bcd ? to_bcd(value) : (uint16_t)value;
}

uint64_t pc_pit_now(const PcPit *p)
{
    return now_ticks(p);
}

/* High ticks of a running periodic counter from its load to `e` ticks on. */
static uint64_t periodic_high(const PcPitCounter *k, uint64_t e)
{
    uint64_t n = k->count, high = (n + 1) / 2;
    if (mode_of(k) == 2) {
        return n == 1 ? e : e - e / n;   /* low for the last tick of each period */
    }
    return e / n * high + (e % n < high ? e % n : high);
}

uint64_t pc_pit_high_ticks(PcPit *p, unsigned i, uint64_t from, uint64_t to)
{
    PcPitCounter *k = &p->counter[i];
    uint64_t total = 0, t = from;
    while (t < to) {
        uint64_t end = to, e;
        uint32_t value;
        bool out;
        advance(k, t);
        if (k->reload_pending && k->next_load > t && k->next_load < end) {
            end = k->next_load;   /* the new count from there */
        }
        if (periodic(k) && !k->paused && elapsed_at(k, t, &e)) {
            total += periodic_high(k, e + (end - t)) - periodic_high(k, e);
        } else {
            uint64_t change = next_change(k, t);
            if (change < end && change > t) {
                end = change;
            }
            state_at(k, t, &value, &out);
            total += out ? end - t : 0;
        }
        t = end;
    }
    return total;
}

bool pc_pit_out(PcPit *p, unsigned i)
{
    PcPitCounter *k = &p->counter[i];
    uint64_t tick = now_ticks(p);
    uint32_t value;
    bool out;
    advance(k, tick);
    state_at(k, tick, &value, &out);
    return out;
}

uint64_t pc_pit_periods(PcPit *p, unsigned i)
{
    PcPitCounter *k = &p->counter[i];
    uint64_t tick = now_ticks(p), e;
    advance(k, tick);
    if (!periodic(k) || !elapsed_at(k, tick, &e)) {
        return 0;
    }
    return e / k->count;
}

static uint8_t status_of(PcPit *p, unsigned i)
{
    PcPitCounter *k = &p->counter[i];
    bool null_count = !k->started || now_ticks(p) < k->load;
    return (uint8_t)((pc_pit_out(p, i) ? 0x80 : 0) | (null_count ? 0x40 : 0) | k->access << 4 |
                     k->mode << 1 | (k->bcd ? 1 : 0));
}

static void latch_count(PcPit *p, unsigned i)
{
    PcPitCounter *k = &p->counter[i];
    if (!k->count_latched) {
        k->latch = value_now(p, i);
        k->count_latched = true;
        k->read_high = false;
    }
}

/* A count written in full: N, and when the counter takes it. */
static void load_count(PcPit *p, unsigned i, uint32_t raw)
{
    PcPitCounter *k = &p->counter[i];
    uint64_t tick = now_ticks(p);
    uint32_t n = k->bcd ? from_bcd(raw) : raw;
    uint64_t e;
    if (n == 0) {
        n = modulus(k);
    }
    advance(k, tick);
    if (periodic(k) && k->started && elapsed_at(k, tick, &e)) {
        /* Running: the new count starts with the next period. */
        k->reload_pending = true;
        k->next_count = n;
        k->next_load = k->load + e - e % k->count + k->count;
    } else {
        k->count = n;
        k->load = tick + 1;   /* loaded on the next clock */
        k->started = true;
        k->paused = false;
        k->reload_pending = false;
        if (mode_of(k) == 1 || mode_of(k) == 5) {
            k->load = NEVER;   /* waits for the gate */
            k->triggered = false;
        }
    }
    if (i == 0) {
        schedule0(p);
    }
}

static void control(PcPit *p, uint8_t v)
{
    unsigned i = v >> 6, j;
    PcPitCounter *k;
    if (i == 3) {
        /* Read-back: bit 5 clear latches counts, bit 4 clear statuses. */
        for (j = 0; j < 3; j++) {
            if (v & (2u << j)) {
                if (!(v & 0x10) && !p->counter[j].status_latched) {
                    p->counter[j].status = status_of(p, j);
                    p->counter[j].status_latched = true;
                }
                if (!(v & 0x20)) {
                    latch_count(p, j);
                }
            }
        }
        return;
    }
    k = &p->counter[i];
    if ((v & 0x30) == 0) {
        latch_count(p, i);
        return;
    }
    k->access = (v >> 4) & 3;
    k->mode = (v >> 1) & 7;
    k->bcd = (v & 1) != 0;
    k->started = false;
    k->paused = false;
    k->triggered = false;
    k->reload_pending = false;
    k->write_high = false;
    k->read_high = false;
    k->count_latched = false;
    if (i == 0) {
        schedule0(p);
    }
}

void pc_pit_write(PcPit *p, unsigned index, uint8_t v)
{
    PcPitCounter *k;
    if (index == 3) {
        control(p, v);
        return;
    }
    k = &p->counter[index];
    switch (k->access) {
    case 1:
        load_count(p, index, v);
        break;
    case 2:
        load_count(p, index, (uint32_t)v << 8);
        break;
    default:
        if (!k->write_high) {
            k->write_low = v;
            k->write_high = true;
            if (mode_of(k) == 0) {
                /* Mode 0 stops counting when the low byte is written. */
                k->started = false;
                if (index == 0) {
                    schedule0(p);
                }
            }
        } else {
            k->write_high = false;
            load_count(p, index, (uint32_t)v << 8 | k->write_low);
        }
        break;
    }
}

uint8_t pc_pit_read(PcPit *p, unsigned index, bool take)
{
    PcPitCounter *k;
    uint16_t value;
    uint8_t byte;
    if (index == 3) {
        return 0xFF;   /* the control word cannot be read */
    }
    k = &p->counter[index];
    if (k->status_latched) {
        k->status_latched = !take;
        return k->status;
    }
    value = k->count_latched ? k->latch : value_now(p, index);
    if (!take) {
        return k->access == 2 || (k->access == 3 && k->read_high) ? (uint8_t)(value >> 8)
                                                                  : (uint8_t)value;
    }
    switch (k->access) {
    case 1:
        byte = (uint8_t)value;
        k->count_latched = false;
        break;
    case 2:
        byte = (uint8_t)(value >> 8);
        k->count_latched = false;
        break;
    default:
        byte = k->read_high ? (uint8_t)(value >> 8) : (uint8_t)value;
        if (k->read_high) {
            k->count_latched = false;
        }
        k->read_high = !k->read_high;
        break;
    }
    return byte;
}

void pc_pit_set_gate2(PcPit *p, bool gate)
{
    PcPitCounter *k = &p->counter[2];
    uint64_t tick = now_ticks(p), e;
    unsigned mode = mode_of(k);
    if (gate == k->gate) {
        return;
    }
    advance(k, tick);
    if (!gate) {
        if ((mode == 0 || mode == 4) && elapsed_at(k, tick, &e)) {
            k->paused = true;
            k->paused_elapsed = e;
        }
    } else if (mode == 0 || mode == 4) {
        if (k->paused) {
            k->paused = false;
            k->load = tick - k->paused_elapsed;
        }
    } else if (k->started) {
        /* Modes 1, 2, 3, 5: a rising gate (re)starts the count. */
        k->load = tick + 1;
        k->triggered = true;
        k->reload_pending = false;
    }
    k->gate = gate;
}
