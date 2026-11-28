/*
 * emu/pc/pc_vga.h - The VGA (07 §5; D-048 step 2, D-049 step 1).
 *
 * Every register a program can program is kept (misc output, sequencer,
 * CRTC with its write protection, graphics controller, attribute
 * controller with its flip-flop, DAC and pel mask), so the BIOS and
 * programs drive the VGA as on the hardware, and what is shown is derived
 * from them.
 *
 * Memory: 256 KB in four planes, as the VGA has it. The CPU reaches it
 * through the window graphics register 6 selects (A0000h-BFFFFh), by the
 * VGA's own logic: chain-4 (mode 13h: the address's low bits choose the
 * plane), odd/even (text: even addresses to planes 0 and 2, odd to 1 and
 * 3), or planar (each plane enabled by the map mask); reads fill the four
 * latches and give a plane (read mode 0) or a colour compare (read mode
 * 1); writes go through write modes 0-3 (rotate, set/reset, logical
 * operation with the latches, bit mask). The character generator is
 * plane 2, where the BIOS and programs load fonts.
 *
 * Picture (pc_vga_render): text modes (glyphs from plane 2's character
 * maps, the attribute palette and the DAC, the ninth dot column of line
 * characters, blinking characters and cursor by frames of emulated time,
 * 40 columns, mono underline); 16-colour planar modes (0Dh, 0Eh, 10h,
 * 11h, 12h and their tweaks); 256-colour modes, chained (13h) or not
 * ("mode X": 320x240, 360x480, any CRTC timings). Start address, line
 * offset, byte/word/doubleword addressing, line repeat and double scan,
 * pel panning, line compare (split screen) and the colour plane enable
 * are applied. Input status 1 (display enable, vertical retrace) comes
 * from the CRTC timings and the dot clock in emulated time.
 *
 * Lines are drawn as the beam passes them: before any register changes,
 * the lines the beam has passed since the last change are drawn with the
 * registers as they were, so changes in the middle of a frame (palettes
 * per line, split screens, panning) show where they happened. The picture
 * is the frame being drawn: the lines already drawn, and the rest with the
 * registers and memory as they are now.
 *
 * The CGA's modes 4 and 5 (graphics register 5's interleaved 2-bit
 * shift) and the address substitutions of CRTC 17h bits 0 and 1 (scan
 * line bits 0 and 1 as address bits 13 and 14: the CGA's and Hercules'
 * interleaved scan lines) are drawn too.
 *
 * Limits: memory writes do not draw lines (only register
 * writes do), so a line drawn at a register change shows memory as it was
 * then, not as the beam found it later in the frame (programs that race
 * the beam by writing memory, not registers, are off by up to the lines
 * between two register writes).
 */
#ifndef EMU_PC_PC_VGA_H
#define EMU_PC_PC_VGA_H

#include "emu/common/emu_sched.h"
#include "emu/pc/pc_raster.h"
#include "emu/pc/pc_video.h"

CORE_EXTERN_C_BEGIN

#define PC_VGA_PLANE_SIZE 0x10000u   /* a plane as the VGA's modes reach it */
#define PC_VGA_VRAM_SIZE  (4u * PC_VGA_PLANE_SIZE)
#define PC_S3_VRAM_SIZE   0x400000u    /* the S3's 4 MB */
#define PC_VGA_GLYPH_BYTES 32u   /* a character in the generator: up to 32 scan lines */

/* The cards built on this core. The EGA is the VGA without what the VGA
 * added: no DAC (the attribute palette's 6 bits are the colour: rgbRGB
 * on a 350-line display, IRGB on a 200-line one, told by the sync
 * polarity of the misc register's bit 7), registers write-only but the
 * CRTC's 0Ch-11h, no chain-4, 256-colour shift, double scan or doubleword
 * mode, no write mode 3 nor colour select; dot clocks 14.318 and 16.257
 * MHz and a horizontal total of register 0 plus 2. The S3 Trio64 is the
 * VGA with S3's extensions (pc_s3.c): 4 MB, the CPU's 64 KB bank, the
 * enhanced mapping of all its memory, the linear frame buffer, 8, 15, 16
 * and 32-bit pixels, the extended start address, line offset and timing
 * bits, its clock synthesizer. */
typedef enum PcVgaModel {
    PC_VGA_MODEL_EGA,
    PC_VGA_MODEL_VGA,
    PC_VGA_MODEL_S3
} PcVgaModel;

/* The S3's linear frame buffer moved, was switched on or off: the
 * machine maps it (pc_vga_set_lfb_listener). */
typedef void (*PcVgaLfbListener)(void *user);

typedef struct PcVga {
    PcVgaModel model;
    uint8_t  *vram;                    /* plane p of offset o at o * 4 + p: byte o * 4 + p
                                        * of the S3's linear memory */
    uint32_t  vram_size;               /* 256 KB; the S3's 4 MB */
    uint32_t  plane_mask;              /* plane offsets: 64 KB, or all of the S3's memory in
                                        * its enhanced mapping */
    uint8_t   latch[4];
    uint8_t   misc;
    uint8_t   seq_index, seq[0x20];
    uint8_t   crtc_index, crtc[0x70];
    unsigned  seq_count, crtc_count;   /* the model's registers */
    uint8_t   gc_index, gc[9];
    uint8_t   attr_index, attr[0x15];
    bool      attr_data_next;          /* the 3C0h flip-flop */
    uint8_t   pel_mask;
    uint8_t   dac[256 * 3];            /* 6-bit components */
    unsigned  dac_write, dac_read;     /* component indexes (entry * 3 + rgb) */
    bool      dac_reading;
    uint8_t   feature;
    uint64_t  changes;                 /* writes that may change the picture */
    EmuSched *sched;
    EmuClock  dot_clock[4];            /* by the misc register's clock select: the VGA's
                                        * 25.175 and 28.322 MHz, the EGA's 14.318 and
                                        * 16.257 MHz, the S3's synthesizer (2, 3) */
    uint64_t  master_hz;
    uint32_t  window_base, window_size;   /* the CPU's window, from graphics register 6 */
    /* the S3 (pc_s3.c) */
    uint32_t  bank;                    /* the CPU's 64 KB bank */
    uint32_t  lfb_base, lfb_size;      /* the linear frame buffer, when lfb_on */
    bool      lfb_on;
    PcVgaLfbListener lfb_listener;
    void     *lfb_user;
    /* the frame being drawn (pc_vga_draw.c) */
    uint32_t  spread[256];             /* a plane byte's 8 bits as 8 nibbles' bit 0 */
    uint32_t *rgb15, *rgb16;           /* the S3's 15 and 16-bit pixels as 0x00RRGGBB */
    PcRaster  raster;
} PcVga;

void pc_vga_init(PcVga *vga, EmuSched *sched, uint64_t master_hz);
void pc_vga_fini(PcVga *vga);
void pc_vga_reset(PcVga *vga);

/* The card this core is (the VGA after init); takes effect at once, so
 * the machine sets it before a power-on. */
void pc_vga_set_model(PcVga *vga, PcVgaModel model);

/* Who hears of the S3's linear frame buffer changing (the machine). */
void pc_vga_set_lfb_listener(PcVga *vga, PcVgaLfbListener listener, void *user);

/* Fills the first `bytes` of memory with zeros, as the S3's BIOS clears
 * its modes with the graphics engine. */
void pc_vga_clear(PcVga *vga, uint32_t bytes);

/* The S3's extension registers (pc_s3.c): what a write to CRTC register
 * `index` or sequencer register `index` changes (bank, mappings, clock),
 * whether a register can be reached (the S3's locks), and its value as
 * read (identification and configuration registers). */
void    pc_s3_reset(PcVga *vga);
void    pc_s3_crtc_written(PcVga *vga, unsigned index);
void    pc_s3_seq_written(PcVga *vga, unsigned index);
bool    pc_s3_crtc_open(const PcVga *vga, unsigned index);
bool    pc_s3_seq_open(const PcVga *vga, unsigned index);
uint8_t pc_s3_crtc_read(const PcVga *vga, unsigned index);

/* The S3's own values of a mode (0 on the other models): the pixel format
 * (CR67 bits 7-4: 0 for VGA pixels or 8 bits, 3 for 15, 5 for 16, 13 for
 * 32), whether the enhanced mapping is on (all memory linear, CR31 bit
 * 3), and the bits above the VGA's of the start address, line offset and
 * the timings. */
CORE_INLINE bool pc_s3_enhanced(const PcVga *v)
{
    return v->model == PC_VGA_MODEL_S3 && (v->crtc[0x31] & 0x08);
}

CORE_INLINE unsigned pc_s3_bit(const PcVga *v, unsigned reg, unsigned bit)
{
    return v->model == PC_VGA_MODEL_S3 ? (v->crtc[reg] >> bit) & 1u : 0;
}

/* The CRTC's horizontal total and display end in characters (with the
 * S3's bit 8). */
CORE_INLINE unsigned pc_vga_display_chars(const PcVga *v)
{
    return (v->crtc[1] | pc_s3_bit(v, 0x5D, 1) << 8) + 1u;
}

/* Dots from one scan line to the next, from the CRTC's horizontal total,
 * the character width and the halved dot clock. */
CORE_INLINE unsigned pc_vga_line_dots(const PcVga *v)
{
    unsigned char_width = (v->seq[1] & 0x01) ? 8 : 9;
    unsigned halve = (v->seq[1] & 0x08) ? 2 : 1;
    unsigned extra = v->model == PC_VGA_MODEL_EGA ? 2 : 5;
    return ((v->crtc[0] | pc_s3_bit(v, 0x5D, 0) << 8) + extra) * char_width * halve;
}

/* Dots since the start, by the clock the misc register selects. */
CORE_INLINE uint64_t pc_vga_dots(const PcVga *v)
{
    unsigned select = (v->misc >> 2) & (v->model == PC_VGA_MODEL_S3 ? 3u : 1u);
    return emu_clock_ticks(&v->dot_clock[select], emu_sched_now(v->sched));
}

/* Ports 3B0h-3DFh. With `take` false it only looks: the value a read would
 * give, and nothing changes (for debuggers). */
uint8_t pc_vga_read(PcVga *vga, uint16_t port, bool take);
void    pc_vga_write(PcVga *vga, uint16_t port, uint8_t value);

/* The CPU's accesses to A0000h-BFFFFh (outside the window: FFh, ignored).
 * With `take` false a read only looks (the latches stay). */
uint8_t pc_vga_mem_read(PcVga *vga, uint32_t address, bool take);
void    pc_vga_mem_write(PcVga *vga, uint32_t address, uint8_t value);

/* A byte at `address` of the window as read mode 0 gives it, and writing
 * one to the planes the map mask enables there, without the latches or
 * the write modes (pc_video_peek and pc_video_poke). */
uint8_t pc_vga_mem_peek_raw(const PcVga *vga, uint32_t address);
void    pc_vga_mem_poke_raw(PcVga *vga, uint32_t address, uint8_t value);

/* A CRTC value of 11 bits: register `low`, two bits of the overflow
 * register (7) and the S3's bit 10 from CR5E. */
CORE_INLINE unsigned pc_vga_crtc_bits(const PcVga *v, unsigned low, unsigned bit8, unsigned bit9,
                                      unsigned bit10)
{
    unsigned overflow = v->crtc[7];
    return v->crtc[low] | ((overflow >> bit8) & 1) << 8 | ((overflow >> bit9) & 1) << 9 |
           pc_s3_bit(v, 0x5E, bit10) << 10;
}

/* Scan lines displayed and in a frame. */
CORE_INLINE unsigned pc_vga_display_lines(const PcVga *v)
{
    return pc_vga_crtc_bits(v, 0x12, 1, 6, 1) + 1u;
}

CORE_INLINE unsigned pc_vga_total_lines(const PcVga *v)
{
    return pc_vga_crtc_bits(v, 6, 0, 5, 0) + 2u;
}

/* A byte of plane `plane` at `offset` (for tests, debuggers, drawing). */
CORE_INLINE uint8_t pc_vga_plane(const PcVga *vga, unsigned plane, uint32_t offset)
{
    return vga->vram[(offset & (PC_VGA_PLANE_SIZE - 1)) * 4u + (plane & 3)];
}

/* Sets a byte of a plane straight (drivers that draw without the CPU's
 * path, as the mouse cursor). */
CORE_INLINE void pc_vga_set_plane(PcVga *vga, unsigned plane, uint32_t offset, uint8_t value)
{
    vga->vram[(offset & (PC_VGA_PLANE_SIZE - 1)) * 4u + (plane & 3)] = value;
    vga->changes++;
}


/* Fills `out` and returns true in a text mode. */
bool pc_vga_text(const PcVga *vga, PcVideoText *out);

/* Character and attribute of cell `index` (from the start) of `text`. */
void pc_vga_text_cell(const PcVga *vga, const PcVideoText *text, unsigned index, uint8_t *ch,
                      uint8_t *attr);

/* Writes `count` glyphs of `height` scan lines (one byte each, bit 7 the
 * leftmost dot) into font block 0 of plane 2 from character `first`, as
 * the BIOS does through the planes. */
void pc_vga_load_font(PcVga *vga, const uint8_t *glyphs, unsigned height, unsigned first,
                      unsigned count);

/* The size in pixels of the picture the registers describe (720x400 in
 * mode 3, 320x200 in mode 13h; 0x0 when nothing can be drawn). */
void pc_vga_picture_size(const PcVga *vga, int *width, int *height);

/* A value that changes whenever what is shown may change (memory or
 * registers written, a blink): draw again only then. */
uint64_t pc_vga_picture_key(const PcVga *vga);

/* The picture now (0x00RRGGBB, `stride` pixels per row), cut to `width` x
 * `height`; false (and black) when nothing can be drawn. */
bool pc_vga_render(PcVga *vga, uint32_t *pixels, int stride, int width, int height);
/* The whole frame drawn again as memory and registers are now (pc_raster_redraw). */
void pc_vga_redraw(PcVga *vga);

/* Draws the lines the beam has passed, with the registers as they are:
 * called before a register changes (pc_vga.c). */
void pc_vga_catch_up(PcVga *vga);

/* Frames shown since the start (blinking counts them; pc_vga_draw.c). */
uint64_t pc_vga_frames(const PcVga *vga);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_VGA_H */
