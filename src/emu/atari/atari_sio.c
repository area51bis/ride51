/*
 * emu/atari/atari_sio.c - The serial bus's devices (see atari_sio.h).
 */
#include "emu/atari/atari_sio.h"

#include <string.h>

#define BAUD       19200u
#define ACK_US     850u

void atari_sio_init(AtariSio *s, uint32_t cpu_hz)
{
    memset(s, 0, sizeof *s);
    s->cpu_hz = cpu_hz;
    s->bit_cycles = cpu_hz / BAUD;
    s->byte_cycles = 10u * s->bit_cycles;
}

void atari_sio_reset(AtariSio *s)
{
    s->asserted = false;
    s->got = 0;
    s->device = NULL;
    s->in_need = s->in_got = 0;
    s->out_count = s->out_next = 0;
}

void atari_sio_fini(AtariSio *s)
{
    unsigned i;
    for (i = 0; i < ATARI_DRIVES; i++) {
        atari_disk_close(&s->drives[i]);
    }
}

uint8_t atari_sio_checksum(const uint8_t *bytes, unsigned count)
{
    unsigned sum = 0, i;
    for (i = 0; i < count; i++) {
        sum += bytes[i];
        sum = (sum & 0xFFu) + (sum >> 8);
    }
    return (uint8_t)sum;
}

AtariDisk *atari_sio_disk(AtariSio *s, unsigned index)
{
    return index < ATARI_DRIVES && s->drives[index].data != NULL ? &s->drives[index] : NULL;
}

/* The drive device id `id` names, if on the bus. */
static AtariDisk *drive_of(AtariSio *s, uint8_t id)
{
    return id >= ATARI_SIO_DISK ? atari_sio_disk(s, id - ATARI_SIO_DISK) : NULL;
}

/* ---- The device's bytes ------------------------------------------------------------- */

static void send(AtariSio *s, uint8_t byte, EmuTime at)
{
    if (s->out_count < ATARI_SIO_QUEUE) {
        s->out[s->out_count] = byte;
        s->out_at[s->out_count++] = at;
    }
}

/* A frame sent from `at` (its first byte's end), then its checksum. */
static EmuTime send_frame(AtariSio *s, const uint8_t *bytes, unsigned count, EmuTime at)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        send(s, bytes[i], at);
        at += s->byte_cycles;
    }
    send(s, atari_sio_checksum(bytes, count), at);
    return at;
}

static EmuTime ack_time(const AtariSio *s, EmuTime from)
{
    return from + (EmuTime)s->cpu_hz * ACK_US / 1000000u + s->byte_cycles;
}

/* The command done after its ACK (at `acked`, the byte's end): Complete or Error after the
 * drive's work, then what it gives back. */
static void work(AtariSio *s, EmuTime acked)
{
    uint8_t out[ATARI_DISK_FRAME_MAX];
    unsigned length;
    uint64_t cycles;
    AtariDiskAnswer answer = atari_disk_command(s->device, s->command, s->aux, s->in, out,
                                                &length, acked, s->cpu_hz, &cycles);
    EmuTime done = acked + cycles + s->byte_cycles;
    send(s, (uint8_t)answer, done);
    if (length > 0) {
        send_frame(s, out, length, done + s->byte_cycles);
    }
    s->device = NULL;
}

/* The command frame complete and the line released at `at`: the drive named answers. */
static void command(AtariSio *s, EmuTime at)
{
    AtariDisk *drive = drive_of(s, s->frame[0]);
    EmuTime ack = ack_time(s, at);
    s->got = 0;
    if (drive == NULL || atari_sio_checksum(s->frame, 4) != s->frame[4]) {
        return;                                    /* nobody, or a frame not understood */
    }
    s->command = s->frame[1];
    s->aux = (uint16_t)(s->frame[2] | s->frame[3] << 8);
    if (!atari_disk_accepts(drive, s->command, s->aux)) {
        send(s, ATARI_DISK_NAK, ack);
        return;
    }
    send(s, 'A', ack);
    s->device = drive;
    s->in_got = 0;
    s->in_need = atari_disk_frame_in(drive, s->command, s->aux);
    if (s->in_need == 0) {
        work(s, ack);
    } else {
        s->in_need++;                              /* and its checksum */
    }
}

/* ---- The computer's side ------------------------------------------------------------ */

void atari_sio_command_line(AtariSio *s, bool asserted, EmuTime at)
{
    if (asserted == s->asserted) {
        return;
    }
    s->asserted = asserted;
    if (asserted) {                                /* a new command: what was going is lost */
        s->got = 0;
        s->device = NULL;
        s->in_need = 0;
        s->out_count = s->out_next = 0;
    } else if (s->got == 5u) {
        s->commands++;
        command(s, at);
    }
}

void atari_sio_byte(AtariSio *s, uint8_t byte, EmuTime at)
{
    if (s->asserted) {
        if (s->got < 5u) {
            s->frame[s->got++] = byte;
        }
        return;
    }
    if (s->device == NULL || s->in_need == 0) {
        return;
    }
    s->in[s->in_got++] = byte;
    if (s->in_got == s->in_need) {
        EmuTime end = at + s->byte_cycles, ack = ack_time(s, end);
        s->in_need = 0;
        if (atari_sio_checksum(s->in, s->in_got - 1u) != s->in[s->in_got - 1u]) {
            send(s, ATARI_DISK_NAK, ack);
            s->device = NULL;
            return;
        }
        send(s, 'A', ack);
        work(s, ack);
    }
}

EmuTime atari_sio_next(const AtariSio *s)
{
    return s->out_next < s->out_count ? s->out_at[s->out_next] : EMU_TIME_NEVER;
}

uint8_t atari_sio_take(AtariSio *s)
{
    uint8_t byte = s->out[s->out_next++];
    if (s->out_next == s->out_count) {
        s->out_count = s->out_next = 0;
    }
    return byte;
}

/* ---- At once ------------------------------------------------------------------------ */

uint8_t atari_sio_call(AtariSio *s, uint8_t device, uint8_t cmd, uint16_t aux, uint8_t *data,
                       unsigned length, bool write)
{
    static const uint8_t STATUS[256] = {
        ['C'] = ATARI_SIO_OK, ['E'] = ATARI_SIO_ERROR, ['N'] = ATARI_SIO_NAK,
    };
    AtariDisk *drive = drive_of(s, device);
    uint8_t out[ATARI_DISK_FRAME_MAX];
    unsigned out_length, in_length;
    uint64_t cycles;
    AtariDiskAnswer answer;
    if (drive == NULL) {
        return 0;
    }
    s->commands++;
    in_length = atari_disk_frame_in(drive, cmd, aux);
    if (!atari_disk_accepts(drive, cmd, aux) || (write && length != in_length)) {
        return ATARI_SIO_NAK;
    }
    answer = atari_disk_command(drive, cmd, aux, data, out, &out_length, 0, s->cpu_hz, &cycles);
    if (answer == ATARI_DISK_NAK) {
        return ATARI_SIO_NAK;
    }
    if (!write && out_length > 0) {
        memcpy(data, out, CORE_MIN(out_length, length));
        if (out_length != length) {
            return ATARI_SIO_CHECKSUM;
        }
    }
    return STATUS[answer];
}
