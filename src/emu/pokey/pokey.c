/*
 * emu/pokey/pokey.c - POKEY (see pokey.h).
 */
#include "emu/pokey/pokey.h"

#include <string.h>

#define NEVER        EMU_TIME_NEVER
#define TICK_64K     28u
#define STIMER_DELAY 3u     /* STIMER to the counters' reload */
#define TWO_TONE_RELOAD 2u  /* two-tone mode: timer 1's underflow to its reload */
#define SERIAL_TICK_DELAY 2u   /* the serial output clock's rise to its tick */
#define FIRST_64K    24u    /* initialization's end to the 64 and 15 kHz clocks' first ticks */
#define FIRST_15K    83u    /* as the timers see them (Altirra's: 22 and 81, 2 more) */
#define TIMER_IRQ_LOW 1u    /* a timer's IRQST bit to /IRQ low (Acid800: 2-3 cycles to the
                             * CPU's sequence) */
#define TICK_15K     114u
#define LEVEL_STEP   546      /* a volume step: four channels at 15 fit the mix */
#define SCAN_STATES  4u
#define KEY_CONTROL_AT 0x00u  /* the scan's codes Control, Shift and Break are seen at */
#define KEY_SHIFT_AT   0x10u
#define KEY_BREAK_AT   0x30u
#define SERIAL_BITS  10u
#define NO_CHANNEL   0xFFu
#define KB_LOOKAHEAD (4u * POKEY_KEYS)
#define TWO_TONE_LOOKAHEAD 1024u   /* underflows run ahead for two-tone mode's IRQs */

/* AUDCTL's bits. */
#define AUDCTL_15K     0x01u
#define AUDCTL_HP2     0x02u   /* channel 2 through 4's flip-flop */
#define AUDCTL_HP1     0x04u   /* channel 1 through 3's */
#define AUDCTL_LINK34  0x08u
#define AUDCTL_LINK12  0x10u
#define AUDCTL_FAST3   0x20u
#define AUDCTL_FAST1   0x40u
#define AUDCTL_POLY9   0x80u
/* AUDC's. */
#define AUDC_VOLUME    0x0Fu
#define AUDC_HOLD      0x10u
#define AUDC_SQUARE    0x20u
#define AUDC_POLY4     0x40u
#define AUDC_UNGATED   0x80u
/* SKCTL's. */
#define SKCTL_DEBOUNCE 0x01u
#define SKCTL_SCAN     0x02u
#define SKCTL_RUN      0x03u   /* both 0: initialization */
#define SKCTL_FAST_POT 0x04u
#define SKCTL_TWO_TONE 0x08u
#define SKCTL_CLOCKS   0x70u   /* the serial clocks' mode: 000 resets the output clock's phase */
#define SKCTL_BREAK    0x80u   /* the serial output held at 0 */

/* Each register's read and write. */
enum {
    R_POT0 = 0x00, R_ALLPOT = 0x08, R_KBCODE = 0x09, R_RANDOM = 0x0A, R_SERIN = 0x0D,
    R_IRQST = 0x0E, R_SKSTAT = 0x0F,
    W_AUDF1 = 0x00, W_AUDCTL = 0x08, W_STIMER = 0x09, W_SKRES = 0x0A, W_POTGO = 0x0B,
    W_SEROUT = 0x0D, W_IRQEN = 0x0E, W_SKCTL = 0x0F
};

/* The timers' IRQ bits by channel (channel 3 has none). */
static const uint8_t TIMER_IRQ[POKEY_CHANNELS] = {
    POKEY_IRQ_TIMER1, POKEY_IRQ_TIMER2, 0, POKEY_IRQ_TIMER4
};

/* The serial output's clock by SKCTL bits 4-6: channel 4, 2, or none (external). */
static const uint8_t SERIAL_CLOCK[8] = {
    NO_CHANNEL, NO_CHANNEL, 3, 3, 3, 3, 1, 1
};

/* ---- The noises: their bits by cycle, made once ---------------------------------- */

#define POLY4_LEN  15u
#define POLY5_LEN  31u
#define POLY9_LEN  511u
#define POLY17_LEN 131071u

static const char POLY4[] = "000011101100101";
static const char POLY5[] = "0000011100100010101111011010011";
static uint8_t poly9[(POLY9_LEN + 7u) / 8u];
static uint8_t poly17[(POLY17_LEN + 7u) / 8u];
static bool polys_made;

/* A maximal XNOR LFSR of `bits` bits from 0, shifting right, its new bit the XNOR of bits 0
 * and `tap`; the table the bit at `out` after each shift (Altirra's: RANDOM reads 8 of them,
 * inverted). */
static void make_poly(uint8_t *table, unsigned length, unsigned bits, unsigned tap,
                      unsigned out)
{
    uint32_t x = 0, top = 1u << (bits - 1u);
    unsigned i;
    for (i = 0; i < length; i++) {
        x = (x >> 1) + (~((x << (bits - 1u)) ^ (x << (bits - 1u - tap))) & top);
        if ((x >> out) & 1u) {
            table[i >> 3] |= (uint8_t)(1u << (i & 7u));
        }
    }
}

static void make_polys(void)
{
    if (polys_made) {
        return;
    }
    make_poly(poly9, POLY9_LEN, 9, 5, 0);
    make_poly(poly17, POLY17_LEN, 17, 5, 8);
    polys_made = true;
}

static unsigned table_bit(const uint8_t *table, uint64_t i)
{
    return (table[i >> 3] >> (i & 7u)) & 1u;
}

/* The noises' position at `t`: their first step a cycle after they started (0 while
 * held). */
static uint64_t poly_pos(const Pokey *p, EmuTime t)
{
    return (p->skctl & SKCTL_RUN) && t > p->clocks_at + 1u ? t - p->clocks_at - 1u : 0u;
}

static unsigned poly4_bit(const Pokey *p, EmuTime t)
{
    return (unsigned)(POLY4[poly_pos(p, t) % POLY4_LEN] - '0');
}

static unsigned poly5_bit(const Pokey *p, EmuTime t)
{
    return (unsigned)(POLY5[poly_pos(p, t) % POLY5_LEN] - '0');
}

static unsigned poly_long_bit(const Pokey *p, uint64_t pos)
{
    return (p->audctl & AUDCTL_POLY9) ? table_bit(poly9, pos % POLY9_LEN)
                                      : table_bit(poly17, pos % POLY17_LEN);
}

/* ---- Timers ---------------------------------------------------------------------- */

static bool linked_high(const Pokey *p, unsigned c)
{
    return (c == 1u && (p->audctl & AUDCTL_LINK12)) || (c == 3u && (p->audctl & AUDCTL_LINK34));
}

static bool linked_low(const Pokey *p, unsigned c)
{
    return (c == 0u && (p->audctl & AUDCTL_LINK12)) || (c == 2u && (p->audctl & AUDCTL_LINK34));
}

/* A channel's clock in cycles a tick: 1 (1.79 MHz), 28 or 114. */
static uint32_t tick_of(const Pokey *p, unsigned c)
{
    if ((c == 0u && (p->audctl & AUDCTL_FAST1)) || (c == 2u && (p->audctl & AUDCTL_FAST3))) {
        return 1u;
    }
    return (p->audctl & AUDCTL_15K) ? TICK_15K : TICK_64K;
}

static uint32_t period_of(const Pokey *p, unsigned c)
{
    uint32_t tick;
    if (linked_high(p, c)) {
        uint32_t n = (uint32_t)p->ch[c].audf << 8 | p->ch[c - 1u].audf;
        tick = tick_of(p, c - 1u);
        return tick == 1u ? n + 7u : (n + 1u) * tick;
    }
    tick = tick_of(p, c);
    if (linked_low(p, c)) {
        return 256u * tick;
    }
    return tick == 1u ? p->ch[c].audf + 4u : (p->ch[c].audf + 1u) * tick;
}

/* A linked pair's low channel: its first underflow after the pair's reload (at 1.79 MHz as
 * an 8-bit timer's period). */
static uint32_t low_first(const Pokey *p, unsigned c)
{
    uint32_t tick = tick_of(p, c);
    return tick == 1u ? p->ch[c].audf + 4u : (p->ch[c].audf + 1u) * tick;
}

/* Whether a channel's clock is held (a 15 or 64 kHz one during initialization). */
static bool held(const Pokey *p, unsigned c)
{
    unsigned source = linked_high(p, c) ? c - 1u : c;
    return !(p->skctl & SKCTL_RUN) && tick_of(p, source) != 1u;
}

/* A counter reloaded at `t`: its next underflow (a linked pair's low one's first); at 64 or
 * 15 kHz its count goes down on that clock's ticks after `t`, every timer's the same. */
static EmuTime after_reload(const Pokey *p, unsigned c, EmuTime t)
{
    unsigned source = linked_high(p, c) ? c & 2u : c;   /* its pair's low one's clock */
    uint32_t span = linked_low(p, c) ? low_first(p, c) : p->ch[c].period;
    uint32_t tick = tick_of(p, source);
    EmuTime first;
    if (tick == 1u) {
        return t + span;
    }
    first = p->clocks_at + (tick == TICK_64K ? FIRST_64K : FIRST_15K);
    if (t >= first) {
        first += ((t - first) / tick + 1u) * tick;
    }
    return first + span - tick;
}

static void update_periods(Pokey *p, EmuTime now)
{
    unsigned c;
    for (c = 0; c < POKEY_CHANNELS; c++) {
        PokeyChannel *k = &p->ch[c];
        k->period = period_of(p, c);
        if (held(p, c)) {
            k->next = NEVER;
        } else if (k->next == NEVER) {
            k->next = after_reload(p, c, now);
        }
    }
}

/* The serial output's clock channel (NO_CHANNEL: none). */
static unsigned serial_clock(const Pokey *p)
{
    return (p->skctl & SKCTL_RUN) ? SERIAL_CLOCK[(p->skctl >> 4) & 7u] : NO_CHANNEL;
}

static bool audible(const Pokey *p, unsigned c)
{
    uint8_t audc = p->ch[c].audc;
    return (audc & AUDC_VOLUME) != 0 && !(audc & AUDC_HOLD);
}

static bool two_tone(const Pokey *p)
{
    return (p->skctl & SKCTL_TWO_TONE) != 0;
}

static bool relevant_alone(const Pokey *p, unsigned c);

/* Whether a channel's underflows matter now (else it is moved on at once); in two-tone mode
 * timers 1 and 2 always do (they reload each other, timer 1 two cycles late: the periods
 * are not even). */
static bool relevant(const Pokey *p, unsigned c)
{
    return relevant_alone(p, c) || (c < 2u && two_tone(p) && p->ch[c].next != NEVER);
}

static bool relevant_alone(const Pokey *p, unsigned c)
{
    if (p->ch[c].next == NEVER) {
        return false;
    }
    if (emu_sound_on(p->sound)) {
        if (audible(p, c)) {
            return true;
        }
        if ((c == 2u && (p->audctl & AUDCTL_HP1) && audible(p, 0))
            || (c == 3u && (p->audctl & AUDCTL_HP2) && audible(p, 1))) {
            return true;
        }
    }
    if ((p->irqen & TIMER_IRQ[c]) && !(p->irqst & TIMER_IRQ[c])) {
        return true;
    }
    if (c == serial_clock(p) && (p->shifting || p->serout_full)) {
        return true;
    }
    return linked_high(p, c) && relevant(p, c - 1u);
}

/* A channel moved on to its first underflow at or after `t`. */
static void sync_channel(PokeyChannel *k, EmuTime t)
{
    if (k->next < t) {
        uint64_t periods = (t - k->next + k->period - 1u) / k->period;
        k->next += periods * k->period;
    }
}

static void reload(Pokey *p, unsigned c, EmuTime t);

/* Channel `c` moved on to `t` if its underflows did not matter (a reload due before taken;
 * a linked pair's low one from its high one's last reload, which did not matter either). */
static void sync_to(Pokey *p, unsigned c, EmuTime t)
{
    PokeyChannel *k = &p->ch[c], *high = &p->ch[c + 1u];
    if (k->reload_due < t) {
        reload(p, c, k->reload_due);
    }
    if (linked_low(p, c) && high->next < t) {
        sync_channel(high, t);
        k->next = high->next - high->period + low_first(p, c);
    }
    if (k->next != NEVER) {
        sync_channel(k, t);
    }
}

/* ---- The serial input ------------------------------------------------------------- */

/* A byte into SERIN: its IRQ (an overrun if the last one's is still latched). */
static void serin_load(Pokey *p, uint8_t byte)
{
    p->serin = byte;
    if (p->irqen & POKEY_IRQ_SERIAL_IN) {
        if (p->irqst & POKEY_IRQ_SERIAL_IN) {
            p->serin_overrun = true;
        }
        p->irqst |= POKEY_IRQ_SERIAL_IN;
    }
}

/* A device's byte come whole. */
static void rx_frame_in(Pokey *p)
{
    p->rx_load = NEVER;
    serin_load(p, (uint8_t)(p->rx_bits >> 1));
}

/* The input's line at `now`: a device's byte's bit, else as given (pokey_set_serial_line). */
static bool rx_line(const Pokey *p, EmuTime now)
{
    if (now >= p->rx_start && now - p->rx_start < SERIAL_BITS * (EmuTime)p->rx_bit_cycles) {
        return (p->rx_bits >> ((now - p->rx_start) / p->rx_bit_cycles)) & 1u;
    }
    return p->serial_line;
}

/* ---- The serial output ------------------------------------------------------------ */

/* The serial output's level now: the bit being shifted (the start bit 0, the byte from bit 0,
 * the stop bit 1), else 1 (marking) unless SKCTL holds it at 0. */
static unsigned serial_bit(const Pokey *p)
{
    unsigned bit = SERIAL_BITS - p->bits_left;
    if (!p->shifting) {
        return (p->skctl & SKCTL_BREAK) ? 0u : 1u;
    }
    return bit == 0u ? 0u : bit > 8u ? 1u : (unsigned)(p->shift_byte >> (bit - 1u)) & 1u;
}

/* The output's clock rising (every second underflow of its channel): its tick 2 cycles on
 * (Altirra's; Acid800's serial port timing). */
static void serial_edge(Pokey *p, EmuTime t)
{
    p->serial_clock ^= 1u;
    if (p->serial_clock && (p->shifting || p->serout_full)) {
        p->serial_tick = t + SERIAL_TICK_DELAY;
    }
}

/* The output's clock tick: the next bit out, or the byte waiting in SEROUT loaded. */
static void serial_shift(Pokey *p, EmuTime t)
{
    p->serial_tick = NEVER;
    if (p->shifting && --p->bits_left == 0) {
        p->shifting = false;
    }
    if (!p->shifting && p->serout_full) {
        p->shifting = true;
        p->bits_left = SERIAL_BITS;
        p->shift_byte = p->serout;
        p->serout_full = false;
        if (p->irqen & POKEY_IRQ_SERIAL_OUT) {
            p->irqst |= POKEY_IRQ_SERIAL_OUT;
        }
        if (p->bus.serial_out != NULL) {
            p->bus.serial_out(p->bus.user, p->serout, t);
        }
    }
}

/* Channel `c`'s counter reloaded from AUDF at `t`. */
static void reload(Pokey *p, unsigned c, EmuTime t)
{
    PokeyChannel *k = &p->ch[c];
    k->reload_due = NEVER;
    if (k->next != NEVER) {
        k->next = after_reload(p, c, t);
    }
}

/* A channel's next event: its underflow, or a reload due before (or with) it. */
static EmuTime event_at(const PokeyChannel *k)
{
    return CORE_MIN(k->next, k->reload_due);
}

/* Channel `c`'s event at `t`: a reload due then (first: it takes an underflow's place), or
 * its underflow. */
static void underflow(Pokey *p, unsigned c, EmuTime t);

static void channel_event(Pokey *p, unsigned c, EmuTime t)
{
    if (p->ch[c].reload_due == t) {
        reload(p, c, t);
    } else {
        underflow(p, c, t);
    }
}

static void underflow(Pokey *p, unsigned c, EmuTime t)
{
    PokeyChannel *k = &p->ch[c];
    uint8_t audc = k->audc;
    if ((audc & AUDC_UNGATED) || poly5_bit(p, t)) {
        if (audc & AUDC_SQUARE) {
            k->out ^= 1u;
        } else {
            k->out = (uint8_t)((audc & AUDC_POLY4) ? poly4_bit(p, t)
                                                   : poly_long_bit(p, poly_pos(p, t)));
        }
    }
    if (c == 2u) {
        p->ch[0].hp = (p->audctl & AUDCTL_HP1) ? p->ch[0].out : 1u;
    } else if (c == 3u) {
        p->ch[1].hp = (p->audctl & AUDCTL_HP2) ? p->ch[1].out : 1u;
    }
    if ((p->irqen & TIMER_IRQ[c]) && !(p->irqst & TIMER_IRQ[c])) {
        p->irqst |= TIMER_IRQ[c];
        p->timer_irq_low = t + TIMER_IRQ_LOW;
    }
    k->next = t + k->period;
    if (linked_high(p, c)) {
        reload(p, c & 2u, t);               /* the pair's low channel: 0 or 2 */
    }
    if (c == serial_clock(p)) {
        serial_edge(p, t);
    }
    if (c < 2u && two_tone(p) && (c == 1u || serial_bit(p))) {
        p->ch[0].reload_due = t + TWO_TONE_RELOAD;  /* 2 reloads 1 and 2; 1 does while the */
        p->ch[1].reload_due = t + TWO_TONE_RELOAD;  /* output is 1: two cycles on */
    }
}

/* Channel `c`'s next underflow as known now: a reload due moves it. */
static EmuTime next_underflow(const Pokey *p, unsigned c)
{
    const PokeyChannel *k = &p->ch[c];
    if (k->next == NEVER || k->next < k->reload_due) {
        return k->next;
    }
    return after_reload(p, c, k->reload_due);
}

/* ---- The keyboard ----------------------------------------------------------------- */

static bool any_key(const Pokey *p)
{
    unsigned i;
    for (i = 0; i < POKEY_KEYS; i++) {
        if (p->keys[i]) {
            return true;
        }
    }
    return false;
}

/* Whether the scan has work: else its ticks change nothing but the counter. */
static bool scan_active(const Pokey *p)
{
    if (!(p->skctl & SKCTL_SCAN) || !(p->skctl & SKCTL_RUN)) {
        return false;
    }
    return p->kb_state != 0 || p->shift != p->shift_seen || p->brk != p->brk_seen
           || any_key(p);
}

static void key_seen(Pokey *p)
{
    if (p->irqen & POKEY_IRQ_KEY) {
        if (p->irqst & POKEY_IRQ_KEY) {
            p->overrun = true;
        }
        p->irqst |= POKEY_IRQ_KEY;
    }
    p->kbcode = (uint8_t)(p->kb_counter | (p->shift ? 0x40u : 0u) | (p->control ? 0x80u : 0u));
    p->kb_down = true;
}

/* A 15 kHz tick of the scan: the key at the counter through the four states (22 §5). */
static void scan_tick(Pokey *p)
{
    uint8_t code = p->kb_counter;
    bool key = p->keys[code];
    bool same = !(p->skctl & SKCTL_DEBOUNCE) || code == p->kb_compare;
    switch (p->kb_state) {
    case 0:
        if (key) {
            p->kb_compare = code;
            p->kb_state = 1;
        }
        break;
    case 1:
        if (same) {
            if (key) {
                key_seen(p);
                p->kb_state = 3;
            } else {
                p->kb_state = 0;
            }
        } else if (key) {
            p->kb_state = 0;
        }
        break;
    case 3:
        if (same && !key) {
            p->kb_state = 2;
        }
        break;
    default:
        if (same) {
            if (key) {
                p->kb_state = 3;
            } else {
                p->kb_down = false;
                p->kb_state = 0;
            }
        }
        break;
    }
    if (code == KEY_SHIFT_AT) {
        p->shift_seen = p->shift;
    }
    if (code == KEY_BREAK_AT) {
        if (p->brk && !p->brk_seen && (p->irqen & POKEY_IRQ_BREAK)) {
            p->irqst |= POKEY_IRQ_BREAK;
        }
        p->brk_seen = p->brk;
    }
    p->kb_counter = (uint8_t)((code + 1u) & (POKEY_KEYS - 1u));
    p->kb_tick += TICK_15K;
}

/* The scan's ticks up to `t` done at once (nothing to see: the counter moves). */
static void scan_skip(Pokey *p, EmuTime t)
{
    if (!(p->skctl & SKCTL_RUN)) {
        p->kb_tick = NEVER;
        return;
    }
    if (p->kb_tick < t) {
        uint64_t ticks = (t - p->kb_tick + TICK_15K - 1u) / TICK_15K;
        if (p->skctl & SKCTL_SCAN) {
            p->kb_counter = (uint8_t)((p->kb_counter + ticks) & (POKEY_KEYS - 1u));
        }
        p->kb_tick += ticks * TICK_15K;
    }
}

/* The keyboard's next IRQ, by its scan run ahead on a copy (EMU_TIME_NEVER: none soon). */
static void foresee_keys(Pokey *p)
{
    Pokey copy;
    unsigned i;
    p->kb_irq_at = NEVER;
    if (!(p->irqen & (POKEY_IRQ_KEY | POKEY_IRQ_BREAK)) || !scan_active(p)) {
        return;
    }
    copy = *p;
    copy.irqst = 0;
    for (i = 0; i < KB_LOOKAHEAD && scan_active(&copy); i++) {
        EmuTime at = copy.kb_tick;
        scan_tick(&copy);
        if (copy.irqst & (POKEY_IRQ_KEY | POKEY_IRQ_BREAK)) {
            p->kb_irq_at = at;
            return;
        }
    }
}

/* ---- Sound ------------------------------------------------------------------------- */

static int32_t level_now(const Pokey *p)
{
    int32_t level = 0;
    unsigned c;
    for (c = 0; c < POKEY_CHANNELS; c++) {
        const PokeyChannel *k = &p->ch[c];
        if ((k->audc & AUDC_HOLD) || (k->out ^ k->hp)) {
            level += (int32_t)(k->audc & AUDC_VOLUME) * LEVEL_STEP;
        }
    }
    return level;
}

static void emit_frame(Pokey *p)
{
    int32_t *mix = emu_sound_at(p->sound, p->frame);
    int32_t level = p->summed != 0 ? (int32_t)(p->sum / (int64_t)p->summed) : 0;
    int32_t out = emu_high_pass(&p->filter, level);
    mix[0] += out;
    mix[1] += out;
    p->sum = 0;
    p->summed = 0;
    p->frame++;
}

static void update(void *user, uint64_t frame)
{
    Pokey *p = (Pokey *)user;
    pokey_run(p, emu_clock_time(&p->sound->clock, frame));
}

/* ---- Running ------------------------------------------------------------------------ */

void pokey_run(Pokey *p, EmuTime to)
{
    EmuSound *sound = p->sound;
    bool on = emu_sound_on(sound);
    unsigned c;
    if (!on) {
        p->frame = emu_clock_ticks(&sound->clock, to);
        p->sum = 0;
        p->summed = 0;
    } else if (p->frame < sound->base) {
        p->frame = sound->base;
        p->sum = 0;
        p->summed = 0;
    }
    while (p->now < to) {
        EmuTime t = to, frame_end = NEVER;
        bool scan = scan_active(p);
        for (c = 0; c < POKEY_CHANNELS; c++) {
            sync_to(p, c, p->now);
            if (p->ch[c].next < t && relevant(p, c)) {
                t = p->ch[c].next;
            }
            t = CORE_MIN(t, p->ch[c].reload_due);
        }
        if (scan && p->kb_tick < t) {
            t = p->kb_tick;
        }
        t = CORE_MIN(t, p->serial_tick);
        t = CORE_MIN(t, p->rx_load);
        if (on) {
            frame_end = emu_clock_time(&sound->clock, p->frame + 1u);
            t = CORE_MIN(t, frame_end);
            p->sum += (int64_t)level_now(p) * (int64_t)(t - p->now);
            p->summed += (uint32_t)(t - p->now);
        }
        p->now = t;
        if (t == frame_end) {
            emit_frame(p);
        }
        if (t == to) {
            break;
        }
        for (c = 0; c < POKEY_CHANNELS; c++) {
            if (p->ch[c].reload_due == t || (p->ch[c].next == t && relevant(p, c))) {
                channel_event(p, c, t);
            }
        }
        if (p->serial_tick == t) {
            serial_shift(p, t);
        }
        if (p->rx_load == t) {
            rx_frame_in(p);
        }
        if (scan && p->kb_tick == t) {
            scan_tick(p);
        }
    }
    p->now = CORE_MAX(p->now, to);
    for (c = 0; c < POKEY_CHANNELS; c++) {
        sync_to(p, c, to);
    }
    if (!scan_active(p)) {
        scan_skip(p, to);
    }
    if (p->kb_irq_at < to) {
        foresee_keys(p);                         /* the one foreseen is past */
    }
}

bool pokey_irq(const Pokey *p)
{
    uint8_t active = p->irqst | (p->shifting ? 0u : POKEY_IRQ_SERIAL_DONE);
    return (active & p->irqen) != 0;
}

/* Two-tone mode: the underflows run ahead on a copy (timers 1 and 2 reload each other, as
 * the serial output's bits say) to the first IRQ they latch; `until` how far it looked
 * (EMU_TIME_NEVER: no underflow left). */
static EmuTime two_tone_irq_at(const Pokey *p, EmuTime *until)
{
    Pokey copy = *p;
    unsigned i, c;
    EmuTime t;
    copy.bus.serial_out = NULL;
    copy.irqst = 0;
    for (c = 0; c < POKEY_CHANNELS; c++) {
        sync_to(&copy, c, copy.now);
    }
    *until = NEVER;
    for (i = 0; i < TWO_TONE_LOOKAHEAD; i++) {
        t = copy.serial_tick;
        for (c = 0; c < POKEY_CHANNELS; c++) {
            t = CORE_MIN(t, event_at(&copy.ch[c]));
        }
        if (t == NEVER) {
            break;
        }
        for (c = 0; c < POKEY_CHANNELS; c++) {
            if (event_at(&copy.ch[c]) == t) {
                channel_event(&copy, c, t);
            }
        }
        if (copy.serial_tick == t) {
            serial_shift(&copy, t);
        }
        if (pokey_irq(&copy)) {
            *until = NEVER;
            return CORE_MAX(t, copy.timer_irq_low);
        }
        *until = t;
    }
    if (i < TWO_TONE_LOOKAHEAD) {
        *until = NEVER;                                  /* nothing left to underflow */
    }
    return NEVER;
}

EmuTime pokey_irq_known_until(const Pokey *p)
{
    EmuTime until = NEVER;
    if (two_tone(p) && !pokey_irq(p)) {
        two_tone_irq_at(p, &until);
    }
    return until;
}

EmuTime pokey_irq_at(const Pokey *p)
{
    EmuTime at = NEVER, until, other = p->kb_irq_at;
    unsigned c, sc = serial_clock(p);
    if (pokey_irq(p)) {
        return CORE_MAX(p->now, p->timer_irq_low);
    }
    if (p->irqen & POKEY_IRQ_SERIAL_IN) {
        other = CORE_MIN(other, p->rx_load);
    }
    if (two_tone(p)) {
        return CORE_MIN(two_tone_irq_at(p, &until), other);
    }
    for (c = 0; c < POKEY_CHANNELS; c++) {
        if ((p->irqen & TIMER_IRQ[c]) && p->ch[c].next != NEVER) {
            at = CORE_MIN(at, next_underflow(p, c) + TIMER_IRQ_LOW);
        }
    }
    if (sc != NO_CHANNEL && p->ch[sc].next != NEVER) {
        const PokeyChannel *k = &p->ch[sc];
        EmuTime rise = p->serial_tick != NEVER
                       ? p->serial_tick
                       : next_underflow(p, sc) + (p->serial_clock ? k->period : 0u)
                         + SERIAL_TICK_DELAY;
        EmuTime cell = 2u * (EmuTime)k->period;
        if ((p->irqen & POKEY_IRQ_SERIAL_OUT) && p->serout_full) {
            at = CORE_MIN(at, rise + (p->shifting ? p->bits_left - 1u : 0u) * cell);
        }
        if (p->irqen & POKEY_IRQ_SERIAL_DONE) {          /* idle after the bytes there */
            unsigned cells = (p->shifting ? p->bits_left - 1u : 0u)
                             + (p->serout_full ? SERIAL_BITS : 0u);
            at = CORE_MIN(at, rise + cells * cell);
        }
    }
    return CORE_MIN(at, other);
}

/* ---- Registers ----------------------------------------------------------------------- */

static unsigned pot_count(const Pokey *p, EmuTime now)
{
    EmuTime elapsed = now - p->pot_start;
    return (unsigned)CORE_MIN(elapsed / ((p->skctl & SKCTL_FAST_POT) ? 1u : TICK_15K),
                              (EmuTime)POKEY_POT_NONE);
}

/* RANDOM: 8 of the long noise's bits, inverted (Altirra's). Initialization clears the
 * register a bit a cycle from the top, from its second cycle on: FFh past 10. */
static uint8_t random_byte(const Pokey *p, EmuTime now)
{
    uint64_t pos;
    unsigned i, value = 0, force = 0;
    if (!(p->skctl & SKCTL_RUN)) {
        EmuTime offset = now - p->init_at;
        if (offset > 10u) {
            return 0xFFu;
        }
        force = (0xFFE00u >> offset) & 0xFFu;
    }
    pos = now > p->clocks_at + 1u ? now - p->clocks_at - 1u : 0u;
    for (i = 8; i-- > 0;) {
        value = value << 1 | poly_long_bit(p, pos + i);
    }
    return (uint8_t)(~value | force);
}

uint8_t pokey_peek(const Pokey *p, uint8_t reg, EmuTime now)
{
    reg &= 0x0Fu;
    if (reg < R_ALLPOT) {
        return (uint8_t)CORE_MIN(pot_count(p, now), (unsigned)p->pot[reg]);
    }
    switch (reg) {
    case R_ALLPOT: {
        unsigned n, count = pot_count(p, now), value = 0;
        for (n = 0; n < POKEY_POTS; n++) {
            value |= count < p->pot[n] ? 1u << n : 0u;
        }
        return (uint8_t)value;
    }
    case R_KBCODE:
        return p->kbcode;
    case R_RANDOM:
        return random_byte(p, now);
    case R_SERIN:
        return p->serin;
    case R_IRQST:
        return (uint8_t)~(p->irqst | (p->shifting ? 0u : POKEY_IRQ_SERIAL_DONE));
    case R_SKSTAT:
        return (uint8_t)(0x80u | (p->overrun ? 0u : 0x40u) | (p->serin_overrun ? 0u : 0x20u)
                         | (rx_line(p, now) ? 0x10u : 0u) | (p->shift_seen ? 0u : 0x08u)
                         | (p->kb_down ? 0u : 0x04u)
                         | (p->rx_started || p->rx_load != NEVER ? 0u : 0x02u) | 0x01u);
    default:
        return 0xFFu;
    }
}

uint8_t pokey_read(Pokey *p, uint8_t reg, EmuTime now)
{
    pokey_run(p, now);
    return pokey_peek(p, reg, now);
}

static void write_skctl(Pokey *p, uint8_t value, EmuTime now)
{
    bool was_running = (p->skctl & SKCTL_RUN) != 0;
    p->skctl = value;
    if (!(value & SKCTL_CLOCKS)) {
        p->serial_clock = 0;
    }
    if (!(value & SKCTL_RUN)) {
        p->rx_lost = p->rx_started;                          /* a byte coming is lost */
        p->rx_load = NEVER;
    }
    if (was_running && !(value & SKCTL_RUN)) {               /* initialization */
        p->init_at = now;
        p->kb_state = 0;
        p->kb_counter = 0;
        p->kb_down = false;
        p->shifting = false;
        p->serout_full = false;
        p->serial_tick = NEVER;
        p->kb_tick = NEVER;
    } else if (!was_running && (value & SKCTL_RUN)) {
        p->clocks_at = now;
        p->kb_tick = now + TICK_15K;
    }
    if (!(value & SKCTL_SCAN)) {
        p->kb_state = 0;
        p->kb_down = false;
    }
    update_periods(p, now);
}

void pokey_write(Pokey *p, uint8_t reg, uint8_t value, EmuTime now)
{
    unsigned c;
    pokey_run(p, now);
    reg &= 0x0Fu;
    if (reg < W_AUDCTL) {
        if (reg & 1u) {
            p->ch[reg >> 1].audc = value;
        } else {
            pokey_run(p, now + 1u);    /* a reload on this cycle takes the AUDF it had */
            p->ch[reg >> 1].audf = value;
            update_periods(p, now);
        }
        foresee_keys(p);
        return;
    }
    switch (reg) {
    case W_AUDCTL:
        p->audctl = value;
        for (c = 0; c < 2u; c++) {
            p->ch[c].hp = 1;
        }
        update_periods(p, now);
        break;
    case W_STIMER:          /* the counters reloaded 3 cycles on: underflows before go on */
        for (c = 0; c < POKEY_CHANNELS; c++) {
            p->ch[c].out = 1;
            p->ch[c].reload_due = now + STIMER_DELAY;
        }
        break;
    case W_SKRES:
        p->overrun = false;
        p->serin_overrun = false;
        break;
    case W_POTGO:
        p->pot_start = now;
        break;
    case W_SEROUT:
        p->serout = value;
        p->serout_full = (p->skctl & SKCTL_RUN) != 0;
        break;
    case W_IRQEN:
        p->irqen = value;
        p->irqst &= value;
        break;
    case W_SKCTL:
        write_skctl(p, value, now);
        break;
    default:
        break;
    }
    foresee_keys(p);
}

/* ---- Inputs ------------------------------------------------------------------------- */

void pokey_set_key(Pokey *p, unsigned code, bool down, EmuTime now)
{
    pokey_run(p, now);
    p->keys[code & (POKEY_KEYS - 1u)] = down;
    foresee_keys(p);
}

void pokey_set_modifiers(Pokey *p, bool shift, bool control, bool brk, EmuTime now)
{
    pokey_run(p, now);
    p->shift = shift;
    p->control = control;
    p->brk = brk;
    foresee_keys(p);
}

void pokey_set_pot(Pokey *p, unsigned n, uint8_t value)
{
    p->pot[n % POKEY_POTS] = value;
}

void pokey_serial_in(Pokey *p, uint8_t byte, EmuTime now)
{
    pokey_run(p, now);
    if (p->rx_lost) {                          /* the port was reset as it came */
        p->rx_started = p->rx_lost = false;
        return;
    }
    p->rx_started = false;
    serin_load(p, byte);
}

void pokey_serial_frame(Pokey *p, uint8_t byte, EmuTime start, uint32_t bit_cycles)
{
    pokey_run(p, start);
    if (p->rx_load == start) {                 /* the byte before, ending now */
        rx_frame_in(p);
    }
    p->rx_start = start;
    p->rx_bit_cycles = bit_cycles;
    p->rx_bits = (uint16_t)(byte << 1 | 1u << (SERIAL_BITS - 1u));
    p->rx_load = (p->skctl & SKCTL_RUN) ? start + SERIAL_BITS * (EmuTime)bit_cycles : NEVER;
}

void pokey_set_serial_line(Pokey *p, bool high, EmuTime now)
{
    pokey_run(p, now);
    if (p->serial_line && !high && !p->rx_started) {     /* a start bit */
        p->rx_started = true;
        p->rx_lost = false;
    }
    p->serial_line = high;
}

/* ---- Power ---------------------------------------------------------------------------- */

void pokey_reset(Pokey *p, EmuTime now)
{
    unsigned c;
    pokey_run(p, now);
    for (c = 0; c < POKEY_CHANNELS; c++) {
        p->ch[c].audf = 0;
        p->ch[c].audc = 0;
        p->ch[c].out = 0;
        p->ch[c].hp = 1;
        p->ch[c].next = NEVER;
        p->ch[c].reload_due = NEVER;
    }
    p->audctl = p->irqen = p->irqst = 0;
    p->skctl = 0;
    p->clocks_at = now;
    p->init_at = now > 11u ? now - 11u : 0;   /* long in initialization: RANDOM FFh */
    p->timer_irq_low = 0;
    p->serout_full = p->shifting = false;
    p->serial_clock = 0;
    p->serial_tick = NEVER;
    p->overrun = p->serin_overrun = false;
    memset(p->keys, 0, sizeof p->keys);
    p->shift = p->control = p->brk = p->brk_seen = p->shift_seen = false;
    p->kb_state = p->kb_compare = p->kb_counter = p->kbcode = 0;
    p->kb_down = false;
    p->kb_tick = NEVER;
    p->kb_irq_at = NEVER;
    memset(p->pot, POKEY_POT_NONE, sizeof p->pot);
    p->pot_start = now;
    update_periods(p, now);
}

void pokey_init(Pokey *p, EmuSound *sound, const PokeyBus *bus)
{
    memset(p, 0, sizeof *p);
    make_polys();
    p->sound = sound;
    p->bus = *bus;
    p->serial_line = true;
    p->rx_start = p->rx_load = NEVER;
    emu_sound_add_source(sound, update, p);
    pokey_reset(p, 0);
}
