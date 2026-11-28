/*
 * emu/bios/bios.c - The BIOS object, its trap dispatch and the POST.
 */
#include "emu/bios/bios_internal.h"

#include "core/alloc.h"
#include "core/assert.h"

/* ---- Helpers ------------------------------------------------------------ */

uint8_t bios_bda8(const Bios *b, unsigned offset)
{
    return x86_cpu_peek8(b->cpu, BDA_BASE + offset);
}

uint16_t bios_bda16(const Bios *b, unsigned offset)
{
    return x86_cpu_peek16(b->cpu, BDA_BASE + offset);
}

uint32_t bios_bda32(const Bios *b, unsigned offset)
{
    return x86_cpu_peek32(b->cpu, BDA_BASE + offset);
}

void bios_set_bda8(Bios *b, unsigned offset, unsigned value)
{
    x86_cpu_poke8(b->cpu, BDA_BASE + offset, (uint8_t)value);
}

void bios_set_bda16(Bios *b, unsigned offset, unsigned value)
{
    x86_cpu_poke16(b->cpu, BDA_BASE + offset, (uint16_t)value);
}

void bios_set_bda32(Bios *b, unsigned offset, uint32_t value)
{
    x86_cpu_poke32(b->cpu, BDA_BASE + offset, value);
}

void bios_return_flags(Bios *b, const X86State *s, uint16_t mask, uint16_t value)
{
    uint32_t at = s->seg[X86_SS].base + ((bios_r16(s, X86_ESP) + 4) & 0xFFFF);
    uint16_t flags = x86_cpu_peek16(b->cpu, at);
    x86_cpu_poke16(b->cpu, at, (uint16_t)((flags & ~mask) | (value & mask)));
}

uint8_t bios_cmos_read(Bios *b, unsigned index)
{
    bios_out(b, 0x70, (uint8_t)index);
    return bios_in(b, 0x71);
}

void bios_cmos_write(Bios *b, unsigned index, uint8_t value)
{
    bios_out(b, 0x70, (uint8_t)index);
    bios_out(b, 0x71, value);
}

/* ---- POST --------------------------------------------------------------- */

static void init_pics(Bios *b)
{
    static const uint8_t INIT[2][4] = { { 0x11, 0x08, 0x04, 0x01 }, { 0x11, 0x70, 0x02, 0x01 } };
    static const uint16_t BASE[2] = { 0x20, 0xA0 };
    unsigned chip, i;
    for (chip = 0; chip < 2; chip++) {
        for (i = 0; i < 4; i++) {
            bios_out(b, (uint16_t)(BASE[chip] + (i > 0)), INIT[chip][i]);
        }
    }
    bios_out(b, 0x21, 0xF8);   /* IRQ 0 timer, 1 keyboard, 2 cascade */
    bios_out(b, 0xA1, 0xFE);   /* IRQ 8 clock (IRQ 12, the mouse: when a driver enables it) */
}

static void init_pit(Bios *b)
{
    bios_out(b, 0x43, 0x36);   /* counter 0: mode 3, count 65536 (18.2 Hz) */
    bios_out(b, 0x40, 0);
    bios_out(b, 0x40, 0);
    bios_out(b, 0x43, 0x54);   /* counter 1: mode 2, count 18 (refresh, 15 us) */
    bios_out(b, 0x41, 18);
    bios_out(b, 0x43, 0xB6);   /* counter 2: mode 3, 896 Hz for the beep */
    bios_out(b, 0x42, 0x33);
    bios_out(b, 0x42, 0x05);
}

static void bell_off(void *user, EmuTime when)
{
    Bios *b = (Bios *)user;
    CORE_UNUSED(when);
    bios_out(b, 0x61, (uint8_t)(bios_in(b, 0x61) & ~0x03));
}

void bios_beep(Bios *b)
{
    bios_out(b, 0x43, 0xB6);
    bios_out(b, 0x42, 0x33);
    bios_out(b, 0x42, 0x05);
    bios_out(b, 0x61, (uint8_t)(bios_in(b, 0x61) | 0x03));
    emu_sched_at(&b->m->sched, b->bell_event, pc_machine_now(b->m) + b->m->config.cpu_hz / 4);
}

static void post(Bios *b, X86State *s)
{
    unsigned i;
    uint16_t reset_flag = bios_bda16(b, BDA_RESET_FLAG);
    bios_rom_set_vectors(b);
    for (i = 0; i < 0x100; i++) {
        bios_set_bda8(b, i, 0);
    }
    x86_cpu_poke8(b->cpu, 0x500, 0);   /* print screen status */
    bios_set_bda16(b, BDA_RESET_FLAG, reset_flag);
    init_pics(b);
    init_pit(b);
    /* 80x25 colour, no diskette; a coprocessor when the CPU found one (ET) */
    bios_set_bda16(b, BDA_EQUIPMENT,
                   0x0020 | ((x86_cpu_state_const(b->cpu)->cr[0] & X86_CR0_ET) ? 0x0002 : 0));
    bios_set_bda16(b, BDA_MEMORY_KB, bios_cmos_read(b, 0x15) | bios_cmos_read(b, 0x16) << 8);
    bios_mouse_init(b);
    bios_keyboard_init(b);
    bios_time_init(b);
    bios_video_init(b);
    /* The boot stack of the AT, then INT 19h from the reset stub. */
    x86_cpu_load_segment(b->cpu, X86_SS, 0x0030);
    bios_set_r16(s, X86_ESP, 0x0100);
    x86_cpu_load_segment(b->cpu, X86_DS, 0x0040);
    x86_cpu_load_segment(b->cpu, X86_ES, 0x0000);
}

/* The reset code: the AT's shutdown codes in CMOS byte 0Fh let a program
 * that reset the CPU to leave protected mode resume at 0040:0067. */
static void reset(Bios *b, X86State *s)
{
    uint8_t code = bios_cmos_read(b, 0x0F);
    bios_cmos_write(b, 0x0F, 0);
    switch (code) {
    case 0x05:   /* EOI, then jump */
        bios_out(b, 0x20, 0x20);
        bios_out(b, 0xA0, 0x20);
        /* fall through */
    case 0x09:   /* return from a block move */
    case 0x0A:   /* jump */
        x86_cpu_load_segment(b->cpu, X86_CS, bios_bda16(b, BDA_SHUTDOWN_RESUME + 2));
        s->eip = bios_bda16(b, BDA_SHUTDOWN_RESUME);
        break;
    default:
        post(b, s);
        break;
    }
}

/* ---- Dispatch ----------------------------------------------------------- */

static const BiosService SERVICES[256] = {
    [0x05] = bios_int05, [0x10] = bios_int10, [0x11] = bios_int11, [0x12] = bios_int12,
    [0x13] = bios_int13, [0x14] = bios_int14, [0x15] = bios_int15, [0x16] = bios_int16,
    [0x17] = bios_int17, [0x18] = bios_int18, [0x19] = bios_int19, [0x1A] = bios_int1a,
};

typedef void (*BiosWork)(Bios *b, X86State *s);

/* Traps BIOS_TRAP_RESET and on. */
static const BiosWork WORK[] = { reset, bios_tick, bios_key, bios_rtc_interrupt, bios_spurious,
                                 bios_mouse_interrupt, bios_vbe_window };

static X86TrapResult trap(void *user, PcMachine *m, uint16_t number)
{
    Bios *b = (Bios *)user;
    X86State *s = x86_cpu_state(b->cpu);
    BiosService service;
    BiosResult result;
    CORE_UNUSED(m);
    if (number >= BIOS_TRAP_RESET) {
        unsigned work = number - BIOS_TRAP_RESET;
        if (work < CORE_ARRAY_COUNT(WORK)) {
            WORK[work](b, s);
        }
        return X86_TRAP_CONTINUE;
    }
    service = SERVICES[number & 0xFF];
    if (service == NULL) {
        return X86_TRAP_CONTINUE;
    }
    result = service(b, s, (number & BIOS_TRAP_AGAIN) != 0);
    /* The stub waits while ZF is set. */
    s->eflags = result == BIOS_WAIT ? s->eflags | X86_FLAG_ZF : s->eflags & ~X86_FLAG_ZF;
    return result == BIOS_STOP ? X86_TRAP_STOP : X86_TRAP_CONTINUE;
}

static void power_on(void *user, PcMachine *m)
{
    CORE_UNUSED(m);
    bios_typing_stop((Bios *)user);
    bios_rom_build((Bios *)user);
}

Bios *bios_create(PcMachine *m)
{
    Bios *b = CORE_NEW(Bios);
    b->m = m;
    b->cpu = m->cpu;
    b->bell_event = emu_sched_add(&m->sched, "bell", bell_off, b);
    bios_typing_init(b);
    pc_machine_add_traps(m, BIOS_TRAP_FIRST, BIOS_TRAP_LAST, trap, b);
    pc_machine_set_power_on(m, power_on, b);
    pc_machine_power_on(m);
    return b;
}

void bios_destroy(Bios *b)
{
    if (b == NULL) {
        return;
    }
    pc_machine_set_power_on(b->m, NULL, NULL);
    emu_sched_cancel(&b->m->sched, b->bell_event);
    bios_typing_stop(b);
    pc_machine_remove_traps(b->m, trap, b);
    core_free(b);
}

void bios_set_boot(Bios *b, BiosBootFn fn, void *user)
{
    b->boot = fn;
    b->boot_user = user;
}

bool bios_vector_is_own(const Bios *b, unsigned vector)
{
    uint16_t offset = b->handler[vector & 0xFF] != 0 ? b->handler[vector & 0xFF] : BIOS_DUMMY_IRET;
    return x86_cpu_peek16(b->cpu, (vector & 0xFF) * 4u) == offset &&
           x86_cpu_peek16(b->cpu, (vector & 0xFF) * 4u + 2) == BIOS_SEG;
}
