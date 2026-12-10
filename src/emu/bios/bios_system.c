/*
 * emu/bios/bios_system.c - The system services: INT 05h, 11h, 12h, 13h,
 * 14h, 15h, 17h, 18h, 19h, and the handler of unexpected interrupts.
 *
 * The machine of this step has no diskette, hard disk, serial or parallel
 * ports (the DOS layer reaches files through its own services): INT 13h,
 * 14h and 17h answer as a BIOS does when the device is absent.
 *
 * INT 15h: keyboard intercept (4Fh), waits (83h, 86h, bios_time.c), block
 * move to and from extended memory (87h), extended memory size (88h,
 * E801h, E820h), the A20 gate (2400h-2403h), configuration (C0h),
 * device busy and interrupt complete (90h, 91h), the pointing device (C2h,
 * bios_mouse.c). Not supported (CF set, AH=86h): switching to protected
 * mode (89h) and the rest.
 */
#include "emu/bios/bios_internal.h"

#define ONE_MB     0x100000u
#define SIXTEEN_MB 0x1000000u

/* ---- Equipment and memory --------------------------------------------- */

BiosResult bios_int11(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(again);
    bios_set_r16(s, X86_EAX, bios_bda16(b, BDA_EQUIPMENT));
    return BIOS_DONE;
}

BiosResult bios_int12(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(again);
    bios_set_r16(s, X86_EAX, bios_bda16(b, BDA_MEMORY_KB));
    return BIOS_DONE;
}

static uint32_t extended_bytes(const Bios *b)
{
    return b->m->ram_size > ONE_MB ? b->m->ram_size - ONE_MB : 0;
}

/* What INT 15h/88h and E801h offer: none once a manager owns it. */
static uint32_t extended_end(const Bios *b)
{
    return b->extended_claimed ? ONE_MB : (b->m->ram_size > ONE_MB ? b->m->ram_size : ONE_MB);
}

/* ---- Absent devices ----------------------------------------------------- */

BiosResult bios_int13(Bios *b, X86State *s, bool again)
{
    unsigned status;
    CORE_UNUSED(again);
    switch (bios_r8(s, X86_AH)) {
    case 0x00: status = 0x00; break;                            /* reset: done */
    case 0x01: status = bios_bda8(b, BDA_DISK_STATUS); break;   /* last status */
    case 0x15: bios_set_r8(s, X86_AH, 0); bios_return_cf(b, s, false); return BIOS_DONE;
    default:   status = 0x80; break;                            /* time-out: no drive */
    }
    bios_set_bda8(b, BDA_DISK_STATUS, status);
    bios_set_r8(s, X86_AH, status);
    bios_return_cf(b, s, status != 0);
    return BIOS_DONE;
}

BiosResult bios_int14(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(b);
    CORE_UNUSED(again);
    bios_set_r16(s, X86_EAX, 0x8000);   /* time-out: no port */
    return BIOS_DONE;
}

BiosResult bios_int17(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(b);
    CORE_UNUSED(again);
    bios_set_r8(s, X86_AH, 0x09);   /* time-out, I/O error: no printer */
    return BIOS_DONE;
}

BiosResult bios_int05(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(s);
    CORE_UNUSED(again);
    x86_cpu_poke8(b->cpu, 0x500, 0xFF);   /* print screen: error (no printer) */
    return BIOS_DONE;
}

/* ---- Boot --------------------------------------------------------------- */

BiosResult bios_int18(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(s);
    CORE_UNUSED(again);
    bios_video_print(b, "No boot device available.\r\n");
    return BIOS_STOP;
}

BiosResult bios_int19(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(again);
    if (b->boot == NULL) {
        return bios_int18(b, s, false);
    }
    b->boot(b->boot_user, b->m);
    return BIOS_DONE;
}

/* ---- Unexpected interrupts --------------------------------------------- */

/* As the AT BIOS: an IRQ with no handler is masked and ended, and the
 * data area's byte 6Bh tells which; FFh means none was in service (a
 * spurious interrupt). */
void bios_spurious(Bios *b, X86State *s)
{
    uint8_t master, slave;
    CORE_UNUSED(s);
    bios_out(b, 0x20, 0x0B);
    master = bios_in(b, 0x20);
    if (master == 0) {
        bios_set_bda8(b, BDA_UNEXPECTED, 0xFF);
        return;
    }
    bios_set_bda8(b, BDA_UNEXPECTED, master);
    if (master & 0x04) {
        bios_out(b, 0xA0, 0x0B);
        slave = bios_in(b, 0xA0);
        bios_out(b, 0xA1, (uint8_t)(bios_in(b, 0xA1) | slave));
        bios_out(b, 0xA0, 0x20);
    } else {
        bios_out(b, 0x21, (uint8_t)(bios_in(b, 0x21) | master));
    }
    bios_out(b, 0x20, 0x20);
}

/* ---- INT 15h ------------------------------------------------------------ */

static BiosResult unsupported(Bios *b, X86State *s)
{
    bios_set_r8(s, X86_AH, 0x86);
    bios_return_cf(b, s, true);
    return BIOS_DONE;
}

static BiosResult ok(Bios *b, X86State *s, unsigned ah)
{
    bios_set_r8(s, X86_AH, ah);
    bios_return_cf(b, s, false);
    return BIOS_DONE;
}

void bios_set_a20(Bios *b, bool enabled)
{
    uint8_t port92 = bios_in(b, 0x92) & ~0x01;   /* never the reset bit */
    bios_out(b, 0x92, (uint8_t)(enabled ? port92 | 0x02 : port92 & ~0x02));
}

void bios_claim_extended(Bios *b)
{
    b->extended_claimed = true;
}

/* AX=2400h-2403h: the A20 gate, through port 92h. */
static BiosResult a20(Bios *b, X86State *s)
{
    switch (bios_r8(s, X86_AL)) {
    case 0x00: bios_set_a20(b, false); break;
    case 0x01: bios_set_a20(b, true); break;
    case 0x02: bios_set_r8(s, X86_AL, pc_machine_a20_gate(b->m) ? 1 : 0); break;
    case 0x03: bios_set_r16(s, X86_EBX, 0x0003); break;   /* keyboard controller and 92h */
    default:   return unsupported(b, s);
    }
    return ok(b, s, 0);
}

/* AH=87h: copies CX words between the descriptors 2 (source) and 3
 * (destination) of the GDT at ES:SI. A20 is on during the move, as the
 * BIOS enables it. */
static BiosResult block_move(Bios *b, X86State *s)
{
    uint32_t gdt = bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_ESI));
    uint32_t bytes = bios_r16(s, X86_ECX) * 2u;
    uint32_t from, to, i;
    bool a20 = x86_cpu_a20(b->cpu);
    if (bytes > 0x10000) {
        return ok(b, s, 0x01);
    }
    from = (x86_cpu_peek32(b->cpu, gdt + 0x12) & 0xFFFFFF) |
           (uint32_t)x86_cpu_peek8(b->cpu, gdt + 0x17) << 24;
    to = (x86_cpu_peek32(b->cpu, gdt + 0x1A) & 0xFFFFFF) |
         (uint32_t)x86_cpu_peek8(b->cpu, gdt + 0x1F) << 24;
    x86_cpu_set_a20(b->cpu, true);
    for (i = 0; i < bytes; i++) {
        x86_cpu_poke8(b->cpu, to + i, x86_cpu_peek8(b->cpu, from + i));
    }
    x86_cpu_set_a20(b->cpu, a20);
    return ok(b, s, 0);
}

/* AX=E801h: memory between 1 and 16 MB in KB, and above in 64 KB blocks. */
static BiosResult memory_e801(Bios *b, X86State *s)
{
    uint32_t end = extended_end(b);
    unsigned low = end > ONE_MB ? ((end < SIXTEEN_MB ? end : SIXTEEN_MB) - ONE_MB) / 1024 : 0;
    unsigned high = end > SIXTEEN_MB ? (end - SIXTEEN_MB) / 0x10000 : 0;
    bios_set_r16(s, X86_EAX, low);
    bios_set_r16(s, X86_ECX, low);
    bios_set_r16(s, X86_EBX, high);
    bios_set_r16(s, X86_EDX, high);
    bios_return_cf(b, s, false);
    return BIOS_DONE;
}

/* EAX=E820h: the memory map, one 20-byte entry per call. */
static BiosResult memory_e820(Bios *b, X86State *s)
{
    typedef struct Range { uint32_t base, length, type; } Range;
    Range ranges[4];
    unsigned count = 0, i = s->regs[X86_EBX];
    uint32_t at = bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_EDI));
    uint32_t low = bios_bda16(b, BDA_MEMORY_KB) * 1024u;
    ranges[count].base = 0;
    ranges[count].length = low;
    ranges[count++].type = 1;
    ranges[count].base = low;                 /* the EBDA */
    ranges[count].length = 0xA0000 - low;
    ranges[count++].type = 2;
    ranges[count].base = 0xF0000;
    ranges[count].length = 0x10000;
    ranges[count++].type = 2;
    if (extended_bytes(b) > 0) {
        ranges[count].base = ONE_MB;
        ranges[count].length = extended_bytes(b);
        ranges[count++].type = 1;
    }
    if (s->regs[X86_EDX] != 0x534D4150u || i >= count || bios_r16(s, X86_ECX) < 20) {
        return unsupported(b, s);
    }
    x86_cpu_poke32(b->cpu, at, ranges[i].base);
    x86_cpu_poke32(b->cpu, at + 4, 0);
    x86_cpu_poke32(b->cpu, at + 8, ranges[i].length);
    x86_cpu_poke32(b->cpu, at + 12, 0);
    x86_cpu_poke32(b->cpu, at + 16, ranges[i].type);
    s->regs[X86_EAX] = 0x534D4150u;   /* "SMAP" */
    s->regs[X86_ECX] = 20;
    s->regs[X86_EBX] = i + 1 < count ? i + 1 : 0;
    bios_return_cf(b, s, false);
    return BIOS_DONE;
}

/* AH=84h, the joysticks (D-112): DX=0 the buttons in AL's bits 4-7 (0 pressed, as port
 * 201h); DX=1 the axes, A's X and Y in AX and BX, B's in CX and DX, each its one-shot's time
 * in microseconds (24-1124; 0 not connected). */
static BiosResult joystick(Bios *b, X86State *s)
{
    const PcGameport *port = &b->m->gameport;
    static const unsigned REGS[2][2] = { { X86_EAX, X86_EBX }, { X86_ECX, X86_EDX } };
    unsigned j;
    switch (bios_r16(s, X86_EDX)) {
    case 0:
        bios_set_r8(s, X86_AL, pc_gameport_read(port, pc_machine_now(b->m)) & 0xF0u);
        return ok(b, s, 0);
    case 1:
        for (j = 0; j < PC_GAMEPORT_STICKS; j++) {
            const PcGameStick *stick = &port->stick[j];
            bios_set_r16(s, REGS[j][0], stick->connected ? pc_gameport_axis_us(stick->x) : 0);
            bios_set_r16(s, REGS[j][1], stick->connected ? pc_gameport_axis_us(stick->y) : 0);
        }
        bios_return_cf(b, s, false);
        return BIOS_DONE;
    default:
        return unsupported(b, s);
    }
}

BiosResult bios_int15(Bios *b, X86State *s, bool again)
{
    unsigned ext_kb;
    switch (bios_r8(s, X86_AH)) {
    case 0x4F:   /* keyboard intercept: not taken */
        bios_return_cf(b, s, true);
        return BIOS_DONE;
    case 0x24: return a20(b, s);
    case 0x83: return bios_event_wait(b, s, again);
    case 0x84: return joystick(b, s);
    case 0x86: return bios_wait(b, s, again);
    case 0x87: return block_move(b, s);
    case 0x88:
        ext_kb = (extended_end(b) - ONE_MB) / 1024;
        bios_set_r16(s, X86_EAX, ext_kb > 0xFFFF ? 0xFFFF : ext_kb);
        bios_return_cf(b, s, false);
        return BIOS_DONE;
    case 0x90:
    case 0x91: return ok(b, s, 0);
    case 0xC2: return bios_int15_mouse(b, s);
    case 0xC0:
        x86_cpu_load_segment(b->cpu, X86_ES, BIOS_SEG);
        bios_set_r16(s, X86_EBX, BIOS_CONFIG_TABLE);
        return ok(b, s, 0);
    case 0xE8:
        if (bios_r8(s, X86_AL) == 0x01) {
            return memory_e801(b, s);
        }
        if (bios_r8(s, X86_AL) == 0x20) {
            return memory_e820(b, s);
        }
        return unsupported(b, s);
    default:
        return unsupported(b, s);
    }
}
