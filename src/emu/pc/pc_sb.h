/*
 * emu/pc/pc_sb.h - The Sound Blaster family: one DSP and its DAC with the
 * models' differences as data (07 §6; D-049 step 3, D-058 step 5).
 *
 * Models (pc_sb_set_model):
 *   SB 2.0   DSP 2.01, no mixer, IRQ 7, DMA 1
 *   SB Pro   DSP 3.00, the CT1345 mixer, IRQ 7, DMA 1
 *   SB Pro 2 DSP 3.02, the CT1345 mixer, IRQ 7, DMA 1
 *   SB16     DSP 4.05, the CT1745 mixer, IRQ 5, DMA 1 and 5
 * (their FM chips are the machine's: pc_sound.c).
 *
 * Ports (by their low 4 bits; the FM chips' are pc_sound's): 2x4h/2x5h
 * the mixer's index and data, 2x6h reset (write 1 then 0; the DSP answers
 * AAh), 2xAh read data, 2xCh command and data (reads: ready), 2xEh data
 * available (a read acknowledges the 8-bit interrupt), 2xFh (SB16: a read
 * acknowledges the 16-bit interrupt).
 *
 * DSP commands of every model: 10h direct DAC; 14h, 1Ch, 90h, 91h 8-bit
 * output by DMA (single-cycle, auto-initialized, high speed); 74h-77h,
 * 16h, 17h, 7Dh, 7Fh, 1Fh ADPCM output (4, 2.6 and 2 bits, with or
 * without a reference byte); 80h silence; 20h, 24h, 2Ch, 98h, 99h input
 * (silence: 80h bytes); 40h time constant; 48h block size; D0h/D4h pause
 * and continue; D1h/D3h/D8h the speaker (the SB16's output stays on);
 * DAh exit auto-initialization; E0h, E1h (the model's version), E2h,
 * E4h/E8h, F2h (an interrupt), F8h. The SB16's (DSP 4.xx): 41h/42h the
 * sample rate in Hz; B0h-BFh and C0h-CFh 16 and 8-bit transfers (bit 3
 * input, bit 2 auto-initialized; the mode byte's bit 4 signed, bit 5
 * stereo; the length in samples); D5h/D6h pause and continue 16-bit,
 * D9h exit 16-bit auto-initialization, F3h a 16-bit interrupt.
 *
 * Stereo: the SB Pro's (mixer 0Eh bit 1) plays the bytes of an 8-bit
 * transfer to the left and right in turn, each at the time constant's
 * rate; the SB16's plays a left and a right sample at each period of its
 * rate. 8-bit samples are unsigned (signed with the SB16's mode bit),
 * 16-bit ones signed (or unsigned).
 *
 * Transfers run in emulated time: sample k of a transfer is fetched by DMA
 * at its start plus k periods, when something looks (the controller's
 * ports, the DSP's, the mix), the interrupt comes at the fetch of a
 * block's last byte, by a scheduled event. A masked DMA channel stalls the
 * DSP until it is unmasked. The DAC holds each sample for its period and
 * is mixed with exact frame overlaps, through the mixer's voice and
 * master volumes; the speaker off mutes it (before the SB16).
 *
 * The mixers: CT1345 (SB Pro): 00h reset, 04h voice, 0Ah microphone, 0Ch
 * input and filter, 0Eh output (stereo, filter), 22h master, 26h FM, 28h
 * CD, 2Eh line, as nibbles of left and right. CT1745 (SB16): 30h-47h
 * (master, voice, FM, CD, line as 5 bits a side; microphone, PC speaker,
 * switches, gains, AGC, tone), the SB Pro's registers mapped onto them,
 * 80h the IRQ (2, 5, 7, 10), 81h the DMA channels (0, 1, 3; 5, 6, 7), 82h
 * the interrupts pending. Volumes go 2 dB a step; the voice's and the
 * master's scale the DAC, the FM's and the master's the FM chips
 * (pc_sb_fm_gain). The mixer starts at full volume (Creative's cards
 * start lower; an AUTOEXEC's mixer program set them).
 *
 * Not modelled: the DSP's busy time after a write (always ready), the
 * analog filters, tone and gain controls, recording from a source (input
 * is silence), the SB16's 8-bit and 16-bit transfers at the same time
 * (a new one replaces the other), the FIFO, the ASP and the MPU-401, the
 * SB Pro's swapped first stereo byte. E2h's answers follow the table
 * published for the DSP; they are not checked against a card.
 */
#ifndef EMU_PC_PC_SB_H
#define EMU_PC_PC_SB_H

#include "emu/common/emu_sound.h"
#include "emu/pc/pc_dma.h"

CORE_EXTERN_C_BEGIN

#define PC_SB_BASE 0x220u
#define PC_SB_IRQ  7u
#define PC_SB_DMA  1u
#define PC_SB_OUT  16u   /* the DSP's output queue */

typedef enum PcSbModel { PC_SB_20, PC_SB_PRO, PC_SB_PRO2, PC_SB_16, PC_SB_MODEL_COUNT } PcSbModel;

/* What a model is. */
typedef struct PcSbInfo {
    uint8_t major, minor;   /* the DSP's version */
    uint8_t mixer;          /* PC_SB_MIXER_* */
    uint8_t irq, dma8, dma16;
    char    type;           /* BLASTER's T */
} PcSbInfo;

enum { PC_SB_MIXER_NONE, PC_SB_MIXER_PRO, PC_SB_MIXER_16 };

const PcSbInfo *pc_sb_info(PcSbModel model);

/* The card's interrupt line `irq` goes to `level`. */
typedef void (*PcSbIrq)(void *user, unsigned irq, bool level);

typedef struct PcSbTransfer {
    bool     active, paused, starved;
    bool     auto_init, exit_auto, to_memory, reference;
    bool     wide, is_signed, stereo;   /* 16-bit samples; the SB16's sign and stereo */
    uint8_t  format;
    unsigned channel;                 /* its DMA channel */
    uint32_t left;                    /* units (bytes or words) left in the block */
    uint32_t reload;                  /* an auto-initialized block's units */
    EmuTime  t0;                      /* when sample 0 was fetched */
    uint64_t k;                       /* samples since then */
    uint64_t period_num, period_den;  /* master ticks per sample */
    uint16_t unit;                    /* the byte or word being played */
    uint8_t  index, count;            /* its samples played, and how many it has */
    uint8_t  adpcm_value, adpcm_row;  /* ADPCM's last sample and step size */
} PcSbTransfer;

typedef struct PcSb {
    EmuSound    *sound;
    EmuSched    *sched;
    PcDma       *dma;
    uint64_t     master_hz;
    PcSbIrq      irq;
    void        *irq_user;
    unsigned     event;            /* a block's end */
    PcSbModel    model;
    const PcSbInfo *info;
    /* the DSP */
    bool         resetting, high_speed, speaker, e2_pending;
    uint8_t      pending;          /* interrupts: bit 0 8-bit, bit 1 16-bit */
    uint8_t      command, params[3], need, got;
    uint8_t      out[PC_SB_OUT], out_head, out_count, last_read;
    uint8_t      time_constant, test, e2_value, e2_count;
    uint32_t     rate;             /* the SB16's rate in Hz; 0: the time constant's */
    uint32_t     block;            /* bytes per block of auto-init and high-speed transfers */
    PcSbTransfer xfer;
    /* the DAC */
    int16_t      dac[2];           /* left and right, signed */
    bool         right_next;       /* the SB Pro's stereo: the next byte is the right's */
    uint64_t     cursor;           /* mixed up to here, in 1/65536 frames */
    /* the mixer */
    uint8_t      mixer_index, mixer[256];
    int32_t      voice_gain[2];    /* x 4096, with the master's */
    unsigned     irq_line, dma8, dma16;
} PcSb;

void pc_sb_init(PcSb *sb, EmuSound *sound, EmuSched *sched, PcDma *dma, uint64_t master_hz,
                PcSbIrq irq, void *irq_user);
void pc_sb_reset(PcSb *sb);

/* The model (the SB 2.0 after init); then a reset. */
void pc_sb_set_model(PcSb *sb, PcSbModel model);

/* Ports 2x0h-2xFh but the FM chips' (by their low 4 bits); with `take`
 * false a read changes nothing. */
uint8_t pc_sb_read(PcSb *sb, unsigned reg, bool take);
void    pc_sb_write(PcSb *sb, unsigned reg, uint8_t value);

/* The FM chips' volume by the mixer (FM and master), left and right, x
 * 4096. */
void pc_sb_fm_gain(const PcSb *sb, int32_t gain[2]);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_SB_H */
