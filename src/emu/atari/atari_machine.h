/*
 * emu/atari/atari_machine.h - An Atari 8-bit computer (22, D-148).
 *
 * The 6502C (emu/m6502's m6502_sally: ANTIC's HALT on any cycle), the RAM (the 130XE's four
 * extended banks too), the OS ROM, BASIC, the XEGS's game, the PIA (emu/pia), on the CPU's map
 * of 2 KB pages (22 §1). On the XL/XE PORTB (the PIA's port B, its inputs pulled up) chooses
 * it: bit 0 the OS at C000h-CFFFh and D800h-FFFFh, bit 1 (low) BASIC at A000h, bits 2-3 the
 * extended bank and bit 4 (low) the CPU's access to it at 4000h-7FFFh, bit 5 (low) ANTIC's,
 * bit 6 (low) the XEGS's game at A000h when BASIC is off, bit 7 (low) the self-test (the OS
 * ROM's 1000h-17FFh) at 5000h-57FFh while the OS is on. On the 400/800 the RAM goes up to the
 * model's size, the OS (10 KB) at D800h-FFFFh, the rest open; port B reads joysticks 3 and 4.
 * A write to a ROM is lost; an area with nothing reads the data bus's last byte. A cartridge
 * (atari_cart.h) shows its banks over all of these at 8000h-BFFFh (BASIC and the game too;
 * the right slot's kinds only on the 800); on the XL/XE TRIG3 says whether it drives
 * A000h-BFFFh (RD5).
 *
 * I/O at D000h-D7FFh by address bits 8-10: GTIA (D000h, 32 registers), the parallel bus
 * (D100h), POKEY (D200h, 16), the PIA (D300h, 4), ANTIC (D400h, 16), the cartridge's control
 * (D500h), nothing at D600h-D7FFh. ANTIC (atari_antic.h) runs behind the CPU, caught up
 * before an access to it or GTIA and whenever the CPU reaches a cycle it may hold (HALT,
 * WSYNC's RDY) or a line's start; GTIA (atari_gtia.h) draws behind it. POKEY (emu/pokey)
 * runs lazily too; its /IRQ is given to the CPU ahead (pokey_irq_at) after each access to it
 * and each input.
 *
 * Input: the keyboard's keys by POKEY's codes, Shift, Control and Break; the console's Start,
 * Select and Option (GTIA's CONSOL); the joysticks (the PIA's ports) and their triggers
 * (GTIA's TRIG0-3); Reset (the XL/XE's /RESET; the 400/800's NMI).
 *
 * Time: EmuTime counts CPU cycles; the CPU's `t` is rebased once a slice is past.
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_ATARI_ATARI_MACHINE_H
#define EMU_ATARI_ATARI_MACHINE_H

#include "emu/atari/atari_antic.h"
#include "emu/atari/atari_cart.h"
#include "emu/atari/atari_cas.h"
#include "emu/atari/atari_gtia.h"
#include "emu/atari/atari_model.h"
#include "emu/atari/atari_sio.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/m6502/m6502.h"
#include "emu/m6502/m6502_watch.h"
#include "emu/pia/pia6520.h"
#include "emu/pokey/pokey.h"

CORE_EXTERN_C_BEGIN

#define ATARI_RAM_SIZE 0x10000u
#define ATARI_EXT_SIZE (4u * ATARI_BANK_SIZE)

/* PORTB's bits on the XL/XE. */
#define ATARI_PORTB_OS        0x01u   /* high: the OS ROM */
#define ATARI_PORTB_BASIC     0x02u   /* low: BASIC */
#define ATARI_PORTB_BANK      0x0Cu   /* the extended bank */
#define ATARI_PORTB_CPU_EXT   0x10u   /* low: the CPU sees the bank at 4000h */
#define ATARI_PORTB_ANTIC_EXT 0x20u   /* low: ANTIC sees it (the 130XE) */
#define ATARI_PORTB_GAME      0x40u   /* low: the XEGS's game */
#define ATARI_PORTB_SELF_TEST 0x80u   /* low: the self-test */

/* The firmware (22 §7): the OS (the 400/800's in its last 10 KB), BASIC, the XEGS's game. */
typedef struct AtariRoms {
    uint8_t os[ATARI_OS_SIZE];
    uint8_t basic[ATARI_BASIC_SIZE];
    uint8_t game[ATARI_GAME_SIZE];
} AtariRoms;

typedef struct AtariMachine {
    const AtariModel *model;
    bool              pal;
    uint32_t          cpu_hz;
    M6502             cpu;
    Pia6520           pia;
    AtariAntic        antic;
    AtariGtia         gtia;
    Pokey             pokey;
    EmuSound          sound;
    AtariRoms         roms;
    uint8_t           ram[ATARI_RAM_SIZE];
    uint8_t           ext[ATARI_EXT_SIZE];       /* the 130XE's banks */
    uint8_t           nowhere[M6502_PAGE_SIZE];  /* the writes no memory takes */
    uint8_t           fill[M6502_PAGE_SIZE];     /* FFh: a cartridge's undriven half */
    /* each page's sides as the map has them (NULL: I/O, an open area), the CPU given them
     * but where watched memory is (its bus then) */
    const uint8_t    *page_read[M6502_PAGE_COUNT];
    uint8_t          *page_write[M6502_PAGE_COUNT];
    uint8_t           breaks[0x10000u / 8u];     /* the debugger's breakpoints, a bit each */
    EmuWatches        watch;                     /* the debugger's watches (D-050) */
    AtariCart         cart;                      /* type NULL: none */
    EmuSched          sched;
    uint64_t          slice_start;               /* the CPU cycles before its `t` 0 */
    uint8_t           portb;                     /* PORTB as the map follows it */
    const uint8_t    *antic_bank;                /* what ANTIC sees at 4000h-7FFFh */
    uint8_t           sticks[4];                 /* the joysticks' lines (low: pressed) */
    AtariSio          sio;                       /* the serial bus's devices */
    unsigned          sio_event;
    unsigned          pokey_event;               /* POKEY's IRQ foreseen again (two-tone) */
    bool              fast_load;                 /* SIO's calls done at once */
    uint16_t          sio_entry;                 /* the OS's SIO (where SIOV jumps) */
    uint8_t          *xex;                       /* a program waiting for the OS's boot */
    size_t            xex_size, xex_pos;
    uint16_t          xex_first;                 /* its first segment's start */
    bool              xex_loading;               /* its segments' INITADs being called */
    AtariCas          tape;                      /* the program recorder's */
    bool              tape_loaded;
    bool              tape_pressed;              /* PLAY down */
    bool              tape_recording;            /* RECORD down too */
    bool              motor;                     /* the PIA's CA2 low */
    unsigned          tape_event;
    void            (*ran)(void *user);          /* atari_machine_set_ran's */
    void             *ran_user;
} AtariMachine;

/* A machine of `model` (PAL or NTSC) with the firmware `roms` (copied), switched on. NULL if
 * out of memory. */
AtariMachine *atari_machine_create(const AtariModel *model, bool pal, const AtariRoms *roms);
void          atari_machine_destroy(AtariMachine *machine);

/* Power on: RAM cleared, POKEY's and the chips' registers cleared, the reset. */
void atari_machine_power_on(AtariMachine *machine);

/* /RESET: the CPU's and the PIA's (PORTB's inputs high again). */
void atari_machine_reset(AtariMachine *machine);

/* Runs until `until` (cycles) or a stop. */
EmuStop atari_machine_run(AtariMachine *machine, EmuTime until);

/* `fn` called at the end of each run (atari_machine_run, whoever runs it: the front's keys
 * held until the OS boots); NULL: none. */
void atari_machine_set_ran(AtariMachine *machine, void (*fn)(void *user), void *user);

/* From a callback: the run ends after the current instruction. */
void atari_machine_request_stop(AtariMachine *machine);

/* Past the CPU's reset sequence, at the reset vector's instruction. */
void atari_machine_start(AtariMachine *machine);

CORE_INLINE EmuTime atari_machine_now(const AtariMachine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* Inputs at the current time. `code` POKEY's (0-63); `keys` the console's low bits
 * pressed (ATARI_CONSOLE_*); a joystick's directions (ATARI_STICK_*, set: pressed). */
#define ATARI_CONSOLE_START  0x01u
#define ATARI_CONSOLE_SELECT 0x02u
#define ATARI_CONSOLE_OPTION 0x04u
#define ATARI_STICK_UP    0x01u
#define ATARI_STICK_DOWN  0x02u
#define ATARI_STICK_LEFT  0x04u
#define ATARI_STICK_RIGHT 0x08u
#define ATARI_STICK_FIRE  0x10u
void atari_machine_set_key(AtariMachine *machine, unsigned code, bool down);
void atari_machine_set_modifiers(AtariMachine *machine, bool shift, bool control, bool brk);
void atari_machine_set_console(AtariMachine *machine, uint8_t pressed);
void atari_machine_set_stick(AtariMachine *machine, unsigned stick, uint8_t pressed);

/* Paddle `paddle`'s count (POKEY's POT, 1 turned fully right to 228 fully left;
 * POKEY_POT_NONE: none): a port's pair are paddles 2 x port and 2 x port + 1, on the XL/XE's
 * two ports or the 800's four. Their buttons are the port's Left and Right lines
 * (ATARI_PADDLE_BUTTON_A and _B, through atari_machine_set_stick). */
#define ATARI_PADDLES_XL  4u
#define ATARI_PADDLES_800 8u
#define ATARI_PADDLE_BUTTON_A ATARI_STICK_LEFT
#define ATARI_PADDLE_BUTTON_B ATARI_STICK_RIGHT
void atari_machine_set_paddle(AtariMachine *machine, unsigned paddle, uint8_t count);

/* Fast load: the OS's SIO calls (its routine, where SIOV at E459h jumps; the OS ROM on) for
 * the disk drives done at once (atari_sio_call), as SIO returns (Y and DSTATS its status).
 * Off: on the bus. */
void atari_machine_set_fast_load(AtariMachine *machine, bool on);

/* A disk (an ATR image; NULL: a blank one) put in drive `drive` (0: D1), or taken out. False
 * with why in `error` (not an ATR). */
bool atari_machine_insert_disk(AtariMachine *machine, unsigned drive, const uint8_t *atr,
                               size_t size, CoreError *error);
void atari_machine_eject_disk(AtariMachine *machine, unsigned drive);

/* The program recorder (22 §8): a tape (a CAS file; NULL: a blank one) put in, PLAY up;
 * taken out. False with why in `error`. PLAY down or up; RECORD and PLAY down (what POKEY
 * sends goes at the tape's end). The tape turns while PLAY is down and the motor on (the
 * PIA's CA2 low). With fast load the OS's SIO calls for it (device 60h: a record read or
 * written) are done at once. */
bool atari_machine_insert_tape(AtariMachine *machine, const uint8_t *cas, size_t size,
                               CoreError *error);
void atari_machine_eject_tape(AtariMachine *machine);
void atari_machine_press_play(AtariMachine *machine, bool down);
void atari_machine_press_record(AtariMachine *machine);
/* A cartridge (a CAR file or a raw ROM, atari_cart.h) put in, at its first banks; taken out.
 * As on the machine, it is to be switched on again (atari_machine_power_on) after either.
 * False with why in `error` (the one there kept). */
bool atari_machine_insert_cart(AtariMachine *machine, const uint8_t *data, size_t size,
                               CoreError *error);
void atari_machine_eject_cart(AtariMachine *machine);

/* The disks, the tape (PLAY up, at its place) and the cartridge moved from machine `from` to
 * `to` (another model: the ones `to` had taken out). */
void atari_machine_move_media(AtariMachine *to, AtariMachine *from);

/* A program (XEX, checked: atari_xex_check) loaded when the OS boots (its first SIO call for
 * D1; the drive not asked), at once, as DOS does (atari_xex.h): its segments put in
 * memory, their INITADs called, RUNAD jumped to (none set: the first segment's start). Kept
 * across resets until then. */
void atari_machine_load_xex(AtariMachine *machine, const uint8_t *xex, size_t size);

/* The Reset key: on the XL/XE the system's reset; on the 400/800 ANTIC's RNMI. */
void atari_machine_reset_key(AtariMachine *machine);

/* Runs to the end of the frame ANTIC is in (or a stop). */
EmuStop atari_machine_run_frame(AtariMachine *machine);

/* The debugger's (D-050): a breakpoint at `address` (the CPU stops before its instruction:
 * EMU_STOP_BREAK); the watches (copied; none: count 0; the RAM's bytes numbered 0-FFFFh, met
 * where the CPU reaches the RAM itself, not a ROM, I/O or the 130XE's bank over it), the run
 * stopping after the instruction that meets one (EMU_STOP_WATCH); after it, the watch met
 * (false if none). */
void atari_machine_set_breakpoint(AtariMachine *machine, uint16_t address, bool on);
bool atari_machine_breakpoint(const AtariMachine *machine, uint16_t address);
void atari_machine_set_watches(AtariMachine *machine, const EmuWatch *watches, unsigned count);
bool atari_machine_watch_hit(const AtariMachine *machine, unsigned *index);

/* The CPU's memory as mapped now, without effects (I/O as the chips' peeks give it), and
 * written (a ROM's byte lost, as the CPU's write). */
uint8_t atari_machine_peek(const AtariMachine *machine, uint16_t address);
void    atari_machine_poke(AtariMachine *machine, uint16_t address, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_MACHINE_H */
