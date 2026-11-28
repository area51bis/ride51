/*
 * emu/bios/bios_time.c - Time: INT 08h's tick count, INT 1Ah (tick count
 * and the real-time clock), INT 70h (the clock's interrupt) and the waits
 * of INT 15h (83h, 86h), which count the clock's 1024 Hz periodic
 * interrupt as the AT BIOS does.
 *
 * The clock is read and set through ports 70h/71h; the POST sets it to BCD
 * and 24 hours, as every BIOS does, and starts the tick count from it.
 */
#include "emu/bios/bios_internal.h"

enum { RTC_SECONDS = 0x00, RTC_SECONDS_ALARM = 0x01, RTC_MINUTES = 0x02,
       RTC_MINUTES_ALARM = 0x03, RTC_HOURS = 0x04, RTC_HOURS_ALARM = 0x05, RTC_DAY = 0x07,
       RTC_MONTH = 0x08, RTC_YEAR = 0x09, RTC_A = 0x0A, RTC_B = 0x0B, RTC_C = 0x0C,
       RTC_CENTURY = 0x32 };
enum { B_SET = 0x80, B_PIE = 0x40, B_AIE = 0x20, B_DST = 0x01 };
enum { WAIT_ACTIVE = 0x01, WAIT_DONE = 0x80 };

#define MICROSECONDS_PER_INTERRUPT 976u   /* 1024 Hz */

static unsigned from_bcd(unsigned v)
{
    return (v >> 4) * 10 + (v & 15);
}

static void rtc_update_b(Bios *b, uint8_t clear, uint8_t set)
{
    bios_cmos_write(b, RTC_B, (uint8_t)((bios_cmos_read(b, RTC_B) & ~clear) | set));
}

/* Lets IRQ 8 through both controllers. */
static void unmask_irq8(Bios *b)
{
    bios_out(b, 0xA1, (uint8_t)(bios_in(b, 0xA1) & ~0x01));
    bios_out(b, 0x21, (uint8_t)(bios_in(b, 0x21) & ~0x04));
}

void bios_time_init(Bios *b)
{
    unsigned seconds;
    bios_cmos_write(b, RTC_A, 0x26);
    rtc_update_b(b, 0xFF, 0x02);   /* BCD, 24 hours, no interrupts */
    (void)bios_cmos_read(b, RTC_C);
    seconds = from_bcd(bios_cmos_read(b, RTC_HOURS)) * 3600u +
              from_bcd(bios_cmos_read(b, RTC_MINUTES)) * 60u +
              from_bcd(bios_cmos_read(b, RTC_SECONDS));
    bios_set_bda32(b, BDA_TICKS, (uint32_t)((uint64_t)seconds * TICKS_PER_DAY / 86400u));
    bios_set_bda8(b, BDA_MIDNIGHT, 0);
}

/* ---- INT 08h ------------------------------------------------------------ */

void bios_tick(Bios *b, X86State *s)
{
    uint32_t ticks = bios_bda32(b, BDA_TICKS) + 1;
    unsigned motor = bios_bda8(b, BDA_MOTOR_COUNT);
    CORE_UNUSED(s);
    if (ticks >= TICKS_PER_DAY) {
        ticks = 0;
        bios_set_bda8(b, BDA_MIDNIGHT, 1);
    }
    bios_set_bda32(b, BDA_TICKS, ticks);
    if (motor != 0) {
        bios_set_bda8(b, BDA_MOTOR_COUNT, motor - 1);
    }
}

/* ---- INT 70h ------------------------------------------------------------ */

void bios_rtc_interrupt(Bios *b, X86State *s)
{
    uint8_t flags = bios_cmos_read(b, RTC_C);
    bios_set_r8(s, X86_AH, 0);
    if ((flags & 0x40) && (bios_bda8(b, BDA_WAIT_ACTIVE) & WAIT_ACTIVE)) {
        uint32_t left = bios_bda32(b, BDA_WAIT_COUNT);
        if (left <= MICROSECONDS_PER_INTERRUPT) {
            uint32_t flag = bios_linear(bios_bda16(b, BDA_WAIT_FLAG_PTR + 2),
                                        bios_bda16(b, BDA_WAIT_FLAG_PTR));
            bios_set_bda8(b, BDA_WAIT_ACTIVE, bios_bda8(b, BDA_WAIT_ACTIVE) & ~WAIT_ACTIVE);
            x86_cpu_poke8(b->cpu, flag, (uint8_t)(x86_cpu_peek8(b->cpu, flag) | WAIT_DONE));
            rtc_update_b(b, B_PIE, 0);
        } else {
            bios_set_bda32(b, BDA_WAIT_COUNT, left - MICROSECONDS_PER_INTERRUPT);
        }
    }
    if (flags & 0x20) {
        bios_set_r8(s, X86_AH, 1);   /* alarm: the stub calls INT 4Ah */
    }
}

/* ---- INT 15h waits ------------------------------------------------------ */

/* Starts counting `microseconds`; the flag at seg:offset gets bit 7. */
static bool start_wait(Bios *b, unsigned seg, unsigned offset, uint32_t microseconds)
{
    if (bios_bda8(b, BDA_WAIT_ACTIVE) & WAIT_ACTIVE) {
        return false;   /* one wait at a time */
    }
    bios_set_bda16(b, BDA_WAIT_FLAG_PTR, offset);
    bios_set_bda16(b, BDA_WAIT_FLAG_PTR + 2, seg);
    bios_set_bda32(b, BDA_WAIT_COUNT, microseconds);
    bios_set_bda8(b, BDA_WAIT_ACTIVE, WAIT_ACTIVE);
    unmask_irq8(b);
    rtc_update_b(b, 0, B_PIE);
    return true;
}

BiosResult bios_event_wait(Bios *b, X86State *s, bool again)
{
    CORE_UNUSED(again);
    if (bios_r8(s, X86_AL) == 1) {   /* cancel */
        bios_set_bda8(b, BDA_WAIT_ACTIVE, 0);
        rtc_update_b(b, B_PIE, 0);
        bios_return_cf(b, s, false);
        return BIOS_DONE;
    }
    bios_return_cf(b, s, !start_wait(b, s->seg[X86_ES].selector, bios_r16(s, X86_EBX),
                                     bios_r16(s, X86_ECX) << 16 | bios_r16(s, X86_EDX)));
    return BIOS_DONE;
}

BiosResult bios_wait(Bios *b, X86State *s, bool again)
{
    uint32_t microseconds = bios_r16(s, X86_ECX) << 16 | bios_r16(s, X86_EDX);
    if (!again) {
        if (microseconds == 0) {
            bios_return_cf(b, s, false);
            return BIOS_DONE;
        }
        if (!start_wait(b, 0x0040, BDA_WAIT_ACTIVE, microseconds)) {
            bios_set_r8(s, X86_AH, 0x83);
            bios_return_cf(b, s, true);
            return BIOS_DONE;
        }
        return BIOS_WAIT;
    }
    if (!(bios_bda8(b, BDA_WAIT_ACTIVE) & WAIT_DONE)) {
        return BIOS_WAIT;
    }
    bios_set_bda8(b, BDA_WAIT_ACTIVE, 0);
    bios_return_cf(b, s, false);
    return BIOS_DONE;
}

/* ---- INT 1Ah ------------------------------------------------------------ */

/* Writes clock registers with updates stopped (register B's SET bit). */
static void rtc_set(Bios *b, const uint8_t *regs, const uint8_t *values, unsigned count)
{
    unsigned i;
    rtc_update_b(b, 0, B_SET);
    for (i = 0; i < count; i++) {
        bios_cmos_write(b, regs[i], values[i]);
    }
    rtc_update_b(b, B_SET, 0);
}

BiosResult bios_int1a(Bios *b, X86State *s, bool again)
{
    static const uint8_t TIME[] = { RTC_HOURS, RTC_MINUTES, RTC_SECONDS };
    static const uint8_t DATE[] = { RTC_CENTURY, RTC_YEAR, RTC_MONTH, RTC_DAY };
    static const uint8_t ALARM[] = { RTC_HOURS_ALARM, RTC_MINUTES_ALARM, RTC_SECONDS_ALARM };
    uint8_t values[4];
    uint32_t ticks;
    CORE_UNUSED(again);
    values[0] = (uint8_t)bios_r8(s, X86_CH);
    values[1] = (uint8_t)bios_r8(s, X86_CL);
    values[2] = (uint8_t)bios_r8(s, X86_DH);
    values[3] = (uint8_t)bios_r8(s, X86_DL);
    switch (bios_r8(s, X86_AH)) {
    case 0x00:
        ticks = bios_bda32(b, BDA_TICKS);
        bios_set_r16(s, X86_ECX, ticks >> 16);
        bios_set_r16(s, X86_EDX, ticks & 0xFFFF);
        bios_set_r8(s, X86_AL, bios_bda8(b, BDA_MIDNIGHT));
        bios_set_bda8(b, BDA_MIDNIGHT, 0);
        break;
    case 0x01:
        bios_set_bda32(b, BDA_TICKS, bios_r16(s, X86_ECX) << 16 | bios_r16(s, X86_EDX));
        bios_set_bda8(b, BDA_MIDNIGHT, 0);
        break;
    case 0x02:
        bios_set_r8(s, X86_CH, bios_cmos_read(b, RTC_HOURS));
        bios_set_r8(s, X86_CL, bios_cmos_read(b, RTC_MINUTES));
        bios_set_r8(s, X86_DH, bios_cmos_read(b, RTC_SECONDS));
        bios_set_r8(s, X86_DL, bios_cmos_read(b, RTC_B) & B_DST);
        bios_return_cf(b, s, false);
        break;
    case 0x03:
        rtc_set(b, TIME, values, 3);
        rtc_update_b(b, B_DST, (uint8_t)(values[3] & B_DST));
        bios_return_cf(b, s, false);
        break;
    case 0x04:
        bios_set_r8(s, X86_CH, bios_cmos_read(b, RTC_CENTURY));
        bios_set_r8(s, X86_CL, bios_cmos_read(b, RTC_YEAR));
        bios_set_r8(s, X86_DH, bios_cmos_read(b, RTC_MONTH));
        bios_set_r8(s, X86_DL, bios_cmos_read(b, RTC_DAY));
        bios_return_cf(b, s, false);
        break;
    case 0x05:
        rtc_set(b, DATE, values, 4);
        bios_return_cf(b, s, false);
        break;
    case 0x06:
        if (bios_cmos_read(b, RTC_B) & B_AIE) {
            bios_return_cf(b, s, true);   /* an alarm is already set */
            break;
        }
        rtc_set(b, ALARM, values, 3);
        unmask_irq8(b);
        rtc_update_b(b, 0, B_AIE);
        bios_return_cf(b, s, false);
        break;
    case 0x07:
        rtc_update_b(b, B_AIE, 0);
        break;
    default:
        break;
    }
    return BIOS_DONE;
}
