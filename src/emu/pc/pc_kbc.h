/*
 * emu/pc/pc_kbc.h - The 8042 keyboard controller and the keyboard behind it
 * (07 §1, D-048 step 2).
 *
 * Ports 60h (data) and 64h (status and commands). The controller commands
 * DOS programs and memory managers use: command byte read and write,
 * self-tests, keyboard interface enable and disable, output port read and
 * write (A20 and CPU reset, also through DDh/DFh and the FEh pulse), and
 * writing a byte to its own output buffer. The keyboard answers its
 * commands (reset, identify, LEDs, typematic, scanning on and off, echo,
 * scan code set) as an MF2 keyboard does.
 *
 * Keys come from the host already as scan codes of set 1 (what the
 * controller passes to the PC with translation on, as every BIOS sets it).
 * The keyboard sends a byte about every millisecond, as its serial line
 * does: a program that reads port 60h twice sees the same byte.
 *
 * The auxiliary port has a PS/2 mouse (pc_kbc_mouse.c): the controller's
 * commands for it (A7h, A8h, A9h, D3h, D4h; command byte bits 1 and 5; the
 * status bit of its bytes; IRQ 12) and the mouse's own (reset, identify,
 * defaults, reporting on and off, stream and remote modes, read data,
 * status, sample rate, resolution, scaling 1:1 and 2:1, wrap mode). Its
 * bytes take turns with the keyboard's in the output buffer, the
 * keyboard's first. Movement from the host is gathered and sent as 3-byte
 * packets at the sample rate, only while there is some.
 *
 * Limits: translation is always on (command byte bit 6 is kept but does
 * not change the codes); the mouse is a standard 2-button-plus-middle
 * PS/2 mouse (no wheel: IntelliMouse's rate sequence does not switch it to
 * ID 3).
 */
#ifndef EMU_PC_PC_KBC_H
#define EMU_PC_PC_KBC_H

#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

#define PC_KBC_QUEUE 32

/* The PS/2 mouse on the auxiliary port (pc_kbc_mouse.c). */
typedef struct PcMouse {
    unsigned event;            /* the next packet, at the sample rate */
    uint8_t  queue[PC_KBC_QUEUE];   /* bytes it has yet to send */
    unsigned head, count;
    uint8_t  pending;          /* command waiting for its parameter */
    bool     reporting;        /* stream mode packets on (F4h) */
    bool     remote;           /* remote mode (F0h): packets only when read */
    bool     wrap;             /* wrap mode (EEh): bytes echoed */
    bool     scaling;          /* 2:1 */
    uint8_t  rate;             /* samples per second */
    uint8_t  resolution;       /* 0-3: 1, 2, 4, 8 counts per mm */
    int      dx, dy;           /* gathered movement, counts (y up) */
    uint8_t  buttons;          /* bit 0 left, 1 right, 2 middle */
    uint8_t  sent_buttons;     /* as the last packet had them */
} PcMouse;

typedef struct PcKbcHost {
    void *user;
    void (*irq1)(void *user, bool level);
    void (*irq12)(void *user, bool level);
    void (*a20)(void *user, bool enabled);
    void (*reset)(void *user);            /* pulse of the CPU reset line */
} PcKbcHost;

typedef struct PcKbc {
    PcKbcHost host;
    EmuSched *sched;
    unsigned  event;           /* the keyboard's next byte */
    EmuTime   byte_time;       /* master ticks per byte */
    uint8_t   command_byte;
    uint8_t   output_port;
    uint8_t   output;          /* the output buffer */
    bool      output_full;
    bool      last_was_command;
    uint8_t   pending;         /* controller command waiting for its data byte */
    uint8_t   kbd_pending;     /* keyboard command waiting for its parameter */
    bool      scanning;        /* the keyboard sends keys (F4h / F5h) */
    uint8_t   queue[PC_KBC_QUEUE];   /* bytes the keyboard has yet to send */
    unsigned  head, count;
    bool      output_aux;      /* the output buffer's byte is the mouse's */
    PcMouse   mouse;
} PcKbc;

void pc_kbc_init(PcKbc *kbc, EmuSched *sched, uint64_t master_hz, const PcKbcHost *host);
void pc_kbc_reset(PcKbc *kbc);

/* Port 60h or 64h. With `take` false it only looks: the value a read would
 * give, and nothing changes (for debuggers). */
uint8_t pc_kbc_read(PcKbc *kbc, unsigned port, bool take);
void    pc_kbc_write(PcKbc *kbc, unsigned port, uint8_t value);

/* Keys pressed or released on the host: set 1 scan codes. Bytes beyond
 * the keyboard's buffer are lost, as on the keyboard. */
void pc_kbc_keys(PcKbc *kbc, const uint8_t *codes, size_t count);

/* A key of the host pressed or released, by its USB HID usage (keyboard
 * page: what plat's scancodes are): its set 1 codes, E0h-prefixed for the
 * extended keys, Pause as its make-only sequence. False for keys the PC
 * keyboard does not have. Held keys repeat when the host repeats them. */
bool pc_kbc_host_key(PcKbc *kbc, unsigned usage, bool down);

/* The host's mouse: movement in counts (x right, y down, as screens go)
 * and the buttons held (bit 0 left, 1 right, 2 middle). */
void pc_kbc_mouse(PcKbc *kbc, int dx, int dy, unsigned buttons);

/* A command to the mouse straight from the BIOS's code, as a BIOS polling
 * the controller with its interrupts off would send it: the answer bytes
 * (at most `max`) come back here instead of through the output buffer.
 * Returns their count. */
unsigned pc_kbc_mouse_command(PcKbc *kbc, uint8_t command, uint8_t *answer, unsigned max);

/* Bytes the keyboard has yet to send. */
CORE_INLINE unsigned pc_kbc_pending(const PcKbc *kbc)
{
    return kbc->count;
}

/* The A20 line as the output port drives it. */
CORE_INLINE bool pc_kbc_a20(const PcKbc *kbc)
{
    return (kbc->output_port & 0x02) != 0;
}

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_KBC_H */
