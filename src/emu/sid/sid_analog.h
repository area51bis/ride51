/*
 * emu/sid/sid_analog.h - The SID's analog side (sid.h): its DACs, its combined waveforms and
 * its filter as circuits, the 6581's and the 8580's.
 *
 * - The DACs (waveform 12 bits, envelope 8, the 6581's cutoff 11): R-2R ladders, the 6581's
 *   with 2R/R = 2.20 and no termination, the 8580's 2.00 and terminated, each switch leaking a
 *   little when off; the 6581's waveform DAC saturating (a cubic) after its buffers.
 * - The combined waveforms: each output bit pulled down by the zeros of the others, weighted
 *   by their distance, against a threshold, with parameters fitted to samples of real chips
 *   (6581R3 0486S and 8580R5 1088; the libsidplayfp project's combined-waveforms data).
 * - A voice is (waveform DAC times envelope DAC) times its range, on a steady level (the
 *   6581's moves with the envelope: why its volume register plays samples).
 * - The filter: the summer, the two integrators, the resonance, the mixer and the volume are
 *   op-amp stages; each op-amp's measured transfer curve (the 6581R4AR's and the 8580R5's),
 *   their resistor ratios as transistors in triode mode (Kirchhoff solved by Newton-Raphson
 *   once, as tables of the mean input). An integrator's capacitor charges through the 6581's
 *   voltage-controlled resistor (its gate from the cutoff DAC; the EKV transistor model) and
 *   its fixed "snake" transistor, or the 8580's DAC-sized transistors: the cutoff moves with
 *   the signal, the 6581's distortion.
 * - The C64's board after the chip: a low pass at 16 kHz, a high pass at 1.6 Hz.
 * Sources: Dag Lem's analysis of the SID's circuits (reSID's documentation); the op-amp
 * curves, transistor sizes and voltages measured on real chips as published with
 * libsidplayfp's reSIDfp.
 *
 * Each model's tables (about 6 MB) are built on its first use and shared, read-only after:
 * the first sid_analog() of a model must not race another's.
 */
#ifndef EMU_SID_SID_ANALOG_H
#define EMU_SID_SID_ANALOG_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* Voltages inside the filter are 16-bit: 0 at the op-amps' lowest, 65535 at their highest. */
#define SID_ANALOG_LEVELS 65536u

/* The combined waveforms with a model of their own (sid.c's wave bits 4-7). */
enum { SID_CW_TS, SID_CW_PT, SID_CW_PS, SID_CW_PTS, SID_CW_NP, SID_CW_COUNT };

typedef struct SidAnalog {
    bool     is6581;
    float    wave_dac[4096];     /* volts / range, the zero level's taken away */
    float    env_dac[256];
    float    voice_dc[256];      /* a voice's steady level (V) by its envelope */
    float    dc_level[256];      /* ... as a level */
    float    voice_range;        /* a voice's full swing (V) */
    float    mixer_gain;         /* a voice into the mixer, beside into the filter */
    uint16_t combined[SID_CW_COUNT][4096];
    float    vmin, vmax, n16;    /* the levels' range (V), levels a volt */
    /* the stages by their mean input's level */
    uint16_t summer[5][SID_ANALOG_LEVELS];      /* 2-6 inputs */
    uint16_t mixer[8][SID_ANALOG_LEVELS];       /* 0-7 inputs */
    uint16_t volume[16][SID_ANALOG_LEVELS];
    uint16_t resonance[16][SID_ANALOG_LEVELS];
    uint16_t opamp_rev[SID_ANALOG_LEVELS];      /* an integrator's vx by (vx - vo) / 2 + 32768 */
    /* the 6581's integrators: the VCR's gate by ((Vddt - Vw)^2 + Vgdt^2) / 2 >> 16, its EKV
     * term ln^2(1 + e^(x / 2Ut)) * 65536 by x + 32768 (levels) */
    uint16_t vcr_gate[SID_ANALOG_LEVELS];
    uint32_t ekv[SID_ANALOG_LEVELS];
    int32_t  n_vddt, n_vth;      /* Vddt as a level, Vth in levels */
    double   capacitor;          /* farads */
    double   k_snake;            /* the 6581's snake: uCox/2 * W/L (A/V^2) */
    double   is_vcr;             /* the 6581's VCR: 2 uCox Ut^2 W/L (A) */
    double   k_dac;              /* the 8580's: uCox/2 */
    int32_t  n_vgt_8580;         /* the 8580's gate over the threshold, a level */
    uint16_t vw[2048];           /* the 6581's VCR gate Vw by the cutoff, a level */
    float    wl[2048];           /* the 8580's DAC W/L by the cutoff */
} SidAnalog;

/* An integrator's state: the op-amp's input (a level), its capacitor's vx - vo (levels *
 * 2^14). */
typedef struct SidIntegrator {
    int32_t vx, vc;
} SidIntegrator;

/* The filter's state and its registers as it uses them. */
typedef struct SidFilter {
    SidIntegrator hp_int, bp_int;
    int32_t  vhp, vbp, vlp;      /* levels */
    int64_t  k_snake, k_vcr;     /* the 6581's charges a cycle, * 2^32 */
    int64_t  k_dac;              /* the 8580's at this cutoff, * 2^32 */
    uint32_t vw_term;            /* the 6581: (Vddt - Vw)^2 / 2, levels */
    double   k_dac_unit;         /* the 8580's charge a cycle for a W/L of 1 */
    float    to_filter, to_mixer;   /* a voice's DAC value to levels, the two ways */
    uint32_t ext;                /* EXT IN: nothing there, the steady level */
    uint8_t  filt, res, mode, vol;
    /* the C64's board */
    float    ext_lp, ext_hp, ext_w_lp, ext_w_hp;
} SidFilter;

/* The tables of `is6581`'s model (built the first time). */
const SidAnalog *sid_analog(bool is6581);

void sid_filter_init(SidFilter *f, const SidAnalog *a, uint32_t clock_hz);
void sid_filter_set(SidFilter *f, const SidAnalog *a, uint16_t cutoff, uint8_t res_filt,
                    uint8_t mode_vol);

/* A cycle of the filter with the voices' outputs (each its DAC's value times its envelope's,
 * and the envelope for the steady level): the chip's output after the board's filters, about
 * -32768 to 32767. */
float sid_filter_clock(SidFilter *f, const SidAnalog *a, const float wave[3],
                       const uint8_t env[3]);

/* The board's filters settled on the output the chip gives now (no thump at power on). */
void sid_filter_settle(SidFilter *f, const SidAnalog *a, const uint8_t env[3]);

CORE_EXTERN_C_END

#endif /* EMU_SID_SID_ANALOG_H */
