/*
 * emu/pc/pc_kbc_mouse.c - The PS/2 mouse on the 8042's auxiliary port.
 */
#include "emu/pc/pc_kbc_internal.h"

#include "core/assert.h"

#include <string.h>

enum { ACK = 0xFA, RESEND = 0xFE, TEST_OK = 0xAA, MOUSE_ID = 0x00, PACKET = 3 };

static void defaults(PcMouse *ms)
{
    ms->rate = 100;
    ms->resolution = 2;
    ms->scaling = false;
    ms->reporting = false;
    ms->dx = ms->dy = 0;
}

/* ---- Packets --------------------------------------------------------------- */

/* Counts from the host (at 4 per mm) at the resolution set. */
static int resolved(const PcMouse *ms, int counts, int *consumed)
{
    static const int MUL[4] = { 1, 1, 1, 2 }, DIV[4] = { 4, 2, 1, 1 };
    int out = counts * MUL[ms->resolution] / DIV[ms->resolution];
    if (out > 255) {
        out = 255;
    } else if (out < -256) {
        out = -256;
    }
    *consumed = out * DIV[ms->resolution] / MUL[ms->resolution];
    return out;
}

/* 2:1 scaling, as the mouse applies it to each packet's movement. */
static int scaled(const PcMouse *ms, int v)
{
    static const int SMALL[6] = { 0, 1, 1, 3, 6, 9 };
    int a = v < 0 ? -v : v;
    if (!ms->scaling) {
        return v;
    }
    a = a < 6 ? SMALL[a] : 2 * a;
    a = a > 255 ? 255 : a;
    return v < 0 ? -a : a;
}

/* The next packet from the movement gathered; false if there is nothing to
 * say. */
static bool make_packet(PcMouse *ms, uint8_t out[PACKET], bool always)
{
    int used_x, used_y, x, y;
    if (!always && ms->dx == 0 && ms->dy == 0 && ms->buttons == ms->sent_buttons) {
        return false;
    }
    x = scaled(ms, resolved(ms, ms->dx, &used_x));
    y = scaled(ms, resolved(ms, ms->dy, &used_y));
    ms->dx -= used_x;
    ms->dy -= used_y;
    if (x == 0 && y == 0 && ms->buttons == ms->sent_buttons && !always) {
        ms->dx = ms->dy = 0;   /* less than a count at this resolution */
        return false;
    }
    out[0] = (uint8_t)(0x08 | (ms->buttons & 7) | (x < 0 ? 0x10 : 0) | (y < 0 ? 0x20 : 0));
    out[1] = (uint8_t)x;
    out[2] = (uint8_t)y;
    ms->sent_buttons = ms->buttons;
    return true;
}

static void queue(PcKbc *k, const uint8_t *bytes, unsigned count)
{
    PcMouse *ms = &k->mouse;
    unsigned i;
    for (i = 0; i < count && ms->count < PC_KBC_QUEUE; i++) {
        ms->queue[(ms->head + ms->count) % PC_KBC_QUEUE] = bytes[i];
        ms->count++;
    }
    pc_kbc_schedule_send(k);
}

static EmuTime sample_period(const PcKbc *k)
{
    return k->byte_time * 1000u / k->mouse.rate;
}

/* A sample: a packet if anything moved and there is room for it. */
static void sample(void *user, EmuTime when)
{
    PcKbc *k = (PcKbc *)user;
    PcMouse *ms = &k->mouse;
    uint8_t packet[PACKET];
    CORE_UNUSED(when);
    if (!ms->reporting || ms->remote || ms->wrap) {
        return;
    }
    if (ms->count + PACKET <= PC_KBC_QUEUE && make_packet(ms, packet, false)) {
        queue(k, packet, PACKET);
    }
    if (ms->dx != 0 || ms->dy != 0 || ms->buttons != ms->sent_buttons) {
        emu_sched_at(k->sched, ms->event, emu_sched_now(k->sched) + sample_period(k));
    }
}

void pc_kbc_mouse(PcKbc *k, int dx, int dy, unsigned buttons)
{
    PcMouse *ms = &k->mouse;
    ms->dx += dx;
    ms->dy -= dy;   /* the mouse counts up as positive */
    ms->buttons = (uint8_t)(buttons & 7);
    if (ms->reporting && !ms->remote && !ms->wrap &&
        emu_sched_when(k->sched, ms->event) == EMU_TIME_NEVER) {
        emu_sched_at(k->sched, ms->event, emu_sched_now(k->sched) + sample_period(k));
    }
}

/* ---- Commands --------------------------------------------------------------- */

static bool valid_rate(unsigned rate)
{
    static const uint8_t RATES[] = { 10, 20, 40, 60, 80, 100, 200 };
    size_t i;
    for (i = 0; i < sizeof(RATES); i++) {
        if (RATES[i] == rate) {
            return true;
        }
    }
    return false;
}

/* The answer to `v` into `out` (room for 4); returns its length. */
static unsigned command(PcKbc *k, uint8_t v, uint8_t *out)
{
    PcMouse *ms = &k->mouse;
    if (ms->pending != 0) {
        uint8_t cmd = ms->pending;
        ms->pending = 0;
        if (cmd == 0xF3 ? !valid_rate(v) : v > 3) {
            out[0] = RESEND;
            return 1;
        }
        if (cmd == 0xF3) {
            ms->rate = v;
        } else {
            ms->resolution = v;
        }
        out[0] = ACK;
        return 1;
    }
    if (ms->wrap && v != 0xEC && v != 0xFF) {
        out[0] = v;   /* wrap mode: echoed */
        return 1;
    }
    out[0] = ACK;
    switch (v) {
    case 0xE6: ms->scaling = false; return 1;
    case 0xE7: ms->scaling = true; return 1;
    case 0xE8: case 0xF3: ms->pending = v; return 1;
    case 0xE9:   /* status: mode, reporting, scaling, buttons (left in bit 2) */
        out[1] = (uint8_t)((ms->remote ? 0x40 : 0) | (ms->reporting ? 0x20 : 0) |
                           (ms->scaling ? 0x10 : 0) | (ms->buttons & 1) << 2 |
                           (ms->buttons & 2) >> 1 | (ms->buttons & 4) >> 1);
        out[2] = ms->resolution;
        out[3] = ms->rate;
        return 4;
    case 0xEA: ms->remote = false; ms->dx = ms->dy = 0; return 1;
    case 0xEB: make_packet(ms, out + 1, true); return 1 + PACKET;
    case 0xEC: ms->wrap = false; return 1;
    case 0xEE: ms->wrap = true; return 1;
    case 0xF0: ms->remote = true; ms->dx = ms->dy = 0; return 1;
    case 0xF2: out[1] = MOUSE_ID; return 2;
    case 0xF4: ms->reporting = true; ms->dx = ms->dy = 0; return 1;
    case 0xF5: ms->reporting = false; return 1;
    case 0xF6: defaults(ms); return 1;
    case 0xFF:
        defaults(ms);
        ms->remote = ms->wrap = false;
        ms->count = 0;
        out[1] = TEST_OK;
        out[2] = MOUSE_ID;
        return 3;
    default:
        out[0] = RESEND;
        return 1;
    }
}

void pc_mouse_write(PcKbc *k, uint8_t value)
{
    uint8_t answer[4];
    unsigned n = command(k, value, answer);
    queue(k, answer, n);
}

unsigned pc_kbc_mouse_command(PcKbc *k, uint8_t value, uint8_t *answer, unsigned max)
{
    uint8_t out[4];
    unsigned n = command(k, value, out), i;
    for (i = 0; i < n && i < max; i++) {
        answer[i] = out[i];
    }
    return n;
}

void pc_mouse_init(PcKbc *k)
{
    k->mouse.event = emu_sched_add(k->sched, "mouse", sample, k);
}

void pc_mouse_reset(PcKbc *k)
{
    PcMouse *ms = &k->mouse;
    unsigned event = ms->event;
    memset(ms, 0, sizeof(*ms));
    ms->event = event;
    defaults(ms);
    emu_sched_cancel(k->sched, event);
}
