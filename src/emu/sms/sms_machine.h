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
 * The Game Gear (model->gg_ports, 17 §9, D-115): ports 00h-06h its own
 * (a ninth row): 00h Start (bit 7, low pressed) and the region (bit 6,
 * export), 01h-05h the EXT port's data and direction and the serial
 * port's registers (kept, nothing plugged in: 04h FFh), 06h the PSG's
 * stereo; its other ports under 3Eh nothing (no mirrors of 3Eh and 3Fh);
 * Start in place of Pause (no NMI); one pad (port A), no Light
 * Phaser. Its BIOS shows over the cartridge's first kilobyte while the
 * memory control's bit 3 is low; the cartridge is always enabled.
 * In its Master System mode (sms_mode: a Master System cartridge through a
 * converter, which grounds the cartridge's MS pin) it is a Master System:
 * the VDP's CRAM a byte a color (TMS_5378_SMS), no ports 00h-06h, Start
 * the Pause (the NMI); the LCD shows the picture squeezed (sms_machine_render).
 *
 * With a BIOS (SMS_BIOS) power on enables it, the RAM and I/O (E3h) and
 * the CPU runs it from 0000h: it finds the medium and starts it. Every
 * medium's mapper sees the CPU's writes, enabled or not.
 * Without a BIOS (17 §7) power on starts the medium as the BIOS leaves
 * the machine: the memory control enabling the cartridge (ABh), or the
 * card (CBh) if no cartridge is in, its value at C000h too; SP DFF0h,
 * IM 1, interrupts off, at 0000h.
 *
 * The ColecoVision (model io SMS_IO_COLECO, D-127): its BIOS (the user's,
 * else a boot of our own: sms_machine_reset) at 0000h-1FFFh, nothing at
 * 2000h-5FFFh, 1 KB of RAM mirrored over 6000h-7FFFh, the cartridge at
 * 8000h-FFFFh (the MegaCart's: its last bank at 8000h, the bank at C000h
 * chosen by reading FFC0h-FFFFh); the RAM's page always hooked, page 3
 * for the MegaCart. Ports by A7, A6 and A5: 80h-9Fh the controllers'
 * keypads, C0h-DFh their sticks (written: which they read), A0h-BFh the
 * VDP, E0h-FFh the PSG and the controllers (A1 the second). The VDP's
 * interrupt is the NMI, as it rises. The Super Game Module
 * (sms_machine_set_sgm): its AY-3-8910 at 50h-52h, its 32 KB of RAM over
 * 2000h-7FFFh (53h bit 0) and over the BIOS (7Fh bit 1 low).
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

#include "emu/ay/ay.h"
#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/ppi/ppi8255.h"
#include "emu/sms/sms_cart.h"
#include "emu/sms/sms_model.h"
#include "emu/sms/sms_tape_rec.h"
#include "emu/sn76489/sn76489.h"
#include "emu/tape/tape.h"
#include "emu/tms9918/tms9918.h"
#include "emu/ym2413/ym2413.h"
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

/* The SC-3000's keys (sms_machine_set_key, D-122): the SK-1100's matrix, row (the 8255's port
 * C bits 0-2) by line (port A's bits 0-7, port B's 0-3 as 8-11; MAME's names); RESET is no
 * line: the NMI, as the SG-1000's Pause. */
#define SMS_KEY_LINES 12u
#define SMS_KEY_ROWS  7u
#define SMS_KEY(row, line) ((row) * SMS_KEY_LINES + (line))

typedef enum SmsKey {
    SMS_KEY_1 = SMS_KEY(0, 0), SMS_KEY_Q, SMS_KEY_A, SMS_KEY_Z, SMS_KEY_ENG_KANA, SMS_KEY_COMMA,
    SMS_KEY_K, SMS_KEY_I, SMS_KEY_8,
    SMS_KEY_2 = SMS_KEY(1, 0), SMS_KEY_W, SMS_KEY_S, SMS_KEY_X, SMS_KEY_SPACE, SMS_KEY_PERIOD,
    SMS_KEY_L, SMS_KEY_O, SMS_KEY_9,
    SMS_KEY_3 = SMS_KEY(2, 0), SMS_KEY_E, SMS_KEY_D, SMS_KEY_C, SMS_KEY_HOME_CLR, SMS_KEY_SLASH,
    SMS_KEY_SEMICOLON, SMS_KEY_P, SMS_KEY_0,
    SMS_KEY_4 = SMS_KEY(3, 0), SMS_KEY_R, SMS_KEY_F, SMS_KEY_V, SMS_KEY_INS_DEL, SMS_KEY_PI,
    SMS_KEY_COLON, SMS_KEY_AT, SMS_KEY_MINUS,
    SMS_KEY_5 = SMS_KEY(4, 0), SMS_KEY_T, SMS_KEY_G, SMS_KEY_B,
    SMS_KEY_DOWN = SMS_KEY(4, 5), SMS_KEY_RIGHT_BRACKET, SMS_KEY_LEFT_BRACKET, SMS_KEY_CARET,
    SMS_KEY_6 = SMS_KEY(5, 0), SMS_KEY_Y, SMS_KEY_H, SMS_KEY_N,
    SMS_KEY_LEFT = SMS_KEY(5, 5), SMS_KEY_CR,
    SMS_KEY_YEN = SMS_KEY(5, 8), SMS_KEY_FUNC = SMS_KEY(5, 11),
    SMS_KEY_7 = SMS_KEY(6, 0), SMS_KEY_U, SMS_KEY_J, SMS_KEY_M,
    SMS_KEY_RIGHT = SMS_KEY(6, 5), SMS_KEY_UP,
    SMS_KEY_BREAK = SMS_KEY(6, 8), SMS_KEY_GRAPH, SMS_KEY_CTRL, SMS_KEY_SHIFT,
    SMS_KEY_RESET = SMS_KEY(SMS_KEY_ROWS, 0),
    SMS_KEY_COUNT
} SmsKey;
#define SMS_GG_PORTS 7u          /* the Game Gear's 00h-06h */

/* A ColecoVision controller's keypad (sms_machine_set_keypad): a bit a key, set while held. */
#define SMS_KEYPAD_0     0x0001u   /* ... SMS_KEYPAD_0 << n the key n (0-9) */
#define SMS_KEYPAD_STAR  0x0400u
#define SMS_KEYPAD_HASH  0x0800u
#define SMS_KEYPAD_KEYS  12u

#define SMS_SGM_RAM 0x8000u      /* the Super Game Module's RAM */
#define SMS_BOOT_FONT (96 * 8)   /* our ColecoVision boot's characters 32-127 */

/* The memory control's (3Eh) bit that turns the RAM off. */
#define SMS_MC_RAM 0x10u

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
    uint8_t         system[SMS_BANK_SIZE + SMS_RAM_SIZE];   /* the RAM after 16 KB (so any
                                                            * address has a page's base) */
    uint8_t        *ram;
    uint16_t        ram_mask;               /* the RAM's size less one (sms_model_ram_size) */
    Ppi8255         ppi;                    /* the SC-3000's keyboard's */
    uint16_t        keys[SMS_KEY_ROWS];     /* the SC-3000's keys held: a bit a line */
    Tape            tape;                   /* the SC-3000's deck (sms_machine_insert_tape) */
    bool            tape_recording;         /* the tape takes what is saved (a BIT, or blank) */
    SmsTapeRec      tape_rec;               /* then its BIT file and what is saved */
    size_t          tape_built;             /* the BIT file's bytes `tape` was made of */
    bool            tape_out;               /* the tape output's level (port C bit 4) */
    uint8_t         page0[SMS_BANK_SIZE];   /* slot 0 with its fixed first kilobyte */
    uint8_t         unmapped[SMS_BANK_SIZE];   /* FFh */
    SmsCart         media[SMS_MEDIA];       /* rom NULL: empty */
    SmsCart        *mapped;                 /* the medium the memory control enables, or NULL */
    bool            cart_high;              /* its RAM over the machine's at C000h (D-122) */
    uint8_t         memory_control;         /* 3Eh */
    uint8_t         io_control;             /* 3Fh */
    uint8_t         th;                     /* the TH pins' levels: bit 0 port A, bit 1 B */
    uint8_t         pad[SMS_PADS];          /* SMS_PAD_* pressed */
    bool            reset_pressed;
    bool            pause_pressed;          /* the console's Pause (the Game Gear's Start) */
    bool            sms_mode;               /* a Game Gear in its Master System mode */
    uint8_t         gg_reg[SMS_GG_PORTS];   /* the Game Gear's ports 01h-06h (0: 00h's unused) */
    uint16_t        bios_shown;             /* the BIOS's bytes over the cartridge now (0: none) */
    int8_t          phaser_port;            /* the Light Phaser's port (0, 1), or -1 */
    int             aim_x, aim_y;           /* its aim: a picture's pixel, or -1 (off it) */
    EmuTime         slice_start;            /* master time of the CPU's T-state 0 */
    EmuTime         irq_at;                 /* when the VDP's /INT may rise next */
    uint64_t        picture_frames;         /* the VDP's frames when last looked at, ... */
    EmuTime         picture_at;             /* ... and when that frame ended */
    bool            coleco;                 /* a ColecoVision: its bus, the VDP's NMI (D-127) */
    bool            nmi_line;               /* the VDP's interrupt as the NMI last saw it */
    bool            keypad_mode;            /* the controllers give their keypads (80h), else
                                             * their sticks (C0h) */
    uint16_t        keypad[SMS_PADS];       /* each controller's keys held (SMS_KEYPAD_*) */
    uint8_t         cv_bank;                /* the MegaCart's bank at C000h */
    bool            sgm;                    /* the Super Game Module plugged in */
    bool            sgm_lower;              /* its RAM at 0000h-1FFFh (7Fh bit 1 low) */
    bool            sgm_upper;              /* its RAM at 2000h-7FFFh (53h bit 0) */
    Ay              ay;                     /* its AY-3-8910 */
    uint8_t         sgm_ram[SMS_SGM_RAM];
    uint8_t         boot_font[SMS_BOOT_FONT];   /* our boot's characters (0: none given) */
    bool            has_boot_font;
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
EmuStop sms_machine_run(SmsMachine *machine, EmuTime until);

/* Runs a frame's time. */
EmuStop sms_machine_run_frame(SmsMachine *machine);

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

/* Pad `port` (0, 1; a model with one pad: 0 only): SMS_PAD_* pressed. */
void sms_machine_set_pad(SmsMachine *machine, unsigned port, uint8_t pressed);

/* The Light Phaser (17 §6) in port `port` (0, 1; -1: pads in both; a model with one pad, an
 * SG-1000 or SC-3000: none, always): its trigger is that
 * port's button 1 (sms_machine_set_pad, SMS_PAD_1); aimed at the picture's pixel (x, y)
 * (sms_machine_picture_height rows of TMS_PICTURE_WIDTH; outside it: at nothing). It sees
 * light (TH low, the H counter latched at the aim's column) on the lines within 3 of the aim,
 * from its column on, where the aimed pixel is bright (its levels summed 6 or more). */
void sms_machine_set_phaser(SmsMachine *machine, int port);
void sms_machine_aim_phaser(SmsMachine *machine, int x, int y);

/* The console's button held or let go: Pause (the NMI as it goes down; the SC-3000's RESET
 * key), the Game Gear's Start (00h bit 7). */
void sms_machine_set_pause(SmsMachine *machine, bool pressed);

/* A Game Gear's Master System mode on or off (a model that is not one: nothing), its VDP
 * made so; then the machine is switched on again (sms_machine_power_on). */
void sms_machine_set_sms_mode(SmsMachine *machine, bool on);

/* The screen's size: a Game Gear's LCD (model->lcd_width x lcd_height), else the whole
 * picture's. */
void sms_machine_screen_size(const SmsMachine *machine, unsigned *width, unsigned *height);

/* The screen as 0xRRGGBB pixels, `stride` a row: the picture; a Game Gear's LCD its part
 * centred in the active area, in Master System mode the active area's middle 240 x 216
 * squeezed into it (MAME's: three pixels into two by the LCD's stripes, R G B: R G of the
 * first and B of the second, R of the second and G B of the third; each row from four lines,
 * a sixth, a third, a third and a sixth, three lines into two). */
void sms_machine_render(const SmsMachine *machine, uint32_t *pixels, int stride);

/* A ColecoVision controller's (`port` 0, 1) keypad: SMS_KEYPAD_* held (its buttons and stick
 * are the pad's: sms_machine_set_pad, button 1 the left, 2 the right). */
void sms_machine_set_keypad(SmsMachine *machine, unsigned port, uint16_t held);

/* Our ColecoVision boot's characters: 32-127's 8 rows each, put where OS 7 has them (15A3h),
 * which programs take as the BIOS's font (z88dk's); NULL: none (FFh there). Copied; seen at
 * the next reset. Another model: nothing. */
void sms_machine_set_boot_font(SmsMachine *machine, const uint8_t *rows);

/* The Super Game Module plugged into a ColecoVision or taken out (another model: nothing);
 * then the machine is switched on again (sms_machine_power_on). */
void sms_machine_set_sgm(SmsMachine *machine, bool on);

/* An SC-3000's key held or let go (another model: nothing). */
void sms_machine_set_key(SmsMachine *machine, SmsKey key, bool down);

/* ---- The SC-3000's tape (D-122) ---- */

/* A tape into the deck (the one there before taken out), stopped at its start: BIT file
 * `data` (`bit`; `size` 0: a blank tape), which then takes what is saved after its bits, or a
 * TZX file. False with why in `error` (a broken file, a TAP file). */
CoreStatus sms_machine_insert_tape(SmsMachine *machine, const uint8_t *data, size_t size,
                                   bool bit, CoreError *error);
void       sms_machine_eject_tape(SmsMachine *machine);

/* The deck's Play pressed (the tape turns: port B bit 7 its signal) or Stop; the tape made
 * again of its BIT file first once bits were saved on it. */
void sms_machine_play_tape(SmsMachine *machine, bool on);

/* The tape at block `block`'s start (0: rewound), stopped. */
void sms_machine_seek_tape(SmsMachine *machine, size_t block);

/* The tape moved from `from` into `to` (a machine made anew), stopped. */
void sms_machine_move_tape(SmsMachine *to, SmsMachine *from);

/* The BIT file of a tape that takes what is saved (`*size` its bytes), or NULL. */
const uint8_t *sms_machine_tape_bit(const SmsMachine *machine, size_t *size);

/* Whether bits were saved on the tape since the last call. */
bool sms_machine_tape_saved(SmsMachine *machine);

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

/* Breakpoints: a run stops before the instruction at one (EMU_STOP_BREAK). */
void sms_machine_set_breakpoint(SmsMachine *machine, uint16_t address, bool on);
bool sms_machine_breakpoint(const SmsMachine *machine, uint16_t address);

/* The watches (copied; none: count 0; the RAM's bytes numbered from 0, met at C000h-FFFFh
 * while it is on): a run stops after the instruction that meets one (EMU_STOP_WATCH). The
 * interrupt is watched at 38h (IM 0 and 1) or 1FFh (IM 2: nothing drives the bus). The pages
 * holding watched memory are hooked while they are watched. */
void sms_machine_set_watches(SmsMachine *machine, const EmuWatch *watches, unsigned count);
/* After EMU_STOP_WATCH: the watch met (false if none). */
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
