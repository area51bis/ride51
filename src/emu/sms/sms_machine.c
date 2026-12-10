/*
 * emu/sms/sms_machine.c - A Master System (see sms_machine.h).
 */
#include "emu/sms/sms_machine.h"

#include "core/alloc.h"

#include <string.h>

#define IO_OFFSET     1u        /* the T-state of an I/O cycle its device takes the data at */
#define SLICE_TSTATES 0x10000u  /* the CPU's T-states are rebased this often */
#define RAM_PAGE      3u
#define PORT_FM       0xF0u     /* the FM unit's: F0h the address, F1h the data, ... */
#define PORT_AUDIO    0xF2u     /* ... F2h the audio control */

/* The memory control's bits (3Eh), low: enabled. */
#define MC_CARTRIDGE  0x40u
#define MC_CARD       0x20u
#define MC_BIOS       0x08u
#define MC_START_CARTRIDGE 0xABu   /* what the BIOS leaves: the cartridge, RAM and I/O on */
#define MC_START_CARD      0xCBu   /* ... the card's */
#define MC_START_BIOS      0xE3u   /* power on with a BIOS: it, RAM and I/O on */

/* The media by the memory control's bits (each low: enabled), the first enabled seen. */
static const struct {
    SmsMedium medium;
    uint8_t   bit;
} ENABLES[SMS_MEDIA] = {
    { SMS_BIOS, MC_BIOS }, { SMS_CARTRIDGE, MC_CARTRIDGE }, { SMS_CARD, MC_CARD },
};

/* The I/O control's bits (3Fh): each port's TR and TH, direction (1 input) and level. */
#define IO_A_TR_IN    0x01u
#define IO_A_TH_IN    0x02u
#define IO_B_TR_IN    0x04u
#define IO_B_TH_IN    0x08u
#define IO_A_TR_OUT   0x10u
#define IO_A_TH_OUT   0x20u
#define IO_B_TR_OUT   0x40u
#define IO_B_TH_OUT   0x80u

/* DDh's bits. */
#define DD_RESET      0x10u
#define DD_CONT       0x20u
#define DD_A_TH       0x40u
#define DD_B_TH       0x80u
#define DD_B_TR       0x08u
#define DC_A_TR       0x20u

#define START_SP      0xDFF0u

/* The Light Phaser (17 §6): it sees light on the lines this near its aim, from its column to
 * the line's end, where the aimed pixel is this bright (its three 2-bit levels summed). */
#define PHASER_LINES  3
#define PHASER_BRIGHT 6u

/* ---- The VDP ------------------------------------------------------------------ */

CORE_FORCE_INLINE void update_int(SmsMachine *m)
{
    z80_set_int(&m->z, tms_irq(&m->vdp));
}

/* The CPU's run ends by `when` (its limit lowered). */
static void stop_by(SmsMachine *m, EmuTime when)
{
    if (when < m->slice_start + m->z.limit) {
        m->z.limit = when > m->slice_start ? (uint32_t)(when - m->slice_start) : 0u;
    }
}

/* /INT as the VDP has it now, and the run stopped where it may rise next (after the VDP moved
 * or was read). */
static void follow_vdp(SmsMachine *m)
{
    update_int(m);
    m->irq_at = tms_next_irq(&m->vdp);
    if (m->irq_at > sms_machine_now(m)) {
        stop_by(m, m->irq_at);
    }
}

static void sync_vdp(SmsMachine *m)
{
    tms_sync(&m->vdp, sms_machine_now(m));
    if (m->vdp.frames != m->picture_frames) {
        m->picture_frames = m->vdp.frames;
        m->picture_at = m->vdp.frame_start / SMS_VDP_TICKS;
    }
    follow_vdp(m);
}

/* ---- Memory ------------------------------------------------------------------- */

/* The medium the memory control enables (ENABLES' first), or NULL. */
static SmsCart *enabled_medium(SmsMachine *m)
{
    unsigned i;
    for (i = 0; i < SMS_MEDIA; i++) {
        SmsCart *c = &m->media[ENABLES[i].medium];
        if (!(m->memory_control & ENABLES[i].bit) && c->rom != NULL) {
            return c;
        }
    }
    return NULL;
}

/* Whether a medium in has a register in slot `slot`: every medium's mapper sees the writes,
 * enabled or not (its address decoding is its own). */
static bool slot_watched(const SmsMachine *m, unsigned slot)
{
    unsigned i;
    for (i = 0; i < SMS_MEDIA; i++) {
        if (m->media[i].rom != NULL && sms_cart_watches(&m->media[i], slot)) {
            return true;
        }
    }
    return false;
}

/* Slot 0 with its fixed first kilobyte: bank 0's there, the bank's after it. */
static const uint8_t *fixed_page(SmsMachine *m, const SmsCart *c, const uint8_t *bank)
{
    uint16_t fixed = sms_mappers[c->mapper].fixed;
    if (fixed == 0 || bank == c->rom) {
        return bank;
    }
    memcpy(m->page0, c->rom, fixed);
    memcpy(m->page0 + fixed, bank + fixed, SMS_BANK_SIZE - fixed);
    return m->page0;
}

/* The RAM's place for the watches: page 3 while it is on. */
static void map_watches(SmsMachine *m)
{
    uint32_t ram_at[Z80_PAGE_COUNT] = { EMU_NO_RAM, EMU_NO_RAM, EMU_NO_RAM, EMU_NO_RAM };
    if (!(m->memory_control & SMS_MC_RAM)) {
        ram_at[RAM_PAGE] = 0;
    }
    emu_watches_map(&m->watch, ram_at);
}

/* Pages 0-2 from the enabled medium and its mapper; hooked too where memory is watched. */
static void remap(SmsMachine *m)
{
    unsigned slot;
    m->mapped = enabled_medium(m);
    map_watches(m);
    for (slot = 0; slot < 3; slot++) {
        const uint8_t *read = m->unmapped;
        uint8_t *ram = NULL;
        bool hooked = slot_watched(m, slot) || ((m->watch.pages >> slot) & 1u);
        if (m->mapped != NULL) {
            read = sms_cart_slot(m->mapped, slot, &ram);
            if (slot == 0 && ram == NULL) {
                read = fixed_page(m, m->mapped, read);
            }
            hooked |= sms_cart_split(m->mapped, slot);
        }
        z80_map(&m->z, slot, read, ram, hooked);
    }
}

/* Page 3 and the hooked slots: the RAM's half (its two halves the same 8 KB), or FFh with it
 * off; a slot whose halves differ (sms_cart_split) its half; a mapper's register written. */
static void on_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    SmsMachine *m = (SmsMachine *)user;
    unsigned slot = address >> Z80_PAGE_SHIFT;
    if (kind == Z80_ACCESS_INTERNAL) {
        return;
    }
    if (slot < RAM_PAGE && m->mapped != NULL && sms_cart_split(m->mapped, slot)) {
        uint8_t *ram;
        z->page[slot].read = sms_cart_half(m->mapped, address, &ram);
        z->page[slot].write = ram;
    }
    if (slot == RAM_PAGE) {
        Z80Page *page = &z->page[RAM_PAGE];
        if (m->memory_control & SMS_MC_RAM) {
            page->read = m->unmapped;
            page->write = NULL;
        } else {
            uint8_t *base = (address & SMS_RAM_SIZE) ? m->system : m->ram;
            page->read = base;
            page->write = base;
        }
    }
    if (kind == Z80_ACCESS_WRITE) {
        bool changed = false;
        unsigned i;
        for (i = 0; i < SMS_MEDIA; i++) {
            if (m->media[i].rom != NULL) {
                changed |= sms_cart_write(&m->media[i], address, value);
            }
        }
        if (changed) {
            remap(m);
        }
    }
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) && kind != Z80_ACCESS_FETCH) {
        emu_watches_memory(&m->watch, address,
                           kind == Z80_ACCESS_READ ? EMU_WATCH_READ : EMU_WATCH_WRITE, false);
    }
}

/* Nothing drives the bus: FFh (RST 38h in IM 0). */
static uint8_t on_int_ack(void *user, Z80 *z)
{
    SmsMachine *m = (SmsMachine *)user;
    if (CORE_UNLIKELY(m->watch.interrupts)) {
        emu_watches_vector(&m->watch, z80_watches_int_vector(z));
    }
    return 0xFF;
}

/* RST n: a software interrupt watched by its address. */
static void on_rst(void *user, Z80 *z, uint8_t address)
{
    CORE_UNUSED(z);
    emu_watches_vector(&((SmsMachine *)user)->watch, address);
}

/* A breakpoint: the only marks. */
static Z80MarkResult on_mark(void *user, Z80 *z)
{
    return sms_machine_breakpoint((const SmsMachine *)user, z->r.pc.w) ? Z80_MARK_STOP
                                                                       : Z80_MARK_RUN;
}

uint8_t sms_machine_peek(const SmsMachine *m, uint16_t address)
{
    unsigned page = address >> Z80_PAGE_SHIFT;
    if (page == RAM_PAGE) {
        return (m->memory_control & SMS_MC_RAM) ? 0xFFu : m->ram[address & (SMS_RAM_SIZE - 1u)];
    }
    if (m->mapped != NULL && sms_cart_split(m->mapped, page)) {
        uint8_t *ram;
        return sms_cart_half(m->mapped, address, &ram)[address & Z80_PAGE_MASK];
    }
    return m->z.page[page].read[address & Z80_PAGE_MASK];
}

static EmuTime io_now(const SmsMachine *m)
{
    return sms_machine_now(m) + IO_OFFSET;
}

/* Each port's TH: its I/O control bits (direction, output level), its bit in DDh. */
static const struct {
    uint8_t in, out, dd;
} TH_PINS[2] = { { IO_A_TH_IN, IO_A_TH_OUT, DD_A_TH }, { IO_B_TH_IN, IO_B_TH_OUT, DD_B_TH } };

/* ---- The controllers ------------------------------------------------------------ */

/* The TH pins' levels: an output's level (a Japanese machine has no outputs there: its pins
 * read 0, SMS Power's region detection), else the pad's (high: nothing pulls it). */
static uint8_t th_levels(const SmsMachine *m)
{
    uint8_t levels = 0;
    unsigned port;
    for (port = 0; port < 2; port++) {
        bool high = (m->io_control & TH_PINS[port].in) ||
                    (!m->model->japanese && (m->io_control & TH_PINS[port].out));
        levels |= (uint8_t)((high ? 1u : 0u) << port);
    }
    return levels;
}

/* A TH pin going high (0 to 1) latches the VDP's H counter (MAME, Genesis Plus GX; FluBBa's
 * VDP test). */
static void update_th(SmsMachine *m, EmuTime now)
{
    uint8_t levels = th_levels(m);
    if (levels & ~m->th) {
        tms_latch_h(&m->vdp, now);
    }
    m->th = levels;
}

/* TR as an output (export machines) reads its level, else the pad's button. */
static bool tr_high(const SmsMachine *m, uint8_t in, uint8_t out, bool pressed)
{
    if (!(m->io_control & in)) {
        return !m->model->japanese && (m->io_control & out);
    }
    return !pressed;
}

static uint8_t read_dc(SmsMachine *m)
{
    uint8_t v = (uint8_t)(~m->pad[0] & 0x1Fu) | (uint8_t)((~m->pad[1] & 0x03u) << 6);
    if (tr_high(m, IO_A_TR_IN, IO_A_TR_OUT, (m->pad[0] & SMS_PAD_2) != 0)) {
        v |= DC_A_TR;
    }
    return v;
}

/* ---- The Light Phaser ---------------------------------------------------------- */

/* Whether the aimed pixel is bright (as the picture last had it). */
static bool phaser_bright(const SmsMachine *m)
{
    unsigned color = m->vdp.picture[m->aim_y][m->aim_x];
    return (color & 3u) + ((color >> 2) & 3u) + ((color >> 4) & 3u) >= PHASER_BRIGHT;
}

/* Whether frame line `line` is near the aim. */
static bool phaser_line(const SmsMachine *m, int line)
{
    return line >= m->aim_y - PHASER_LINES && line <= m->aim_y + PHASER_LINES;
}

/* Whether the phaser sees light at `now`: TH low. With `latch`, the H counter latched where
 * the beam last passed the aim (TH falling there). */
static bool phaser_lit(SmsMachine *m, EmuTime now, bool latch)
{
    unsigned line;
    int column, passed;
    if (m->phaser_port < 0 || m->aim_y < 0 || !phaser_bright(m)) {
        return false;
    }
    tms_beam(&m->vdp, now, &line, &column);
    passed = column >= m->aim_x ? (int)line : (int)line - 1;
    if (latch && phaser_line(m, passed)) {
        tms_latch_h_at(&m->vdp, m->aim_x);
    }
    return phaser_line(m, (int)line) && column >= m->aim_x;
}

static uint8_t read_dd(SmsMachine *m, bool latch)
{
    uint8_t v = (uint8_t)((~m->pad[1] >> 2) & 0x07u) | DD_CONT;
    if (tr_high(m, IO_B_TR_IN, IO_B_TR_OUT, (m->pad[1] & SMS_PAD_2) != 0)) {
        v |= DD_B_TR;
    }
    if (!m->reset_pressed) {
        v |= DD_RESET;
    }
    v |= (uint8_t)(((m->th & 1u) ? DD_A_TH : 0u) | ((m->th & 2u) ? DD_B_TH : 0u));
    if (m->phaser_port >= 0 && (m->io_control & TH_PINS[m->phaser_port].in) &&
        phaser_lit(m, io_now(m), latch)) {
        v &= (uint8_t)~TH_PINS[m->phaser_port].dd;
    }
    return v;
}

/* ---- Ports -------------------------------------------------------------------------- */

static uint8_t in_none(SmsMachine *m, uint8_t port)
{
    (void)m;
    (void)port;
    return 0xFF;
}

static uint8_t in_v_counter(SmsMachine *m, uint8_t port)
{
    (void)port;
    return tms_v_counter(&m->vdp, io_now(m));
}

static uint8_t in_h_counter(SmsMachine *m, uint8_t port)
{
    (void)port;
    phaser_lit(m, io_now(m), true);   /* the latch of the beam's passing */
    return tms_h_counter(&m->vdp);
}

static uint8_t in_vdp(SmsMachine *m, uint8_t port)
{
    uint8_t value = tms_read(&m->vdp, port & 1u, io_now(m));
    follow_vdp(m);
    return value;
}

/* The FM unit's ports (model->fm): F2h reads its audio control, the others C0h-FFh even's
 * DCh. */
static uint8_t in_dc(SmsMachine *m, uint8_t port)
{
    return m->model->fm && port == PORT_AUDIO ? m->audio_control : read_dc(m);
}

/* F2h's audio control: 0 the PSG, 1 the FM chip, 2 neither, 3 both. */
static void set_audio_control(SmsMachine *m, uint8_t value)
{
    static const bool PSG_ON[4] = { true, false, false, true };
    EmuTime now = io_now(m);
    m->audio_control = value & 3u;
    sn_set_muted(&m->psg, now, !PSG_ON[m->audio_control]);
    ym2413_set_muted(&m->fm, now, !(m->audio_control & 1u));
}

/* The FM unit's: F0h the YM2413's address, F1h its data, F2h the audio control. */
static void out_fm(SmsMachine *m, uint8_t port, uint8_t value)
{
    if (!m->model->fm) {
        return;
    }
    if (port == PORT_AUDIO) {
        set_audio_control(m, value);
    } else if ((port & 0xFEu) == PORT_FM) {
        ym2413_write(&m->fm, io_now(m), port & 1u, value);
    }
}

static uint8_t in_dd(SmsMachine *m, uint8_t port)
{
    (void)port;
    return read_dd(m, true);
}

static void out_memory_control(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    m->memory_control = value;
    remap(m);
}

static void out_io_control(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    m->io_control = value;
    update_th(m, io_now(m));
}

static void out_psg(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    sn_write(&m->psg, io_now(m), value);
}

static void out_vdp(SmsMachine *m, uint8_t port, uint8_t value)
{
    tms_write(&m->vdp, port & 1u, value, io_now(m));
    sync_vdp(m);
}

/* The devices by A7, A6 and A0 (17 §1). */
static const struct Port {
    uint8_t (*in)(SmsMachine *m, uint8_t port);
    void    (*out)(SmsMachine *m, uint8_t port, uint8_t value);
} PORTS[8] = {
    { in_none, out_memory_control },     /* 00h-3Fh even */
    { in_none, out_io_control },         /* 00h-3Fh odd */
    { in_v_counter, out_psg },           /* 40h-7Fh even */
    { in_h_counter, out_psg },           /* 40h-7Fh odd */
    { in_vdp, out_vdp },                 /* 80h-BFh even: data */
    { in_vdp, out_vdp },                 /* 80h-BFh odd: control */
    { in_dc, out_fm },                /* C0h-FFh even (the FM unit's F0h, F2h) */
    { in_dd, out_fm },                   /* C0h-FFh odd (F1h) */
};

CORE_INLINE unsigned port_index(uint8_t port)
{
    return ((port >> 5) & 6u) | (port & 1u);
}

static uint8_t on_in(void *user, Z80 *z, uint16_t port)
{
    SmsMachine *m = (SmsMachine *)user;
    uint8_t value = PORTS[port_index((uint8_t)port)].in(m, (uint8_t)port);
    CORE_UNUSED(z);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_READ);
    }
    return value;
}

static void on_out(void *user, Z80 *z, uint16_t port, uint8_t value)
{
    SmsMachine *m = (SmsMachine *)user;
    CORE_UNUSED(z);
    PORTS[port_index((uint8_t)port)].out(m, (uint8_t)port, value);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_WRITE);
    }
}

/* A port read without effects: the VDP's ports FFh (a read moves its address or clears its
 * status), the H counter as latched, DDh without latching it. */
static uint8_t peek_port(SmsMachine *m, uint8_t port)
{
    unsigned i = port_index(port);
    if (PORTS[i].in == in_vdp) {
        return 0xFF;
    }
    if (PORTS[i].in == in_h_counter) {
        return tms_h_counter(&m->vdp);
    }
    return PORTS[i].in == in_dd ? read_dd(m, false) : PORTS[i].in(m, port);
}

/* ---- The scheduler's clock ----------------------------------------------------- */

static EmuTime sched_now(void *user)
{
    return sms_machine_now((const SmsMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    stop_by((SmsMachine *)user, when);
}

/* ---- API ------------------------------------------------------------------------- */

SmsMachine *sms_machine_create(const SmsModel *model)
{
    SmsMachine *m = CORE_NEW(SmsMachine);
    Z80Bus bus;
    m->model = model;
    m->ram = m->system + SMS_RAM_SIZE;
    m->phaser_port = -1;
    m->aim_x = m->aim_y = -1;
    memset(m->unmapped, 0xFF, sizeof m->unmapped);
    z80_watches_init(&m->watch, &m->z);
    m->watch.ram_mask = SMS_RAM_SIZE - 1u;   /* the 8 KB seen twice in page 3 */
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = on_access;
    bus.in = on_in;
    bus.out = on_out;
    bus.int_ack = on_int_ack;
    bus.mark = on_mark;
    z80_init(&m->z, &bus);
    z80_map(&m->z, RAM_PAGE, m->ram, m->ram, true);   /* on_access maps each access's half */
    tms_init(&m->vdp, model->vdp, SMS_VDP_TICKS);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, model->cpu_hz);
    sn_init(&m->psg, SN_SEGA, &m->sound, model->cpu_hz, model->cpu_hz);
    ym2413_init(&m->fm, &m->sound, model->cpu_hz, model->cpu_hz);
    sms_machine_power_on(m);
    return m;
}

void sms_machine_destroy(SmsMachine *m)
{
    unsigned i;
    if (m == NULL) {
        return;
    }
    for (i = 0; i < SMS_MEDIA; i++) {
        sms_cart_close(&m->media[i]);
    }
    emu_watches_fini(&m->watch);
    emu_sound_fini(&m->sound);
    core_free(m);
}

/* What the BIOS leaves (17 §7): the memory control enabling the medium (also at C000h), the
 * CPU at 0000h with SP DFF0h, IM 1, interrupts off. */
static void start_medium(SmsMachine *m)
{
    m->memory_control = m->media[SMS_CARTRIDGE].rom == NULL && m->media[SMS_CARD].rom != NULL
                            ? MC_START_CARD : MC_START_CARTRIDGE;
    m->ram[0] = m->memory_control;
    m->z.r.sp.w = START_SP;
    m->z.r.im = 1;
}

void sms_machine_reset(SmsMachine *m)
{
    EmuTime now = sms_machine_now(m);
    unsigned i;
    z80_reset(&m->z);
    tms_reset(&m->vdp, now);
    sn_reset(&m->psg, now);
    ym2413_reset(&m->fm, now);
    set_audio_control(m, 0);
    for (i = 0; i < SMS_MEDIA; i++) {
        if (m->media[i].rom != NULL) {
            sms_cart_reset(&m->media[i]);
        }
    }
    m->io_control = 0xFF;
    m->th = th_levels(m);
    if (m->media[SMS_BIOS].rom != NULL) {
        m->memory_control = MC_START_BIOS;   /* the BIOS starts the medium */
    } else {
        start_medium(m);
    }
    remap(m);
    sync_vdp(m);
}

void sms_machine_power_on(SmsMachine *m)
{
    memset(m->ram, 0, SMS_RAM_SIZE);
    memset(m->vdp.vram, 0, sizeof m->vdp.vram);
    memset(m->vdp.cram, 0, sizeof m->vdp.cram);
    memset(m->pad, 0, sizeof m->pad);
    m->reset_pressed = false;
    m->picture_frames = m->vdp.frames;
    m->picture_at = sms_machine_now(m);
    sms_machine_reset(m);
}

/* The CPU's T-states rebased once a slice is past, so they never wrap. */
static void rebase(SmsMachine *m)
{
    uint32_t done = m->z.t;
    if (done < SLICE_TSTATES) {
        return;
    }
    m->slice_start += done;
    m->z.t = 0;
}

SmsStop sms_machine_run(SmsMachine *m, EmuTime until)
{
    SmsStop stop = SMS_STOP_TIME;
    emu_watches_rearm(&m->watch);
    while (sms_machine_now(m) < until) {
        EmuTime now, end;
        Z80Stop why;
        emu_sched_run_due(&m->sched, sms_machine_now(m));
        now = sms_machine_now(m);
        end = CORE_MIN(until, emu_sched_next(&m->sched));     /* later than now */
        if (m->irq_at > now) {
            end = CORE_MIN(end, m->irq_at);
        }
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_TSTATES);
        why = z80_run(&m->z, (uint32_t)(end - m->slice_start));
        sync_vdp(m);
        if (why != Z80_STOP_LIMIT) {
            stop = why == Z80_STOP_MARK ? SMS_STOP_BREAK
                   : m->watch.hit       ? SMS_STOP_WATCH
                                        : SMS_STOP_REQUEST;
            break;
        }
        rebase(m);
    }
    emu_sound_flush(&m->sound);
    return stop;
}

SmsStop sms_machine_run_frame(SmsMachine *m)
{
    return sms_machine_run(m, sms_machine_now(m) + sms_machine_frame_tstates(m));
}

void sms_machine_request_stop(SmsMachine *m)
{
    z80_request_stop(&m->z);
}

void sms_machine_set_pad(SmsMachine *m, unsigned port, uint8_t pressed)
{
    m->pad[port % SMS_PADS] = pressed;
}

void sms_machine_set_phaser(SmsMachine *m, int port)
{
    m->phaser_port = (int8_t)port;
    m->aim_x = m->aim_y = -1;
}

void sms_machine_aim_phaser(SmsMachine *m, int x, int y)
{
    bool on = x >= 0 && y >= 0 && x < (int)TMS_PICTURE_WIDTH &&
              y < (int)sms_machine_picture_height(m);
    m->aim_x = on ? x : -1;
    m->aim_y = on ? y : -1;
}

void sms_machine_pause(SmsMachine *m)
{
    z80_nmi(&m->z);
}

void sms_machine_set_reset_button(SmsMachine *m, bool pressed)
{
    m->reset_pressed = pressed && m->model->reset_button;
}

bool sms_machine_insert(SmsMachine *m, SmsMedium medium, SmsCart *cart)
{
    if (medium == SMS_CARD && !m->model->card_slot) {
        return false;
    }
    sms_cart_close(&m->media[medium]);
    m->media[medium] = *cart;
    memset(cart, 0, sizeof *cart);
    remap(m);
    return true;
}

void sms_machine_eject(SmsMachine *m, SmsMedium medium)
{
    sms_cart_close(&m->media[medium]);
    remap(m);
}

/* ---- Debugging ------------------------------------------------------------------------ */

void sms_machine_set_breakpoint(SmsMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    if (on) {
        m->breaks[address >> 3] |= bit;
    } else {
        m->breaks[address >> 3] &= (uint8_t)~bit;
    }
    z80_set_mark(&m->z, address, on);
}

bool sms_machine_breakpoint(const SmsMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

void sms_machine_set_watches(SmsMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    m->z.bus.rst = m->watch.interrupts ? on_rst : NULL;   /* nothing per RST without them */
    remap(m);                                            /* the pages watched hooked */
}

bool sms_machine_watch_hit(const SmsMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

void sms_machine_poke(SmsMachine *m, uint16_t address, uint8_t value)
{
    unsigned page = address >> Z80_PAGE_SHIFT;
    uint8_t *write = m->z.page[page].write;
    if (page == RAM_PAGE) {
        write = (m->memory_control & SMS_MC_RAM) ? NULL : m->ram;
        address &= SMS_RAM_SIZE - 1u;
    } else if (m->mapped != NULL && sms_cart_split(m->mapped, page)) {
        sms_cart_half(m->mapped, address, &write);
    }
    if (write != NULL) {
        write[address & Z80_PAGE_MASK] = value;
    }
}

uint8_t sms_machine_peek_port(SmsMachine *m, uint16_t port)
{
    return peek_port(m, (uint8_t)port);
}

void sms_machine_out(SmsMachine *m, uint16_t port, uint8_t value)
{
    PORTS[port_index((uint8_t)port)].out(m, (uint8_t)port, value);
}

bool sms_machine_set_bank(SmsMachine *m, unsigned slot, uint8_t bank)
{
    const SmsMapperInfo *info;
    if (m->mapped == NULL || slot >= 3) {
        return false;
    }
    info = &sms_mappers[m->mapped->mapper];
    if (!info->has_reg[slot]) {
        return false;
    }
    sms_cart_write(m->mapped, info->reg[slot], bank);
    remap(m);
    return true;
}
