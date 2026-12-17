/*
 * emu/pokey/pokey.h - Atari's POKEY (C012294): sound, timers, the keyboard's scan, the paddles,
 * the serial port, IRQs (22 §5, D-148).
 *
 * Time is the machine's clock (1.79 MHz on the Atari's computers): POKEY runs lazily up to
 * each access and each sound flush, and tells when its /IRQ falls next (pokey_irq_at) so the
 * machine gives it to the CPU ahead.
 *
 * - Four channels: AUDF1-4 (00h, 02h, 04h, 06h) and AUDC1-4 (01h ... 07h). A channel's timer
 *   underflows every N + 4 cycles on the 1.79 MHz clock (AUDCTL bit 6 channel 1, bit 5
 *   channel 3), else every (N + 1) ticks of the 64 kHz clock (28 cycles) or the 15 kHz one
 *   (114, AUDCTL bit 0). AUDCTL bit 4 links channels 1 and 2 into one 16-bit timer (bit 3: 3
 *   and 4): N + 7 cycles at 1.79 MHz; the low channel then underflows its N + 1 ticks after the
 *   pair's reload and every 256 after. A new AUDF counts from the next reload; STIMER (09h)
 *   reloads every timer now, the outputs set.
 * - At an underflow a channel's output changes (AUDC bits 7-5): kept unless bit 7 or the
 *   5-bit noise's bit is set; then toggled (bit 5) or the 4-bit noise's bit (bit 6), else the
 *   17-bit's (AUDCTL bit 7: the 9-bit's). The noises are free-running polynomial counters,
 *   their bits at a cycle a table's. AUDC bit 4 holds the output on; bits 0-3 the volume.
 *   AUDCTL bit 2 (1) puts channel 1's (2's) output through a flip-flop channel 3's (4's)
 *   underflow sets from it (the high-pass), XORed.
 * - IRQs (IRQEN 0Eh written, IRQST 0Eh read, its bits 0 when active): timers 1, 2, 4 (bits
 *   0-2) at their underflows, the serial output's byte taken (bit 4) and its shift register
 *   idle (bit 3, not latched), a serial input's byte (bit 5), a key (bit 6), Break (bit 7);
 *   a bit cleared in IRQEN clears its IRQ.
 * - The serial output (SEROUT 0Dh): its clock toggles at each underflow of channel 4 (SKCTL
 *   bits 4-6 010, 011, 100, 101) or 2 (110, 111); at a rising edge the shift register, idle or
 *   done with its 10 bits, takes SEROUT's byte (PokeyBus.serial_out sees it). Two-tone mode
 *   (SKCTL bit 3, channels 1 and 2 not linked), the tape's two tones: timer 2's underflow
 *   reloads timer 1, and timer 1's reloads timer 2 while the output is 1 (as MAME has it).
 *   The input: a byte given (pokey_serial_in) into SERIN (0Dh read) with its IRQ; SKSTAT's
 *   overrun; the line's level (pokey_set_serial_line) SKSTAT bit 4. A byte whose start bit
 *   the line showed is lost if the port is reset (SKCTL's initialization) before it is given.
 * - The keyboard: a key a 15 kHz tick (SKCTL bit 1), the hardware's four states (bit 0, the
 *   debounce: a key seen twice; else the next one): KBCODE (09h) with Shift and Control in
 *   bits 6-7, its IRQ, SKSTAT bit 2 while down, bit 3 Shift; Break's IRQ as it goes down.
 * - The paddles: POTGO (0Bh) starts the count (a 15 kHz tick each, SKCTL bit 2: a cycle);
 *   POT0-7 (00h-07h) and ALLPOT (08h); none connected counts to 228.
 * - SKCTL bits 0-1 both 0: initialization: the noises, the 15 and 64 kHz clocks, the
 *   keyboard and serial port held; RANDOM (0Ah) the 17- or 9-bit noise's top 8 bits.
 * Unassigned reads give FFh. Sources: Altirra Hardware Reference Manual, chapter 5.
 *
 * Sound: each output frame (48000 a second) the mean of the four channels' levels over its
 * cycles (the volume, linear), through a high-pass; nothing made while the sound is off.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_POKEY_POKEY_H
#define EMU_POKEY_POKEY_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define POKEY_CHANNELS 4u
#define POKEY_KEYS     64u
#define POKEY_POTS     8u
#define POKEY_POT_NONE 228u

/* IRQEN's and IRQST's bits. */
#define POKEY_IRQ_TIMER1   0x01u
#define POKEY_IRQ_TIMER2   0x02u
#define POKEY_IRQ_TIMER4   0x04u
#define POKEY_IRQ_SERIAL_DONE  0x08u
#define POKEY_IRQ_SERIAL_OUT   0x10u
#define POKEY_IRQ_SERIAL_IN    0x20u
#define POKEY_IRQ_KEY      0x40u
#define POKEY_IRQ_BREAK    0x80u

/* The machine, for POKEY: the serial output's bytes (NULL: none listen). */
typedef struct PokeyBus {
    void  *user;
    void (*serial_out)(void *user, uint8_t byte, EmuTime at);
} PokeyBus;

typedef struct PokeyChannel {
    uint8_t  audf, audc;
    EmuTime  next;          /* its next underflow (EMU_TIME_NEVER: its clock held) */
    EmuTime  reload_due;    /* a reload from AUDF to come (STIMER's, two-tone's), its
                             * underflows before it going on (EMU_TIME_NEVER: none) */
    uint32_t period;        /* cycles from one underflow to the next */
    uint8_t  out;           /* the output's flip-flop */
    uint8_t  hp;            /* the high-pass's flip-flop (1 while off) */
} PokeyChannel;

typedef struct Pokey {
    EmuSound    *sound;
    PokeyBus     bus;
    EmuTime      now;               /* run up to here */
    PokeyChannel ch[POKEY_CHANNELS];
    uint8_t      audctl, skctl, irqen;
    uint8_t      irqst;             /* the latched IRQs (1: active) */
    EmuTime      clocks_at;         /* the 15 and 64 kHz clocks' and the noises' start */
    EmuTime      init_at;           /* initialization's start (the noises run on a while) */
    EmuTime      timer_irq_low;     /* /IRQ low for the last timer IRQ latched (a cycle on) */
    /* the serial port */
    uint8_t      serout, serin;
    uint8_t      shift_byte;        /* the byte being shifted out */
    bool         serout_full, shifting;
    uint8_t      bits_left, serial_clock;
    EmuTime      serial_tick;       /* the output's clock tick due, its rise's 2 cycles on */
    bool         overrun, serin_overrun;
    bool         serial_line;       /* the serial input's line (high: idle), SKSTAT bit 4 */
    bool         rx_started, rx_lost;  /* a byte's start bit seen on the line; lost to a reset */
    /* a device's byte on the input (pokey_serial_frame): its bits on the line from `rx_start`,
     * into SERIN at `rx_load` (EMU_TIME_NEVER: none coming, or lost to initialization) */
    EmuTime      rx_start, rx_load;
    uint32_t     rx_bit_cycles;
    uint16_t     rx_bits;           /* the start bit 0, the byte from bit 0, the stop bit 1 */
    /* the keyboard */
    bool         keys[POKEY_KEYS];
    bool         shift, control, brk, brk_seen;
    uint8_t      kb_state, kb_compare, kb_counter, kbcode;
    bool         kb_down, shift_seen;   /* SKSTAT bits 2 and 3 as scanned */
    EmuTime      kb_tick;           /* the next 15 kHz tick */
    EmuTime      kb_irq_at;         /* the keyboard's next IRQ foreseen */
    /* the paddles */
    uint8_t      pot[POKEY_POTS];
    EmuTime      pot_start;
    /* the sound */
    uint64_t     frame;
    int64_t      sum;
    uint32_t     summed;
    EmuHighPass  filter;
} Pokey;

/* `sound` the machine's (its master clock the one POKEY counts); `bus` copied. */
void pokey_init(Pokey *pokey, EmuSound *sound, const PokeyBus *bus);

/* Power on at `now`: the registers 0 (initialization), the keys up, no paddles. */
void pokey_reset(Pokey *pokey, EmuTime now);

/* Runs up to `now` (the IRQs latched, the sound made). */
void pokey_run(Pokey *pokey, EmuTime now);

uint8_t pokey_read(Pokey *pokey, uint8_t reg, EmuTime now);
/* As read, without effects (none have) and without running: as of the last run. */
uint8_t pokey_peek(const Pokey *pokey, uint8_t reg, EmuTime now);
void    pokey_write(Pokey *pokey, uint8_t reg, uint8_t value, EmuTime now);

/* Whether /IRQ is low now (after pokey_run), and when it falls next if not (EMU_TIME_NEVER:
 * not before a change, or not up to pokey_irq_known_until). In two-tone mode the timers'
 * reloads are foreseen on a copy run ahead a while: pokey_irq_known_until says how far
 * (EMU_TIME_NEVER: no limit), for the machine to ask again then. */
bool    pokey_irq(const Pokey *pokey);
EmuTime pokey_irq_at(const Pokey *pokey);
EmuTime pokey_irq_known_until(const Pokey *pokey);

/* Key `code` (0-63, the scan's: KBCODE's bits 0-5) up or down at `now`; Shift, Control,
 * Break. */
void pokey_set_key(Pokey *pokey, unsigned code, bool down, EmuTime now);
void pokey_set_modifiers(Pokey *pokey, bool shift, bool control, bool brk, EmuTime now);

/* Paddle `n`'s count (0-228; POKEY_POT_NONE: none). */
void pokey_set_pot(Pokey *pokey, unsigned n, uint8_t value);

/* A byte received at `now` (the tape's, its line given apart): into SERIN, its IRQ. */
void pokey_serial_in(Pokey *pokey, uint8_t byte, EmuTime now);
/* A device's byte on the input from its start bit at `start`, `bit_cycles` a bit: its bits on
 * the line (SKSTAT bit 4), the input busy (SKSTAT bit 1) until it is in SERIN, 10 bits on
 * (dropped while in initialization). */
void pokey_serial_frame(Pokey *pokey, uint8_t byte, EmuTime start, uint32_t bit_cycles);
/* The serial input's line high or low at `now` (SKSTAT bit 4: a program timing its bits). */
void pokey_set_serial_line(Pokey *pokey, bool high, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_POKEY_POKEY_H */
