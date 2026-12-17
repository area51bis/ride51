/*
 * emu/sms/sms_machine.c - A Master System (see sms_machine.h).
 */
#include "emu/sms/sms_machine.h"

#include "core/alloc.h"
#include "core/bytes.h"
#include "fileformat/sms/fmt_sc_bit.h"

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

/* The Game Gear's ports (00h-06h): 00h's bits, the registers' values at power on (01h the EXT
 * port's data, 02h its direction, 03h-05h the serial port's, 06h the stereo). */
#define GG_START      0x80u     /* low: pressed */
#define GG_EXPORT     0x40u
#define GG_STEREO     6u
#define GG_RECEIVE    4u        /* read only: nothing plugged in */
static const uint8_t GG_POWER_ON[SMS_GG_PORTS] = { 0x00, 0x7F, 0xFF, 0x00, 0xFF, 0x00, 0xFF };

/* The Light Phaser (17 §6): it sees light on the lines this near its aim, from its column to
 * the line's end, where the aimed pixel is this bright (its three 2-bit levels summed). */
#define PHASER_LINES  3
#define PHASER_BRIGHT 6u

/* ---- The VDP ------------------------------------------------------------------ */

/* The VDP's interrupt: /INT, or the ColecoVision's NMI as it rises. */
CORE_FORCE_INLINE void update_int(SmsMachine *m)
{
    bool line = tms_irq(&m->vdp);
    if (CORE_UNLIKELY(m->coleco)) {
        if (line && !m->nmi_line) {
            z80_nmi(&m->z);
        }
        m->nmi_line = line;
        return;
    }
    z80_set_int(&m->z, line);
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

/* The medium the memory control enables (ENABLES' first), or NULL; a model whose BIOS shows
 * over the cartridge: the cartridge, always. */
static SmsCart *enabled_medium(SmsMachine *m)
{
    unsigned i;
    if (m->model->bios_window != 0) {
        return m->media[SMS_CARTRIDGE].rom != NULL ? &m->media[SMS_CARTRIDGE] : NULL;
    }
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

/* Slot 0 with the BIOS over its first bytes (model->bios_window), while the memory control
 * shows it; else `read` as it is. */
static const uint8_t *bios_page(SmsMachine *m, const uint8_t *read)
{
    const SmsCart *bios = &m->media[SMS_BIOS];
    m->bios_shown = 0;
    if (m->model->bios_window == 0 || bios->rom == NULL || (m->memory_control & MC_BIOS)) {
        return read;
    }
    if (read != m->page0) {
        memcpy(m->page0, read, SMS_BANK_SIZE);
    }
    memcpy(m->page0, bios->rom, m->model->bios_window);
    m->bios_shown = m->model->bios_window;
    return m->page0;
}

/* ---- The ColecoVision's memory (D-127) ---- */

#define CV_HALF      0x2000u    /* the BIOS's 8 KB; the RAM's 8 KB from 6000h */
#define CV_RAM_AT    0x6000u
#define CV_CART_AT   0x8000u
#define CV_SELECT_AT 0xFFC0u    /* the MegaCart's: a read here chooses the bank at C000h */
#define CV_FIRST     0x0070u    /* our boot's code (the BIOS's is from 006Eh) */

/* Our boot without the BIOS: SP 73B9h and the PSG silenced as OS 7 leaves them, the cartridge
 * started at its header's address (800Ah); RST 08h-38h and the NMI at its vectors from 800Ch,
 * as the BIOS's. */
static const uint8_t CV_BOOT[] = {
    0x31, 0xB9, 0x73, 0xC3, 0x70, 0x00, 0xFF, 0xFF,       /* 0000h: LD SP,73B9h; JP 0070h */
};
static const uint8_t CV_BOOT_CODE[] = {
    0x3E, 0x9F, 0xD3, 0xFF, 0x3E, 0xBF, 0xD3, 0xFF,       /* 0070h: each channel's volume 15 */
    0x3E, 0xDF, 0xD3, 0xFF, 0x3E, 0xFF, 0xD3, 0xFF,
    0x2A, 0x0A, 0x80, 0xE9,                               /* LD HL,(800Ah); JP (HL) */
};
#define CV_RST_FIRST 0x08u      /* RST 08h ... 38h: JP 800Ch ... 801Eh */
#define CV_NMI       0x66u      /* the NMI: JP 8021h */
#define CV_VECTORS   0x800Cu
#define CV_FONT      0x15A3u    /* OS 7's characters 32-127 */

/* Page 0's bytes without the Super Game Module's RAM: the BIOS's, or our boot's, then FFh. */
static void cv_build_page0(SmsMachine *m)
{
    const SmsCart *bios = &m->media[SMS_BIOS];
    unsigned i;
    memset(m->page0, 0xFF, sizeof m->page0);
    if (bios->rom != NULL) {
        memcpy(m->page0, bios->rom, CV_HALF);
        return;
    }
    memcpy(m->page0, CV_BOOT, sizeof CV_BOOT);
    memcpy(m->page0 + CV_FIRST, CV_BOOT_CODE, sizeof CV_BOOT_CODE);
    for (i = 0; i < 7u; i++) {
        uint8_t *jp = m->page0 + CV_RST_FIRST * (i + 1u);
        jp[0] = 0xC3;
        core_put_le16(jp + 1, (uint16_t)(CV_VECTORS + 3u * i));
    }
    m->page0[CV_NMI] = 0xC3;
    core_put_le16(m->page0 + CV_NMI + 1u, (uint16_t)(CV_VECTORS + 3u * 7u));
    if (m->has_boot_font) {
        memcpy(m->page0 + CV_FONT, m->boot_font, SMS_BOOT_FONT);
    }
}

/* The cartridge's 16 KB at `address` (8000h-FFFFh) as a page's base: the MegaCart's last bank
 * at 8000h and its chosen one at C000h; another's first 32 KB. */
static const uint8_t *cv_cart_base(const SmsMachine *m, uint16_t address)
{
    const SmsCart *c = &m->media[SMS_CARTRIDGE];
    unsigned slot = address >> Z80_PAGE_SHIFT, bank = slot - 2u;
    if (c->rom == NULL) {
        return m->unmapped;
    }
    if (c->mapper == SMS_MAPPER_MEGACART) {
        bank = slot == 2u ? c->bank_mask : m->cv_bank;
    }
    return c->rom + (size_t)(bank & c->bank_mask) * SMS_BANK_SIZE;
}

/* Address `address`'s memory as a 16 KB page's base, `write` the same where it is RAM (else
 * NULL): the Super Game Module's RAM where it is on, the BIOS, the RAM mirrored, nothing, the
 * cartridge. */
static const uint8_t *cv_base(SmsMachine *m, uint16_t address, uint8_t **write)
{
    *write = NULL;
    if (address >= CV_CART_AT) {
        return cv_cart_base(m, address);
    }
    if (address < CV_HALF ? m->sgm_lower : m->sgm_upper) {
        *write = m->sgm_ram + (address & ~Z80_PAGE_MASK);
        return *write;
    }
    if (address < CV_HALF) {
        return m->page0;
    }
    if (address < CV_RAM_AT) {
        return m->unmapped;
    }
    *write = m->ram + (address & m->ram_mask) - (address & Z80_PAGE_MASK);
    return *write;
}

/* Whether 16 KB slot `slot` is not one memory: page 0 with the BIOS and the RAM, page 1 with
 * the RAM mirrored, page 3 the MegaCart's (its bank chosen by reading). */
static bool cv_split(const SmsMachine *m, unsigned slot)
{
    switch (slot) {
    case 0:  return m->sgm_lower != m->sgm_upper;
    case 1:  return !m->sgm_upper;
    case 2:  return false;
    default: return m->media[SMS_CARTRIDGE].mapper == SMS_MAPPER_MEGACART;
    }
}

static void cv_remap(SmsMachine *m)
{
    uint32_t ram_at[Z80_PAGE_COUNT] = { EMU_NO_RAM, 0, EMU_NO_RAM, EMU_NO_RAM };
    unsigned slot;
    if (m->sgm_upper) {
        ram_at[1] = EMU_NO_RAM;    /* the machine's RAM hidden */
    }
    emu_watches_map(&m->watch, ram_at);
    for (slot = 0; slot < Z80_PAGE_COUNT; slot++) {
        uint8_t *write;
        const uint8_t *read = cv_base(m, (uint16_t)(slot << Z80_PAGE_SHIFT), &write);
        z80_map(&m->z, slot, read, write,
                cv_split(m, slot) || emu_watches_watched(&m->watch, slot));
    }
}

/* Address `address`'s byte (C000h-FFFFh) as a 16 KB page's base: a cartridge's RAM over the
 * machine's (sms_cart_high), else the machine's, mirrored. */
static uint8_t *ram_page(SmsMachine *m, uint16_t address)
{
    if (CORE_UNLIKELY(m->cart_high)) {
        return sms_cart_high(m->mapped, address);
    }
    return m->ram + (address & m->ram_mask) - (address & Z80_PAGE_MASK);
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
    if (m->coleco) {
        cv_remap(m);
        return;
    }
    m->mapped = enabled_medium(m);
    m->cart_high = m->mapped != NULL && sms_cart_high(m->mapped, 0xC000u) != NULL;
    map_watches(m);
    for (slot = 0; slot < 3; slot++) {
        const uint8_t *read = m->unmapped;
        uint8_t *ram = NULL;
        bool hooked = slot_watched(m, slot) || emu_watches_watched(&m->watch, slot);
        if (m->mapped != NULL) {
            read = sms_cart_slot(m->mapped, slot, &ram);
            if (slot == 0 && ram == NULL) {
                read = fixed_page(m, m->mapped, read);
            }
            hooked |= sms_cart_split(m->mapped, slot);
        }
        if (slot == 0) {
            read = bios_page(m, read);
            ram = m->bios_shown != 0 ? NULL : ram;
        }
        z80_map(&m->z, slot, read, ram, hooked);
    }
}

/* Page 3 and the hooked slots: the RAM's byte (ram_page: the RAM mirrored), or FFh with it
 * off; a slot that is not one memory (sms_cart_split) its byte; a mapper's register written. */
/* A watched page's access met (not an instruction's fetch). */
CORE_FORCE_INLINE void watch_access(SmsMachine *m, Z80Access kind, uint16_t address)
{
    if (CORE_UNLIKELY(emu_watches_page(&m->watch, address)) && kind != Z80_ACCESS_FETCH) {
        emu_watches_memory(&m->watch, address,
                           kind == Z80_ACCESS_READ ? EMU_WATCH_READ : EMU_WATCH_WRITE, false);
    }
}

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
            uint8_t *base = ram_page(m, address);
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
    watch_access(m, kind, address);
}

/* The ColecoVision's hooked pages (D-127): page 0 or 1's memory at each access (the RAM
 * mirrored, the BIOS beside the Super Game Module's RAM); page 3 the MegaCart's, a read at
 * FFC0h-FFFFh choosing its bank (else its page stays). */
static void on_cv_access(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value)
{
    SmsMachine *m = (SmsMachine *)user;
    (void)value;
    if (kind == Z80_ACCESS_INTERNAL) {
        return;
    }
    if (address < CV_CART_AT) {
        Z80Page *page = &z->page[address >> Z80_PAGE_SHIFT];
        uint8_t *write;
        page->read = cv_base(m, address, &write);
        page->write = write;
    } else if (address >= CV_SELECT_AT && kind != Z80_ACCESS_WRITE &&
               m->media[SMS_CARTRIDGE].mapper == SMS_MAPPER_MEGACART) {
        m->cv_bank = (uint8_t)(address - CV_SELECT_AT);
        z->page[3].read = cv_cart_base(m, address);
    }
    watch_access(m, kind, address);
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
    if (m->coleco) {
        uint8_t *write;
        return cv_base((SmsMachine *)m, address, &write)[address & Z80_PAGE_MASK];
    }
    if (page == RAM_PAGE) {
        return (m->memory_control & SMS_MC_RAM) ? 0xFFu
                                                : ram_page((SmsMachine *)m,
                                                           address)[address & Z80_PAGE_MASK];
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

/* The Game Gear's ports: 00h Start and the region, the others their registers. */
static uint8_t read_gg(const SmsMachine *m, uint8_t port)
{
    if (port != 0) {
        return m->gg_reg[port];
    }
    return (uint8_t)((m->pause_pressed ? 0u : GG_START) | (m->model->japanese ? 0u : GG_EXPORT));
}

static uint8_t read_dc(SmsMachine *m)
{
    uint8_t v = (uint8_t)(~m->pad[0] & 0x1Fu) | (uint8_t)((~m->pad[1] & 0x03u) << 6);
    if (tr_high(m, IO_A_TR_IN, IO_A_TR_OUT, (m->pad[0] & SMS_PAD_2) != 0)) {
        v |= DC_A_TR;
    }
    return v;
}

/* The SG-1000's pads (MAME's): DCh pad 1's six lines and pad 2's up and down, DDh pad 2's
 * other four; each low while pressed. */
static uint8_t in_sg_dc(SmsMachine *m, uint8_t port)
{
    (void)port;
    return (uint8_t)~((m->pad[0] & 0x3Fu) | ((m->pad[1] & 0x03u) << 6));
}

static uint8_t in_sg_dd(SmsMachine *m, uint8_t port)
{
    (void)port;
    return (uint8_t)~((m->pad[1] >> 2) & 0x0Fu);
}

/* ---- The SC-3000's keyboard ------------------------------------------------------- */

/* The 8255's port B above the keys (sk1100.cpp): bit 4 /CONT high, bit 5 the printer's
 * /FAULT high and bit 6 its BUSY low (none plugged in), bit 7 the tape's input. */
#define PB_CONT  0x10u
#define PB_FAULT 0x20u
#define PB_TAPE  0x80u
#define PC_TAPE  0x10u     /* port C's tape output */
#define JOY_ROW  7u        /* the row of the joysticks' lines */

/* The lines of the row port C chooses, high where nothing is pressed: a row of keys, or row
 * 7's the joysticks (pad 1's six, pad 2's six). */
static uint16_t key_lines(const SmsMachine *m)
{
    unsigned row = ppi_output(&m->ppi, 2) & 7u;
    uint16_t held = row == JOY_ROW
                        ? (uint16_t)((m->pad[0] & 0x3Fu) | ((m->pad[1] & 0x3Fu) << 6))
                        : m->keys[row];
    return (uint16_t)~held;
}

/* The 8255's port `port` (0-3) as the CPU reads it. */
static uint8_t read_keyboard(SmsMachine *m, unsigned port)
{
    uint16_t lines = key_lines(m);
    uint8_t in[3];
    if (port > 2) {
        return 0xFF;
    }
    in[0] = (uint8_t)lines;
    in[1] = (uint8_t)(((lines >> 8) & 0x0Fu) | PB_CONT | PB_FAULT);
    if (m->tape.playing && tape_level(&m->tape, io_now(m))) {
        in[1] |= PB_TAPE;
    }
    in[2] = 0xFF;
    return ppi_read(&m->ppi, port, in[port]);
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

static void out_none(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)m;
    (void)port;
    (void)value;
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

static uint8_t in_gg(SmsMachine *m, uint8_t port)
{
    return read_gg(m, port);
}

/* 01h-03h and 05h kept; 06h the stereo too; 00h and 04h read only. */
static void out_gg(SmsMachine *m, uint8_t port, uint8_t value)
{
    if (port == 0 || port == GG_RECEIVE) {
        return;
    }
    m->gg_reg[port] = value;
    if (port == GG_STEREO) {
        sn_set_stereo(&m->psg, io_now(m), value);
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

/* The devices by A7, A6 and A0 (17 §1); the Game Gear's 00h-06h the ninth, its other ports
 * under 3Eh the tenth (nothing: it has no mirrors of 3Eh and 3Fh, MAME's gg_io). */
#define PORT_GG   8u
#define PORT_NONE 9u
#define GG_MEMORY_CONTROL 0x3Eu

/* Whether ports 00h-06h are the Game Gear's (not in its Master System mode). */
CORE_INLINE bool gg_ports(const SmsMachine *m)
{
    return m->model->gg_ports && !m->sms_mode;
}

static const struct Port {
    uint8_t (*in)(SmsMachine *m, uint8_t port);
    void    (*out)(SmsMachine *m, uint8_t port, uint8_t value);
} PORTS[10] = {
    { in_none, out_memory_control },     /* 00h-3Fh even */
    { in_none, out_io_control },         /* 00h-3Fh odd */
    { in_v_counter, out_psg },           /* 40h-7Fh even */
    { in_h_counter, out_psg },           /* 40h-7Fh odd */
    { in_vdp, out_vdp },                 /* 80h-BFh even: data */
    { in_vdp, out_vdp },                 /* 80h-BFh odd: control */
    { in_dc, out_fm },                /* C0h-FFh even (the FM unit's F0h, F2h) */
    { in_dd, out_fm },                   /* C0h-FFh odd (F1h) */
    { in_gg, out_gg },                   /* the Game Gear's 00h-06h */
    { in_none, out_none },               /* the Game Gear's others under 3Eh */
};

/* The SC-3000's (MAME's sc3000_io): each device where its line is low, A7 the PSG, A6 the
 * VDP, A5 the keyboard's 8255 (A1-A0 its port); a read the devices' ANDed (none: FFh). */
#define SC_PSG      0x80u
#define SC_VDP      0x40u
#define SC_KEYBOARD 0x20u

static uint8_t in_sc(SmsMachine *m, uint8_t port)
{
    uint8_t value = 0xFF;
    if (!(port & SC_VDP)) {
        value &= in_vdp(m, port);
    }
    if (!(port & SC_KEYBOARD)) {
        value &= read_keyboard(m, port & 3u);
    }
    return value;
}

static void out_sc(SmsMachine *m, uint8_t port, uint8_t value)
{
    if (!(port & SC_PSG)) {
        out_psg(m, port, value);
    }
    if (!(port & SC_VDP)) {
        out_vdp(m, port, value);
    }
    if (!(port & SC_KEYBOARD)) {
        bool out;
        ppi_write(&m->ppi, port & 3u, value);
        out = (ppi_output(&m->ppi, 2) & PC_TAPE) != 0;
        if (out != m->tape_out) {
            m->tape_out = out;
            if (m->tape_recording) {
                sms_tape_rec_edge(&m->tape_rec, io_now(m));
            }
        }
    }
}

/* The SG-1000's by A7, A6 and A0 (MAME's sg1000_io, mirrored as its decoder does). */
static const struct Port SG_PORTS[8] = {
    { in_none, out_none }, { in_none, out_none },     /* 00h-3Fh */
    { in_none, out_psg }, { in_none, out_psg },       /* 40h-7Fh */
    { in_vdp, out_vdp }, { in_vdp, out_vdp },         /* 80h-BFh */
    { in_sg_dc, out_none }, { in_sg_dd, out_none },   /* C0h-FFh */
};

static const struct Port SC_PORTS[8] = {
    { in_sc, out_sc }, { in_sc, out_sc }, { in_sc, out_sc }, { in_sc, out_sc },
    { in_sc, out_sc }, { in_sc, out_sc }, { in_sc, out_sc }, { in_sc, out_sc },
};

/* ---- The ColecoVision's ports (D-127, MAME's coleco.cpp) ---- */

/* A controller's lines, each low while pressed (the others high but bit 7): the stick's
 * (up, right, down, left) and the left button; or the keypad's code and the right button. */
#define CV_LINES      0x7Fu
#define CV_BUTTON     0x40u
#define CV_CODE       0x0Fu

/* The stick's lines of a pad's SMS_PAD_UP, _DOWN, _LEFT, _RIGHT (bits 0-3): up 0, right 1,
 * down 2, left 3. */
static const uint8_t CV_STICK[16] = { 0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15 };

/* The keypad's code of each key (0-9, *, #); keys held together AND theirs. */
static const uint8_t CV_KEYS[SMS_KEYPAD_KEYS] = {
    0x0A, 0x0D, 0x07, 0x0C, 0x02, 0x03, 0x0E, 0x05, 0x01, 0x0B, 0x09, 0x06,
};

static uint8_t in_cv_controller(SmsMachine *m, uint8_t port)
{
    unsigned n = (port >> 1) & 1u, i;
    uint8_t pad = m->pad[n], code = CV_CODE;
    if (!m->keypad_mode) {
        uint8_t held = (uint8_t)(CV_STICK[pad & 0x0Fu] | ((pad & SMS_PAD_1) ? CV_BUTTON : 0u));
        return (uint8_t)(CV_LINES & ~held);
    }
    for (i = 0; i < SMS_KEYPAD_KEYS; i++) {
        if (m->keypad[n] & (1u << i)) {
            code &= CV_KEYS[i];
        }
    }
    return (uint8_t)((CV_LINES & ~(CV_CODE | ((pad & SMS_PAD_2) ? CV_BUTTON : 0u))) | code);
}

static void out_cv_keypad(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    (void)value;
    m->keypad_mode = true;
}

static void out_cv_stick(SmsMachine *m, uint8_t port, uint8_t value)
{
    (void)port;
    (void)value;
    m->keypad_mode = false;
}

/* The Super Game Module's (Opcode's): 50h the AY's register, 51h its data, 52h read; 53h
 * bit 0 its RAM at 2000h-7FFFh, 7Fh bit 1 low at 0000h-1FFFh. */
#define SGM_AY_SELECT 0x50u
#define SGM_AY_WRITE  0x51u
#define SGM_AY_READ   0x52u
#define SGM_UPPER     0x53u
#define SGM_LOWER     0x7Fu

static uint8_t in_sgm(SmsMachine *m, uint8_t port)
{
    return m->sgm && port == SGM_AY_READ ? ay_read(&m->ay) : 0xFFu;
}

static void out_sgm(SmsMachine *m, uint8_t port, uint8_t value)
{
    bool lower = m->sgm_lower, upper = m->sgm_upper;
    if (!m->sgm) {
        return;
    }
    switch (port) {
    case SGM_AY_SELECT: ay_select(&m->ay, value & 0x0Fu); break;
    case SGM_AY_WRITE:  ay_write(&m->ay, io_now(m), value); break;
    case SGM_UPPER:     upper = (value & 1u) != 0; break;
    case SGM_LOWER:     lower = !(value & 2u); break;
    default:            break;
    }
    if (lower != m->sgm_lower || upper != m->sgm_upper) {
        m->sgm_lower = lower;
        m->sgm_upper = upper;
        remap(m);
    }
}

/* By A7, A6 and A5: 00h-7Fh the Super Game Module's, then keypads, the VDP, sticks, the PSG
 * and the controllers. */
static const struct Port CV_PORTS[8] = {
    { in_sgm, out_sgm }, { in_sgm, out_sgm }, { in_sgm, out_sgm }, { in_sgm, out_sgm },
    { in_none, out_cv_keypad }, { in_vdp, out_vdp },
    { in_none, out_cv_stick }, { in_cv_controller, out_psg },
};

CORE_INLINE unsigned port_index(const SmsMachine *m, uint8_t port)
{
    if (m->coleco) {
        return port >> 5;
    }
    if (port < GG_MEMORY_CONTROL && m->model->gg_ports) {
        return port < SMS_GG_PORTS && gg_ports(m) ? PORT_GG : PORT_NONE;
    }
    return ((port >> 5) & 6u) | (port & 1u);
}

/* The device of port `port`, by the model's bus. */
CORE_INLINE const struct Port *port_of(const SmsMachine *m, uint8_t port)
{
    static const struct Port *const BUS[SMS_IO_COUNT] = { PORTS, SG_PORTS, SC_PORTS, CV_PORTS };
    return &BUS[m->model->io][port_index(m, port)];
}

static uint8_t on_in(void *user, Z80 *z, uint16_t port)
{
    SmsMachine *m = (SmsMachine *)user;
    uint8_t value = port_of(m, (uint8_t)port)->in(m, (uint8_t)port);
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
    port_of(m, (uint8_t)port)->out(m, (uint8_t)port, value);
    if (CORE_UNLIKELY(m->watch.ports)) {
        emu_watches_port(&m->watch, port, EMU_WATCH_WRITE);
    }
}

/* A port read without effects: the VDP's ports FFh (a read moves its address or clears its
 * status), the H counter as latched, DDh without latching it. */
static uint8_t peek_port(SmsMachine *m, uint8_t port)
{
    const struct Port *p = port_of(m, port);
    if (p->in == in_vdp || (p->in == in_sc && !(port & SC_VDP))) {
        return 0xFF;
    }
    if (p->in == in_h_counter) {
        return tms_h_counter(&m->vdp);
    }
    return p->in == in_dd ? read_dd(m, false) : p->in(m, port);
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
    m->coleco = sms_model_is_coleco(model);
    m->ram = m->system + SMS_BANK_SIZE;
    m->ram_mask = (uint16_t)(sms_model_ram_size(model) - 1u);
    m->phaser_port = -1;
    m->aim_x = m->aim_y = -1;
    memset(m->unmapped, 0xFF, sizeof m->unmapped);
    z80_watches_init(&m->watch, &m->z);
    m->watch.ram_mask = m->ram_mask;   /* the RAM mirrored in page 3 */
    memset(&bus, 0, sizeof bus);
    bus.user = m;
    bus.access = m->coleco ? on_cv_access : on_access;
    bus.in = on_in;
    bus.out = on_out;
    bus.int_ack = on_int_ack;
    bus.mark = on_mark;
    z80_init(&m->z, &bus);
    z80_map(&m->z, RAM_PAGE, m->ram, m->ram, true);   /* on_access maps each access's half */
    tms_init(&m->vdp, model->vdp, SMS_VDP_TICKS);
    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    emu_sound_init(&m->sound, &m->sched, model->cpu_hz);
    sn_init(&m->psg, sms_model_is_tms(model) ? SN_TI : SN_SEGA, &m->sound, model->cpu_hz, 1);
    if (m->coleco) {   /* the Super Game Module's (a source only where it can be: silent costs
                        * little) */
        ay_init(&m->ay, &m->sound, model->cpu_hz / 2u, model->cpu_hz, 1);
    }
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
    sms_machine_eject_tape(m);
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
    if (m->coleco) {
        ay_reset(&m->ay, now);
    }
    set_audio_control(m, 0);
    for (i = 0; i < SMS_MEDIA; i++) {
        if (m->media[i].rom != NULL) {
            sms_cart_reset(&m->media[i]);
        }
    }
    m->io_control = 0xFF;
    m->th = th_levels(m);
    memcpy(m->gg_reg, GG_POWER_ON, sizeof m->gg_reg);
    ppi_reset(&m->ppi, false);
    m->nmi_line = false;
    m->keypad_mode = false;
    m->cv_bank = 0;
    m->sgm_lower = m->sgm_upper = false;
    if (m->coleco) {
        cv_build_page0(m);
    }
    if (sms_model_is_tms(m->model)) {
        m->memory_control = MC_START_CARTRIDGE;   /* no memory control: the cartridge, from 0 */
    } else if (m->media[SMS_BIOS].rom != NULL) {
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
    memset(m->keys, 0, sizeof m->keys);
    memset(m->keypad, 0, sizeof m->keypad);
    memset(m->sgm_ram, 0, sizeof m->sgm_ram);
    m->reset_pressed = false;
    m->pause_pressed = false;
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

EmuStop sms_machine_run(SmsMachine *m, EmuTime until)
{
    EmuStop stop = EMU_STOP_TIME;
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
            stop = emu_stop_of(why == Z80_STOP_MARK, m->watch.hit);
            break;
        }
        rebase(m);
    }
    emu_sound_flush(&m->sound);
    return stop;
}

EmuStop sms_machine_run_frame(SmsMachine *m)
{
    return sms_machine_run(m, sms_machine_now(m) + sms_machine_frame_tstates(m));
}

void sms_machine_request_stop(SmsMachine *m)
{
    z80_request_stop(&m->z);
}

void sms_machine_set_pad(SmsMachine *m, unsigned port, uint8_t pressed)
{
    port %= SMS_PADS;
    if (port == 0 || !m->model->one_pad) {
        m->pad[port] = pressed;
    }
}

void sms_machine_set_phaser(SmsMachine *m, int port)
{
    m->phaser_port = (int8_t)(m->model->one_pad || sms_model_is_tms(m->model) ? -1 : port);
    m->aim_x = m->aim_y = -1;
}

void sms_machine_aim_phaser(SmsMachine *m, int x, int y)
{
    bool on = x >= 0 && y >= 0 && x < (int)TMS_PICTURE_WIDTH &&
              y < (int)sms_machine_picture_height(m);
    m->aim_x = on ? x : -1;
    m->aim_y = on ? y : -1;
}

void sms_machine_set_pause(SmsMachine *m, bool pressed)
{
    if (pressed && !m->pause_pressed && !gg_ports(m) && !m->coleco) {
        z80_nmi(&m->z);   /* as it goes down */
    }
    m->pause_pressed = pressed;
}

void sms_machine_set_keypad(SmsMachine *m, unsigned port, uint16_t held)
{
    m->keypad[port % SMS_PADS] = held;
}

void sms_machine_set_boot_font(SmsMachine *m, const uint8_t *rows)
{
    m->has_boot_font = rows != NULL && m->coleco;
    if (m->has_boot_font) {
        memcpy(m->boot_font, rows, SMS_BOOT_FONT);
    }
}

void sms_machine_set_sgm(SmsMachine *m, bool on)
{
    m->sgm = on && m->coleco;
}

void sms_machine_set_key(SmsMachine *m, SmsKey key, bool down)
{
    uint16_t line;
    if (!sms_model_has_keyboard(m->model) || key >= SMS_KEY_COUNT) {
        return;
    }
    if (key == SMS_KEY_RESET) {
        sms_machine_set_pause(m, down);
        return;
    }
    line = (uint16_t)(1u << (key % SMS_KEY_LINES));
    m->keys[key / SMS_KEY_LINES] = (uint16_t)(down ? m->keys[key / SMS_KEY_LINES] | line
                                                   : m->keys[key / SMS_KEY_LINES] & ~line);
}

/* ---- The SC-3000's tape ------------------------------------------------------------ */

/* The tape of a BIT file, or of a TZX file. */
static CoreStatus open_tape(const SmsMachine *m, Tape *tape, const uint8_t *data, size_t size,
                            bool bit, CoreError *error)
{
    uint8_t *tzx = NULL;
    size_t tzx_size = 0;
    CoreStatus status = CORE_STATUS_OK;
    memset(tape, 0, sizeof *tape);
    if (bit) {
        status = fmt_sc_bit_to_tzx(data, size, &tzx, &tzx_size, error);
    }
    if (status == CORE_STATUS_OK) {
        status = tape_open(tape, bit ? tzx : data, bit ? tzx_size : size, m->model->cpu_hz,
                           error);
    }
    core_free(tzx);
    if (status == CORE_STATUS_OK && tape->format != TAPE_TZX) {
        tape_close(tape);
        status = core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                "a Spectrum's TAP file, not an SC-3000 tape");
    }
    if (status == CORE_STATUS_OK) {
        tape->mode_48k = false;
    }
    return status;
}

CoreStatus sms_machine_insert_tape(SmsMachine *m, const uint8_t *data, size_t size, bool bit,
                                   CoreError *error)
{
    Tape tape;
    memset(&tape, 0, sizeof tape);
    if (size > 0) {
        CoreStatus status = open_tape(m, &tape, data, size, bit, error);
        if (status != CORE_STATUS_OK) {
            return status;
        }
    }
    sms_machine_eject_tape(m);
    m->tape = tape;
    if (bit || size == 0) {
        m->tape_recording = true;
        sms_tape_rec_init(&m->tape_rec, data, size, m->model->cpu_hz);
        m->tape_built = size;
    }
    return CORE_STATUS_OK;
}

void sms_machine_eject_tape(SmsMachine *m)
{
    tape_close(&m->tape);
    memset(&m->tape, 0, sizeof m->tape);
    if (m->tape_recording) {
        sms_tape_rec_fini(&m->tape_rec);
    }
    m->tape_recording = false;
    m->tape_built = 0;
}

/* The tape made again of its BIT file once bits were saved on it (stopped where it was). */
static void rebuild_tape(SmsMachine *m)
{
    Tape tape;
    size_t block = m->tape.cursor.block;
    if (!m->tape_recording || m->tape_rec.bits.len == m->tape_built ||
        open_tape(m, &tape, (const uint8_t *)m->tape_rec.bits.data, m->tape_rec.bits.len, true,
                  NULL) != CORE_STATUS_OK) {
        return;
    }
    m->tape_built = m->tape_rec.bits.len;
    tape_close(&m->tape);
    m->tape = tape;
    tape_seek(&m->tape, block);
}

void sms_machine_play_tape(SmsMachine *m, bool on)
{
    if (on && !m->tape.playing) {
        rebuild_tape(m);
        if (tape_loaded(&m->tape)) {
            tape_play(&m->tape, sms_machine_now(m));
        }
    } else if (!on && m->tape.playing) {
        tape_stop(&m->tape, sms_machine_now(m));
    }
}

void sms_machine_seek_tape(SmsMachine *m, size_t block)
{
    sms_machine_play_tape(m, false);
    rebuild_tape(m);
    if (tape_loaded(&m->tape)) {
        tape_seek(&m->tape, block);
    }
}

void sms_machine_move_tape(SmsMachine *to, SmsMachine *from)
{
    sms_machine_play_tape(from, false);
    sms_machine_eject_tape(to);
    to->tape = from->tape;
    to->tape_recording = from->tape_recording;
    to->tape_rec = from->tape_rec;
    to->tape_built = from->tape_built;
    memset(&from->tape, 0, sizeof from->tape);
    memset(&from->tape_rec, 0, sizeof from->tape_rec);
    from->tape_recording = false;
    if (tape_loaded(&to->tape)) {
        tape_seek(&to->tape, to->tape.cursor.block);   /* its time is the old machine's */
    }
}

const uint8_t *sms_machine_tape_bit(const SmsMachine *m, size_t *size)
{
    *size = m->tape_recording ? m->tape_rec.bits.len : 0u;
    return m->tape_recording ? (const uint8_t *)m->tape_rec.bits.data : NULL;
}

bool sms_machine_tape_saved(SmsMachine *m)
{
    return m->tape_recording && sms_tape_rec_take_changed(&m->tape_rec);
}

void sms_machine_set_sms_mode(SmsMachine *m, bool on)
{
    m->sms_mode = on && sms_model_is_gg(m->model);
    tms_set_chip(&m->vdp, m->sms_mode ? TMS_5378_SMS : m->model->vdp);
}

void sms_machine_screen_size(const SmsMachine *m, unsigned *width, unsigned *height)
{
    *width = m->model->lcd_width != 0 ? m->model->lcd_width : TMS_PICTURE_WIDTH;
    *height = m->model->lcd_height != 0 ? m->model->lcd_height : sms_machine_picture_height(m);
}

#define SQUEEZE_WIDTH 240u      /* the picture's columns the Master System mode shows */
#define SQUEEZE_LINES 216u      /* its lines */

CORE_STATIC_ASSERT(SQUEEZE_WIDTH * 2u / 3u == 160u && SQUEEZE_LINES * 2u / 3u == 144u,
                   squeeze_fills_the_lcd);

/* Picture row `row`'s columns from `x` squeezed three into two (`width` of them, even). */
static void squeeze_row(const Tms9918 *vdp, unsigned x, int row, uint32_t *out, unsigned width)
{
    uint32_t in[SQUEEZE_WIDTH];
    unsigned i;
    if (row < 0 || row >= (int)tms_picture_rows(vdp)) {
        memset(out, 0, width * sizeof *out);
        return;
    }
    tms_picture_rgb_area(vdp, x, (unsigned)row, width / 2u * 3u, 1, in, 0);
    for (i = 0; i < width / 2u; i++) {
        const uint32_t *p = in + 3u * i;
        out[2u * i] = (p[0] & 0xFFFF00u) | (p[1] & 0xFFu);
        out[2u * i + 1u] = (p[1] & 0xFF0000u) | (p[2] & 0xFFFFu);
    }
}

/* A channel's level (at `shift`) of four rows weighed 1, 2, 2, 1. */
CORE_INLINE uint32_t blend(const uint32_t *const r[4], unsigned i, unsigned shift)
{
    uint32_t sum = (r[0][i] >> shift & 0xFFu) + 2u * (r[1][i] >> shift & 0xFFu) +
                   2u * (r[2][i] >> shift & 0xFFu) + (r[3][i] >> shift & 0xFFu);
    return sum / 6u << shift;
}

/* The Master System mode's LCD: picture lines kept squeezed in a ring of four (a line's
 * index & 3), each read once. */
static void render_squeezed(const SmsMachine *m, uint32_t *pixels, int stride)
{
    const Tms9918 *vdp = &m->vdp;
    unsigned width = m->model->lcd_width, height = m->model->lcd_height, y, i;
    unsigned x = TMS_ACTIVE_COLUMN + (256u - SQUEEZE_WIDTH) / 2u;
    int top = (int)(vdp->layout.top + vdp->layout.active / 2u - SQUEEZE_LINES / 2u);
    int have = top - 2;                 /* the last line squeezed */
    uint32_t ring[4][SQUEEZE_WIDTH * 2u / 3u];
    for (y = 0; y < height; y++) {
        int first = top + 3 * (int)(y / 2u) + (int)(y & 1u) - 1;
        const uint32_t *r[4];
        uint32_t *out = pixels + (size_t)y * (size_t)stride;
        for (; have < first + 3; have++) {
            squeeze_row(vdp, x, have + 1, ring[(have + 1) & 3], width);
        }
        for (i = 0; i < 4u; i++) {
            r[i] = ring[(first + (int)i) & 3];
        }
        for (i = 0; i < width; i++) {
            out[i] = blend(r, i, 16) | blend(r, i, 8) | blend(r, i, 0);
        }
    }
}

void sms_machine_render(const SmsMachine *m, uint32_t *pixels, int stride)
{
    const SmsModel *model = m->model;
    if (m->sms_mode) {
        render_squeezed(m, pixels, stride);
    } else if (model->lcd_width == 0) {
        tms_picture_rgb_area(&m->vdp, 0, 0, TMS_PICTURE_WIDTH, sms_machine_picture_height(m),
                             pixels, stride);
    } else {
        tms_picture_rgb_area(&m->vdp, TMS_ACTIVE_COLUMN + (256u - model->lcd_width) / 2u,
                             m->vdp.layout.top + (m->vdp.layout.active - model->lcd_height) / 2u,
                             model->lcd_width, model->lcd_height, pixels, stride);
    }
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
    if (m->coleco) {
        cv_base(m, address, &write);
    } else if (page == RAM_PAGE) {
        write = (m->memory_control & SMS_MC_RAM) ? NULL : ram_page(m, address);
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
    port_of(m, (uint8_t)port)->out(m, (uint8_t)port, value);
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
