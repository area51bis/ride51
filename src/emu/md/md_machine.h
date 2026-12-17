/*
 * emu/md/md_machine.h - A Mega Drive (21, D-149).
 *
 * The 68000 (emu/m68k) on its map of 4 KB pages (21 §1): the cartridge
 * (md_cart.h: the ROM's pages host pointers through Sega's mapper, its
 * SRAM's through the bus), the work RAM's 64 KB mirrored over
 * E00000h-FFFFFFh; the rest through a table of handlers by the address's
 * top byte, and A1xxxxh's by its next byte:
 *   - A00000h-A0FFFFh: the Z80's space while the 68000 holds its bus
 *     (BUSREQ): its 8 KB of RAM (a word's high byte written, a byte read
 *     in both halves), the bank register; open bus without the bus;
 *   - A10001h-A1001Fh: the version register (the model's region and
 *     standard, no expansion unit), the three ports' data and control
 *     registers (ports 1 and 2's pads, md_pad.h; three-button ones at
 *     first) and their serial registers;
 *   - A11100h: BUSREQ, its bit 0 read as BUSACK (0 once the bus is
 *     given: asked, the Z80 out of reset and past its instruction);
 *     A11200h: the Z80's RESET;
 *   - A130F1h: the SRAM's switch and write protection; A130F3h-A130FFh:
 *     the mapper's banks;
 *   - a serial EEPROM's lines where its board puts them (md_cart.h);
 *   - with the TMSS (md_machine_set_tmss): the version 1; A14000h-A14003h,
 *     which must hold "SEGA" for the VDP to answer (an access to it before
 *     locks the 68000 up till a reset, as the console's bus never answers);
 *     A14101h's bit 0, the cartridge in the place of the TMSS's ROM (the
 *     user's, mirrored over the cartridge's space, from power on and each
 *     reset); without its ROM the cartridge starts at once.
 * What is not decoded reads as open bus: the word prefetched last (IRC).
 * The bus drops TAS's write (m68k.h).
 *
 * Time: EmuTime counts master cycles from power on; the 68000's cycle is
 * 7 of them. A line is 3420, a frame the model's lines.
 *
 * C00000h-DFFFFFh are the VDP's (md_vdp.h): its interrupts (HINT level 4,
 * VINT level 6) autovectored, its DMA from the 68000's space holding the CPU.
 *
 * The Z80 is md_z80.h's, the YM2612 in its space; the PSG the VDP's
 * (md_vdp.h).
 *
 * A debugger's breakpoints are the CPU's marks; its watches (emu_watch.h,
 * the work RAM's bytes numbered 0-FFFFh, met in each of its mirrors) make
 * the pages with watched memory go through the bus; its exception
 * breakpoints are the vectors' numbers. The Z80 has its own (md_z80.h).
 *
 * Thread-safety: none; the machine runs on the emulation thread.
 */
#ifndef EMU_MD_MD_MACHINE_H
#define EMU_MD_MD_MACHINE_H

#include "emu/common/emu_sched.h"
#include "emu/common/emu_sound.h"
#include "emu/common/emu_stop.h"
#include "emu/common/emu_watch.h"
#include "emu/eeprom24/eeprom24.h"
#include "emu/m68k/m68k.h"
#include "emu/md/md_cart.h"
#include "emu/md/md_model.h"
#include "emu/md/md_vdp.h"
#include "emu/sn76489/sn76489.h"
#include "emu/ym2612/ym2612.h"
#include "emu/z80/z80.h"
#include "emu/z80/z80_watch.h"

CORE_EXTERN_C_BEGIN

#define MD_WRAM_SIZE 0x10000u
#define MD_ZRAM_SIZE 0x2000u     /* the Z80's RAM ... */
#define MD_Z80_RAM_END 0x4000u   /* ... mirrored once below 4000h */
#define MD_Z80_UNIT  15u          /* master cycles a Z80 T-state, the PSG's clock */
#define MD_FM_DIVIDER  7u         /* the YM2612's clock: the master's / 7 */
#define MD_PSG_DIVIDER MD_Z80_UNIT
#define MD_LINE      3420u        /* master cycles a line */
#define MD_CPU_UNIT  7u           /* master cycles a 68000 cycle */
#define MD_LOW_PASS_HZ 3390u     /* the console's output filter (BlastEm's, a Model 1's) */
#define MD_PORTS     3u           /* pad 1, pad 2, the extension port */
#define MD_IO_REGISTERS 16u       /* A10001h-A1001Fh, a byte every other address */
#define MD_TMSS_SIZE  0x800u      /* the TMSS's ROM */

/* The TMSS ROM's good dumps' SHA-1s (app_rom_find's list). */
extern const char md_tmss_roms[];

struct MdMachine;

/* A handler of the 68000's bus (m68k.h's read and write, `address` 24 bits). */
typedef uint16_t (*MdRead)(struct MdMachine *machine, uint32_t address, unsigned flags);
typedef void     (*MdWrite)(struct MdMachine *machine, uint32_t address, uint16_t value,
                            unsigned flags);

/* A control port's pad (md_pad.h). */
typedef enum MdPadType { MD_PAD_NONE, MD_PAD_THREE, MD_PAD_SIX, MD_PAD_TYPES } MdPadType;

typedef struct MdPad {
    uint8_t  type;           /* MdPadType */
    uint8_t  step;           /* the six-button pad's count of TH's changes */
    uint16_t held;           /* MD_PAD_* */
    EmuTime  edge;           /* when TH last changed */
} MdPad;

#define MD_PORT_PADS 2u   /* control ports 1 and 2 */
#define MD_PADS      4u   /* and the J-Cart's two (md_cart.h) */

typedef struct MdMachine {
    const MdModel *model;
    M68k           cpu;
    MdCart         cart;            /* empty without one */
    EmuWatches     watch;           /* md_machine_set_watches */
    EmuSched       sched;
    EmuSound       sound;
    Ym2612         fm;              /* in the Z80's space (md_z80.h) */
    Sn76489        psg;             /* in the VDP's ports */
    unsigned       line_event;      /* each line's start (the V counter's step) */
    unsigned       vint_event;
    uint64_t       slice_start;     /* master cycles before the CPU's `t` 0 */
    EmuTime        frame_start;
    uint64_t       frames;
    /* The I/O registers: the version, the ports' data and control, their serial. */
    uint8_t        io[MD_IO_REGISTERS];
    MdPad          pads[MD_PADS];   /* in ports 1 and 2, the J-Cart's 3 and 4 (md_pad.h) */
    bool           jcart_th;        /* the J-Cart's TH, its pads' (written at 380000h) */
    /* The Z80 (md_z80.h): its time's start, its lines, its bank. */
    Z80            z80;
    EmuTime        z80_base;        /* the master time of the Z80's `t` 0 */
    EmuTime        z80_busack_at;   /* when it gives the bus asked for */
    EmuTime        bus_free_at;     /* when a DMA gives the 68000's bus back */
    unsigned       z80_int_event;   /* the end of VINT's /INT */
    bool           z80_busreq;      /* the 68000 asked for its bus */
    bool           z80_reset;       /* RESET held */
    bool           z80_step;        /* a debugger's: its next instruction, then a stop */
    bool           z80_stopped;     /* at a mark, after the step or a watch: the run ends */
    EmuWatches     z80_watch;       /* the Z80's (md_z80_set_watches) */
    uint16_t       z80_bank;        /* A15-A23 of its window on the 68000's space */
    /* The cartridge's /TIME registers. */
    uint8_t        sram_control;    /* A130F1h: bit 0 the SRAM mapped, bit 1 protected */
    uint8_t        banks[MD_CART_SPACE / MD_CART_WINDOW];   /* the mapper's */
    /* A serial EEPROM's board (the cartridge's eeprom). */
    Ee24           eeprom;          /* over the cartridge's sram */
    bool           eeprom_rom;      /* Acclaim's 32 Mbit board: the ROM read, not the chip */
    /* The TMSS (md_machine_set_tmss). */
    bool           tmss;            /* the console has it: its version 1 */
    uint8_t       *boot;            /* its ROM (owned), or NULL */
    size_t         boot_size;
    bool           boot_mapped;     /* its ROM in the cartridge's place (A14101h's bit 0) */
    uint8_t        tmss_register[4];   /* A14000h-A14003h: "SEGA" lets the VDP answer */
    /* The bus's handlers by the address's top byte; A1xxxxh's by the next. */
    MdRead         read[256];
    MdWrite        write[256];
    MdRead         control_read[256];
    MdWrite        control_write[256];
    MdVdp          vdp;
    uint8_t        wram[MD_WRAM_SIZE];
    uint8_t        zram[MD_Z80_RAM_END];   /* both halves kept alike */
    uint8_t        zscratch[Z80_PAGE_SIZE]; /* what a hooked page's access is to read */
} MdMachine;

#include "emu/md/md_pad.h"
#include "emu/md/md_z80.h"


/* ---- For the machine's parts: its bus's handlers ---- */

/* What the data bus holds when nothing drives it: the word the 68000 prefetched last. */
CORE_INLINE uint16_t md_open_bus(const MdMachine *m, uint32_t address, unsigned flags)
{
    uint16_t word = m->cpu.r.irc;
    if (flags & M68K_ACCESS_BYTE) {
        return (uint16_t)(address & 1u ? word & 0xFFu : word >> 8);
    }
    return word;
}

/* An 8-bit register read: a byte as it is, a word with it in both halves. */
CORE_INLINE uint16_t md_byte_read(uint8_t value, unsigned flags)
{
    return flags & M68K_ACCESS_BYTE ? value : (uint16_t)(value << 8 | value);
}

/* An 8-bit register's byte as a write gives it: on the odd lines (a word's low byte, a byte
 * at an odd address) or the even ones (a word's high byte, a byte at an even address); -1
 * when the write is not on them. */
CORE_INLINE int md_odd_byte(uint32_t address, uint16_t value, unsigned flags)
{
    if (flags & M68K_ACCESS_BYTE) {
        return address & 1u ? (int)(value & 0xFFu) : -1;
    }
    return value & 0xFF;
}

CORE_INLINE int md_even_byte(uint32_t address, uint16_t value, unsigned flags)
{
    if (flags & M68K_ACCESS_BYTE) {
        return address & 1u ? -1 : (int)(value & 0xFFu);
    }
    return value >> 8;
}

/* ---- API ---- */

/* A machine of `model`, switched on, without a cartridge. NULL if out of memory. */
MdMachine *md_machine_create(const MdModel *model);
void       md_machine_destroy(MdMachine *machine);

/* Puts a cartridge's ROM file in (the one there taken out) and powers on. */
CoreStatus md_machine_insert(MdMachine *machine, const uint8_t *data, size_t size,
                             CoreError *error);

/* Puts a loaded cartridge in (the machine owns it from then on: `cart` left empty) and powers
 * on; the cartridge of `from` (its SRAM as it is) put in the same way; the cartridge taken
 * out (powered on without). */
void md_machine_insert_cart(MdMachine *machine, MdCart *cart);
void md_machine_take_cart(MdMachine *machine, MdMachine *from);
void md_machine_eject(MdMachine *machine);

/* The TMSS: whether the console has it; its ROM (`rom`, `size` bytes, copied; NULL none: the
 * cartridge starts at once). Powers on. */
void md_machine_set_tmss(MdMachine *machine, bool on, const uint8_t *rom, size_t size);

/* Whether the VDP answers: no TMSS, or "SEGA" written to it. */
bool md_machine_vdp_unlocked(const MdMachine *machine);

/* Power on: the RAMs and the VDP cleared, a frame begun, then the reset. */
void md_machine_power_on(MdMachine *machine);

/* The reset button: the 68000's reset, the Z80 held in reset without its bus asked, the
 * ports, the SRAM's switch, the mapper's banks and the TMSS (its ROM mapped, the VDP locked)
 * as at power on (the VDP as it is). */
void md_machine_reset(MdMachine *machine);

/* Runs until `until` (master cycles) or a stop. */
EmuStop md_machine_run(MdMachine *machine, EmuTime until);
EmuStop md_machine_run_frame(MdMachine *machine);

/* From a callback: the run ends after the current instruction. */
void md_machine_request_stop(MdMachine *machine);

/* Runs a pending reset sequence, so that the next instruction is the program's first, at
 * its vector: where a debugger finds the machine as it starts. */
void md_machine_start(MdMachine *machine);

/* Breakpoints: the CPU stops before a marked address's instruction (24 bits, even). */
void md_machine_set_breakpoint(MdMachine *machine, uint32_t address, bool on);
/* The watches (copied; none: count 0; the work RAM's bytes numbered 0-FFFFh, met wherever
 * the CPU sees them; exceptions by their vectors' numbers). */
void md_machine_set_watches(MdMachine *machine, const EmuWatch *watches, unsigned count);
/* After EMU_STOP_WATCH: the watch met (false if none). */
bool md_machine_watch_hit(const MdMachine *machine, unsigned *index);

CORE_INLINE EmuTime md_machine_now(const MdMachine *machine)
{
    return machine->slice_start + machine->cpu.t;
}

/* A master time as the CPU's `t` (0 if past the slice's start, M68K_NEVER for never). */
CORE_INLINE uint32_t md_machine_cpu_time(const MdMachine *machine, EmuTime when)
{
    if (when == EMU_TIME_NEVER) {
        return M68K_NEVER;
    }
    if (when <= machine->slice_start) {
        return 0;
    }
    if (when - machine->slice_start >= M68K_NEVER) {
        return M68K_NEVER - 1u;
    }
    return (uint32_t)(when - machine->slice_start);
}

/* The pictures completed (each at the picture's end), and when the last was. */
CORE_INLINE uint64_t md_machine_pictures(const MdMachine *machine)
{
    return machine->vdp.pictures;
}

/* When the last picture was completed. */
CORE_INLINE EmuTime md_machine_picture_at(const MdMachine *machine)
{
    return machine->vdp.picture_at;
}

/* When the current frame ends; master cycles a frame. */
EmuTime md_machine_frame_end(const MdMachine *machine);
EmuTime md_machine_frame_ticks(const MdMachine *machine);

/* The 68000's memory without effects (what is not memory read as FFh), and written (the
 * ROM too). */
uint8_t md_machine_peek(const MdMachine *machine, uint32_t address);
/* What the cartridge shows at the CPU's `address` now: its ROM's byte (false: none, or the
 * SRAM's), its SRAM's (false: none, or the ROM's); the offset in `out`. */
bool    md_machine_rom_at(const MdMachine *machine, uint32_t address, uint32_t *out);
bool    md_machine_sram_at(const MdMachine *machine, uint32_t address, uint32_t *out);
void    md_machine_poke(MdMachine *machine, uint32_t address, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_MACHINE_H */
