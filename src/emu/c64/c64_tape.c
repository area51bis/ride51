/*
 * emu/c64/c64_tape.c - Fast load and save (see c64_tape.h).
 */
#include "emu/c64/c64_tape.h"

#include "core/alloc.h"

#include <string.h>

#define STATUS       0x90u      /* the KERNAL's ST */
#define VERIFY       0x93u      /* 0: LOAD, else VERIFY */
#define LEADER       0xABu      /* a write's leader, in 256s of shorts */
#define BUFFER       0xB2u      /* the tape's buffer (a header's) */
#define START        0xC1u      /* where a block is ... */
#define END          0xAEu      /* ... and its end */
#define MOTOR_HELD   0xC0u      /* not 0: the IRQ leaves the motor alone (else PLAY runs it) */
#define PORT         0x01u
#define PORT_MOTOR   0x20u      /* 1: the motor stopped */
#define ST_SHORT     0x04u
#define ST_LONG      0x08u
#define ST_MISMATCH  0x10u
#define ST_CHECKSUM  0x20u

bool c64_tape_trap_at(uint16_t pc)
{
    return pc == C64_TRAP_HEADER || pc == C64_TRAP_DATA || pc == C64_TRAP_WRITE_HEADER
           || pc == C64_TRAP_WRITE_DATA;
}

static uint16_t word(const C64Machine *m, uint16_t at)
{
    return (uint16_t)(m->ram[at] | m->ram[at + 1u] << 8);
}

static void put_word(C64Machine *m, uint16_t at, uint16_t value)
{
    m->ram[at] = (uint8_t)value;
    m->ram[at + 1u] = (uint8_t)(value >> 8);
}

/* The block's bytes from `start` to `end` as the KERNAL puts them (or compares them), its
 * status. */
static void put_block(C64Machine *m, const uint8_t *bytes, const TapeC64Block *b,
                      uint16_t start, uint16_t end)
{
    size_t want = end > start ? (size_t)(end - start) : 0, n = CORE_MIN(want, b->size), i;
    uint8_t status = m->ram[STATUS];
    bool verify = m->ram[VERIFY] != 0;
    for (i = 0; i < n; i++) {
        uint16_t at = (uint16_t)(start + i);
        if (verify) {
            status |= c64_machine_peek(m, at) != bytes[i] ? ST_MISMATCH : 0u;
        } else {
            c64_machine_poke(m, at, bytes[i]);
        }
    }
    status |= b->size < want ? ST_SHORT : b->size > want ? ST_LONG : 0u;
    status |= b->check_ok ? 0u : ST_CHECKSUM;
    m->ram[STATUS] = status;
}

/* A read: the next block (a header's: the next of 192 bytes, as the KERNAL's loop). */
static bool read_block(C64Machine *m, bool header)
{
    uint8_t *bytes = (uint8_t *)core_alloc(C64_RAM_SIZE);
    TapeC64Block b;
    size_t from = tape_c64_position(&m->tape);
    bool found;
    do {
        found = tape_c64_read_block(&m->tape, from, header, bytes, C64_RAM_SIZE, &b);
        from = b.end;
    } while (found && header && b.size != TAPE_C64_HEADER_SIZE);
    if (found) {
        uint16_t start, end;
        if (header) {                                /* F841h: ST and VERIFY cleared, F7D7h */
            m->ram[STATUS] = 0;
            m->ram[VERIFY] = 0;
            start = word(m, BUFFER);
            end = (uint16_t)(start + TAPE_C64_HEADER_SIZE);
            put_word(m, START, start);
            put_word(m, END, end);
        } else {
            start = word(m, START);
            end = word(m, END);
        }
        put_block(m, bytes, &b, start, end);
        tape_c64_seek(&m->tape, b.end);
    }
    core_free(bytes);
    return found;
}

/* A write: the bytes the KERNAL reads (as mapped), at the tape's end. */
static void write_block(C64Machine *m)
{
    uint16_t start = word(m, START), end = word(m, END);
    size_t size = end > start ? (size_t)(end - start) : 0, i;
    uint8_t *bytes = (uint8_t *)core_alloc(size + 1u);
    for (i = 0; i < size; i++) {
        bytes[i] = c64_machine_peek(m, (uint16_t)(start + i));
    }
    tape_c64_write_block(&m->tape, bytes, size, m->ram[LEADER] * 256u);
    core_free(bytes);
    c64_machine_tape_written(m);
}

bool c64_tape_trap(C64Machine *m, uint16_t pc)
{
    bool write = pc == C64_TRAP_WRITE_HEADER || pc == C64_TRAP_WRITE_DATA;
    if (!m->tape_pressed || !tape_loaded(&m->tape) || m->tape.format != TAPE_C64_TAP
        || m->tape_recording != write) {
        return false;
    }
    if (write) {
        write_block(m);
    } else if (!read_block(m, pc == C64_TRAP_HEADER)) {
        return false;
    }
    m->ram[MOTOR_HELD] = (uint8_t)((m->port_data & 0x1Fu) | 1u);   /* F8ABh's: not 0 */
    c64_machine_poke(m, PORT, (uint8_t)(m->port_data | PORT_MOTOR)); /* FCCAh: stopped */
    m->cpu.r.p &= (uint8_t)~M6502_FLAG_C;
    m->cpu.r.pc = (uint16_t)(pc + 3u);
    return true;
}
