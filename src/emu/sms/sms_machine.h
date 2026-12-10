/*
 * emu/sms/sms_machine.h - A Master System (17, D-099).
 *
 * The Z80, the VDP (tms9918's Sega chips), the SN76489, the 8 KB of RAM,
 * the memory control (3Eh: which medium the bus sees), the cartridge and
 * the card with their mappers (sms_cart), the controller ports (pads, the
 * Light Phaser) and their I/O control (3Fh), pause (the NMI) and the reset
 * button.
 *
 * Memory (17 §1): 0000h-BFFFh the medium the memory control enables (the
 * cartridge, else the card; FFh without one), through its mapper; C000h-
 * DFFFh the RAM, seen again at E000h-FFFFh. The CPU's pages 0-2 point
 * straight at the medium's banks (a fixed first kilobyte made into a page
 * of its own when slot 0's bank is not 0); a page is hooked only where
 * the mapper has a register, and page 3 (the RAM in two halves, the Sega
 * mapper's registers at FFFCh-FFFFh) always.
 *
 * Ports, A7, A6 and A0 decoded (a table of eight): 3Eh memory control,
 * 3Fh I/O control, 7Eh/7Fh the V and H counters (read) and the PSG
 * (written), BEh/BFh the VDP, DCh/DDh the controllers.
 *
 * With a BIOS (SMS_BIOS) power on enables it, the RAM and I/O (E3h) and
 * the CPU runs it from 0000h: it finds the medium and starts it. Every
 * medium's mapper sees the CPU's writes, enabled or not.
 * Without a BIOS (17 §7) power on starts the medium as the BIOS leaves
 * the machine: the memory control enabling the cartridge (ABh), or the
 * card (CBh) if no cartridge is in, its value at C000h too; SP DFF0h,
 * IM 1, interrupts off, at 0000h.
 *
 * Time (17 §3): master time counts T-states (3.579545 MHz NTSC, 3.546893
 * MHz PAL); no wait states. The VDP is brought up to the CPU at its ports
 * and at each run's end; a run stops where /INT may rise.
 *
 * Ownership: sms_machine_create allocates everything; nothing is allocated
 * while it runs. Thread-safety: none; on its emulation thread.
 */
#ifndef EMU_SMS_SMS_MACHINE_H
#define EMU_SMS_SMS_MACHINE_H

#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/sms/sms_cart.h"
#include "emu/sms/sms_model.h"
#include "emu/sn76489/sn76489.h"
#include "emu/ym2413/ym2413.h"
#include "emu/tms9918/tms9918.h"
#include "emu/z80/z80.h"
#include "emu/z80/z80_watch.h"

CORE_EXTERN_C_BEGIN

/* A pad's buttons (sms_machine_set_pad): set while pressed. */
#define SMS_PAD_UP    0x01u
#define SMS_PAD_DOWN  0x02u
#define SMS_PAD_LEFT  0x04u
#define SMS_PAD_RIGHT 0x08u
#define SMS_PAD_1     0x10u
#define SMS_PAD_2     0x20u

#define SMS_PADS 2u

/* The memory control's (3Eh) bit that turns the RAM off. */
#define SMS_MC_RAM 0x10u

typedef enum SmsStop {
    SMS_STOP_TIME,       /* the time asked for was reached */
    SMS_STOP_BREAK,      /* before an instruction at a breakpoint */
    SMS_STOP_REQUEST,    /* sms_machine_request_stop */
    SMS_STOP_WATCH       /* after an instruction that met a watch (sms_machine_watch_hit) */
} SmsStop;

/* The media slots. */
typedef enum SmsMedium {
    SMS_CARTRIDGE,
    SMS_CARD,
    SMS_BIOS,            /* the user's (sms_model's dumps), in the machine's ROM socket */
    SMS_MEDIA
} SmsMedium;

typedef struct SmsMachine {
    Z80             z;
    const SmsModel *model;
    Tms9918         vdp;
    Sn76489         psg;
    Ym2413          fm;             /* the FM unit's (model->fm) */
    uint8_t         audio_control;  /* F2h (model->fm): bit 0 the FM chip, bit 1 the PSG's
                                     * opposite: both or neither when they match */
    EmuSched        sched;
    EmuSound        sound;
    uint8_t         system[2u * SMS_RAM_SIZE];   /* the RAM in its second half (a half's base) */
    uint8_t        *ram;
    uint8_t         page0[SMS_BANK_SIZE];   /* slot 0 with its fixed first kilobyte */
    uint8_t         unmapped[SMS_BANK_SIZE];   /* FFh */
    SmsCart         media[SMS_MEDIA];       /* rom NULL: empty */
    SmsCart        *mapped;                 /* the medium the memory control enables, or NULL */
    uint8_t         memory_control;         /* 3Eh */
    uint8_t         io_control;             /* 3Fh */
    uint8_t         th;                     /* the TH pins' levels: bit 0 port A, bit 1 B */
    uint8_t         pad[SMS_PADS];          /* SMS_PAD_* pressed */
    bool            reset_pressed;
    int8_t          phaser_port;            /* the Light Phaser's port (0, 1), or -1 */
    int             aim_x, aim_y;           /* its aim: a picture's pixel, or -1 (off it) */
    EmuTime         slice_start;            /* master time of the CPU's T-state 0 */
    EmuTime         irq_at;                 /* when the VDP's /INT may rise next */
    uint64_t        picture_frames;         /* the VDP's frames when last looked at, ... */
    EmuTime         picture_at;             /* ... and when that frame ended */
    uint8_t         breaks[65536 / 8];      /* breakpoints, a bit per address */
    EmuWatches      watch;                  /* sms_machine_set_watches */
} SmsMachine;

SmsMachine *sms_machine_create(const SmsModel *model);
void        sms_machine_destroy(SmsMachine *machine);

/* Power on: RAM and VRAM cleared, every chip reset, the medium started (17 §7). */
void sms_machine_power_on(SmsMachine *machine);

/* The reset (the CPU's, the chips', the mappers'), the medium started again; RAM kept. */
void sms_machine_reset(SmsMachine *machine);

CORE_INLINE EmuTime sms_machine_now(const SmsMachine *machine)
{
    return machine->slice_start + machine->z.t;
}

/* A frame's T-states: 228 a line, 262 lines (NTSC) or 313 (PAL). */
CORE_INLINE uint32_t sms_machine_frame_tstates(const SmsMachine *machine)
{
    return SMS_LINE_TSTATES * machine->vdp.chip->lines;
}

/* Runs until master time `until`, or until something stops it. */
SmsStop sms_machine_run(SmsMachine *machine, EmuTime until);

/* Runs a frame's time. */
SmsStop sms_machine_run_frame(SmsMachine *machine);

/* From a callback during a run: stops after the current instruction. */
void sms_machine_request_stop(SmsMachine *machine);

/* The last complete picture (tms9918's: TMS_PICTURE_WIDTH a row,
 * sms_machine_picture_height rows), how many there have been, when the last ended. */
CORE_INLINE unsigned sms_machine_picture_height(const SmsMachine *machine)
{
    return tms_picture_height(&machine->vdp);
}

CORE_INLINE uint64_t sms_machine_pictures(const SmsMachine *machine)
{
    return machine->vdp.frames;
}

CORE_INLINE EmuTime sms_machine_picture_at(const SmsMachine *machine)
{
    return machine->picture_at;
}

/* Pad `port` (0, 1): SMS_PAD_* pressed. */
void sms_machine_set_pad(SmsMachine *machine, unsigned port, uint8_t pressed);

/* The Light Phaser (17 §6) in port `port` (0, 1; -1: pads in both): its trigger is that
 * port's button 1 (sms_machine_set_pad, SMS_PAD_1); aimed at the picture's pixel (x, y)
 * (sms_machine_picture_height rows of TMS_PICTURE_WIDTH; outside it: at nothing). It sees
 * light (TH low, the H counter latched at the aim's column) on the lines within 3 of the aim,
 * from its column on, where the aimed pixel is bright (its levels summed 6 or more). */
void sms_machine_set_phaser(SmsMachine *machine, int port);
void sms_machine_aim_phaser(SmsMachine *machine, int x, int y);

/* The pause button pressed (the NMI). */
void sms_machine_pause(SmsMachine *machine);

/* The reset button (the models that have one: DDh bit 4) held or let go. */
void sms_machine_set_reset_button(SmsMachine *machine, bool pressed);

/* A cartridge, a card or a BIOS (`cart`, taken: left empty; the one there before closed);
 * the machine is not switched on again: the front end does, as one must. A card into a model
 * without the slot is refused (false, `cart` kept). A BIOS is a medium opened as any (with
 * the Sega mapper above 48 KB: the ones with a game). */
bool sms_machine_insert(SmsMachine *machine, SmsMedium medium, SmsCart *cart);
void sms_machine_eject(SmsMachine *machine, SmsMedium medium);

CORE_INLINE const SmsCart *sms_machine_medium(const SmsMachine *machine, SmsMedium medium)
{
    return machine->media[medium].rom != NULL ? &machine->media[medium] : NULL;
}

/* A byte as the CPU reads its memory now, without effects. */
uint8_t sms_machine_peek(const SmsMachine *machine, uint16_t address);

/* ---- Debugging (D-050) ---- */

/* Breakpoints: a run stops before the instruction at one (SMS_STOP_BREAK). */
void sms_machine_set_breakpoint(SmsMachine *machine, uint16_t address, bool on);
bool sms_machine_breakpoint(const SmsMachine *machine, uint16_t address);

/* The watches (copied; none: count 0; the RAM's bytes numbered 0-1FFFh, met at C000h-FFFFh
 * while it is on): a run stops after the instruction that meets one (SMS_STOP_WATCH). The
 * interrupt is watched at 38h (IM 0 and 1) or 1FFh (IM 2: nothing drives the bus). The pages
 * holding watched memory are hooked while they are watched. */
void sms_machine_set_watches(SmsMachine *machine, const EmuWatch *watches, unsigned count);
/* After SMS_STOP_WATCH: the watch met (false if none). */
bool sms_machine_watch_hit(const SmsMachine *machine, unsigned *index);

/* A byte written where the CPU would write it (the RAM, a cartridge's RAM; a mapper's
 * registers left alone). */
void sms_machine_poke(SmsMachine *machine, uint16_t address, uint8_t value);

/* The enabled medium's bank in `slot` (0-2) as its mapper's register sets it; false without
 * a register there. */
bool sms_machine_set_bank(SmsMachine *machine, unsigned slot, uint8_t bank);

/* A port read as an IN would now, without effects (the VDP's ports: FFh); written as an OUT. */
uint8_t sms_machine_peek_port(SmsMachine *machine, uint16_t port);
void    sms_machine_out(SmsMachine *machine, uint16_t port, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_MACHINE_H */
