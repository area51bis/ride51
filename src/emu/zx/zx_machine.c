/*
 * emu/zx/zx_machine.c - The Spectrum (see zx_machine.h).
 */
#include "emu/zx/zx_machine.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/str.h"

#include <string.h>

static void restore_marks(ZxMachine *m);

/* ---- Bus ---------------------------------------------------------------- */

CORE_INLINE bool page_contended(const ZxMachine *m, uint16_t address)
{
    return (m->contended_now >> (address >> Z80_PAGE_SHIFT)) & 1u;
}

/* ---- Watches ----------------------------------------------------------------- */

/* Met watch `i`: the run stops after this instruction. */
static void watch_met(ZxMachine *m, unsigned i)
{
    if (!m->watch.hit) {
        m->watch.hit = true;
        m->watch.index = i;
        z80_request_stop(&m->z);
    }
}

static void watch_memory(ZxMachine *m, uint16_t address, uint8_t access)
{
    unsigned page = address >> Z80_PAGE_SHIFT, i;
    uint32_t ram = zx_machine_page_is_ram(m, page)
                       ? m->bank_at[page] * ZX_PAGE_SIZE + (address & Z80_PAGE_MASK)
                       : UINT32_MAX;
    for (i = 0; i < m->watch.count; i++) {
        const ZxWatch *w = &m->watch.list[i];
        uint32_t at = w->kind == ZX_WATCH_MEMORY ? address : w->kind == ZX_WATCH_BANK ? ram
                                                                                       : UINT32_MAX;
        if ((w->access & access) && at >= w->first && at <= w->last && at != UINT32_MAX) {
            watch_met(m, i);
        }
    }
}

static void watch_port(ZxMachine *m, uint16_t port, uint8_t access)
{
    unsigned i;
    for (i = 0; i < m->watch.count; i++) {
        const ZxWatch *w = &m->watch.list[i];
        uint32_t at = w->last < 0x100u ? (port & 0xFFu) : port;
        if (w->kind == ZX_WATCH_PORT && (w->access & access) && at >= w->first && at <= w->last) {
            watch_met(m, i);
        }
    }
}

static void watch_vector(ZxMachine *m, uint32_t vector)
{
    unsigned i;
    for (i = 0; i < m->watch.count; i++) {
        const ZxWatch *w = &m->watch.list[i];
        if (w->kind == ZX_WATCH_INTERRUPT && vector >= w->first && vector <= w->last) {
            watch_met(m, i);
        }
    }
}

/* The CPU pages holding watched memory, as the paging is now. */
static uint8_t watched_pages(const ZxMachine *m)
{
    uint8_t pages = 0;
    unsigned i, page;
    for (i = 0; i < m->watch.count; i++) {
        const ZxWatch *w = &m->watch.list[i];
        for (page = 0; page < Z80_PAGE_COUNT; page++) {
            uint32_t start = page * ZX_PAGE_SIZE, end = start + ZX_PAGE_SIZE - 1u;
            if (w->kind == ZX_WATCH_BANK && zx_machine_page_is_ram(m, page)) {
                start = m->bank_at[page] * ZX_PAGE_SIZE;
                end = start + ZX_PAGE_SIZE - 1u;
            } else if (w->kind != ZX_WATCH_MEMORY) {
                continue;
            }
            if (w->first <= end && w->last >= start) {
                pages |= (uint8_t)(1u << page);
            }
        }
    }
    return pages;
}

/* ---- Bus ------------------------------------------------------------------- */

/* Whether a CPU cycle of this kind at a contended address waits: every
 * one, or the memory cycles only (the +2A's gate array sees MREQ). */
CORE_INLINE bool cycle_contended(const ZxMachine *m, Z80Access kind)
{
    return kind != Z80_ACCESS_INTERNAL || !(m->model->devices & ZX_DEVICE_MREQ_CONTENTION);
}

/* A memory cycle with a contended bank ends at frame T-state `end`: the
 * +2A's latched bus holds its byte (`value` written, else the one read). */
static void latch_transfer(ZxMachine *m, Z80Access kind, uint16_t address, uint8_t value,
                           uint32_t end)
{
    m->bus.value = kind == Z80_ACCESS_WRITE ? value
                                            : m->z.page[address >> Z80_PAGE_SHIFT]
                                                  .read[address & Z80_PAGE_MASK];
    m->bus.time = m->frame_start + end;
}

/* Every access to a hooked page: contention, then the picture drawn up to
 * a write to the screen; watched memory; the +2A's latched bus. */
static void on_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    ZxMachine *m = (ZxMachine *)user;
    if (CORE_UNLIKELY(m->beta.paged) && kind == Z80_ACCESS_FETCH && address >= 0x4000u) {
        zx_machine_page_dos(m, false);                 /* an opcode from RAM: TR-DOS out */
    }
    if (CORE_UNLIKELY((m->watch.pages >> (address >> Z80_PAGE_SHIFT)) & 1u) &&
        (kind == Z80_ACCESS_READ || kind == Z80_ACCESS_WRITE)) {
        watch_memory(m, address, kind == Z80_ACCESS_READ ? ZX_WATCH_READ : ZX_WATCH_WRITE);
    }
    if (page_contended(m, address) && cycle_contended(m, kind)) {
        z->t += zx_ula_delay(&m->ula, z->t);
        if ((m->model->devices & ZX_DEVICE_LATCHED_BUS) && kind != Z80_ACCESS_INTERNAL) {
            latch_transfer(m, kind, address, value, z->t + 3u);
        }
    }
    if (kind == Z80_ACCESS_WRITE && ((m->screen_now >> (address >> Z80_PAGE_SHIFT)) & 1u) &&
        (address & Z80_PAGE_MASK) < ZX_SCREEN_BYTES) {
        zx_ula_screen_write(&m->ula, z->t);
    } else if (kind == Z80_ACCESS_FETCH && m->snowing) {
        /* the refresh in T3 (R already counted this M1) reads the bank I's
         * page holds, as the screen's half of the RAM sees it (bank 1 or 3
         * with the shadow screen's bit, else 5 or 7) */
        unsigned bank = m->bank_at[z->r.i >> 6];
        unsigned snow = (bank & 5u) | (m->screen_bank & 2u);
        zx_ula_refresh(&m->ula, z->t + 2u, (uint8_t)(z->r.r + 1u), zx_machine_bank(m, snow));
    }
}

/* Whether I/O cycles are contended (not by the +2A's gate array). */
CORE_INLINE bool io_contended(const ZxMachine *m)
{
    return !(m->model->devices & ZX_DEVICE_MREQ_CONTENTION);
}

/* The first T-state of an I/O cycle: contended with a contended high byte.
 * Returns the T-state the port is read or written at. */
static uint32_t io_early(ZxMachine *m, uint16_t port, uint32_t t)
{
    if (page_contended(m, port) && io_contended(m)) {
        t += zx_ula_delay(&m->ula, t);
    }
    return t + 1u;
}

/* The rest of the cycle: the ULA's ports (bit 0 clear) are contended once
 * for 3 T-states; other ports with a contended high byte at each T-state. */
static uint32_t io_late(ZxMachine *m, uint16_t port, uint32_t t)
{
    unsigned i;
    if (!io_contended(m)) {
        return t + 3u;
    }
    if (!(port & 1u)) {
        return t + zx_ula_delay(&m->ula, t) + 3u;
    }
    if (page_contended(m, port)) {
        for (i = 0; i < 3; i++) {
            t += zx_ula_delay(&m->ula, t) + 1u;
        }
        return t;
    }
    return t + 3u;
}

/* The tape's signal to the speaker up to master time `when`, each edge
 * at its time (only while sound is made: the edges are computed anyway
 * by the port reads that sample them). */
static void tape_sound(ZxMachine *m, EmuTime when)
{
    EmuTime edge;
    if (!emu_sound_on(&m->sound)) {
        return;
    }
    while (m->tape.playing && (edge = zx_tape_next_edge(&m->tape)) <= when) {
        zx_beeper_set_tape(&m->beeper, edge, zx_tape_level(&m->tape, edge));
    }
    zx_beeper_set_tape(&m->beeper, when, m->tape.playing && m->tape.level);
}

/* ---- Memory map ---------------------------------------------------------- */

/* Whether I points at contended memory on a model whose ULA snows. */
static bool snow_due(const ZxMachine *m)
{
    return (m->model->devices & ZX_DEVICE_SNOW) && !m->snow_off &&
           ((m->contended_now >> (m->z.r.i >> 6)) & 1u);
}

/* The CPU's pages as the ROM and banks now paged in: a page is hooked
 * when its bank is contended or is the one the ULA shows, and every page
 * while the ULA may snow; every RAM page while TR-DOS's ROM is in (an
 * opcode fetched there pages it out). */
static void map_memory(ZxMachine *m)
{
    unsigned page, first_ram = m->all_ram ? 0u : 1u;
    m->contended_now = 0;
    m->screen_now = 0;
    for (page = first_ram; page < Z80_PAGE_COUNT; page++) {
        unsigned bank = m->bank_at[page];
        m->contended_now |= (uint8_t)(((m->model->contended_banks >> bank) & 1u) << page);
        m->screen_now |= (uint8_t)((bank == m->screen_bank) << page);
    }
    m->snowing = snow_due(m);
    m->watch.pages = watched_pages(m);
    if (!m->all_ram) {
        z80_map(&m->z, 0, m->rom + (size_t)zx_machine_rom_at0(m) * ZX_PAGE_SIZE,
                (m->model->devices & ZX_DEVICE_RAM_UNDER_ROM) ? zx_machine_ram_under_rom(m)
                                                              : NULL,
                m->snowing || (m->watch.pages & 1u));
    }
    for (page = first_ram; page < Z80_PAGE_COUNT; page++) {
        uint8_t *ram = zx_machine_bank(m, m->bank_at[page]);
        bool hooked = (((m->contended_now | m->screen_now | m->watch.pages) >> page) & 1u) ||
                      m->snowing || m->beta.paged;
        z80_map(&m->z, page, ram, ram, hooked);
    }
}

/* LD I,A: the ULA may start or stop snowing. */
static void on_i_written(void *user, Z80 *z)
{
    ZxMachine *m = (ZxMachine *)user;
    CORE_UNUSED(z);
    if (snow_due(m) != m->snowing) {
        map_memory(m);
    }
}

/* A 48K, or a 128K in 48K mode (its paging locked with the 48K BASIC's
 * ROM in): TZX's block 2Ah stops the tape. */
static void update_tape_mode(ZxMachine *m)
{
    m->tape.mode_48k = !(m->model->devices & ZX_DEVICE_PAGING) ||
                       (m->paging_locked && zx_machine_rom_at0(m) == m->model->tape_rom);
}

/* 1FFDh's configurations of RAM everywhere (bits 1-2): the banks at 0000h-C000h. */
static const uint8_t ALL_RAM[4][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 4, 5, 6, 3 },
                                       { 4, 7, 6, 3 } };

#define P1FFD_ALL_RAM  0x01u
#define P1FFD_ROM_HIGH 0x04u

/* The banks, ROM and screen ports 7FFDh and 1FFDh select, from frame T-state `t`. */
static void apply_paging(ZxMachine *m, uint32_t t)
{
    const ZxModel *model = m->model;
    uint8_t p = m->port_7ffd, p2 = m->port_1ffd;
    memcpy(m->bank_at + 1, model->banks, sizeof model->banks);
    m->rom_paged = 0;
    m->all_ram = false;
    m->screen_bank = model->screen_banks[0];
    if (model->devices & ZX_DEVICE_PAGING) {
        m->bank_at[3] = p & 7u;
        m->rom_paged = (uint8_t)(((p >> 4) & 1u) | ((p2 & P1FFD_ROM_HIGH) >> 1));
        m->screen_bank = model->screen_banks[(p >> 3) & 1u];
    }
    if (p2 & P1FFD_ALL_RAM) {
        m->all_ram = true;
        memcpy(m->bank_at, ALL_RAM[(p2 >> 1) & 3u], sizeof m->bank_at);
    }
    map_memory(m);
    zx_ula_set_screen(&m->ula, t, zx_machine_bank(m, m->screen_bank));
    update_tape_mode(m);
}

/* ---- Devices on ports -------------------------------------------------------- */

typedef uint8_t (*PortReadFn)(ZxMachine *m, uint16_t port, uint32_t t);
typedef void (*PortWriteFn)(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t);

/* A read of port FEh at `now` with a tape in: a loader's edge loop reads
 * it again and again, counting in B. */
static void detect_loader(ZxMachine *m, EmuTime now)
{
    uint8_t b = m->z.r.bc.b.h, step = (uint8_t)(b - m->loader.b);
    bool like = now - m->loader.read <= ZX_LOADER_GAP && (step == 1u || step == 0xFFu);
    m->loader.read = now;
    m->loader.b = b;
    m->loader.reads = like ? m->loader.reads + 1u : 0u;
    if (m->loader.reads < ZX_LOADER_READS) {
        return;
    }
    m->loader.frame = m->frames;
    if (!m->tape.playing && m->tape.cursor.block < m->tape.block_count) {
        zx_tape_play(&m->tape, now);
    }
}

/* Port FEh (any even port): keyboard, EAR in. */
static uint8_t ula_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    if (m->loader.on && zx_tape_loaded(&m->tape)) {
        detect_loader(m, m->frame_start + t);
    }
    tape_sound(m, m->frame_start + t);
    m->ula.ear_in_connected = m->tape.playing;
    if (m->tape.playing) {
        m->ula.ear_in = zx_tape_level(&m->tape, m->frame_start + t);
    }
    return zx_ula_read(&m->ula, (uint8_t)(port >> 8));
}

/* Border, EAR and MIC out; on the Inves ANDed with the RAM at the port's address. */
static void ula_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    if (m->model->devices & ZX_DEVICE_ULA_AND_RAM) {
        value &= zx_machine_ram_at(m, port);
    }
    if ((value ^ m->ula.out) & 0x18u) {
        tape_sound(m, m->frame_start + t);
        zx_beeper_set(&m->beeper, m->frame_start + t, value);
    }
    zx_ula_write(&m->ula, t, value);
}

static uint8_t kempston_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    CORE_UNUSED(port);
    CORE_UNUSED(t);
    return m->kempston_bits;
}

static void paging_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    CORE_UNUSED(port);
    if (!m->paging_locked) {
        m->port_7ffd = value;
        m->paging_locked = (value & 0x20u) != 0;
        apply_paging(m, t);
    }
}

#define P1FFD_MOTOR 0x08u

/* What 1FFDh drives besides the memory: the +3's disk motor. */
static void apply_1ffd_devices(ZxMachine *m, uint32_t t)
{
    if (m->model->devices & ZX_DEVICE_FDC765) {
        zx_upd_set_motor(&m->upd, (m->port_1ffd & P1FFD_MOTOR) != 0, m->frame_start + t);
    }
}

/* The +2A's 1FFDh, locked with 7FFDh. */
static void paging_1ffd_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    CORE_UNUSED(port);
    if (!m->paging_locked) {
        m->port_1ffd = value;
        apply_paging(m, t);
        apply_1ffd_devices(m, t);
    }
}

/* The AY's port A is wired to the sockets: what it drives and what they
 * drive, ANDed (open collector). */
static uint8_t ay_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    const ZxAy *ay = &m->ay[m->ay_chip];
    uint8_t value = zx_ay_read(ay);
    CORE_UNUSED(port);
    if (m->ay_chip == 0 && ay->selected == ZX_AY_PORT_A &&
        (m->model->devices & ZX_DEVICE_SERIAL)) {
        value &= zx_serial_pins_in(&m->serial, m->frame_start + t);
    }
    return value;
}

/* After a write to register `index` of AY `chip`: port A's pins may
 * change (the first's register, or its mixer's direction bit). */
static void ay_port_changed(ZxMachine *m, unsigned chip, unsigned index, EmuTime when)
{
    if (chip == 0 && (index == ZX_AY_PORT_A || index == ZX_AY_MIXER) &&
        (m->model->devices & ZX_DEVICE_SERIAL)) {
        zx_serial_pins_out(&m->serial, when, zx_ay_port_a(&m->ay[0]));
    }
}

#define TURBO_SOUND_CHIP 0xFEu   /* FFFDh's FEh and FFh choose a chip: bit 0 clear, the second */

static void ay_select(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    CORE_UNUSED(port);
    CORE_UNUSED(t);
    if ((m->model->devices & ZX_DEVICE_TURBO_SOUND) &&
        (value & TURBO_SOUND_CHIP) == TURBO_SOUND_CHIP) {
        m->ay_chip = (uint8_t)(~value & 1u);
    } else {
        zx_ay_select(&m->ay[m->ay_chip], value);
    }
}

static void ay_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    ZxAy *ay = &m->ay[m->ay_chip];
    CORE_UNUSED(port);
    zx_ay_write(ay, m->frame_start + t, value);
    ay_port_changed(m, m->ay_chip, ay->selected, m->frame_start + t);
}

static uint8_t upd_status_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    CORE_UNUSED(port);
    return zx_upd_read_status(&m->upd, m->frame_start + t);
}

static uint8_t upd_data_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    CORE_UNUSED(port);
    return zx_upd_read_data(&m->upd, m->frame_start + t);
}

static void upd_data_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    CORE_UNUSED(port);
    zx_upd_write_data(&m->upd, value, m->frame_start + t);
}

static uint8_t beta_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    return zx_beta_read(&m->beta, port, m->frame_start + t);
}

static void beta_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    zx_beta_write(&m->beta, port, value, m->frame_start + t);
}

/* The devices and the address lines each decodes (port & mask == value). */
#define DEVICE_KEMPSTON    0x1000000u   /* a Kempston interface (A0 high, A5 low), while there */
#define DEVICE_KEMPSTON_A5 0x2000000u   /* the Inves's: A5 low alone, while there */
#define DEVICE_DOS         0x4000000u   /* (with ZX_DEVICE_BETA) while TR-DOS is paged in */
#define DEVICE_7FFD_A15    0x8000000u   /* (with ZX_DEVICE_PAGING) 7FFDh by A15 and A1 alone:
                                         * not on the +2A */

static const struct PortDevice {
    uint16_t    mask, value;
    uint32_t    device;          /* ZX_DEVICE_*, DEVICE_* needed; 0: always */
    PortReadFn  read;            /* NULL: it does not drive the bus */
    PortWriteFn write;
} PORTS[] = {
    { 0x0020, 0x0000, DEVICE_KEMPSTON_A5, kempston_read, NULL },        /* A5 low, before FEh */
    { 0x0001, 0x0000, 0, ula_read, ula_write },                         /* FEh */
    { ZX_BETA_PORT_MASK, ZX_BETA_PORT_VALUE, ZX_DEVICE_BETA | DEVICE_DOS,
      beta_read, beta_write },                                          /* 1Fh-FFh */
    { 0x0021, 0x0001, DEVICE_KEMPSTON, kempston_read, NULL },           /* 1Fh */
    { 0x8002, 0x0000, ZX_DEVICE_PAGING | DEVICE_7FFD_A15, NULL, paging_write },   /* 7FFDh */
    { 0xC002, 0x4000, ZX_DEVICE_PAGING | ZX_DEVICE_PAGING_1FFD, NULL, paging_write },
    { 0xF002, 0x1000, ZX_DEVICE_PAGING_1FFD, NULL, paging_1ffd_write },  /* 1FFDh */
    { 0xF002, 0x2000, ZX_DEVICE_FDC765, upd_status_read, NULL },        /* 2FFDh */
    { 0xF002, 0x3000, ZX_DEVICE_FDC765, upd_data_read, upd_data_write },/* 3FFDh */
    { 0xC002, 0xC000, ZX_DEVICE_AY, ay_read, ay_select },               /* FFFDh */
    { 0xC002, 0x8000, ZX_DEVICE_AY, NULL, ay_write },                   /* BFFDh */
};

static bool device_present(const ZxMachine *m, uint32_t device)
{
    uint32_t devices = m->model->devices;
    uint32_t kempston = (devices & ZX_DEVICE_KEMPSTON_A5) ? DEVICE_KEMPSTON_A5 : DEVICE_KEMPSTON;
    uint32_t have = devices | (m->kempston ? kempston : 0u) | (m->beta.paged ? DEVICE_DOS : 0u) |
                    ((devices & ZX_DEVICE_PAGING_1FFD) ? 0u : DEVICE_7FFD_A15);
    return (device & have) == device;
}

/* The +2A's latched bus at frame T-state `t`: the ULA's last fetch or the
 * CPU's last transfer with a contended bank, whichever came later, bit 0
 * set; only at ports 0xxx xxxx xxxx xx01 while the paging is not locked. */
#define LATCHED_PORT_MASK  0xF003u
#define LATCHED_PORT_VALUE 0x0001u

static uint8_t latched_bus(const ZxMachine *m, uint16_t port, uint32_t t)
{
    int64_t fetched;
    uint8_t value;
    if ((port & LATCHED_PORT_MASK) != LATCHED_PORT_VALUE || m->paging_locked) {
        return 0xFF;
    }
    value = zx_ula_last_fetch(&m->ula, t, &fetched);
    if ((int64_t)m->frame_start + fetched <= (int64_t)m->bus.time) {
        value = m->bus.value;
    }
    return (uint8_t)(value | 1u);
}

/* A port's value at T-state `t` of the frame: the first device that
 * answers, else what the ULA puts on the bus (FFh on a model without a
 * floating bus). */
static uint8_t port_read(ZxMachine *m, uint16_t port, uint32_t t)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PORTS); i++) {
        const struct PortDevice *d = &PORTS[i];
        if (d->read != NULL && (port & d->mask) == d->value && device_present(m, d->device)) {
            return d->read(m, port, t);
        }
    }
    if (m->model->devices & ZX_DEVICE_LATCHED_BUS) {
        return latched_bus(m, port, t);
    }
    return (m->model->devices & ZX_DEVICE_FLOATING_BUS) ? zx_ula_floating(&m->ula, t) : 0xFFu;
}

/* Every device the address selects takes the byte. */
static void port_write(ZxMachine *m, uint16_t port, uint8_t value, uint32_t t)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PORTS); i++) {
        const struct PortDevice *d = &PORTS[i];
        if (d->write != NULL && (port & d->mask) == d->value && device_present(m, d->device)) {
            d->write(m, port, value, t);
        }
    }
}

/* A read takes the data bus in the cycle's last T-state (T4), after its
 * wait states: what the floating bus holds then. On the 128K, reading an
 * address of port 7FFDh also writes it with what was read. */
static uint8_t on_in(void *user, Z80 *z, uint16_t port)
{
    ZxMachine *m = (ZxMachine *)user;
    uint32_t end = io_late(m, port, io_early(m, port, z->t));
    uint8_t value = port_read(m, port, end - 1u);
    if (CORE_UNLIKELY(m->watch.ports)) {
        watch_port(m, port, ZX_WATCH_READ);
    }
    if (!(port & 1u) && m->tape.playing) {
        m->tape_sampled = m->frames;   /* a program listens: zx_machine_loading */
    }
    if ((m->model->devices & ZX_DEVICE_7FFD_READ_WRITES) && (port & 0x8002u) == 0) {
        paging_write(m, port, value, end - 1u);
    }
    z->t = end - 4u;                       /* the CPU adds the cycle's 4 */
    return value;
}

/* A write reaches the devices at the I/O cycle's second T-state; the
 * ULA's own ports (bit 0 clear) wait there while it fetches the screen,
 * and it takes the byte when it lets the cycle go on (ULA 128 Timing Test
 * on a real +2: an OUT to the border as a line's screen begins lands
 * after the wait). */
static void on_out(void *user, Z80 *z, uint16_t port, uint8_t value)
{
    ZxMachine *m = (ZxMachine *)user;
    uint32_t t = io_early(m, port, z->t);
    port_write(m, port, value, (port & 1u) || !io_contended(m) ? t : t + zx_ula_delay(&m->ula, t));
    z->t = io_late(m, port, t) - 4u;
    if (CORE_UNLIKELY(m->watch.ports)) {
        watch_port(m, port, ZX_WATCH_WRITE);
    }
}

/* The maskable interrupt taken: the data bus floats (FFh: RST 38h in IM 0,
 * the vector table's FFh in IM 2); a watch on its vector stops at the
 * handler. */
/* The Inves's interrupt writes FFh at I x 256 + R, R as the acknowledge leaves it: once,
 * while IFF1 is still set (IM 0's CALL reads the bus again after it is cleared). */
static void int_write(ZxMachine *m, Z80 *z)
{
    uint8_t r = (uint8_t)((z->r.r & 0x80u) | ((z->r.r + 1u) & 0x7Fu));
    uint16_t address = (uint16_t)((z->r.i << 8) | r);
    uint8_t *write = m->z.page[address >> Z80_PAGE_SHIFT].write;
    if (!z->r.iff1) {
        return;
    }
    if ((m->screen_now >> (address >> Z80_PAGE_SHIFT)) & 1u) {
        zx_ula_draw_to(&m->ula, z->t);
    }
    if (write != NULL) {
        write[address & Z80_PAGE_MASK] = 0xFF;
        m->ula.changes++;
    }
}

static uint8_t on_int_ack(void *user, Z80 *z)
{
    ZxMachine *m = (ZxMachine *)user;
    if (m->model->devices & ZX_DEVICE_INT_WRITE) {
        int_write(m, z);
    }
    if (m->watch.interrupts) {
        watch_vector(m, z->r.im == 2 ? ZX_VECTOR_IM2 + 0xFFu : 0x38u);
    }
    return 0xFF;
}

/* RST n: a software interrupt watched by its address. */
static void on_rst(void *user, Z80 *z, uint8_t address)
{
    CORE_UNUSED(z);
    watch_vector((ZxMachine *)user, address);
}

/* The ROM's loader at LD-START with a tape in the player. The tape starts
 * if it is stopped (LOAD starts it: a tape loads only when a program asks
 * for it, as a person presses PLAY when the loader waits, and it plays on
 * for loaders of the program's own). With fast load and a standard block
 * that can still be read whole, the block goes to memory as LD-BYTES
 * would put it (flag, data, checksum), the loader returns through its RET
 * with carry set if it loaded, and the tape goes on from the next block. */
static void tape_trap(ZxMachine *m)
{
    Z80Regs *r = &m->z.r;
    const uint8_t *bytes;
    size_t length, i = 1;
    uint8_t parity;
    bool load = (r->af2.b.l & Z80_FLAG_C) != 0, ok;
    zx_machine_play_tape(m);
    if (!m->tape_traps || !zx_tape_standard_block(&m->tape, &bytes, &length)) {
        return;
    }
    tape_sound(m, zx_machine_now(m));
    zx_tape_next_block(&m->tape, zx_machine_now(m));
    ok = length > 0 && bytes[0] == r->af2.b.h;     /* the flag byte the caller wants */
    parity = length > 0 ? bytes[0] : 0;
    while (ok && r->de.w > 0 && i < length) {
        uint8_t b = bytes[i++];
        parity ^= b;
        if (load) {
            zx_machine_poke(m, r->ix.w, b);
        } else {
            ok = zx_machine_peek(m, r->ix.w) == b;
        }
        r->ix.w++;
        r->de.w--;
    }
    if (ok && r->de.w == 0 && i < length) {
        parity ^= bytes[i];                         /* the checksum */
        ok = parity == 0;
    } else {
        ok = false;
    }
    r->hl.b.h = parity;
    r->af.b.h = parity;
    r->af.b.l = ok ? Z80_FLAG_C : 0;
    r->pc.w = m->model->tape_trap_return;
}

/* An address whose opcode fetch pages TR-DOS in (with the 48K BASIC's
 * ROM in, which on_mark checks): 3D00h-3DFFh on a model with the Beta. */
static bool dos_entry(const ZxMachine *m, uint16_t address)
{
    return (m->model->devices & ZX_DEVICE_BETA) && (address & 0xFF00u) == 0x3D00u;
}

/* Paging TR-DOS in comes first: a breakpoint there stops in its ROM. */
static Z80MarkResult on_mark(void *user, Z80 *z)
{
    ZxMachine *m = (ZxMachine *)user;
    if (dos_entry(m, z->r.pc.w) && !m->beta.paged && !m->all_ram &&
        m->model->rom_kinds[m->rom_paged] == ZX_ROM_BASIC48) {
        zx_machine_page_dos(m, true);
    }
    if (zx_machine_breakpoint(m, z->r.pc.w)) {
        return Z80_MARK_STOP;
    }
    if (z->r.pc.w == m->model->tape_trap && zx_machine_rom_at0(m) == m->model->tape_rom &&
        zx_tape_loaded(&m->tape)) {
        tape_trap(m);                     /* at the RET, or the loader goes on with the tape */
    }
    return Z80_MARK_RUN;
}

static EmuTime sched_now(void *user)
{
    return zx_machine_now((const ZxMachine *)user);
}

/* An event scheduled during a run, sooner than the run's end. */
static void sched_sooner(void *user, EmuTime when)
{
    ZxMachine *m = (ZxMachine *)user;
    if (when < m->frame_start + m->z.limit) {
        m->z.limit = when > m->frame_start ? (uint32_t)(when - m->frame_start) : 0u;
    }
}

/* ---- Typing ---------------------------------------------------------------------- */

#define TYPE_FRAMES 4u   /* held, then released */

static void type_release(ZxMachine *m)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        if (m->typing.keys[i] != ZX_KEY_COUNT) {
            zx_machine_set_key(m, m->typing.keys[i], false);
            m->typing.keys[i] = ZX_KEY_COUNT;
        }
    }
}

static void type_stop(ZxMachine *m)
{
    type_release(m);
    emu_sched_cancel(&m->sched, m->typing.event);
    core_free(m->typing.text);
    m->typing.text = NULL;
}

/* Presses the next character's keys, or releases them. */
static void type_step(void *user, EmuTime when)
{
    ZxMachine *m = (ZxMachine *)user;
    EmuTime later = when + TYPE_FRAMES * m->model->frame_tstates;
    const char *text = m->typing.text;
    if (m->typing.keys[0] != ZX_KEY_COUNT) {
        type_release(m);
        emu_sched_at(&m->sched, m->typing.event, later);
        return;
    }
    while (text[m->typing.next] != '\0' &&
           !zx_keys_of_char(text[m->typing.next], &m->typing.keys[0], &m->typing.keys[1])) {
        m->typing.next++;
    }
    if (text[m->typing.next] == '\0') {
        ZxTypedFn done = m->typing.done;
        m->typing.keys[0] = m->typing.keys[1] = ZX_KEY_COUNT;
        type_stop(m);
        if (done != NULL) {
            done(m->typing.user, m);
        }
        return;
    }
    m->typing.next++;
    zx_machine_set_key(m, m->typing.keys[0], true);
    if (m->typing.keys[1] != ZX_KEY_COUNT) {
        zx_machine_set_key(m, m->typing.keys[1], true);
    }
    emu_sched_at(&m->sched, m->typing.event, later);
}

void zx_machine_type(ZxMachine *m, const char *text, EmuTime start, ZxTypedFn done, void *user)
{
    type_stop(m);
    m->typing.text = core_str_dup(text);
    m->typing.next = 0;
    m->typing.done = done;
    m->typing.user = user;
    emu_sched_at(&m->sched, m->typing.event, CORE_MAX(start, zx_machine_now(m)));
}

bool zx_machine_typing(const ZxMachine *m)
{
    return m->typing.text != NULL;
}

/* ---- API ---------------------------------------------------------------- */

ZxMachine *zx_machine_create(const ZxModel *model)
{
    ZxMachine *m = CORE_NEW(ZxMachine);
    Z80Bus bus;
    unsigned i;
    CORE_ASSERT(model->rom_count <= ZX_MAX_ROMS && model->bank_count <= ZX_MAX_BANKS);
    m->model = model;
    m->rom = (uint8_t *)core_alloc_zero(model->rom_count * ZX_PAGE_SIZE);
    m->ram = (uint8_t *)core_alloc_zero(
        (model->bank_count + ((model->devices & ZX_DEVICE_RAM_UNDER_ROM) ? 1u : 0u)) *
        ZX_PAGE_SIZE);
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = on_access;
    bus.in = on_in;
    bus.out = on_out;
    bus.mark = on_mark;
    bus.i_written = on_i_written;
    bus.int_ack = on_int_ack;
    z80_init(&m->z, &bus);
    zx_ula_init(&m->ula, model, zx_machine_bank(m, model->screen_banks[0]));
    apply_paging(m, 0);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, model->cpu_hz);
    zx_beeper_init(&m->beeper, &m->sound);
    m->beeper.ear_xor_mic = (model->devices & ZX_DEVICE_ULA_AND_RAM) != 0;
    for (i = 0; i < zx_machine_ay_count(m); i++) {
        zx_ay_init(&m->ay[i], &m->sound, model->ay_hz, model->cpu_hz, zx_machine_ay_count(m));
    }
    zx_serial_init(&m->serial, model->cpu_hz);
    if (model->devices & ZX_DEVICE_BETA) {
        zx_beta_init(&m->beta, model->cpu_hz);
        restore_marks(m);
    }
    if (model->devices & ZX_DEVICE_FDC765) {
        zx_upd_init(&m->upd, model->cpu_hz);
    }
    m->typing.event = emu_sched_add(&m->sched, "typing", type_step, m);
    m->typing.keys[0] = m->typing.keys[1] = ZX_KEY_COUNT;
    m->tape_traps = true;
    m->loader.on = true;
    zx_machine_power_on(m);
    return m;
}

void zx_machine_destroy(ZxMachine *m)
{
    if (m == NULL) {
        return;
    }
    type_stop(m);
    zx_tape_close(&m->tape);
    zx_serial_fini(&m->serial);
    zx_beta_fini(&m->beta);
    zx_upd_fini(&m->upd);
    core_free(m->watch.list);
    emu_sound_fini(&m->sound);
    zx_ula_fini(&m->ula);
    core_free(m->rom);
    core_free(m->ram);
    core_free(m);
}

CoreStatus zx_machine_load_rom(ZxMachine *m, unsigned index, const uint8_t *data, size_t size,
                               CoreError *error)
{
    size_t count = size / ZX_PAGE_SIZE;
    if (size == 0 || size % ZX_PAGE_SIZE != 0 || index + count > m->model->rom_count) {
        return core_error_set(error, CORE_STATUS_INVALID_ARGUMENT,
                              "%zu bytes are not ROMs %u up to %u of the %s (16 KB each)", size,
                              index, m->model->rom_count - 1u, m->model->name);
    }
    memcpy(m->rom + index * ZX_PAGE_SIZE, data, size);
    return CORE_STATUS_OK;
}

CoreStatus zx_machine_load_roms(ZxMachine *m, const ZxRomSet *set, ZxRomReader read, void *user,
                                CoreError *error)
{
    CoreStatus status = CORE_STATUS_OK;
    unsigned index = 0, i;
    for (i = 0; status == CORE_STATUS_OK && i < ZX_MAX_ROMS && set->files[i] != NULL; i++) {
        char *data = NULL;
        size_t size = 0;
        status = read(user, set->files[i], &data, &size, error);
        if (status == CORE_STATUS_OK) {
            status = zx_machine_load_rom(m, index, (const uint8_t *)data, size, error);
            index += (unsigned)(size / ZX_PAGE_SIZE);
        }
        if (status != CORE_STATUS_OK && error != NULL) {
            CoreError why = *error;
            core_error_set(error, why.code, "%s: %s", set->files[i], why.message);
        }
        core_free(data);
    }
    if (status == CORE_STATUS_OK && index != m->model->rom_count) {
        status = core_error_set(error, CORE_STATUS_INVALID_ARGUMENT,
                                "the %s's %s ROMs are %u of its %u", m->model->name,
                                zx_roms_name(set->roms), index, m->model->rom_count);
    }
    m->rom_set = status == CORE_STATUS_OK ? set : NULL;
    return status;
}

void zx_machine_power_on(ZxMachine *m)
{
    if (m->model->devices & ZX_DEVICE_RAM_UNDER_ROM) {   /* the Inves: FFh, 00h, ... */
        size_t i, n = ((size_t)m->model->bank_count + 1u) * ZX_PAGE_SIZE;
        for (i = 0; i < n; i++) {
            m->ram[i] = (i & 1u) ? 0x00u : 0xFFu;
        }
    } else {
        memset(m->ram, 0, m->model->bank_count * ZX_PAGE_SIZE);
    }
    zx_machine_reset(m);
}

void zx_machine_reset(ZxMachine *m)
{
    unsigned i;
    z80_reset(&m->z);
    zx_ula_reset(&m->ula);
    if (m->model->devices & ZX_DEVICE_BETA) {
        m->beta.paged = false;
        zx_beta_reset(&m->beta, zx_machine_now(m));
    }
    if (m->model->devices & ZX_DEVICE_FDC765) {
        zx_upd_reset(&m->upd, zx_machine_now(m));
    }
    zx_machine_set_paging(m, 0, 0);
    m->bus.value = 0xFF;
    m->bus.time = zx_machine_now(m);
    for (i = 0; i < zx_machine_ay_count(m); i++) {
        zx_ay_reset(&m->ay[i], zx_machine_now(m));
    }
    m->ay_chip = 0;
    if (m->model->devices & ZX_DEVICE_SERIAL) {
        zx_serial_pins_out(&m->serial, zx_machine_now(m), zx_ay_port_a(&m->ay[0]));
    }
    zx_beeper_set(&m->beeper, zx_machine_now(m), m->ula.out);
}

void zx_machine_set_paging(ZxMachine *m, uint8_t port_7ffd, uint8_t port_1ffd)
{
    if (m->model->devices & ZX_DEVICE_PAGING) {
        m->port_7ffd = port_7ffd;
        m->paging_locked = (port_7ffd & 0x20u) != 0;
    }
    if (m->model->devices & ZX_DEVICE_PAGING_1FFD) {
        m->port_1ffd = port_1ffd;
    }
    apply_paging(m, m->z.t);
    apply_1ffd_devices(m, m->z.t);
}

void zx_machine_page_dos(ZxMachine *m, bool in)
{
    if ((m->model->devices & ZX_DEVICE_BETA) && m->beta.paged != in) {
        m->beta.paged = in;
        map_memory(m);
    }
}

void zx_machine_boot_dos(ZxMachine *m)
{
    zx_machine_reset(m);
    zx_machine_set_paging(m, 0x10, 0);
    zx_machine_page_dos(m, true);
}

void zx_machine_insert_disk(ZxMachine *m, unsigned drive, ZxDisk *disk)
{
    if (m->model->devices & ZX_DEVICE_FDC765) {
        zx_upd_sync(&m->upd, zx_machine_now(m));
        zx_upd_insert(&m->upd, drive, disk);
    } else {
        zx_wd_sync(&m->beta.fdc, zx_machine_now(m));
        zx_wd_insert(&m->beta.fdc, drive, disk);
    }
}

void zx_machine_eject_disk(ZxMachine *m, unsigned drive)
{
    if (m->model->devices & ZX_DEVICE_FDC765) {
        zx_upd_sync(&m->upd, zx_machine_now(m));
        zx_upd_eject(&m->upd, drive);
    } else {
        zx_wd_sync(&m->beta.fdc, zx_machine_now(m));
        zx_wd_eject(&m->beta.fdc, drive);
    }
}

void zx_machine_set_late_timings(ZxMachine *m, bool late)
{
    zx_ula_set_late(&m->ula, late);
}

void zx_machine_set_snow(ZxMachine *m, bool on)
{
    m->snow_off = !on;
    map_memory(m);
}

/* Ends the frame when the CPU has passed its last T-state. */
static void end_frame_if_due(ZxMachine *m)
{
    uint32_t length = m->model->frame_tstates;
    if (m->z.t < length) {
        return;
    }
    zx_ula_end_frame(&m->ula);
    if (m->serial.attached) {
        zx_serial_flush(&m->serial, m->frame_start + length);
    }
    m->z.t -= length;
    m->frame_start += length;
    m->frames++;
    if (m->loader.on && m->tape.playing && m->frames - m->loader.frame >= ZX_LOADER_IDLE_FRAMES) {
        zx_machine_stop_tape(m);                    /* no loader reads it */
    }
}

/* The 48K's late timings: some Z80s sample /INT again in the second half
 * of an opcode fetch's T4 when the instruction ends there (HALT's fetches
 * too), so an instruction ending with its M1 on the frame's last T-state
 * takes the interrupt at once, a T-state before the others would; /INT
 * itself is not moved (MartianGirl, 2025; SpecIde; Butler's Timing Tests
 * 48K pass on such machines). */
static bool int_after_m1(const ZxMachine *m)
{
    return m->ula.late && m->model->late == ZX_LATE_INT_AFTER_M1;
}

ZxStop zx_machine_run(ZxMachine *m, EmuTime until)
{
    const ZxModel *model = m->model;
    uint32_t last = model->frame_tstates - 1u;
    ZxStop stop = ZX_STOP_TIME;
    m->watch.hit = false;
    on_i_written(m, &m->z);           /* I set from outside (a debugger, a snapshot) */
    while (zx_machine_now(m) < until) {
        EmuTime end;
        uint32_t limit;
        Z80Stop why;
        emu_sched_run_due(&m->sched, zx_machine_now(m));
        end = CORE_MIN(until, m->frame_start + model->frame_tstates);
        end = CORE_MIN(end, emu_sched_next(&m->sched));     /* later than now */
        limit = (uint32_t)(end - m->frame_start);
        if (m->z.t < model->int_tstates) {
            z80_set_int(&m->z, true);
            limit = CORE_MIN(limit, model->int_tstates);
        } else if (int_after_m1(m) && m->z.t == last && m->z.m1_end == last) {
            z80_set_int(&m->z, true);                       /* seen a T-state early */
        } else {
            z80_set_int(&m->z, false);
            if (int_after_m1(m) && m->z.t < last) {
                limit = CORE_MIN(limit, last);              /* to look there */
            }
        }
        why = z80_run(&m->z, limit);
        if (why != Z80_STOP_LIMIT) {
            stop = why == Z80_STOP_MARK ? ZX_STOP_BREAK
                   : m->watch.hit       ? ZX_STOP_WATCH : ZX_STOP_REQUEST;
            break;
        }
        end_frame_if_due(m);
    }
    tape_sound(m, zx_machine_now(m));
    emu_sound_flush(&m->sound);
    return stop;
}

ZxStop zx_machine_run_frame(ZxMachine *m)
{
    return zx_machine_run(m, m->frame_start + m->model->frame_tstates);
}

void zx_machine_request_stop(ZxMachine *m)
{
    z80_request_stop(&m->z);
}

void zx_machine_set_key(ZxMachine *m, ZxKey key, bool pressed)
{
    uint8_t bit = (uint8_t)(1u << zx_key_bit(key));
    if (pressed) {
        m->ula.keys[zx_key_row(key)] |= bit;
    } else {
        m->ula.keys[zx_key_row(key)] &= (uint8_t)~bit;
    }
}

void zx_machine_release_keys(ZxMachine *m)
{
    memset(m->ula.keys, 0, sizeof m->ula.keys);
}

/* ---- Breakpoints and the tape trap: the CPU's marks ------------------------ */

static bool trap_at(const ZxMachine *m, uint16_t address)
{
    return address == m->model->tape_trap && zx_tape_loaded(&m->tape);
}

static void update_mark(ZxMachine *m, uint16_t address)
{
    z80_set_mark(&m->z, address, zx_machine_breakpoint(m, address) || trap_at(m, address) ||
                                     dos_entry(m, address));
}

static void update_trap_mark(ZxMachine *m)
{
    update_mark(m, m->model->tape_trap);
}

/* The marks that are not breakpoints: the tape's trap, TR-DOS's entry. */
static void restore_marks(ZxMachine *m)
{
    unsigned address;
    update_trap_mark(m);
    for (address = 0x3D00u; address <= 0x3DFFu; address++) {
        update_mark(m, (uint16_t)address);
    }
}

void zx_machine_set_breakpoint(ZxMachine *m, uint16_t address, bool on)
{
    uint8_t bit = (uint8_t)(1u << (address & 7u));
    if (on) {
        m->breaks[address >> 3] |= bit;
    } else {
        m->breaks[address >> 3] &= (uint8_t)~bit;
    }
    update_mark(m, address);
}

void zx_machine_clear_breakpoints(ZxMachine *m)
{
    memset(m->breaks, 0, sizeof m->breaks);
    z80_clear_marks(&m->z);
    restore_marks(m);
}

bool zx_machine_breakpoint(const ZxMachine *m, uint16_t address)
{
    return (m->breaks[address >> 3] >> (address & 7u)) & 1u;
}

/* ---- Watches ------------------------------------------------------------------ */

void zx_machine_set_watches(ZxMachine *m, const ZxWatch *watches, unsigned count)
{
    unsigned i;
    Z80Bus bus = m->z.bus;
    core_free(m->watch.list);
    m->watch.list = count ? (ZxWatch *)core_alloc(count * sizeof *watches) : NULL;
    if (count) {
        memcpy(m->watch.list, watches, count * sizeof *watches);
    }
    m->watch.count = count;
    m->watch.ports = m->watch.interrupts = false;
    for (i = 0; i < count; i++) {
        m->watch.ports = m->watch.ports || watches[i].kind == ZX_WATCH_PORT;
        m->watch.interrupts = m->watch.interrupts || watches[i].kind == ZX_WATCH_INTERRUPT;
    }
    bus.rst = m->watch.interrupts ? on_rst : NULL;    /* nothing per RST without them */
    m->z.bus = bus;
    map_memory(m);
}

bool zx_machine_watch_hit(const ZxMachine *m, unsigned *index)
{
    *index = m->watch.index;
    return m->watch.hit;
}

/* ---- Serial ------------------------------------------------------------------ */

void zx_machine_set_ay_reg(ZxMachine *m, unsigned chip, unsigned index, uint8_t value)
{
    if (chip < zx_machine_ay_count(m)) {
        zx_ay_set_reg(&m->ay[chip], zx_machine_now(m), index, value);
        ay_port_changed(m, chip, index, zx_machine_now(m));
    }
}

void zx_machine_set_ay_stereo(ZxMachine *m, ZxAyStereo stereo)
{
    unsigned i;
    for (i = 0; i < zx_machine_ay_count(m); i++) {
        zx_ay_set_stereo(&m->ay[i], zx_machine_now(m), stereo);
    }
}

void zx_machine_attach_serial(ZxMachine *m, bool attached, uint32_t baud,
                              ZxSerialByteFn received, void *user)
{
    if (m->model->devices & ZX_DEVICE_SERIAL) {
        zx_serial_attach(&m->serial, attached, baud, received, user);
        zx_serial_pins_out(&m->serial, zx_machine_now(m), zx_ay_port_a(&m->ay[0]));
    }
}

/* ---- Tape -------------------------------------------------------------------- */

CoreStatus zx_machine_insert_tape(ZxMachine *m, const uint8_t *data, size_t size,
                                  CoreError *error)
{
    CoreStatus status;
    zx_tape_close(&m->tape);
    status = zx_tape_open(&m->tape, data, size, m->model->cpu_hz, error);
    update_tape_mode(m);
    update_trap_mark(m);
    return status;
}

void zx_machine_eject_tape(ZxMachine *m)
{
    zx_tape_close(&m->tape);
    tape_sound(m, zx_machine_now(m));
    update_trap_mark(m);
}

void zx_machine_play_tape(ZxMachine *m)
{
    m->loader.frame = m->frames;                     /* time for a loader to come */
    zx_tape_play(&m->tape, zx_machine_now(m));
}

void zx_machine_set_detect_loaders(ZxMachine *m, bool on)
{
    m->loader.on = on;
    m->loader.reads = 0;
    m->loader.frame = m->frames;
}

void zx_machine_stop_tape(ZxMachine *m)
{
    tape_sound(m, zx_machine_now(m));
    zx_tape_stop(&m->tape, zx_machine_now(m));
    tape_sound(m, zx_machine_now(m));
}

bool zx_machine_loading(const ZxMachine *m)
{
    return m->tape.playing && m->frames - m->tape_sampled <= 1u;
}

void zx_machine_set_tape_traps(ZxMachine *m, bool on)
{
    m->tape_traps = on;
    update_trap_mark(m);
}

uint8_t zx_machine_peek(const ZxMachine *m, uint16_t address)
{
    const Z80Page *page = &m->z.page[address >> Z80_PAGE_SHIFT];
    return page->read[address & Z80_PAGE_MASK];
}

void zx_machine_poke(ZxMachine *m, uint16_t address, uint8_t value)
{
    const Z80Page *page = &m->z.page[address >> Z80_PAGE_SHIFT];
    if (page->write != NULL) {
        page->write[address & Z80_PAGE_MASK] = value;
        m->ula.changes++;
    }
}

uint8_t zx_machine_peek_port(ZxMachine *m, uint16_t port)
{
    return port_read(m, port, m->z.t);
}

void zx_machine_out(ZxMachine *m, uint16_t port, uint8_t value)
{
    port_write(m, port, value, m->z.t);
}
