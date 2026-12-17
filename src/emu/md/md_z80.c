/*
 * emu/md/md_z80.c - The Z80 and its bus (see md_z80.h).
 */
#include "emu/md/md_machine.h"

#include <string.h>

#define RAM_HALF      0x2000u
#define YM_FIRST      0x4000u
#define BANK_FIRST    0x6000u
#define BANK_END      0x6100u
#define VDP_FIRST     0x7F00u
#define VDP_END       0x7F20u
#define WINDOW_FIRST  0x8000u
#define WINDOW_WAIT   3u          /* T-states more an access to the 68000's space ... */
#define WINDOW_STALL  (11u * MD_CPU_UNIT)   /* ... and what the 68000 loses */
#define REBASE_AT     0x10000000u

/* ---- Its space (both CPUs') ------------------------------------------------------------ */

void md_z80_ram_write(MdMachine *m, uint16_t address, uint8_t value)
{
    m->zram[address & (RAM_HALF - 1u)] = value;
    m->zram[(address & (RAM_HALF - 1u)) | RAM_HALF] = value;
}

/* A byte of the 68000's space, as the 68000 sees it (its pages, or its handlers). */
static uint8_t window_read(MdMachine *m, uint32_t address)
{
    const uint8_t *page = m->cpu.read[address >> M68K_PAGE_SHIFT];
    if ((address & 0xFF0000u) == 0xA00000u) {
        return 0xFF;                                  /* the Z80's own: it locks up */
    }
    if (page != NULL) {
        return page[address & M68K_PAGE_MASK];
    }
    return (uint8_t)m->read[address >> 16](m, address, M68K_ACCESS_BYTE | M68K_FC_USER_DATA);
}

static void window_write(MdMachine *m, uint32_t address, uint8_t value)
{
    uint8_t *page = m->cpu.write[address >> M68K_PAGE_SHIFT];
    if ((address & 0xFF0000u) == 0xA00000u) {
        return;
    }
    if (page != NULL) {
        page[address & M68K_PAGE_MASK] = value;
    } else {
        m->write[address >> 16](m, address, value, M68K_ACCESS_BYTE | M68K_FC_USER_DATA);
    }
}

static uint32_t window_address(const MdMachine *m, uint16_t address)
{
    return (uint32_t)m->z80_bank << 15 | (address & 0x7FFFu);
}

/* The VDP's wait given to whichever CPU made the access. */
static void vdp_waited(MdMachine *m, EmuTime wait, bool z80)
{
    if (z80) {
        m->z80.t += (uint32_t)((wait + MD_Z80_UNIT - 1u) / MD_Z80_UNIT);
    } else {
        m->cpu.t += (uint32_t)wait;
    }
}

/* A byte of the space at `now` (from the 68000: no window). */
static uint8_t space_read(MdMachine *m, uint16_t address, EmuTime now, bool z80)
{
    if (address < YM_FIRST) {
        return m->zram[address];
    }
    if (address < BANK_FIRST) {                       /* the YM2612: its status */
        return m->z80_reset ? 0x00 : ym2612_read(&m->fm, now);
    }
    if (address >= VDP_FIRST && address < VDP_END) {
        EmuTime wait;
        uint8_t byte = (uint8_t)md_vdp_read(m, 0xC00000u | address, M68K_ACCESS_BYTE, now,
                                            &wait);
        vdp_waited(m, wait, z80);
        return byte;
    }
    if (address >= WINDOW_FIRST && z80) {
        return window_read(m, window_address(m, address));
    }
    return 0xFF;
}

static void space_write(MdMachine *m, uint16_t address, uint8_t value, EmuTime now, bool z80)
{
    if (address < YM_FIRST) {
        md_z80_ram_write(m, address, value);
    } else if (address < BANK_FIRST) {
        if (!m->z80_reset) {                          /* held in reset with the Z80 */
            ym2612_write(&m->fm, now, address & 3u, value);
        }
    } else if (address >= BANK_FIRST && address < BANK_END) {
        m->z80_bank = (uint16_t)((m->z80_bank >> 1) | (value & 1u) << 8);
    } else if (address >= VDP_FIRST && address < VDP_END) {
        EmuTime wait;
        md_vdp_write(m, 0xC00000u | address, value, M68K_ACCESS_BYTE, now, &wait);
        vdp_waited(m, wait, z80);
    } else if (address >= WINDOW_FIRST && z80) {
        window_write(m, window_address(m, address), value);
    }
}

/* ---- The CPU ------------------------------------------------------------------------- */

/* An access through its window: the 68000's bus taken, after a DMA holding it. */
static void take_bus(MdMachine *m, Z80 *z)
{
    EmuTime now = md_z80_now(m);
    if (now < m->bus_free_at) {
        z->t += (uint32_t)((m->bus_free_at - now + MD_Z80_UNIT - 1u) / MD_Z80_UNIT);
    }
    z->t += WINDOW_WAIT;
    m->cpu.t += WINDOW_STALL;
}

/* Its RAM's page: a write made in both halves (the CPU writes its own byte after). The
 * others: a read's byte put where the CPU reads it; a write to the device. */
static void on_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    MdMachine *m = (MdMachine *)user;
    EmuTime now;
    if (kind == Z80_ACCESS_INTERNAL) {
        return;
    }
    if (CORE_UNLIKELY(m->z80_watch.count != 0) && kind != Z80_ACCESS_FETCH) {
        emu_watches_memory(&m->z80_watch, address,
                           kind == Z80_ACCESS_WRITE ? EMU_WATCH_WRITE : EMU_WATCH_READ, false);
    }
    if (address < YM_FIRST) {
        if (kind == Z80_ACCESS_WRITE) {
            m->zram[address ^ RAM_HALF] = value;
        }
        return;
    }
    if (address >= WINDOW_FIRST) {
        take_bus(m, z);
    }
    now = md_z80_now(m);
    if (kind == Z80_ACCESS_WRITE) {
        space_write(m, address, value, now, true);
    } else {
        m->zscratch[address & Z80_PAGE_MASK] = space_read(m, address, now, true);
    }
}

static void on_int_end(void *user, EmuTime when);

/* Nothing drives the bus: FFh (RST 38h in IM 0). */
static uint8_t on_int_ack(void *user, Z80 *z)
{
    MdMachine *m = (MdMachine *)user;
    if (CORE_UNLIKELY(m->z80_watch.interrupts)) {
        emu_watches_vector(&m->z80_watch, z80_watches_int_vector(z));
    }
    return 0xFF;
}

/* RST n: a software interrupt watched by its address. */
static void on_rst(void *user, Z80 *z, uint8_t address)
{
    CORE_UNUSED(z);
    emu_watches_vector(&((MdMachine *)user)->z80_watch, address);
}

void md_z80_init(MdMachine *m)
{
    Z80Bus bus;
    unsigned page;
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = on_access;
    bus.int_ack = on_int_ack;
    z80_init(&m->z80, &bus);
    z80_watches_init(&m->z80_watch, &m->z80);
    z80_map(&m->z80, 0, m->zram, m->zram, true);
    for (page = 1; page < Z80_PAGE_COUNT; page++) {
        z80_map(&m->z80, page, m->zscratch, m->zscratch, true);
    }
    m->z80_int_event = emu_sched_add(&m->sched, "z80 int", on_int_end, m);
}

void md_z80_reset(MdMachine *m)
{
    m->z80_base = md_machine_now(m);
    m->z80.t = 0;
    m->z80.m1_end = 0;
    z80_reset(&m->z80);
    z80_set_int(&m->z80, false);
    emu_sched_cancel(&m->sched, m->z80_int_event);
    ym2612_reset(&m->fm, m->z80_base);
    m->z80_busreq = false;
    m->z80_reset = true;
    m->z80_bank = 0;
    m->z80_busack_at = m->z80_base;
    m->bus_free_at = 0;
}

/* A debugger's stop: at a mark, or after the step's instruction (made now). */
static CORE_NOINLINE void debug_stop(MdMachine *m)
{
    if (m->z80_step) {
        m->z80_step = false;
        z80_run(&m->z80, m->z80.t + 1u);
    }
    m->z80_stopped = true;
    m68k_request_stop(&m->cpu);
}

void md_z80_catch_up(MdMachine *m, EmuTime now)
{
    Z80 *z = &m->z80;
    uint32_t target;
    if (now <= md_z80_now(m)) {
        return;
    }
    if (CORE_UNLIKELY(m->z80_stopped)) {   /* stays where it stopped till the next run */
        return;
    }
    target = (uint32_t)((now - m->z80_base + MD_Z80_UNIT - 1u) / MD_Z80_UNIT);
    if (md_z80_running(m)) {
        Z80Stop stop = CORE_UNLIKELY(m->z80_step) ? Z80_STOP_MARK : z80_run(z, target);
        if (stop == Z80_STOP_MARK) {
            debug_stop(m);
        } else if (CORE_UNLIKELY(stop == Z80_STOP_REQUEST)) {   /* a watch met */
            m->z80_stopped = true;
            m68k_request_stop(&m->cpu);
        }
    } else {
        z->t = target;
    }
    if (z->t >= REBASE_AT) {                          /* so its time never wraps */
        m->z80_base += (EmuTime)z->t * MD_Z80_UNIT;
        z->m1_end = z->m1_end >= z->t ? z->m1_end - z->t : 0;
        z->t = 0;
    }
}

static void on_int_end(void *user, EmuTime when)
{
    MdMachine *m = (MdMachine *)user;
    md_z80_catch_up(m, when);
    z80_set_int(&m->z80, false);
}

void md_z80_vint(MdMachine *m, EmuTime now)
{
    md_z80_catch_up(m, now);
    z80_set_int(&m->z80, true);
    emu_sched_at(&m->sched, m->z80_int_event, now + MD_LINE);
}

/* ---- A debugger's -------------------------------------------------------------------------- */

void md_z80_set_breakpoint(MdMachine *m, uint16_t address, bool on)
{
    z80_set_mark(&m->z80, address, on);
}

void md_z80_set_watches(MdMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->z80_watch, watches, count);
    m->z80.bus.rst = m->z80_watch.interrupts ? on_rst : NULL;   /* nothing without */
}

bool md_z80_watch_hit(const MdMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->z80_watch, index);
}

void md_z80_step(MdMachine *m)
{
    m->z80_step = true;
}

uint8_t md_z80_peek(const MdMachine *m, uint16_t address)
{
    uint32_t far = window_address(m, address);
    if (address < YM_FIRST) {
        return m->zram[address];
    }
    if (address >= BANK_FIRST && address < BANK_END) {
        return 0xFF;
    }
    return address >= WINDOW_FIRST && (far & 0xFF0000u) != 0xA00000u ? md_machine_peek(m, far)
                                                                       : 0xFF;
}

void md_z80_poke(MdMachine *m, uint16_t address, uint8_t value)
{
    uint32_t far = window_address(m, address);
    if (address < YM_FIRST) {
        md_z80_ram_write(m, address, value);
    } else if (address >= WINDOW_FIRST && (far & 0xFF0000u) != 0xA00000u) {
        md_machine_poke(m, far, value);
    }
}

/* ---- The 68000's side ------------------------------------------------------------------- */

static bool granted(const MdMachine *m, EmuTime now)
{
    return m->z80_busreq && !m->z80_reset && now >= m->z80_busack_at;
}

uint16_t md_z80_bus_read(MdMachine *m, uint32_t address, unsigned flags)
{
    EmuTime now = md_machine_now(m);
    md_z80_catch_up(m, now);
    if (!m->z80_busreq) {
        return md_open_bus(m, address, flags);
    }
    return md_byte_read(space_read(m, (uint16_t)address, now, false), flags);
}

/* Its bus is 8 bits wide: a word writes its high byte. */
void md_z80_bus_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    EmuTime now = md_machine_now(m);
    md_z80_catch_up(m, now);
    if (m->z80_busreq) {
        space_write(m, (uint16_t)address, (uint8_t)(flags & M68K_ACCESS_BYTE ? value : value >> 8),
                    now, false);
    }
}

/* Started: the 68000's run ends after this instruction, to go on in step. */
static void step_if_running(MdMachine *m)
{
    if (md_z80_running(m)) {
        m->cpu.limit = m->cpu.t;
    }
}

uint16_t md_z80_busreq_read(MdMachine *m, uint32_t address, unsigned flags)
{
    EmuTime now = md_machine_now(m);
    uint16_t bus = md_open_bus(m, address & ~1u, 0);
    uint16_t word;
    md_z80_catch_up(m, now);
    word = (uint16_t)((bus & 0xFEFFu) | (granted(m, now) ? 0u : 0x0100u));
    if (flags & M68K_ACCESS_BYTE) {
        return (uint16_t)(address & 1u ? word & 0xFFu : word >> 8);
    }
    return word;
}

/* Asked: the Z80 gives it once its instruction ends. */
void md_z80_busreq_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    int byte = md_even_byte(address, value, flags);
    EmuTime now = md_machine_now(m);
    bool asked;
    if (byte < 0) {
        return;
    }
    md_z80_catch_up(m, now);
    asked = (byte & 1) != 0;
    if (asked && !m->z80_busreq) {
        m->z80_busack_at = md_z80_now(m);
    }
    m->z80_busreq = asked;
    step_if_running(m);
}

void md_z80_reset_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    int byte = md_even_byte(address, value, flags);
    EmuTime now = md_machine_now(m);
    bool held;
    if (byte < 0) {
        return;
    }
    md_z80_catch_up(m, now);
    held = (byte & 1) == 0;
    if (held && !m->z80_reset) {
        z80_reset(&m->z80);
        ym2612_reset(&m->fm, now);
    }
    if (!held && m->z80_reset && m->z80_busreq) {
        m->z80_busack_at = md_z80_now(m);
    }
    m->z80_reset = held;
    step_if_running(m);
}
