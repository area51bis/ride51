/*
 * emu/pc/pc_rtc.h - The MC146818 real-time clock and CMOS memory
 * (07 §1, D-048 step 2).
 *
 * Ports 70h (index; bit 7 masks NMI) and 71h (data). The clock counts in
 * emulated time from a start given by the front end (the host's local time
 * by default there; the core never reads the host clock, so runs are
 * reproducible). Time registers in BCD or binary, 12 or 24 hours;
 * register A's update-in-progress bit during the last 244 µs of each
 * second; periodic, alarm and update-ended interrupts on IRQ 8, with their
 * flags in register C (read clears them). The CMOS memory holds the AT's
 * configuration (memory sizes, equipment, century) with its checksum.
 *
 * Limits: the flags of register C are set by the interrupts' timers, so
 * the periodic flag only rises while the periodic interrupt is enabled
 * and the update and alarm flags only while one of theirs is;
 * daylight saving (register B bit 0) is kept but never applied;
 * the divider in register A is kept but the clock always runs; the
 * square-wave output goes nowhere (no pin on a PC).
 */
#ifndef EMU_PC_PC_RTC_H
#define EMU_PC_PC_RTC_H

#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

typedef struct PcRtc {
    uint8_t   ram[128];      /* registers 0-0Dh are computed, not read from here */
    uint8_t   index;
    bool      nmi_masked;
    int64_t   start;         /* seconds since 1970-01-01 00:00 at `power_on` */
    EmuTime   power_on;      /* when the clock was made (it runs on its battery
                              * through later power-ons) */
    int64_t   offset;        /* seconds added by programs that set the clock */
    uint64_t  master_hz;
    EmuClock  periodic;      /* the periodic interrupt's rate */
    EmuSched *sched;
    unsigned  periodic_event, second_event;
    uint8_t   flags;         /* register C */
    void     *user;
    void    (*irq8)(void *user, bool level);
} PcRtc;

void pc_rtc_init(PcRtc *rtc, EmuSched *sched, uint64_t master_hz, int64_t start,
                 void (*irq8)(void *user, bool level), void *user);

/* CMOS defaults (the clock keeps its time) for a machine with `base_kb`
 * of conventional and `ext_kb` of extended memory. */
void pc_rtc_reset(PcRtc *rtc, unsigned base_kb, unsigned ext_kb);

/* Port 70h or 71h. With `take` false it only looks: the value a read would
 * give, and nothing changes (for debuggers). */
uint8_t pc_rtc_read(PcRtc *rtc, unsigned port, bool take);
void    pc_rtc_write(PcRtc *rtc, unsigned port, uint8_t value);

/* Seconds since 1970 that the clock shows now. */
int64_t pc_rtc_seconds(const PcRtc *rtc);

/* Calendar conversions (proleptic Gregorian), shared with the BIOS. */
typedef struct PcDateTime {
    int      year;
    unsigned month, day, hour, minute, second, weekday;   /* weekday 0 = Sunday */
} PcDateTime;

void    pc_date_from_seconds(int64_t seconds, PcDateTime *out);
int64_t pc_date_to_seconds(const PcDateTime *date);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_RTC_H */
