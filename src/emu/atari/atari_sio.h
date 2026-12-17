/*
 * emu/atari/atari_sio.h - The serial bus's devices (22 §8): the disk drives D1-D4 (a drive
 * with no disk is off the bus).
 *
 * The bus as the computer drives it: the command line (the PIA's CB2, low: asserted) framing
 * a command's five bytes (the device, the command, aux1, aux2, their checksum) that POKEY
 * sends; once the line is released, the device named answers ACK ('A') or NAK ('N'), takes
 * the data frame a write has (its bytes and checksum, then ACK, or NAK if the checksum is
 * wrong), works (atari_disk.h's time), answers Complete ('C') or Error ('E') and sends the
 * data frame a read has. Its bytes go to POKEY's serial input at 19 200 baud, each when it
 * has come whole (atari_sio_next, atari_sio_take). A line asserted again drops what was going
 * on. Answers: ACK 850 µs after the line is released or the data frame has come, Complete
 * after the work, the data frame right after Complete.
 *
 * And SIO's call done at once (fast load: the OS's SIOV trapped, atari_sio_call): a disk
 * drive's command done without the bus's time, its status as SIO gives it.
 *
 * Time: the CPU's cycles (EmuTime). Thread-safety: none.
 */
#ifndef EMU_ATARI_ATARI_SIO_H
#define EMU_ATARI_ATARI_SIO_H

#include "emu/atari/atari_disk.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define ATARI_DRIVES     4u
#define ATARI_SIO_DISK   0x31u     /* D1's device id; D2-D4 the next */
#define ATARI_SIO_QUEUE  (3u + ATARI_DISK_FRAME_MAX + 1u)

/* SIO's statuses (Y and DSTATS). */
#define ATARI_SIO_OK        1u
#define ATARI_SIO_TIMEOUT   138u
#define ATARI_SIO_NAK       139u
#define ATARI_SIO_CHECKSUM  143u
#define ATARI_SIO_ERROR     144u

typedef struct AtariSio {
    AtariDisk drives[ATARI_DRIVES];
    uint32_t  cpu_hz;
    uint32_t  bit_cycles;        /* a bit at 19 200 baud */
    uint32_t  byte_cycles;       /* a byte's 10 bits */
    uint32_t  commands;          /* the command frames and calls seen */
    /* the computer's side */
    bool      asserted;          /* the command line */
    uint8_t   frame[5];
    unsigned  got;               /* the command frame's bytes come */
    AtariDisk *device;           /* the drive answering, or NULL */
    uint8_t   command;
    uint16_t  aux;
    uint8_t   in[ATARI_DISK_FRAME_MAX + 1u];
    unsigned  in_need, in_got;   /* a write's data frame (and its checksum) expected */
    /* the device's side: its bytes and when each has come */
    uint8_t   out[ATARI_SIO_QUEUE];
    EmuTime   out_at[ATARI_SIO_QUEUE];
    unsigned  out_count, out_next;
} AtariSio;

void atari_sio_init(AtariSio *sio, uint32_t cpu_hz);
/* The bus idle (the drives and their disks kept). */
void atari_sio_reset(AtariSio *sio);
/* The drives' disks closed. */
void atari_sio_fini(AtariSio *sio);

/* The command line asserted or released at `at`. */
void atari_sio_command_line(AtariSio *sio, bool asserted, EmuTime at);
/* A byte POKEY sends, its shifting started at `at`. */
void atari_sio_byte(AtariSio *sio, uint8_t byte, EmuTime at);

/* When the devices' next byte has come (EMU_TIME_NEVER: none), and that byte. */
EmuTime atari_sio_next(const AtariSio *sio);
uint8_t atari_sio_take(AtariSio *sio);

/* The disk in drive `index` (0: D1), NULL: none (off the bus). */
AtariDisk *atari_sio_disk(AtariSio *sio, unsigned index);

/* SIO's call for `device` (DDEVIC + DUNIT - 1): `command` with `aux`, `data` its buffer of
 * `length` bytes (`write`: sent, else filled). Its status (ATARI_SIO_*), or 0: no device of
 * ours (SIO runs on the bus). */
uint8_t atari_sio_call(AtariSio *sio, uint8_t device, uint8_t command, uint16_t aux,
                       uint8_t *data, unsigned length, bool write);

/* A frame's checksum: its bytes added, each carry added back. */
uint8_t atari_sio_checksum(const uint8_t *bytes, unsigned count);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_SIO_H */
