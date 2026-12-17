/*
 * emu/md/md_debug.c - The Mega Drive as a debug target (see md_debug.h).
 */
#include "emu/md/md_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define CPU_SIZE    0x1000000u
#define WRAM_WINDOW 16u          /* the work RAM: its 64 KB mirrored */
#define ROM_WINDOW  19u          /* the ROM: the mapper's 512 KB windows */
#define CRAM_SIZE   (2u * MD_CRAM_COLORS)
#define VSRAM_SIZE  (2u * MD_VSRAM_WORDS)
#define Z80_SIZE    0x10000u
#define VIEW_68000  1u           /* view bits */
#define VIEW_Z80    2u
#define VIEW_BOTH   3u

struct MdDebug {
    M68kDebug  m68k;      /* first: the target's user; CPU 0 */
    Z80Debug   z80;       /* CPU 1 */
    MdMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[MD_REG_COUNT] = {
    M68K_DEBUG_REGISTERS,
    { "MODE1", 8, RDP_REG_CONTROL }, { "MODE2", 8, RDP_REG_CONTROL },
    { "MODE3", 8, RDP_REG_CONTROL }, { "MODE4", 8, RDP_REG_CONTROL },
    { "CYCLE", 64, RDP_REG_CONTROL }, { "FRAME", 64, RDP_REG_CONTROL },
    { "LINE", 16, RDP_REG_CONTROL },
    Z80_DEBUG_REGISTERS,
};

/* The 68000's, the VDP's registers whole and their bits (as Sega's manual names them), the
 * counters (in both views), the Z80's. */
#define MACHINE_FIELD(name, reg, bit, width) { name, reg, bit, width, VIEW_BOTH }
static const RdpField FIELDS[] = {
    M68K_DEBUG_FIELDS,
    MACHINE_FIELD("MODE1", MD_REG_MODE1, 0, 8), MACHINE_FIELD("IE1", MD_REG_MODE1, 4, 1),
    MACHINE_FIELD("MODE2", MD_REG_MODE2, 0, 8), MACHINE_FIELD("DISP", MD_REG_MODE2, 6, 1),
    MACHINE_FIELD("IE0", MD_REG_MODE2, 5, 1),   MACHINE_FIELD("M1", MD_REG_MODE2, 4, 1),
    MACHINE_FIELD("M2", MD_REG_MODE2, 3, 1),
    MACHINE_FIELD("MODE3", MD_REG_MODE3, 0, 8),
    MACHINE_FIELD("MODE4", MD_REG_MODE4, 0, 8), MACHINE_FIELD("RS1", MD_REG_MODE4, 0, 1),
    MACHINE_FIELD("SHI", MD_REG_MODE4, 3, 1),
    MACHINE_FIELD("CYCLE", MD_REG_CYCLE, 0, 64), MACHINE_FIELD("FRAME", MD_REG_FRAME, 0, 64),
    MACHINE_FIELD("LINE", MD_REG_LINE, 0, 16),
    Z80_DEBUG_FIELDS_IN(MD_REG_Z80, VIEW_Z80),
};

static const RdpFlag FLAGS[] = {
    M68K_DEBUG_FLAGS_IN(VIEW_68000),
    Z80_DEBUG_FLAGS_IN(MD_REG_Z80, VIEW_Z80),
};

static const RdpView VIEWS[] = {
    { "68000", RDP_ALWAYS, 0, 0 },
    { "Z80", RDP_ALWAYS, 0, 1 },
};

static const RdpPointer POINTERS[] = {
    M68K_DEBUG_POINTERS_IN(VIEW_68000),
    Z80_DEBUG_POINTERS_IN(MD_REG_Z80, MD_SPACE_Z80, VIEW_Z80),
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 24, 0, 0, 0 }, { "wram", 0, 16, 0, 0, WRAM_WINDOW },
    { "rom", 0, 24, 0, 0, ROM_WINDOW }, { "sram", 0, 20, 0, 0, 0 },
    { "vram", 0, 16, 0, 0, 0 },   { "cram", 0, 7, 0, 0, 0 },
    { "vsram", 0, 7, 0, 0, 0 },   { "zram", 0, 13, 0, 0, 0 },
    { "z80", 0, 16, 0, 0, 0 },
};

static const RdpDescription DESCRIPTION = {
    "md", "68000", M68K_DEBUG_CAN,
    REGISTERS, MD_REG_COUNT,
    FLAGS, (unsigned)CORE_ARRAY_COUNT(FLAGS),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    VIEWS, (unsigned)CORE_ARRAY_COUNT(VIEWS),
    POINTERS, (unsigned)CORE_ARRAY_COUNT(POINTERS),
};

/* ---- Registers -------------------------------------------------------------- */

/* The VDP's registers after the 68000's: their numbers. */
static const uint8_t MODES[] = { 0, 1, 11, 12 };

static void read_registers(void *user, RdpValue *values)
{
    const MdMachine *m = ((MdDebug *)user)->m;
    EmuTime now = md_machine_now(m);
    unsigned i;
    m68k_debug_read_registers(&m->cpu, values);
    for (i = 0; i < CORE_ARRAY_COUNT(MODES); i++) {
        values[MD_REG_MODE1 + i] = rdp_value_of(m->vdp.reg[MODES[i]]);
    }
    values[MD_REG_CYCLE] = rdp_value_of(now);
    values[MD_REG_FRAME] = rdp_value_of(m->frames);
    values[MD_REG_LINE] = rdp_value_of((now - m->frame_start) / MD_LINE);
    z80_debug_read_registers(&m->z80, values + MD_REG_Z80);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    MdMachine *m = ((MdDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    unsigned mode = index - MD_REG_MODE1;
    if (index < M68K_DEBUG_REG_COUNT) {
        return m68k_debug_write_register(&m->cpu, index, value);
    }
    if (index >= MD_REG_Z80) {
        return z80_debug_write_register(&m->z80, index - MD_REG_Z80, value);
    }
    if (mode >= CORE_ARRAY_COUNT(MODES) || value > 0xFFu) {
        return false;
    }
    md_vdp_set_register(m, MODES[mode], (uint8_t)value, md_machine_now(m));
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

static uint32_t space_size(const MdMachine *m, unsigned space)
{
    switch (space) {
    case MD_SPACE_MEMORY: return CPU_SIZE;
    case MD_SPACE_WRAM:   return MD_WRAM_SIZE;
    case MD_SPACE_ROM:    return m->cart.rom != NULL ? m->cart.rom_size : 0u;
    case MD_SPACE_SRAM:   return m->cart.sram != NULL ? m->cart.sram_size : 0u;
    case MD_SPACE_VRAM:   return MD_VRAM_SIZE;
    case MD_SPACE_CRAM:   return CRAM_SIZE;
    case MD_SPACE_VSRAM:  return VSRAM_SIZE;
    case MD_SPACE_ZRAM:   return MD_ZRAM_SIZE;
    case MD_SPACE_Z80:    return Z80_SIZE;
    default:              return 0u;
    }
}

static bool in_space(const MdMachine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

/* A byte of a table of words, high byte first. */
static uint8_t word_byte(const uint16_t *words, uint32_t a)
{
    return (uint8_t)(words[a >> 1] >> ((a & 1u) ? 0u : 8u));
}

static uint8_t read_byte(const MdMachine *m, unsigned space, uint32_t a)
{
    switch (space) {
    case MD_SPACE_WRAM:  return m->wram[a];
    case MD_SPACE_ROM:   return m->cart.rom[a];
    case MD_SPACE_SRAM:  return m->cart.sram[a];
    case MD_SPACE_VRAM:  return m->vdp.vram[a];
    case MD_SPACE_CRAM:  return word_byte(m->vdp.cram, a);
    case MD_SPACE_VSRAM: return word_byte(m->vdp.vsram, a);
    case MD_SPACE_ZRAM:  return m->zram[a];
    case MD_SPACE_Z80:   return md_z80_peek(m, (uint16_t)a);
    default:             return md_machine_peek(m, a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    const MdMachine *m = ((MdDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(m, at->space, (uint32_t)(at->offset + i));
    }
    return true;
}

static void write_byte(MdMachine *m, unsigned space, uint32_t a, uint8_t value)
{
    EmuTime now = md_machine_now(m);
    switch (space) {
    case MD_SPACE_WRAM:  m->wram[a] = value; break;
    case MD_SPACE_ROM:   m->cart.rom[a] = value; break;
    case MD_SPACE_SRAM:  m->cart.sram[a] = value; break;
    case MD_SPACE_VRAM:  md_vdp_poke(m, MD_VDP_VRAM, a, value, now); break;
    case MD_SPACE_CRAM:  md_vdp_poke(m, MD_VDP_CRAM, a, value, now); break;
    case MD_SPACE_VSRAM: md_vdp_poke(m, MD_VDP_VSRAM, a, value, now); break;
    case MD_SPACE_ZRAM:  md_z80_ram_write(m, (uint16_t)a, value); break;
    case MD_SPACE_Z80:   md_z80_poke(m, (uint16_t)a, value); break;
    default:             md_machine_poke(m, a, value); break;
    }
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    MdMachine *m = ((MdDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        write_byte(m, at->space, (uint32_t)(at->offset + i), data[i]);
    }
    return true;
}

/* ---- Translation ---------------------------------------------------------------- */

static bool memory_to_wram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    CORE_UNUSED(machine);
    *out = a & (MD_WRAM_SIZE - 1u);
    return a >= 0xE00000u;
}

static bool memory_to_rom(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    return md_machine_rom_at((const MdMachine *)machine, a, out);
}

static const RdpTranslation TRANSLATIONS[] = {
    { MD_SPACE_WRAM, WRAM_WINDOW, memory_to_wram },
    { MD_SPACE_ROM, ROM_WINDOW, memory_to_rom },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_in(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((MdDebug *)user)->m, CPU_SIZE, from, space, out);
}

/* ---- The machine for the common parts (`machine`: the MdDebug) ------------------------ */

static MdMachine *machine_of(void *machine)
{
    return ((MdDebug *)machine)->m;
}

static uint8_t op_peek(void *machine, uint32_t address)
{
    return md_machine_peek(machine_of(machine), address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    md_machine_set_breakpoint(machine_of(machine), address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    md_machine_set_watches(machine_of(machine), list, count);
}

/* One instruction (or an interrupt's sequence): past what comes before it (the prefetch
 * filled after PC is written, the reset); none while the CPU waits or is halted. */
static EmuStop run_one(MdMachine *m)
{
    uint32_t instructions = m->cpu.instructions, interrupts = m->cpu.interrupts;
    EmuStop stop;
    do {
        stop = md_machine_run(m, md_machine_now(m) + 1u);
    } while (stop == EMU_STOP_TIME && m->cpu.instructions == instructions &&
             m->cpu.interrupts == interrupts && !m->cpu.stopped && !m->cpu.halted);
    return stop;
}

/* A millisecond. */
static EmuStop run_slice(MdMachine *m)
{
    return md_machine_run(m, md_machine_now(m) + m->model->master_hz / 1000u);
}

/* The machine's stop as the protocol's, the CPU that stopped selected; `stepped`: the Z80's
 * stop is its step's end. */
static RdpStop stopped(MdDebug *d, EmuStop stop, bool stepped, RdpStopInfo *info)
{
    unsigned watch;
    d->m->z80_step = false;   /* a step the 68000's stop came before */
    switch (stop) {
    case EMU_STOP_BREAK:
        cpu_debug_select(&d->m68k.base, 0);
        return RDP_STOP_BREAK;
    case EMU_STOP_OTHER_CPU:
        if (md_z80_watch_hit(d->m, &watch)) {
            info->breakpoint = (int)watch;
        } else if (stepped) {
            return RDP_STOP_NONE;
        }
        cpu_debug_select(&d->m68k.base, 1);
        return RDP_STOP_BREAK;
    case EMU_STOP_WATCH:
        if (!md_machine_watch_hit(d->m, &watch)) {
            return RDP_STOP_NONE;
        }
        cpu_debug_select(&d->m68k.base, 0);
        info->breakpoint = (int)watch;
        return RDP_STOP_BREAK;
    default:
        return RDP_STOP_NONE;
    }
}

static RdpStop op_execute(void *machine, bool one, RdpStopInfo *info)
{
    MdMachine *m = machine_of(machine);
    return stopped((MdDebug *)machine, one ? run_one(m) : run_slice(m), false, info);
}

static const CpuDebugOps OPS = {
    .peek = op_peek, .set_breakpoint = op_set_breakpoint, .set_watches = op_set_watches,
    .execute = op_execute
};

/* ---- The Z80's part ------------------------------------------------------------------ */

static uint8_t z80_peek(void *machine, uint32_t address)
{
    return md_z80_peek(machine_of(machine), (uint16_t)address);
}

static void z80_set_breakpoint(void *machine, uint32_t address, bool on)
{
    md_z80_set_breakpoint(machine_of(machine), (uint16_t)address, on);
}

static void z80_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    md_z80_set_watches(machine_of(machine), list, count);
}

/* One instruction of the Z80's: the machine runs till it is made (none while it waits). */
static RdpStop z80_execute(void *machine, bool one, RdpStopInfo *info)
{
    MdMachine *m = machine_of(machine);
    EmuStop stop;
    if (!one) {
        return stopped((MdDebug *)machine, run_slice(m), false, info);
    }
    md_z80_step(m);
    do {
        stop = md_machine_run(m, md_machine_now(m) + 1u);
    } while (stop == EMU_STOP_TIME && md_z80_running(m));
    return stopped((MdDebug *)machine, stop, true, info);
}

static bool z80_waiting(void *machine)
{
    return !md_z80_running(machine_of(machine));
}

static const Z80DebugOps Z80_OPS = {
    { .peek = z80_peek, .set_breakpoint = z80_set_breakpoint, .set_watches = z80_set_watches,
      .execute = z80_execute },
    NULL, z80_waiting
};

/* ---- Object ------------------------------------------------------------------- */

MdDebug *md_debug_create(MdMachine *m)
{
    MdDebug *d = CORE_NEW(MdDebug);
    RdpTarget *t = &d->m68k.base.target;
    d->m = m;
    m68k_debug_init(&d->m68k, &m->cpu, &OPS, d);
    z80_debug_init(&d->z80, &m->z80, &Z80_OPS, d);
    cpu_debug_add_cpu(&d->m68k.base, &d->z80.base, MD_SPACE_Z80);
    d->m68k.base.banks.space = MD_SPACE_WRAM;
    d->m68k.base.banks.count = 1;
    d->m68k.base.banks.size = MD_WRAM_SIZE;
    d->m68k.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void md_debug_destroy(MdDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->m68k.base);   /* first: its goals clear the Z80's breakpoints too */
    cpu_debug_fini(&d->z80.base);
    core_free(d);
}

const RdpTarget *md_debug_target(MdDebug *d)
{
    return &d->m68k.base.target;
}
