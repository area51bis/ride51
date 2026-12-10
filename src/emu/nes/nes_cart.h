/*
 * emu/nes/nes_cart.h - The NES's cartridges: iNES and NES 2.0 files, the
 * mappers as a table (18 §5, D-109).
 *
 * A file (`.nes`) is a 16-byte header, a trainer (512 bytes for 7000h) if
 * the header says so, the PRG ROM (the CPU's, 16 KB units) and the CHR ROM
 * (the PPU's, 8 KB units; none: 8 KB of CHR RAM). The header says the
 * nametables' mirroring (horizontal, vertical, or four screens with the
 * cartridge's own 2 KB), a battery, the mapper and, NES 2.0's, the
 * submapper, the sizes of PRG RAM and CHR RAM, and the region the game is
 * for. An iNES header with something in bytes 12-15 (a ripper's name,
 * "DiskDude!") keeps only the mapper's low nibble; iNES has 8 KB of PRG
 * RAM at 6000h, NES 2.0 what it says.
 *
 * The ROMs are kept rounded up to a power of two (repeated), so a bank
 * number beyond them wraps as the address lines do. The mapper is a row
 * of the table (nes_mappers): its number and name, its start, its
 * register writes (which set the banks the machine maps: the PRG's 8 KB
 * at 8000h, A000h, C000h, E000h, the PRG RAM's 8 KB at 6000h, the CHR's
 * 1 KB pages, the mirroring), its registers' reads, its timers counted in
 * CPU cycles (run to a cycle, and the cycle they set its IRQ at) and, for a
 * mapper that counts the PPU's A12 rises (the MMC3), each rise and how many
 * more set its IRQ. A slot from 8000h may show the PRG RAM (the FDS's). Variants are
 * data in the row: the submapper with bus conflicts (a write ANDed with
 * the ROM's byte there), the MMC3A's IRQ, the submappers that are the
 * chip (another, such as mapper 4's MMC6, is another chip). An unknown
 * mapper or submapper is refused with its number.
 *
 * - NROM (0): 16 or 32 KB of PRG, 8 KB of CHR.
 * - MMC1 (1): a serial register (five writes, bit 7 resets it; a write
 *   in the cycle after another is ignored: a read-modify-write's second);
 *   PRG in 32 KB or 16 KB (the first or the last fixed), CHR in 8 KB or
 *   two 4 KB, the mirroring, the PRG RAM's enable; for the boards with
 *   512 KB of PRG (SUROM, SXROM) its 256 KB half, with 16 or 32 KB of RAM
 *   (SOROM, SXROM) its bank, from the CHR register in use.
 * - UxROM (2): 16 KB at 8000h, the last fixed at C000h.
 * - CNROM (3): 8 KB CHR banks.
 * - MMC3 (4): two 8 KB PRG banks and a fixed one that swap places, two
 *   2 KB and four 1 KB CHR banks whose halves swap, the mirroring, the
 *   PRG RAM's enable and write protection; the scanline counter clocked
 *   by A12's rises, reloaded at 0 or when asked, its IRQ when it is 0
 *   (the MMC3A's: only when it got there by a decrement or a reload
 *   asked).
 * - AxROM (7): 32 KB PRG banks, one screen of the two chosen.
 * - MMC2 (9): an 8 KB PRG bank and the last three fixed; MMC4 (10): a 16
 *   KB bank and the last fixed; both: each pattern table's half one of two
 *   4 KB banks, as its latch says (the PPU's, set by its reads of tiles
 *   FDh and FEh), the mirroring.
 * - Konami's VRC2 and VRC4 (21, 22, 23, 25) and VRC6 (24, 26), with the
 *   VRCs' IRQ and the VRC6's sound: nes_konami.c.
 * - Sunsoft's FME-7, 5A and 5B (69), the 5B's sound the machine's PSG:
 *   nes_sunsoft.c.
 * - Namco's 129 and 163 (19), the 163's sound and RAM: nes_namco.c.
 * - Nintendo's MMC5 (5), its ExRAM, line counter and sound: nes_mmc5.c.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_NES_NES_CART_H
#define EMU_NES_NES_CART_H

#include "core/status.h"
#include "emu/nes/nes_apu.h"

CORE_EXTERN_C_BEGIN

#define NES_HEADER_SIZE  16u
#define NES_TRAINER_SIZE 512u
#define NES_PRG_BANK     0x2000u     /* the CPU's view: 8 KB slots at 8000h-FFFFh */
#define NES_CHR_BANK     0x0400u     /* the PPU's: 1 KB pages at 0000h-1FFFh */
#define NES_CART_MAX     (8u * 1024u * 1024u)   /* the largest ROM taken */

typedef enum NesMirroring {
    NES_MIRROR_HORIZONTAL,   /* 2000h = 2400h, 2800h = 2C00h (vertical scrolling) */
    NES_MIRROR_VERTICAL,     /* 2000h = 2800h, 2400h = 2C00h (horizontal scrolling) */
    NES_MIRROR_SINGLE_A,     /* every nametable the VRAM's first 1 KB */
    NES_MIRROR_SINGLE_B,     /* its second */
    NES_MIRROR_FOUR,         /* four: the VRAM's two and the cartridge's two */
    NES_MIRROR_MAPPED,       /* each as the mapper says (NesCart.nt) */
    NES_MIRROR_COUNT
} NesMirroring;

/* A nametable's 1 KB as a mapper maps it (NES_MIRROR_MAPPED): the VRAM's `vram` (0 or 1)
 * when `memory` is NULL, else the cartridge's (its CHR, its own RAM), writable or not. */
typedef struct NesNtPage {
    uint8_t *memory;
    uint8_t  vram;
    bool     writable;
} NesNtPage;

/* The region a game is for (NES 2.0's byte 12; iNES: NTSC). */
typedef enum NesRegion {
    NES_REGION_NTSC,
    NES_REGION_PAL,
    NES_REGION_MULTI,
    NES_REGION_DENDY
} NesRegion;

typedef struct NesCart NesCart;

/* What a mapper's write or read changed. */
#define NES_CART_BANKS 0x01u     /* the banks, the mirroring, the PRG RAM's access */
#define NES_CART_IRQ   0x02u     /* the IRQ, or when it comes */
#define NES_CART_NEVER UINT64_MAX
#define NES_CART_NO_LINE 0xFFFFu

/* A mapper, as data. */
typedef struct NesMapper {
    uint16_t    number;      /* iNES's */
    const char *name;        /* "NROM" */
    uint16_t    submappers;  /* bit n: NES 2.0's submapper n is this chip (others refused) */
    uint8_t     conflicts;   /* the submapper with bus conflicts (0: none) */
    uint8_t     old_irq;     /* the submapper of the MMC3A's IRQ (0: none) */
    /* Its state at power on and reset: the banks and mirroring set. */
    void      (*reset)(NesCart *cart);
    /* A CPU write to 4020h-FFFFh at `cycle` where no RAM takes it: NES_CART_* of what
     * changed. NULL: none of its registers. */
    unsigned  (*write)(NesCart *cart, uint64_t cycle, uint16_t address, uint8_t value);
    /* A CPU read of 4020h-FFFFh at `cycle` where no memory answers: the byte (`bus`, the
     * open bus, where it drives nothing), NES_CART_* of what changed in `*changed`. NULL:
     * the open bus. */
    uint8_t   (*read)(NesCart *cart, uint64_t cycle, uint16_t address, uint8_t bus,
                      unsigned *changed);
    /* Its timers run up to `cycle` (before a read or a write then). NULL: none. */
    void      (*sync)(NesCart *cart, uint64_t cycle);
    /* The CPU cycle its timers set the IRQ at if nothing changes (NES_CART_NEVER: none). NULL:
     * no timer. */
    uint64_t  (*irq_at)(const NesCart *cart);
    /* A counted rise of the PPU's A12 (nes_ppu_watch_a12). NULL: not watched. */
    void      (*a12_rise)(NesCart *cart);
    /* How many rises from now set the IRQ (0: none will). */
    unsigned  (*irq_rises)(const NesCart *cart);
    /* Its sound chip, its user the cartridge (NULL: none). */
    const NesApuSound *sound;
    /* The bytes of the chip's own RAM (0: none); the first `chip_kept` kept by a battery
     * with the PRG RAM. */
    uint16_t    chip_ram, chip_kept;
    /* A CPU write to PPUCTRL or PPUMASK (2000h, 2001h: not their mirrors) the chip snoops:
     * NES_CART_* of what changed. NULL: none (the MMC5's). */
    unsigned  (*ppu_write)(NesCart *cart, uint16_t address, uint8_t value);
    /* A line's start (nes_ppu_watch_lines), of `lines`: NES_CART_* of what changed. NULL, no
     * lines counted. */
    unsigned  (*ppu_line)(NesCart *cart, unsigned line, unsigned lines, bool rendering);
    /* The line starts to come (1 or more) up to the one that sets its IRQ if nothing changes,
     * the PPU at `line` of `lines` (its start seen): NES_CART_NO_LINE for none. */
    unsigned  (*irq_lines)(const NesCart *cart, unsigned line, unsigned lines);
    /* An iNES header's PRG RAM (0: 8 KB, iNES's). */
    uint32_t    ines_ram;
} NesMapper;

extern const NesMapper *const nes_mappers[];
extern const unsigned         nes_mapper_count;

/* The mapper of a number, or NULL. */
const NesMapper *nes_mapper_find(unsigned number);

/* The mappers' own registers. */
typedef struct NesMmc1 {
    uint8_t  shift, writes;        /* the serial register and the bits in it */
    uint8_t  control, chr[2], prg;
    bool     chr_last;             /* the second CHR register written last */
    uint64_t written;              /* the last write's cycle */
} NesMmc1;

typedef struct NesMmc3 {
    uint8_t  select;               /* 8000h: the register, PRG and CHR modes */
    uint8_t  banks[8];             /* R0-R7 */
    uint8_t  mirroring, protect;   /* A000h, A001h */
    uint8_t  counter, latch;
    bool     reload, enabled;
} NesMmc3;

/* The MMC2 and MMC4: the PRG bank at 8000h, the four 4 KB CHR banks (each half's for its
 * latch FDh and FEh), the mirroring. */
typedef struct NesMmc2 {
    uint8_t  prg;
    uint8_t  chr[2][2];
    uint8_t  mirroring;
} NesMmc2;

/* The VRCs' IRQ (Konami's VRC4, VRC6, VRC7): an 8-bit counter counting up to FFh, then
 * reloaded with its IRQ, clocked each CPU cycle or by a prescaler of 341 thirds of a cycle (a
 * line's); lazy, its state at `at` (its clocks after counted). */
typedef struct NesVrcIrq {
    uint8_t  latch, counter;
    bool     enabled, after_ack, cycles;   /* the control's E, A, M */
    int32_t  prescaler;
    uint64_t at;
} NesVrcIrq;

/* The VRC6's sound: two pulses and a saw. */
typedef struct NesVrcPulse {
    uint8_t  volume, duty, step;   /* 16 steps */
    bool     constant, on;
    uint16_t period;               /* 12 bits */
    uint32_t left;                 /* the cycles to its next step */
} NesVrcPulse;

typedef struct NesVrcSaw {
    uint8_t  rate, acc, step;      /* 14 steps: the accumulator added to every second */
    bool     on;
    uint16_t period;
    uint32_t left;
} NesVrcSaw;

/* Konami's VRC2, VRC4 and VRC6. */
typedef struct NesVrc {
    uint8_t     a0, a1;            /* the address lines of its registers' bits (masks) */
    bool        vrc2;              /* the VRC2: no IRQ, CHR banks of 8 bits */
    uint8_t     prg[2];
    uint16_t    chr[8];
    uint8_t     control;           /* the VRC4's 9002h (PRG mode), the VRC6's B003h */
    uint8_t     mirroring;
    NesVrcIrq   irq;
    NesVrcPulse pulse[2];          /* the VRC6's sound */
    NesVrcSaw   saw;
    uint8_t     sound;             /* 9003h: halt, the frequencies' shift */
} NesVrc;

/* The FDS's sound (nes_fds.h): a wave of 64 steps, its modulator, two envelopes. */
typedef struct NesFdsEnvelope {
    uint8_t  speed, gain;          /* 4080h's (4084h's) bits 0-5; the gain, 0-32 and more */
    bool     increase, off;
    uint32_t timer;                /* the CPU cycles to its next step (0: 2^32) */
} NesFdsEnvelope;

typedef struct NesFdsSound {
    uint8_t        wave[64];       /* 4040h-407Fh: 6 bits */
    uint8_t        table[64];      /* the modulator's steps (4088h, each twice) */
    uint16_t       freq, mod_freq; /* 4082h-4083h, 4086h-4087h: 12 bits */
    uint16_t       acc, mod_acc;   /* their accumulators: a step as each overflows */
    uint8_t        position, mod_position;
    int8_t         counter;        /* 4085h: 7 bits, signed */
    int32_t        mod_out;        /* the pitch's change */
    NesFdsEnvelope volume, mod;
    bool           halt, env_halt; /* 4083h's bits 7 and 6 */
    bool           mod_off;        /* 4087h's bit 7 */
    bool           wave_write;     /* 4089h's bit 7 */
    uint8_t        master, env_speed;   /* 4089h's bits 0-1, 408Ah */
} NesFdsSound;

/* The FDS's RAM adapter (nes_fds.h): its registers, its timer, its drive, its sound. */
typedef struct NesFds {
    uint16_t reload, counter;      /* 4020h-4021h; the timer's count ... */
    uint64_t counted;              /* ... at this cycle (it counts the cycles after) */
    bool     timer_on, repeat;     /* 4022h */
    bool     timer_irq, disk_irq;
    bool     disk_regs, sound_regs;   /* 4023h */
    uint8_t  control;              /* 4025h */
    uint8_t  write_data, read_data, external;
    bool     motor;                /* 4025h's bit 0, until the side's end */
    bool     end_of_head, scanning, gap_ended, transferred, last_crc;
    uint16_t crc;
    uint32_t position;             /* the next byte's in the side */
    uint64_t drive_at;             /* the drive run up to (its cycles done) */
    uint32_t left;                 /* the cycles it counts until its next byte */
    NesFdsSound sound;
} NesFds;

/* Sunsoft's FME-7 (5A, 5B): the command chosen, the 16-bit IRQ counter (lazy: its value at
 * `at`), the 5B's register chosen (above 15: writes go nowhere). */
typedef struct NesFme7 {
    uint8_t  command;
    uint8_t  chr[8], prg[4];       /* prg[0]: 6000h's (ERbBBBBB) */
    uint8_t  mirroring;
    bool     irq_on, counting;
    uint16_t counter;
    uint64_t at;
    uint8_t  psg_reg;
} NesFme7;

/* Namco's 163: its banks' registers, the 15-bit IRQ counter (lazy: its value at `at`, bit 15
 * its enable), the chip RAM's address (bit 7: it steps); the sound's next update (the cycles
 * to it, its channel), each channel's output (the mean of the enabled ones mixed). */
typedef struct NesN163 {
    uint8_t  chr[8], nt[4], prg[3];
    uint16_t counter;
    uint64_t at;
    uint8_t  address;
    uint8_t  channel, left;
    int16_t  out[8];               /* (sample - 8) x volume */
} NesN163;

/* The MMC5's pulses: the APU's without a sweep, their envelope and length clocked at 240 Hz. */
typedef struct NesMmc5Pulse {
    NesEnvelope envelope;
    uint8_t     length, duty, step;   /* the sequencer counts down from 0, as the APU's */
    bool        halt, enabled;
    uint16_t    period;               /* 11 bits */
    uint32_t    left;                 /* the CPU cycles to its next step */
} NesMmc5Pulse;

/* Nintendo's MMC5: its registers (5100h-5130h, 5203h-5206h), the line counter, its sound. */
typedef struct NesMmc5 {
    uint8_t      prg_mode, chr_mode, protect[2], ex_mode, nt, fill_tile, fill_attr;
    uint8_t      prg[5];              /* 5113h-5117h */
    uint16_t     chr_a[8], chr_b[4];  /* 5120h-5127h, 5128h-512Bh: 10 bits, 5130h's on top */
    uint8_t      upper;               /* 5130h */
    bool         last_b;              /* the last written 5128h-512Bh (PPUDATA's set) */
    bool         tall, rendering;     /* PPUCTRL's bit 5, PPUMASK's bits 3-4 (snooped) */
    bool         fetching;            /* the PPU's lines that fetch (pre-render to 239) */
    uint8_t      compare, counter;    /* 5203h; the line's */
    bool         irq_on, pending, in_frame;
    uint8_t      factor[2];           /* 5205h, 5206h */
    NesMmc5Pulse pulse[2];
    uint8_t      pcm;                 /* 5011h */
    bool         pcm_irq_on, pcm_trip;
    uint32_t     tick_left;           /* the CPU cycles to the pulses' next 240 Hz clock */
} NesMmc5;

typedef union NesMapperState {
    NesMmc1 mmc1;
    NesMmc2 mmc2;
    NesMmc3 mmc3;
    NesFds  fds;
    NesVrc  vrc;
    NesFme7 fme7;
    NesN163 n163;
    NesMmc5 mmc5;
} NesMapperState;

/* A disk in the cartridge's drive (the FDS's), kept over a reset. */
typedef struct NesDisk {
    uint8_t *raw;                  /* each side as the drive reads it, side_size bytes */
    uint32_t side_size;
    uint8_t  sides;
    int8_t   side;                 /* the side in the drive (-1: none) ... */
    uint64_t in_at;                /* ... from this CPU cycle */
    uint64_t out_at;               /* when the last went out */
    bool     written;              /* written since it was opened */
} NesDisk;

struct NesCart {
    uint8_t         *prg;          /* PRG ROM, prg_mask + 1 bytes */
    uint32_t         prg_size;     /* the file's */
    uint32_t         prg_mask;
    uint8_t         *chr;          /* CHR ROM or RAM, chr_mask + 1 bytes */
    uint32_t         chr_size;
    uint32_t         chr_mask;
    bool             chr_ram;
    uint8_t         *ram;          /* PRG RAM at 6000h (NULL: none), ram_mask + 1 bytes */
    uint32_t         ram_size;
    uint32_t         ram_mask;
    uint8_t         *chip_ram;     /* the mapper's own (its row's chip_ram bytes; NULL: none) */
    uint8_t         *four;         /* four screens: the cartridge's 2 KB of nametables */
    NesMirroring     wired;        /* the header's mirroring (the board's solder pads) */
    bool             battery;      /* the PRG RAM is kept (18 §5) */
    bool             trainer;      /* 512 bytes at 7000h, in the RAM at power on */
    uint8_t          trainer_data[NES_TRAINER_SIZE];
    bool             nes2;         /* the header is NES 2.0's */
    NesRegion        region;
    uint16_t         number;       /* the mapper's, as the header says */
    uint8_t          submapper;
    const NesMapper *mapper;
    bool             conflicts;    /* bus conflicts (the mapper's row and the submapper) */
    bool             old_irq;      /* the MMC3A's IRQ */
    /* What the mapper shows. */
    uint32_t         prg_bank[4];  /* each 8 KB slot's offset in the PRG ROM (or RAM) */
    uint8_t          prg_ram;      /* the slots (bit n: slot n) showing the PRG RAM */
    uint32_t         chr_bank[8];  /* each 1 KB page's offset in the CHR */
    bool             spr_split;    /* the sprites' pages apart (the MMC5's tall sprites) ... */
    uint32_t         spr_bank[8];  /* ... their offsets */
    uint8_t          chr_vram;     /* bit n: page n the VRAM's 1 KB instead (the N163's) ... */
    uint8_t          chr_vram_b;   /* ... bit n: its second */
    bool             chr_latched;  /* the PPU's latches choose (the MMC2's, MMC4's) ... */
    uint32_t         chr_latch[2][2];   /* ... each half's 4 KB for FDh and FEh (offsets) */
    uint8_t          latch_rows;   /* ... bit h: half h's latch set by any row of the tile */
    NesMirroring     mirroring;
    NesNtPage        nt[4];        /* with NES_MIRROR_MAPPED */
    bool             ex_attr;      /* the chip RAM's 1 KB the extended attributes (MMC5) ... */
    uint32_t         ex_chr;       /* ... their CHR's 256 KB (offset) */
    uint32_t         low_bank;     /* the 8 KB at 6000h: their offset in the RAM (or ROM) */
    bool             low_rom;      /* 6000h shows the PRG ROM (the FME-7's), not the RAM */
    uint8_t          low_locked;   /* bit n: 6000h's 2 KB n read-only (the N163's) */
    bool             ram_on;       /* the RAM enabled (else open bus) ... */
    bool             ram_writable; /* ... and writable */
    bool             irq;          /* the mapper's IRQ line, held */
    NesMapperState   state;
    NesDisk          disk;         /* a disk's drive (disk.raw NULL: none) */
    /* The machine's PSG (a YM2149, the Sunsoft 5B's): its register `reg` written at CPU
     * cycle `cycle` (the machine sets it when the cartridge goes in). */
    void           (*psg_write)(void *user, uint64_t cycle, unsigned reg, uint8_t value);
    void            *psg_user;
};

/* A cartridge from a file's bytes, its mapper reset. False with why in `error` (not an NES
 * file, too short, too big, an unknown mapper). The bytes are copied. */
CoreStatus nes_cart_open(NesCart *cart, const uint8_t *bytes, size_t size, CoreError *error);

/* What its battery keeps: the PRG RAM, then the chip's own RAM (nes_cart_kept_size bytes;
 * 0: nothing). Taken back: false if the size is not that. */
size_t nes_cart_kept_size(const NesCart *cart);
void   nes_cart_kept(const NesCart *cart, uint8_t *out);
bool   nes_cart_take_kept(NesCart *cart, const uint8_t *bytes, size_t size);

/* Its memory freed; a zeroed cart (closed, or never opened) is ignored. */
void nes_cart_close(NesCart *cart);

/* The mapper's start (power on, reset). */
void nes_cart_reset(NesCart *cart);

/* A CPU write the cartridge sees (4020h-FFFFh, no RAM there) at `cycle`: NES_CART_* of
 * what changed. */
CORE_INLINE unsigned nes_cart_write(NesCart *cart, uint64_t cycle, uint16_t address,
                                    uint8_t value)
{
    return cart->mapper->write != NULL ? cart->mapper->write(cart, cycle, address, value) : 0u;
}

/* What the CPU sees in 8 KB slot `slot` (0-3: 8000h-FFFFh), and the PPU in 1 KB page `page`. */
CORE_INLINE uint8_t *nes_cart_prg(const NesCart *cart, unsigned slot)
{
    slot &= 3u;
    return ((cart->prg_ram >> slot) & 1u ? cart->ram : cart->prg) + cart->prg_bank[slot];
}

CORE_INLINE uint8_t *nes_cart_chr(const NesCart *cart, unsigned page)
{
    return cart->chr + cart->chr_bank[page & 7u];
}

/* The region's name ("NTSC", "PAL", "multi-region", "Dendy"). */
const char *nes_region_name(NesRegion region);

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_CART_H */
