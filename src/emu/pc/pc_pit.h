/*
 * emu/pc/pc_pit.h - The 8254 programmable interval timer (07 §1, §3,
 * D-048 step 2).
 *
 * Three counters on the 1.193182 MHz clock (14.31818 MHz / 12): 0 drives
 * IRQ 0, 1 the DRAM refresh request (port 61h bit 4), 2 the speaker (its
 * gate and output are in port 61h). All six modes, binary and BCD
 * counting, the four access modes, counter latch and the 8254 read-back
 * command.
 *
 * Nothing counts per tick: a counter keeps the tick at which its count was
 * loaded, and its value and output are computed from the current time.
 * The only event is the next change of counter 0's output, which drives
 * IRQ 0, so a timer costs one event per edge whatever its rate.
 *
 * Limits: a new count written to a running counter in mode 3 takes effect
 * at the end of the current period (the 8254 takes it at the end of the
 * current half period); a count read in the tick right after it was
 * written gives the new count, before the 8254 has loaded it.
 */
#ifndef EMU_PC_PC_PIT_H
#define EMU_PC_PC_PIT_H

#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

#define PC_PIT_HZ_NUM 14318180u   /* the PIT clock is PC_PIT_HZ_NUM / PC_PIT_HZ_DEN Hz */
#define PC_PIT_HZ_DEN 12u

typedef struct PcPitCounter {
    uint8_t  mode;            /* 0-5 */
    uint8_t  access;          /* 1 low byte, 2 high byte, 3 low then high */
    bool     bcd;
    bool     started;         /* a count was written since the mode */
    bool     gate;
    bool     paused;          /* modes 0 and 4 with the gate low */
    bool     triggered;       /* modes 1 and 5: the gate rose */
    bool     write_high;      /* the next write is the high byte */
    bool     read_high;       /* the next read is the high byte */
    uint8_t  write_low;
    bool     count_latched;
    bool     status_latched;
    uint16_t latch;
    uint8_t  status;
    uint32_t count;           /* 1 .. 65536 (or 10000 in BCD) */
    uint64_t load;            /* PIT tick at which the counter holds `count` */
    uint64_t paused_elapsed;
    bool     reload_pending;  /* modes 2 and 3: a new count at the next period */
    uint32_t next_count;
    uint64_t next_load;
} PcPitCounter;

typedef struct PcPit {
    PcPitCounter counter[3];
    EmuClock     clock;
    EmuSched    *sched;
    unsigned     event;       /* counter 0's next output edge */
    void        *user;
    void       (*out0)(void *user, bool level);   /* IRQ 0 */
} PcPit;

void pc_pit_init(PcPit *pit, EmuSched *sched, uint64_t master_hz,
                 void (*out0)(void *user, bool level), void *user);
void pc_pit_reset(PcPit *pit);

/* Ports 40h-43h: `index` 0-3. */
/* With `take` false it only looks: the value a read would give, and
 * nothing changes (for debuggers). */
uint8_t pc_pit_read(PcPit *pit, unsigned index, bool take);
void    pc_pit_write(PcPit *pit, unsigned index, uint8_t value);

/* Counter 2's gate (port 61h bit 0). */
void pc_pit_set_gate2(PcPit *pit, bool gate);

/* A counter's output now. */
bool pc_pit_out(PcPit *pit, unsigned counter);

/* The PIT tick now. */
uint64_t pc_pit_now(const PcPit *pit);

/* For how many PIT ticks of [from, to) a counter's output is high, as the
 * counter is set now (for the speaker, which renders up to now before
 * anything changes; from must not precede the last change). Modes 2 and 3
 * in closed form, whatever their rate. */
uint64_t pc_pit_high_ticks(PcPit *pit, unsigned counter, uint64_t from, uint64_t to);

/* How many full periods a counter in mode 2 or 3 has run (port 61h's
 * refresh bit toggles with counter 1's). */
uint64_t pc_pit_periods(PcPit *pit, unsigned counter);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_PIT_H */
