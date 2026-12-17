/*
 * emu/hg51b/hg51b.c - Hitachi's HG51B S169 (see hg51b.h).
 */
#include "emu/hg51b/hg51b.h"

#include <stddef.h>
#include <string.h>

#define M24 0xFFFFFFu
#define M15 0x7FFFu

static const uint8_t SHIFTS[4] = { 0, 1, 8, 16 };

/* ---- Time and the bus ----------------------------------------------------------------- */

/* `clocks` on; a delayed access done when its wait is over. */
static void step(Hg51b *h, unsigned clocks)
{
    h->t += clocks;
    if (!h->bus_enable) {
        return;
    }
    if (h->bus_pending > clocks) {
        h->bus_pending = (uint8_t)(h->bus_pending - clocks);
        return;
    }
    h->bus_enable = false;
    h->bus_pending = 0;
    if (h->bus_reading) {
        h->bus_reading = false;
        h->mdr = h->bus.read(h->bus.user, h->bus_address);
    }
    if (h->bus_writing) {
        h->bus_writing = false;
        h->bus.write(h->bus.user, h->bus_address, (uint8_t)h->mdr);
    }
}

static unsigned wait_of(const Hg51b *h, uint32_t address)
{
    switch (h->bus.area(h->bus.user, address & M24)) {
    case HG51B_ROM: return 1u + h->wait_rom;
    case HG51B_RAM: return 1u + h->wait_ram;
    default: return 0;
    }
}

static void halt(Hg51b *h)
{
    h->halt = true;
    if (!h->irq_off) {
        h->i = true;
        if (!h->irq_line) {
            h->irq_line = true;
            h->irq_t = h->t;
        }
    }
}

/* The program page at PB in the cache: kept if there, else loaded into the page not locked;
 * false when both are locked. */
static bool cache(Hg51b *h)
{
    uint32_t address = (h->cache_base + (uint32_t)h->pb * 512u) & M24;
    unsigned i;
    if (!h->cache_preload) {
        if (h->cache_address[h->cache_page] == address) {
            h->cache_enable = false;
            return true;
        }
        h->cache_page = !h->cache_page;
        if (h->cache_address[h->cache_page] == address) {
            h->cache_enable = false;
            return true;
        }
        if (h->cache_lock[h->cache_page]) {
            h->cache_page = !h->cache_page;
        }
        if (h->cache_lock[h->cache_page]) {
            h->cache_enable = false;
            return false;
        }
    }
    h->cache_preload = false;
    h->cache_address[h->cache_page] = address;
    for (i = 0; i < 256u; i++) {
        uint16_t word;
        step(h, wait_of(h, address));
        word = h->bus.read(h->bus.user, address);
        address = (address + 1u) & M24;
        step(h, wait_of(h, address));
        word = (uint16_t)(word | h->bus.read(h->bus.user, address) << 8);
        address = (address + 1u) & M24;
        h->program[h->cache_page][i] = word;
    }
    h->cache_enable = false;
    return true;
}

/* The program counter on: past a page's end, the second page from P (halted past it). */
static void advance(Hg51b *h)
{
    if (++h->pc != 0) {
        return;
    }
    if (h->cache_page) {
        halt(h);
        return;
    }
    h->cache_page = true;
    if (h->cache_lock[1]) {
        halt(h);
        return;
    }
    h->pb = h->p;
    if (!cache(h)) {
        halt(h);
    }
}

static void dma(Hg51b *h)
{
    unsigned offset;
    for (offset = 0; offset < h->dma_length; offset++) {
        uint32_t source = (h->dma_source + offset) & M24, target = (h->dma_target + offset) & M24;
        unsigned from = h->bus.area(h->bus.user, source), to = h->bus.area(h->bus.user, target);
        uint8_t value;
        if (from == to && from != HG51B_OTHER) {   /* ROM to ROM, RAM to RAM: it locks up */
            h->lock = true;
            return;
        }
        step(h, wait_of(h, source));
        value = h->bus.read(h->bus.user, source);
        step(h, wait_of(h, target));
        h->bus.write(h->bus.user, target, value);
    }
    h->dma_enable = false;
}

/* ---- Registers ------------------------------------------------------------------------- */

/* The constants at 50h-5Fh. */
static const uint32_t CONSTANTS[16] = {
    0x000000u, 0xFFFFFFu, 0x00FF00u, 0xFF0000u, 0x00FFFFu, 0xFFFF00u, 0x800000u, 0x7FFFFFu,
    0x008000u, 0x007FFFu, 0xFF7FFFu, 0xFFFF7Fu, 0x010000u, 0xFEFFFFu, 0x000100u, 0x00FEFFu,
};

/* A delayed access to MAR's address, by the ROM's or the RAM's wait. */
static void start_access(Hg51b *h, bool ram, bool writing)
{
    h->bus_enable = true;
    h->bus_reading = !writing;
    h->bus_writing = writing;
    h->bus_pending = ram ? h->wait_ram : h->wait_rom;
    h->bus_address = h->mar;
}

static uint32_t read_register(Hg51b *h, unsigned reg)
{
    reg &= 0x7Fu;
    if (reg >= 0x60u) {
        return h->gpr[reg & 15u];
    }
    if (reg >= 0x50u) {
        return CONSTANTS[reg & 15u];
    }
    switch (reg) {
    case 0x01: return (uint32_t)(h->mul >> 24) & M24;
    case 0x02: return (uint32_t)h->mul & M24;
    case 0x03: return h->mdr;
    case 0x08: return h->rom;
    case 0x0C: return h->ram;
    case 0x13: return h->mar;
    case 0x1C: return h->dpr;
    case 0x20: return h->pc;
    case 0x28: return h->p;
    case 0x2E: case 0x2F: start_access(h, reg == 0x2Fu, false); return 0;
    default: return 0;
    }
}

static void write_register(Hg51b *h, unsigned reg, uint32_t value)
{
    reg &= 0x7Fu;
    value &= M24;
    if (reg >= 0x60u) {
        h->gpr[reg & 15u] = value;
        return;
    }
    switch (reg) {
    case 0x01: h->mul = (h->mul & M24) | (uint64_t)value << 24; break;
    case 0x02: h->mul = (h->mul & ((uint64_t)M24 << 24)) | value; break;
    case 0x03: h->mdr = value; break;
    case 0x08: h->rom = value; break;
    case 0x0C: h->ram = value; break;
    case 0x13: h->mar = value; break;
    case 0x1C: h->dpr = value; break;
    case 0x20: h->pc = (uint8_t)value; break;
    case 0x28: h->p = (uint16_t)(value & M15); break;
    case 0x2E: case 0x2F: start_access(h, reg == 0x2Fu, true); break;
    default: break;
    }
}

/* ---- The ALU --------------------------------------------------------------------------- */

static uint32_t logic_flags(Hg51b *h, uint32_t x)
{
    x &= M24;
    h->n = (x & 0x800000u) != 0;
    h->z = x == 0;
    return x;
}

static uint32_t add(Hg51b *h, uint32_t x, uint32_t y)
{
    uint32_t z = x + y;
    h->n = (z & 0x800000u) != 0;
    h->z = (z & M24) == 0;
    h->c = z > M24;
    h->v = (~(x ^ y) & (x ^ z) & 0x800000u) != 0;
    return z & M24;
}

static uint32_t sub(Hg51b *h, uint32_t x, uint32_t y)
{
    int32_t z = (int32_t)x - (int32_t)y;
    h->n = (z & 0x800000) != 0;
    h->z = (z & (int32_t)M24) == 0;
    h->c = z >= 0;
    h->v = (~(x ^ y) & (x ^ (uint32_t)z) & 0x800000u) != 0;
    return (uint32_t)z & M24;
}

static int32_t signed24(uint32_t x)
{
    return (int32_t)(x << 8) >> 8;
}

/* A shift's or rotation's result (`s` above 24: none). */
static uint32_t shift(Hg51b *h, unsigned kind, unsigned s)
{
    uint32_t a = h->a;
    s &= 31u;
    if (s > 24u) {
        s = 0;
    }
    switch (kind) {
    case 0: a >>= s; break;                                           /* SHR */
    case 1: a = (uint32_t)(signed24(a) >> s); break;                  /* ASR */
    case 2: a = s == 0 ? a : (a >> s | a << (24u - s)); break;        /* ROR */
    default: a <<= s; break;                                          /* SHL */
    }
    return logic_flags(h, a);
}

/* The two-operand group (8xh-Bxh): `op`'s kind, A shifted, a register or an immediate. */
static void alu(Hg51b *h, unsigned kind, uint16_t op)
{
    uint32_t a = (h->a << SHIFTS[(op >> 8) & 3u]) & M24;
    uint32_t y = (op & 0x400u) ? (uint32_t)(op & 0xFFu) : read_register(h, op);
    switch (kind) {
    case 0: h->a = add(h, a, y); break;                       /* ADD */
    case 1: h->a = sub(h, y, a); break;                       /* SUBR */
    case 2: h->a = sub(h, a, y); break;                       /* SUB */
    case 3:                                                   /* MUL (A unshifted) */
        h->mul = (uint64_t)((int64_t)signed24(h->a) * signed24(y)) & 0xFFFFFFFFFFFFull;
        break;
    case 4: h->a = logic_flags(h, ~a ^ y); break;             /* XNOR */
    case 5: h->a = logic_flags(h, a ^ y); break;              /* XOR */
    case 6: h->a = logic_flags(h, a & y); break;              /* AND */
    default: h->a = logic_flags(h, a | y); break;             /* OR */
    }
}

/* ---- Instructions ---------------------------------------------------------------------- */

static void push(Hg51b *h)
{
    memmove(&h->stack[1], &h->stack[0], 7u * sizeof h->stack[0]);
    h->stack[0] = ((uint32_t)h->pb << 8 | h->pc) & 0x7FFFFFu;
}

static void pull(Hg51b *h)
{
    uint32_t pc = h->stack[0];
    memmove(&h->stack[0], &h->stack[1], 7u * sizeof h->stack[0]);
    h->stack[7] = 0;
    h->pb = (uint16_t)((pc >> 8) & M15);
    h->pc = (uint8_t)pc;
}

/* The condition of a jump or call by bits 10-12 (0: always; Z, C, N, V). */
static bool condition(const Hg51b *h, unsigned which)
{
    switch (which) {
    case 0: return true;
    case 1: return h->z;
    case 2: return h->c;
    case 3: return h->n;
    default: return h->v;
    }
}

static uint16_t data_ram_address(uint32_t address)
{
    address &= 0xFFFu;
    return (uint16_t)(address >= 0xC00u ? address - 0x400u : address);
}

static void execute(Hg51b *h, uint16_t op)
{
    unsigned group = op >> 10, low = (op >> 8) & 3u;
    switch (group) {
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x06:            /* JMP */
        if (condition(h, group - 2u)) {
            if (op & 0x200u) {
                h->pb = h->p;
            }
            h->pc = (uint8_t)op;
            step(h, 2);
        }
        break;
    case 0x07:                                                        /* WAIT */
        if (h->bus_enable) {
            step(h, h->bus_pending);
        }
        break;
    case 0x09: {                                                      /* SKIP V, C, Z, N */
        static const unsigned FLAG[4] = { 4, 2, 1, 3 };
        if (condition(h, FLAG[low]) == ((op & 1u) != 0)) {
            advance(h);
            step(h, 1);
        }
        break;
    }
    case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E:            /* JSR */
        if (condition(h, group - 0x0Au)) {
            push(h);
            if (op & 0x200u) {
                h->pb = h->p;
            }
            h->pc = (uint8_t)op;
            step(h, 2);
        }
        break;
    case 0x0F: pull(h); step(h, 2); break;                            /* RTS */
    case 0x10: h->mar = (h->mar + 1u) & M24; break;                   /* INC MAR */
    case 0x12: case 0x13: {                                           /* CMPR */
        uint32_t y = group == 0x13 ? (uint32_t)(op & 0xFFu) : read_register(h, op);
        sub(h, y, (h->a << SHIFTS[low]) & M24);
        break;
    }
    case 0x14: case 0x15: {                                           /* CMP */
        uint32_t y = group == 0x15 ? (uint32_t)(op & 0xFFu) : read_register(h, op);
        sub(h, (h->a << SHIFTS[low]) & M24, y);
        break;
    }
    case 0x16:
        if (low == 1u) {                                              /* SXB */
            h->a = logic_flags(h, (uint32_t)(int32_t)(int8_t)h->a);
        } else if (low == 2u) {                                       /* SXW */
            h->a = logic_flags(h, (uint32_t)(int32_t)(int16_t)h->a);
        }
        break;
    case 0x18:
        switch (low) {
        case 0: h->a = read_register(h, op); break;                   /* LD A,reg */
        case 1: h->mdr = read_register(h, op); break;                 /* LD MDR,reg */
        case 2: h->mar = read_register(h, op); break;                 /* LD MAR,reg */
        default: h->p = (uint16_t)(h->gpr[op & 15u] & M15); break;    /* LD P,Rn */
        }
        break;
    case 0x19:
        switch (low) {
        case 0: h->a = op & 0xFFu; break;
        case 1: h->mdr = op & 0xFFu; break;
        case 2: h->mar = op & 0xFFu; break;
        default: h->p = op & 0xFFu; break;
        }
        break;
    case 0x1A: case 0x1B:                                             /* RDRAM */
        if (low != 3u) {
            uint32_t at = group == 0x1A ? h->a : h->dpr + (op & 0xFFu);
            unsigned bit = low * 8u;
            h->ram = (h->ram & ~(0xFFu << bit)) |
                     (uint32_t)h->data_ram[data_ram_address(at)] << bit;
        }
        break;
    case 0x1C: h->rom = h->data_rom[h->a & 0x3FFu]; break;            /* RDROM A */
    case 0x1D: h->rom = h->data_rom[op & 0x3FFu]; break;              /* RDROM imm */
    case 0x1F:
        if (low == 0) {                                               /* LD PL,imm */
            h->p = (uint16_t)((h->p & 0x7F00u) | (op & 0xFFu));
        } else if (low == 1u) {                                       /* LD PH,imm */
            h->p = (uint16_t)((h->p & 0x00FFu) | (op & 0x7Fu) << 8);
        }
        break;
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
    case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F:
        alu(h, (group - 0x20u) >> 1, op);
        break;
    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: {
        unsigned s = (group & 1u) ? (op & 31u) : read_register(h, op);
        h->a = shift(h, (group - 0x30u) >> 1, s);
        break;
    }
    case 0x38:
        if (low < 2u) {                                               /* ST reg,A / MDR */
            write_register(h, op, low == 0 ? h->a : h->mdr);
        }
        break;
    case 0x3A: case 0x3B:                                             /* WRRAM */
        if (low != 3u) {
            uint32_t at = group == 0x3A ? h->a : h->dpr + (op & 0xFFu);
            h->data_ram[data_ram_address(at)] = (uint8_t)(h->ram >> (low * 8u));
        }
        break;
    case 0x3C: {                                                      /* SWAP A,Rn */
        uint32_t a = h->a;
        h->a = h->gpr[op & 15u];
        h->gpr[op & 15u] = a;
        break;
    }
    case 0x3E: h->a = 0; h->p = 0; h->ram = 0; h->dpr = 0; break;     /* CLEAR */
    case 0x3F: halt(h); break;                                        /* HALT */
    default: break;                                                   /* NOP and the rest */
    }
}

/* ---- Running ----------------------------------------------------------------------------- */

void hg51b_init(Hg51b *h, const Hg51bBus *bus, const uint8_t *data_rom)
{
    unsigned i;
    memset(h, 0, sizeof *h);
    h->bus = *bus;
    for (i = 0; i < HG51B_DATA_ROM; i++) {
        h->data_rom[i] = data_rom[i * 3u] | (uint32_t)data_rom[i * 3u + 1u] << 8 |
                         (uint32_t)data_rom[i * 3u + 2u] << 16;
    }
    hg51b_power(h);
}

void hg51b_power(Hg51b *h)
{
    uint64_t t = h->t;
    size_t keep = offsetof(Hg51b, pb);
    memset((uint8_t *)h + keep, 0, sizeof *h - keep);
    h->t = t;
    h->halt = true;
    h->one_rom = true;
    h->wait_rom = h->wait_ram = 3;
}

bool hg51b_busy(const Hg51b *h)
{
    return h->cache_enable || h->dma_enable || h->bus_pending != 0;
}

bool hg51b_running(const Hg51b *h)
{
    return hg51b_busy(h) || !h->halt;
}

/* Whether it is stopped from running its program (locked, suspended, loading its cache, in
 * a DMA, halted). */
static bool stalled(const Hg51b *h)
{
    return h->lock || h->suspend || h->cache_enable || h->dma_enable || h->halt;
}

void hg51b_run(Hg51b *h, uint64_t limit)
{
    while (h->t < limit) {
        if (!stalled(h)) {
            /* the program: on while the cache's page holds PB's code (as ares checks before
             * each instruction; a far jump, a return, a page's end can change it) */
            if (!cache(h)) {
                halt(h);
                continue;
            }
            do {
                uint16_t op = h->program[h->cache_page][h->pc];
                if (h->pc != 0xFFu) {
                    h->pc++;
                } else {
                    advance(h);
                }
                if (h->bus_enable) {
                    step(h, 1);
                } else {
                    h->t++;
                }
                execute(h, op);
                if (h->cache_address[h->cache_page] !=
                    ((h->cache_base + (uint32_t)h->pb * 512u) & M24)) {
                    break;
                }
            } while (h->t < limit && !stalled(h));
        } else if (h->suspend && h->suspend_clocks != 0 && !h->lock) {
            step(h, h->suspend_clocks);
            h->suspend_clocks = 0;
            h->suspend = false;
        } else if (h->lock || h->suspend || !(h->cache_enable || h->dma_enable)) {
            if (!h->bus_enable) {   /* locked, suspended until resumed, halted */
                h->t = limit;
            } else {
                step(h, 1);
            }
        } else if (h->cache_enable) {
            cache(h);
        } else {
            dma(h);
        }
    }
}

/* ---- The interface ----------------------------------------------------------------------- */

static uint8_t byte_of(uint32_t value, unsigned n)
{
    return (uint8_t)(value >> (n * 8u));
}

static uint32_t with_byte(uint32_t value, unsigned n, uint8_t b)
{
    return (value & ~(0xFFu << (n * 8u))) | (uint32_t)b << (n * 8u);
}

static bool is_gpr(unsigned reg)
{
    return (reg >= 0x380u && reg <= 0x3AFu) || (reg >= 0x3C0u && reg <= 0x3EFu);
}

uint8_t hg51b_read_io(const Hg51b *h, unsigned reg)
{
    reg &= 0x3FFu;
    if (reg >= 0x360u && reg <= 0x37Fu) {
        return h->vector[reg & 31u];
    }
    if (is_gpr(reg)) {
        return byte_of(h->gpr[(reg & 0x3Fu) / 3u], (reg & 0x3Fu) % 3u);
    }
    switch (reg) {
    case 0x340: case 0x341: case 0x342: return byte_of(h->dma_source, reg - 0x340u);
    case 0x343: case 0x344: return byte_of(h->dma_length, reg - 0x343u);
    case 0x345: case 0x346: case 0x347: return byte_of(h->dma_target, reg - 0x345u);
    case 0x348: return h->cache_page;
    case 0x349: case 0x34A: case 0x34B: return byte_of(h->cache_base, reg - 0x349u);
    case 0x34C: return (uint8_t)(h->cache_lock[0] | h->cache_lock[1] << 1);
    case 0x34D: case 0x34E: return byte_of(h->cache_pb, reg - 0x34Du);
    case 0x34F: return h->cache_pc;
    case 0x350: return (uint8_t)(h->wait_ram | h->wait_rom << 4);
    case 0x351: return h->irq_off;
    case 0x352: return h->one_rom;
    case 0x353: case 0x354: case 0x355: case 0x356: case 0x357: case 0x359: case 0x35B:
    case 0x35C: case 0x35D: case 0x35E: case 0x35F:
        return (uint8_t)(h->suspend | h->i << 1 | hg51b_running(h) << 6 | hg51b_busy(h) << 7);
    default: return 0;
    }
}

void hg51b_write_io(Hg51b *h, unsigned reg, uint8_t value)
{
    reg &= 0x3FFu;
    if (reg >= 0x360u && reg <= 0x37Fu) {
        h->vector[reg & 31u] = value;
        return;
    }
    if (is_gpr(reg)) {
        uint32_t *g = &h->gpr[(reg & 0x3Fu) / 3u];
        *g = with_byte(*g, (reg & 0x3Fu) % 3u, value);
        return;
    }
    if (reg >= 0x355u && reg <= 0x35Cu) {   /* suspend: until resumed, or 32-224 clocks */
        h->suspend = true;
        h->suspend_clocks = (uint8_t)((reg - 0x355u) * 32u);
        return;
    }
    switch (reg) {
    case 0x340: case 0x341: case 0x342:
        h->dma_source = with_byte(h->dma_source, reg - 0x340u, value);
        break;
    case 0x343: case 0x344:
        h->dma_length = (uint16_t)with_byte(h->dma_length, reg - 0x343u, value);
        break;
    case 0x345: case 0x346: case 0x347:
        h->dma_target = with_byte(h->dma_target, reg - 0x345u, value);
        if (reg == 0x347u && h->halt) {
            h->dma_enable = true;
        }
        break;
    case 0x348:
        h->cache_page = (value & 1u) != 0;
        if (h->halt) {
            h->pb = h->cache_pb;
            h->cache_preload = true;
            h->cache_enable = true;
        }
        break;
    case 0x349: case 0x34A: case 0x34B:
        h->cache_base = with_byte(h->cache_base, reg - 0x349u, value);
        break;
    case 0x34C:
        h->cache_lock[0] = (value & 1u) != 0;
        h->cache_lock[1] = (value & 2u) != 0;
        break;
    case 0x34D: case 0x34E:
        h->cache_pb = (uint16_t)(with_byte(h->cache_pb, reg - 0x34Du, value) & M15);
        break;
    case 0x34F:
        h->cache_pc = value;
        if (h->halt) {
            h->halt = false;
            h->pb = h->cache_pb;
            h->pc = h->cache_pc;
        }
        break;
    case 0x350:
        h->wait_ram = value & 7u;
        h->wait_rom = (value >> 4) & 7u;
        break;
    case 0x351:
        h->irq_off = (value & 1u) != 0;
        if (h->irq_off) {
            h->i = false;
            h->irq_line = false;
        }
        break;
    case 0x352: h->one_rom = (value & 1u) != 0; break;
    case 0x353: h->lock = false; h->halt = true; break;
    case 0x35D: h->suspend = false; break;
    case 0x35E: h->i = false; break;   /* the CPU's IRQ stays */
    default: break;
    }
}
