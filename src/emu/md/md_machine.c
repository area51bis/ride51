/*
 * emu/md/md_machine.c - The machine (see md_machine.h).
 */
#include "emu/md/md_machine.h"

#include "core/alloc.h"
#include "emu/m68k/m68k_watch.h"

#include <string.h>

#define NEVER         EMU_TIME_NEVER
#define SLICE_CYCLES  0x4000000u   /* the CPU's time is rebased this often ... */
#define REBASE_KEEP   0x10000u     /* ... keeping this much behind */
#define PAGE_SHIFT    M68K_PAGE_SHIFT
#define PAGE_SIZE     M68K_PAGE_SIZE
#define CART_PAGES    (MD_CART_SPACE >> PAGE_SHIFT)
#define WRAM_FIRST    (0xE00000u >> PAGE_SHIFT)
#define WRAM_PAGES    (MD_WRAM_SIZE >> PAGE_SHIFT)

/* The I/O registers (A10001h + 2 x the index). */
#define IO_VERSION     0u
#define IO_DATA        1u          /* + the port */
#define IO_CONTROL     4u          /* + the port */
#define IO_SERIAL      7u          /* + 3 x the port: TxData, RxData, S-Ctrl */
#define VERSION_OVERSEAS  0x80u
#define VERSION_PAL       0x40u
#define VERSION_NO_EXPANSION 0x20u
#define VERSION_TMSS      0x01u
#define PORT_TH        0x40u       /* a port's TH pin */


/* /TIME's registers (A130xxh's low byte). */
#define TIME_SRAM      0xF1u
#define TIME_BANKS     0xF1u       /* the banks of windows 1-7 at F3h-FFh */
#define SRAM_ON        0x01u
#define SRAM_PROTECTED 0x02u

/* The Genesis's TMSS (Sega, 1990), as MAME's "tmss.md". */
const char md_tmss_roms[] = "3f50b76b0529db7f79c396b5e808cc0786ffc311";

/* ---- Time --------------------------------------------------------------------------- */

static EmuTime frame_length(const MdMachine *m)
{
    return (EmuTime)m->model->lines * MD_LINE;
}

/* ---- The bus's pieces ------------------------------------------------------------------ */

static uint16_t read_open(MdMachine *m, uint32_t address, unsigned flags)
{
    return md_open_bus(m, address, flags);
}

static void write_none(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    CORE_UNUSED(m);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    CORE_UNUSED(flags);
}

/* ---- The cartridge ----------------------------------------------------------------------- */

static bool sram_mapped(const MdMachine *m)
{
    return m->cart.sram_bus != MD_SRAM_NONE
        && (m->cart.sram_always || (m->sram_control & SRAM_ON));
}

static void map_cart(MdMachine *m);

/* Whether SDA is read at `address` (a serial EEPROM's board). */
static bool eeprom_reads(const MdMachine *m, uint32_t address)
{
    const MdEepromWiring *w = md_cart_eeprom_wiring(m->cart.eeprom);
    return m->cart.eeprom != MD_EEPROM_NONE && address >= w->read_first
        && address <= w->read_last && !(w->split && m->eeprom_rom);
}

/* The J-Cart's word (its TH and pins 0-5 of port 3 in the low byte, port 4's 0-5 in the
 * high), 0 elsewhere. */
static unsigned jcart_word(const MdMachine *m, uint32_t address)
{
    EmuTime now = md_machine_now(m);
    if (!m->cart.jcart || address < MD_JCART_FIRST) {
        return 0;
    }
    return (unsigned)(md_pad_pins(m, 2, m->jcart_th, now) & (m->jcart_th ? 0x7Fu : 0x3Fu))
         | (unsigned)(md_pad_pins(m, 3, m->jcart_th, now) & 0x3Fu) << 8;
}

/* A byte of the word read there: SDA at its bit, the rest as the board has it (the J-Cart's
 * pads on Codemasters'). */
static int eeprom_byte(const MdMachine *m, uint32_t address)
{
    const MdEepromWiring *w = md_cart_eeprom_wiring(m->cart.eeprom);
    unsigned word = (ee24_sda(&m->eeprom) ? 1u << w->out : 0u) | w->rest
                  | jcart_word(m, address);
    return address & 1u ? (int)(word & 0xFFu) : (int)(word >> 8);
}

/* The J-Cart's TH written (bit 0): its pads told of a change. */
static void jcart_write(MdMachine *m, uint16_t value)
{
    bool th = (value & 1u) != 0;
    if (th != m->jcart_th) {
        m->jcart_th = th;
        md_pad_th(m, 2, th, md_machine_now(m));
        md_pad_th(m, 3, th, md_machine_now(m));
    }
}

/* A write where the board takes the lines: SCL and SDA by their bits (a byte by /LWR only
 * on most boards); Acclaim's 32 Mbit board: D0 SDA by the odd byte, SCL by the even, a
 * word's D0 the ROM or the chip read. */
static void eeprom_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    const MdEepromWiring *w = md_cart_eeprom_wiring(m->cart.eeprom);
    bool scl = m->eeprom.scl, sda = m->eeprom.sda;
    if (w->split) {
        if (!(flags & M68K_ACCESS_BYTE)) {
            m->eeprom_rom = (value & 1u) != 0;
            map_cart(m);
            return;
        }
        if (address & 1u) {
            sda = (value & 1u) != 0;
        } else {
            scl = (value & 1u) != 0;
        }
    } else {
        if ((flags & M68K_ACCESS_BYTE) && w->odd_only && !(address & 1u)) {
            return;
        }
        scl = (value >> w->scl) & 1u;
        sda = (value >> w->sda) & 1u;
    }
    ee24_lines(&m->eeprom, scl, sda);
}

/* The ROM's byte of a cartridge address, through the mapper's window and mirrored. */
static uint32_t rom_offset(const MdMachine *m, uint32_t address)
{
    uint32_t bank = m->banks[address / MD_CART_WINDOW];
    return emu_rom_mirror(bank * MD_CART_WINDOW + address % MD_CART_WINDOW, m->cart.rom_size);
}

/* A byte of the cartridge's space (the TMSS's ROM, SRAM or ROM): -1 where nothing drives
 * the bus. */
static int cart_byte(const MdMachine *m, uint32_t address)
{
    long at;
    if (m->boot_mapped) {
        return m->boot[address % m->boot_size];
    }
    if (eeprom_reads(m, address)) {
        return eeprom_byte(m, address);
    }
    if (m->cart.jcart && address >= MD_JCART_FIRST) {
        unsigned word = jcart_word(m, address);
        return address & 1u ? (int)(word & 0xFFu) : (int)(word >> 8);
    }
    if (sram_mapped(m) && md_cart_in_sram(&m->cart, address)) {
        at = md_cart_sram_offset(&m->cart, address);
        return at < 0 ? -1 : m->cart.sram[at];
    }
    return m->cart.rom == NULL ? -1 : m->cart.rom[rom_offset(m, address)];
}

static uint16_t cart_read(MdMachine *m, uint32_t address, unsigned flags)
{
    uint16_t open = md_open_bus(m, address & ~1u, 0);
    int high, low;
    if (flags & M68K_ACCESS_BYTE) {
        high = cart_byte(m, address);
        return high < 0 ? md_open_bus(m, address, flags) : (uint16_t)high;
    }
    high = cart_byte(m, address);
    low = cart_byte(m, address + 1u);
    if (high < 0) {
        high = open >> 8;
    }
    if (low < 0) {
        low = open & 0xFF;
    }
    return (uint16_t)(high << 8 | low);
}

static void sram_write(MdMachine *m, uint32_t address, uint8_t value)
{
    long at = md_cart_sram_offset(&m->cart, address);
    if (at >= 0) {
        m->cart.sram[at] = value;
    }
}

/* The ROM ignores writes; the SRAM takes them while mapped and not protected; a serial
 * EEPROM's board its lines. */
static void cart_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    const MdEepromWiring *w = md_cart_eeprom_wiring(m->cart.eeprom);
    if (m->cart.eeprom != MD_EEPROM_NONE && address >= w->write_first
        && address <= w->write_last) {
        eeprom_write(m, address, value, flags);
        return;
    }
    if (m->cart.jcart && address >= MD_JCART_FIRST) {
        jcart_write(m, value);
        return;
    }
    if (!sram_mapped(m) || (m->sram_control & SRAM_PROTECTED)
        || !md_cart_in_sram(&m->cart, address)) {
        return;
    }
    if (flags & M68K_ACCESS_BYTE) {
        sram_write(m, address, (uint8_t)value);
    } else {
        sram_write(m, address, (uint8_t)(value >> 8));
        sram_write(m, address + 1u, (uint8_t)value);
    }
}

/* Page `page`'s sides given to the CPU, but where watched memory is (the bus then). */
static void map_page(MdMachine *m, unsigned page, const uint8_t *read, uint8_t *write)
{
    bool watched = emu_watches_watched(&m->watch, page);
    m68k_map(&m->cpu, page, watched ? NULL : read, watched ? NULL : write);
}

/* The cartridge's pages: the ROM's bytes through the mapper; the SRAM's and a serial
 * EEPROM's through the bus; the TMSS's ROM, smaller than a page, through the bus. */
static void map_cart(MdMachine *m)
{
    unsigned page;
    if (m->boot_mapped) {
        for (page = 0; page < CART_PAGES; page++) {
            map_page(m, page, NULL, NULL);
        }
        return;
    }
    for (page = 0; page < CART_PAGES; page++) {
        uint32_t first = (uint32_t)page << PAGE_SHIFT, last = first + PAGE_SIZE - 1u;
        bool sram = (sram_mapped(m) && last >= m->cart.sram_start
                     && first <= m->cart.sram_end) || eeprom_reads(m, first)
                    || (m->cart.jcart && first >= MD_JCART_FIRST);
        const uint8_t *rom = m->cart.rom != NULL && !sram ? m->cart.rom + rom_offset(m, first)
                                                         : NULL;
        map_page(m, page, rom, NULL);
    }
}

/* ---- The work RAM (its pages are host pointers; this for a page sent through the bus) ---- */

static uint16_t wram_read(MdMachine *m, uint32_t address, unsigned flags)
{
    const uint8_t *p = m->wram + (address & (MD_WRAM_SIZE - 1u));
    return flags & M68K_ACCESS_BYTE ? *p : (uint16_t)(p[0] << 8 | p[1]);
}

static void wram_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    uint8_t *p = m->wram + (address & (MD_WRAM_SIZE - 1u));
    if (flags & M68K_ACCESS_BYTE) {
        *p = (uint8_t)value;
    } else {
        p[0] = (uint8_t)(value >> 8);
        p[1] = (uint8_t)value;
    }
}

/* ---- The I/O registers ------------------------------------------------------------------ */

/* Port `port`'s TH: the console's output, or pulled up. */
static bool port_th(const MdMachine *m, unsigned port)
{
    return !(m->io[IO_CONTROL + port] & PORT_TH) || (m->io[IO_DATA + port] & PORT_TH);
}

/* A data register: its outputs as written, its inputs the pins (a pad's, or pulled up). */
static uint8_t io_register(const MdMachine *m, unsigned index, EmuTime now)
{
    if (index >= IO_DATA && index < IO_DATA + MD_PORTS) {
        unsigned port = index - IO_DATA;
        uint8_t control = m->io[IO_CONTROL + port];
        uint8_t pins = port < MD_PORT_PADS ? md_pad_pins(m, port, port_th(m, port), now)
                                      : MD_PAD_PINS;
        return (uint8_t)((m->io[index] & (control | 0x80u)) | (pins & ~control & 0x7Fu));
    }
    return m->io[index];
}

static uint16_t io_read(MdMachine *m, uint32_t address, unsigned flags)
{
    if ((address & 0xFFu) >= 2u * MD_IO_REGISTERS) {
        return md_open_bus(m, address, flags);
    }
    return md_byte_read(io_register(m, (address >> 1) & (MD_IO_REGISTERS - 1u),
                                    md_machine_now(m)), flags);
}

/* The version and RxData are read-only; S-Ctrl keeps its upper five bits. */
static void io_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    static const uint8_t WRITABLE[MD_IO_REGISTERS] = {
        0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0x00, 0xF8, 0xFF, 0x00, 0xF8, 0xFF, 0x00, 0xF8
    };
    int byte = md_odd_byte(address, value, flags);
    unsigned index = (address >> 1) & (MD_IO_REGISTERS - 1u), port;
    bool th[MD_PORT_PADS];
    if (byte < 0 || (address & 0xFFu) >= 2u * MD_IO_REGISTERS) {
        return;
    }
    for (port = 0; port < MD_PORT_PADS; port++) {
        th[port] = port_th(m, port);
    }
    m->io[index] = (uint8_t)((m->io[index] & ~WRITABLE[index]) | (byte & WRITABLE[index]));
    for (port = 0; port < MD_PORT_PADS; port++) {               /* TH changed: the pad told */
        if (port_th(m, port) != th[port]) {
            md_pad_th(m, port, !th[port], md_machine_now(m));
        }
    }
}

static void time_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    int byte = md_odd_byte(address, value, flags);
    unsigned reg = (address & 0xFFu) | 1u;             /* a word's low byte: the odd one */
    if (byte < 0) {
        return;
    }
    md_z80_catch_up(m, md_machine_now(m));            /* its window as it was till now */
    if (reg == TIME_SRAM) {
        m->sram_control = (uint8_t)(byte & (SRAM_ON | SRAM_PROTECTED));
    } else if (reg > TIME_BANKS && m->cart.mapper) {
        m->banks[(reg - TIME_BANKS) / 2u] = (uint8_t)(byte & 0x3F);
    } else {
        return;
    }
    map_cart(m);
}

/* ---- The TMSS ------------------------------------------------------------------------- */

/* A14000h-A14003h: bytes or words, "SEGA" there letting the VDP answer. */
static void tmss_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    unsigned at = address & 3u;
    if ((address & 0xFFu) > 3u || !m->tmss) {
        return;
    }
    if (flags & M68K_ACCESS_BYTE) {
        m->tmss_register[at] = (uint8_t)value;
    } else {
        m->tmss_register[at & 2u] = (uint8_t)(value >> 8);
        m->tmss_register[(at & 2u) + 1u] = (uint8_t)value;
    }
}

/* A14101h: bit 0 the cartridge in the place of the TMSS's ROM. */
static void tmss_cart_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    int byte = md_odd_byte(address, value, flags);
    if (byte < 0 || (address & 0xFFu) > 1u || m->boot == NULL) {
        return;
    }
    m->boot_mapped = (byte & 1) == 0;
    map_cart(m);
}

bool md_machine_vdp_unlocked(const MdMachine *m)
{
    return !m->tmss || memcmp(m->tmss_register, "SEGA", 4) == 0;
}

/* The VDP touched while the TMSS locks it: the bus never answers, the 68000 waits forever. */
static bool vdp_locked(MdMachine *m)
{
    if (CORE_LIKELY(md_machine_vdp_unlocked(m))) {
        return false;
    }
    m->cpu.halted = true;
    return true;
}

/* ---- The VDP (md_vdp.c) --------------------------------------------------------------- */

static uint16_t vdp_read(MdMachine *m, uint32_t address, unsigned flags)
{
    EmuTime wait;
    uint16_t word;
    if (vdp_locked(m)) {
        return md_open_bus(m, address, flags);
    }
    word = md_vdp_read(m, address, flags, md_machine_now(m), &wait);
    m->cpu.t += (uint32_t)wait;
    return word;
}

static void vdp_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    EmuTime wait;
    if (!vdp_locked(m)) {
        md_vdp_write(m, address, value, flags, md_machine_now(m), &wait);
        m->cpu.t += (uint32_t)wait;
    }
}

/* A1xxxxh, by its next byte. */
static uint16_t control_read(MdMachine *m, uint32_t address, unsigned flags)
{
    return m->control_read[(address >> 8) & 0xFFu](m, address, flags);
}

static void control_write(MdMachine *m, uint32_t address, uint16_t value, unsigned flags)
{
    m->control_write[(address >> 8) & 0xFFu](m, address, value, flags);
}

/* ---- The 68000's bus --------------------------------------------------------------------- */

static uint16_t on_read(void *user, M68k *c, uint32_t address, unsigned flags)
{
    MdMachine *m = (MdMachine *)user;
    CORE_UNUSED(c);
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        m68k_watches_access(&m->watch, address, flags, EMU_WATCH_READ);
    }
    return m->read[address >> 16](m, address, flags);
}

static void on_write(void *user, M68k *c, uint32_t address, uint16_t value, unsigned flags)
{
    MdMachine *m = (MdMachine *)user;
    CORE_UNUSED(c);
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address))) {
        m68k_watches_access(&m->watch, address, flags, EMU_WATCH_WRITE);
    }
    m->write[address >> 16](m, address, value, flags);
}

/* An exception about to read its vector, watched. */
static void on_exception(void *user, M68k *c, unsigned vector)
{
    CORE_UNUSED(c);
    emu_watches_vector(&((MdMachine *)user)->watch, vector);
}

/* The VDP's interrupts, autovectored. */
static unsigned on_acknowledge(void *user, M68k *c, unsigned level)
{
    MdMachine *m = (MdMachine *)user;
    md_vdp_acknowledge(m, level, md_machine_now(m));
    CORE_UNUSED(c);
    return M68K_VECTOR_AUTOVECTOR + level;
}

/* Held by the VDP's DMA from the 68000's space till it ends. */
static void on_halt(void *user, M68k *c)
{
    MdMachine *m = (MdMachine *)user;
    uint32_t end = md_machine_cpu_time(m, md_vdp_dma_end(m));
    m->bus_free_at = md_vdp_dma_end(m);
    if (end > c->t) {
        c->t = end;
    }
    c->halt_at = M68K_NEVER;
}

/* The handlers' tables and the work RAM's pages. */
static void build_bus(MdMachine *m)
{
    unsigned i;
    for (i = 0; i < 256; i++) {
        m->read[i] = read_open;
        m->write[i] = write_none;
        m->control_read[i] = read_open;
        m->control_write[i] = write_none;
    }
    for (i = 0x00; i < MD_CART_SPACE >> 16; i++) {
        m->read[i] = cart_read;
        m->write[i] = cart_write;
    }
    for (i = 0xE0; i <= 0xFF; i++) {
        m->read[i] = wram_read;
        m->write[i] = wram_write;
    }
    for (i = 0xC0; i <= 0xDF; i++) {
        m->read[i] = vdp_read;
        m->write[i] = vdp_write;
    }
    m->read[0xA0] = md_z80_bus_read;
    m->write[0xA0] = md_z80_bus_write;
    m->read[0xA1] = control_read;
    m->write[0xA1] = control_write;
    m->control_read[0x00] = io_read;
    m->control_write[0x00] = io_write;
    m->control_read[0x11] = md_z80_busreq_read;
    m->control_write[0x11] = md_z80_busreq_write;
    m->control_write[0x12] = md_z80_reset_write;
    m->control_write[0x30] = time_write;
    m->control_write[0x40] = tmss_write;
    m->control_write[0x41] = tmss_cart_write;
}

/* The work RAM's byte at the start of page `page` (its mirrors over E00000h-FFFFFFh). */
static uint32_t wram_at(unsigned page)
{
    return ((page - WRAM_FIRST) % WRAM_PAGES) * PAGE_SIZE;
}

static void map_wram(MdMachine *m)
{
    unsigned page;
    for (page = WRAM_FIRST; page < M68K_PAGE_COUNT; page++) {
        map_page(m, page, m->wram + wram_at(page), m->wram + wram_at(page));
    }
}

/* The pages showing the work RAM, for the watches. */
static void map_watched_ram(MdMachine *m)
{
    uint32_t ram_at[M68K_PAGE_COUNT];
    unsigned page;
    for (page = 0; page < M68K_PAGE_COUNT; page++) {
        ram_at[page] = page >= WRAM_FIRST ? wram_at(page) : EMU_NO_RAM;
    }
    emu_watches_map(&m->watch, ram_at);
}

/* ---- The frame ------------------------------------------------------------------------- */

/* A new frame from `now`: its line 0, its VINT. */
static void start_frame(MdMachine *m, EmuTime now)
{
    m->frame_start = now;
    md_vdp_line(m, 0, now);
    emu_sched_at(&m->sched, m->vint_event, now + md_vdp_vint_offset(m));
}

static void on_line(void *user, EmuTime when)
{
    MdMachine *m = (MdMachine *)user;
    unsigned line = (unsigned)((when - m->frame_start) / MD_LINE);
    emu_sched_at(&m->sched, m->line_event, when + MD_LINE);
    if (line >= m->model->lines) {
        m->frames++;
        start_frame(m, when);
    } else {
        md_vdp_line(m, line, when);
    }
}

static void on_vint(void *user, EmuTime when)
{
    md_vdp_vint((MdMachine *)user, when);
    md_z80_vint((MdMachine *)user, when);
}

static EmuTime sched_now(void *user)
{
    return md_machine_now((const MdMachine *)user);
}

static void sched_sooner(void *user, EmuTime when)
{
    MdMachine *m = (MdMachine *)user;
    uint32_t limit = md_machine_cpu_time(m, when);
    if (limit < m->cpu.limit) {
        m->cpu.limit = limit;
    }
}

/* ---- API ------------------------------------------------------------------------------- */

MdMachine *md_machine_create(const MdModel *model)
{
    MdMachine *m = CORE_NEW(MdMachine);
    M68kBus bus;
    m->model = model;
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.read = on_read;
    bus.write = on_write;
    bus.acknowledge = on_acknowledge;
    bus.halt = on_halt;
    m68k_init(&m->cpu, &bus);
    m->cpu.unit = MD_CPU_UNIT;
    m->cpu.tas_write = false;
    m68k_watches_init(&m->watch, &m->cpu);
    map_watched_ram(m);
    build_bus(m);
    map_wram(m);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    m->line_event = emu_sched_add(&m->sched, "line", on_line, m);
    m->vint_event = emu_sched_add(&m->sched, "vint", on_vint, m);
    emu_sound_init(&m->sound, &m->sched, model->master_hz);
    emu_sound_set_low_pass(&m->sound, MD_LOW_PASS_HZ);
    ym2612_init(&m->fm, &m->sound, model->master_hz, MD_FM_DIVIDER);
    sn_init(&m->psg, SN_SEGA, &m->sound, model->master_hz, MD_PSG_DIVIDER);
    md_z80_init(m);
    md_machine_set_pad_type(m, 0, MD_PAD_THREE);
    md_machine_set_pad_type(m, 1, MD_PAD_THREE);
    md_machine_power_on(m);
    return m;
}

void md_machine_destroy(MdMachine *m)
{
    if (m == NULL) {
        return;
    }
    md_cart_free(&m->cart);
    core_free(m->boot);
    emu_sound_fini(&m->sound);
    emu_watches_fini(&m->watch);
    emu_watches_fini(&m->z80_watch);
    m68k_clear_marks(&m->cpu);
    core_free(m);
}

CoreStatus md_machine_insert(MdMachine *m, const uint8_t *data, size_t size, CoreError *error)
{
    MdCart cart;
    CoreStatus status = md_cart_load(&cart, data, size, error);
    if (status == CORE_STATUS_OK) {
        md_machine_insert_cart(m, &cart);
    }
    return status;
}

void md_machine_insert_cart(MdMachine *m, MdCart *cart)
{
    md_cart_free(&m->cart);
    m->cart = *cart;
    memset(cart, 0, sizeof *cart);
    md_machine_power_on(m);
}

void md_machine_take_cart(MdMachine *m, MdMachine *from)
{
    md_machine_insert_cart(m, &from->cart);
}

void md_machine_eject(MdMachine *m)
{
    md_cart_free(&m->cart);
    md_machine_power_on(m);
}

void md_machine_reset(MdMachine *m)
{
    unsigned i;
    m68k_reset(&m->cpu);
    memset(m->io, 0, sizeof m->io);
    m->io[IO_VERSION] = (uint8_t)((m->model->overseas ? VERSION_OVERSEAS : 0u)
                                  | (m->model->pal ? VERSION_PAL : 0u) | VERSION_NO_EXPANSION
                                  | (m->tmss ? VERSION_TMSS : 0u));
    for (i = 0; i < MD_PORTS; i++) {
        m->io[IO_SERIAL + 3u * i] = 0xFF;              /* TxData */
    }
    for (i = 0; i < MD_PADS; i++) {
        m->pads[i].step = 0;
        m->pads[i].edge = 0;
    }
    md_z80_reset(m);
    m->sram_control = 0;
    for (i = 0; i < CORE_ARRAY_COUNT(m->banks); i++) {
        m->banks[i] = (uint8_t)i;
    }
    memset(m->tmss_register, 0, sizeof m->tmss_register);
    m->boot_mapped = m->boot != NULL;
    m->eeprom_rom = true;
    m->jcart_th = true;
    map_cart(m);
}

void md_machine_set_tmss(MdMachine *m, bool on, const uint8_t *rom, size_t size)
{
    core_free(m->boot);
    m->boot = NULL;
    m->boot_size = 0;
    m->tmss = on;
    if (on && rom != NULL && size > 0) {
        m->boot = (uint8_t *)core_alloc(size);
        memcpy(m->boot, rom, size);
        m->boot_size = size;
    }
    md_machine_power_on(m);
}

void md_machine_power_on(MdMachine *m)
{
    memset(m->wram, 0, sizeof m->wram);
    memset(m->zram, 0, sizeof m->zram);
    if (m->cart.eeprom != MD_EEPROM_NONE) {
        ee24_init(&m->eeprom, m->cart.eeprom_type, m->cart.sram);
    }
    md_machine_set_pad_type(m, 2, m->cart.jcart ? MD_PAD_THREE : MD_PAD_NONE);
    md_machine_set_pad_type(m, 3, m->cart.jcart ? MD_PAD_THREE : MD_PAD_NONE);
    md_vdp_power_on(m);
    sn_reset(&m->psg, md_machine_now(m));
    md_machine_reset(m);
    start_frame(m, md_machine_now(m));
    emu_sched_at(&m->sched, m->line_event, m->frame_start + MD_LINE);
}

/* The CPU's time rebased once a slice is past, so it never wraps. */
static void rebase(MdMachine *m)
{
    uint32_t done = m->cpu.t;
    if (done < SLICE_CYCLES) {
        return;
    }
    done -= REBASE_KEEP;
    m68k_rebase(&m->cpu, done);
    m->slice_start += done;
}

/* The 68000 up to `end` and the Z80 after it; while the Z80 runs, in step (md_z80.h). */
static M68kStop run_cpus(MdMachine *m, EmuTime end)
{
    M68k *c = &m->cpu;
    uint32_t limit = md_machine_cpu_time(m, end);
    M68kStop stop = M68K_STOP_LIMIT;
    while (stop == M68K_STOP_LIMIT && c->t < limit && !m->z80_stopped) {
        uint32_t step = limit;
        if (md_z80_running(m)) {                     /* an instruction, or STOP's wait */
            step = c->stopped && c->ipl_at > c->t ? CORE_MIN(limit, c->ipl_at) : c->t + 1u;
        }
        stop = m68k_run(c, step);
        md_z80_catch_up(m, md_machine_now(m));
    }
    return m->z80_stopped ? M68K_STOP_REQUEST : stop;
}

EmuStop md_machine_run(MdMachine *m, EmuTime until)
{
    emu_watches_rearm(&m->watch);
    emu_watches_rearm(&m->z80_watch);
    m->z80_stopped = false;
    while (md_machine_now(m) < until) {
        EmuTime end;
        M68kStop stop;
        emu_sched_run_due(&m->sched, md_machine_now(m));
        end = CORE_MIN(until, emu_sched_next(&m->sched));
        end = CORE_MIN(end, m->slice_start + 2u * SLICE_CYCLES);
        stop = run_cpus(m, end);
        if (stop != M68K_STOP_LIMIT) {
            emu_sound_flush(&m->sound);
            return m->z80_stopped && stop != M68K_STOP_MARK
                       ? EMU_STOP_OTHER_CPU
                       : emu_stop_of(stop == M68K_STOP_MARK, m->watch.hit);
        }
        rebase(m);
    }
    emu_sched_run_due(&m->sched, md_machine_now(m));
    emu_sound_flush(&m->sound);
    return m->z80_stopped ? EMU_STOP_OTHER_CPU : EMU_STOP_TIME;   /* by an event's catching up */
}

EmuStop md_machine_run_frame(MdMachine *m)
{
    return md_machine_run(m, md_machine_frame_end(m));
}

void md_machine_request_stop(MdMachine *m)
{
    m68k_request_stop(&m->cpu);
}

void md_machine_start(MdMachine *m)
{
    if (m->cpu.pending & M68K_PENDING_RESET) {
        md_machine_run(m, md_machine_now(m) + 1u);
    }
}

void md_machine_set_breakpoint(MdMachine *m, uint32_t address, bool on)
{
    m68k_set_mark(&m->cpu, address & M68K_ADDRESS_MASK & ~1u, on);
}

void md_machine_set_watches(MdMachine *m, const EmuWatch *watches, unsigned count)
{
    emu_watches_set(&m->watch, watches, count);
    m->cpu.bus.exception = m->watch.interrupts ? on_exception : NULL;   /* nothing without */
    map_cart(m);
    map_wram(m);
}

bool md_machine_watch_hit(const MdMachine *m, unsigned *index)
{
    return emu_watches_hit(&m->watch, index);
}

EmuTime md_machine_frame_end(const MdMachine *m)
{
    return m->frame_start + frame_length(m);
}

EmuTime md_machine_frame_ticks(const MdMachine *m)
{
    return frame_length(m);
}

uint8_t md_machine_peek(const MdMachine *m, uint32_t address)
{
    int byte;
    address &= M68K_ADDRESS_MASK;
    if (address >= WRAM_FIRST << PAGE_SHIFT) {
        return m->wram[address & (MD_WRAM_SIZE - 1u)];
    }
    if (address < MD_CART_SPACE) {
        byte = cart_byte(m, address);
        return byte < 0 ? 0xFFu : (uint8_t)byte;
    }
    if ((address & 0xFF0000u) == 0xA00000u && (address & 0xFFFFu) < MD_Z80_RAM_END) {
        return m->zram[address & (MD_Z80_RAM_END - 1u)];
    }
    return 0xFF;
}

bool md_machine_rom_at(const MdMachine *m, uint32_t address, uint32_t *out)
{
    address &= M68K_ADDRESS_MASK;
    if (address >= MD_CART_SPACE || m->cart.rom == NULL || m->boot_mapped ||
        (sram_mapped(m) && md_cart_in_sram(&m->cart, address))) {
        return false;
    }
    *out = rom_offset(m, address);
    return true;
}

bool md_machine_sram_at(const MdMachine *m, uint32_t address, uint32_t *out)
{
    long at;
    address &= M68K_ADDRESS_MASK;
    if (address >= MD_CART_SPACE || m->boot_mapped || !sram_mapped(m) ||
        !md_cart_in_sram(&m->cart, address)) {
        return false;
    }
    at = md_cart_sram_offset(&m->cart, address);
    *out = (uint32_t)at;
    return at >= 0;
}

void md_machine_poke(MdMachine *m, uint32_t address, uint8_t value)
{
    long at;
    address &= M68K_ADDRESS_MASK;
    if (address >= WRAM_FIRST << PAGE_SHIFT) {
        m->wram[address & (MD_WRAM_SIZE - 1u)] = value;
    } else if (address < MD_CART_SPACE) {
        if (sram_mapped(m) && md_cart_in_sram(&m->cart, address)) {
            at = md_cart_sram_offset(&m->cart, address);
            if (at >= 0) {
                m->cart.sram[at] = value;
            }
        } else if (m->cart.rom != NULL) {
            m->cart.rom[rom_offset(m, address)] = value;
        }
    } else if ((address & 0xFF0000u) == 0xA00000u && (address & 0xFFFFu) < MD_Z80_RAM_END) {
        md_z80_ram_write(m, (uint16_t)address, value);
    }
}
