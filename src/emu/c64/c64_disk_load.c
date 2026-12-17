/*
 * emu/c64/c64_disk_load.c - Fast load from the disk (see c64_disk_load.h).
 */
#include "emu/c64/c64_disk_load.h"

#include "core/alloc.h"

#define STATUS     0x90u      /* the KERNAL's ST */
#define VERIFY     0x93u
#define END        0xAEu
#define DEVICE     0xBAu
#define NAME       0xBBu
#define NAME_SIZE  0xB7u
#define START      0xC3u      /* LOAD's own address (secondary address 0) */
#define ST_VERIFY  0x10u
#define ST_EOI     0x40u
#define PRINT_LOAD 0xF4F0u    /* JSR F5D2h: LOADING or VERIFYING */
#define LOAD_DONE  0xF5A9u    /* CLC; LDX AEh; LDY AFh; RTS */

bool c64_disk_trap_at(uint16_t pc)
{
    return pc == C64_TRAP_DISK_OPEN || pc == C64_TRAP_DISK_DATA;
}

static uint16_t word(const C64Machine *m, uint16_t at)
{
    return (uint16_t)(m->ram[at] | m->ram[at + 1u] << 8);
}

/* The file found and put in memory: false if it is not the drive's or not on its disk. */
static bool load(C64Machine *m)
{
    uint8_t name[256], *bytes;
    size_t length = m->ram[NAME_SIZE], size, i;
    uint16_t at, start;
    bool verify = m->ram[VERIFY] != 0;
    if (!m->has_drive || !m->drive.disk.loaded || m->ram[DEVICE] != m->drive.device) {
        return false;
    }
    for (i = 0; i < length; i++) {
        name[i] = c64_machine_peek(m, (uint16_t)(word(m, NAME) + i));
    }
    if ((length > 0 && name[0] == '$')
        || !c64_disk_find_program(&m->drive.disk, name, length, &bytes, &size)) {
        return false;
    }
    start = m->cpu.r.x != 0 ? (uint16_t)(bytes[0] | bytes[1] << 8) : word(m, START);
    for (i = 2, at = start; i < size; i++, at++) {
        if (!verify) {
            c64_machine_poke(m, at, bytes[i]);
        } else if (c64_machine_peek(m, at) != bytes[i]) {
            m->ram[STATUS] |= ST_VERIFY;
        }
    }
    m->ram[END] = (uint8_t)at;
    m->ram[END + 1u] = (uint8_t)(at >> 8);
    m->ram[STATUS] |= ST_EOI;
    core_free(bytes);
    return true;
}

bool c64_disk_trap(C64Machine *m, uint16_t pc)
{
    if (pc == C64_TRAP_DISK_OPEN) {
        if (!load(m)) {
            return false;
        }
        m->disk_loaded = true;
        m->cpu.r.pc = PRINT_LOAD;
        return true;
    }
    if (!m->disk_loaded) {
        return false;
    }
    m->disk_loaded = false;
    m->cpu.r.pc = LOAD_DONE;
    return true;
}
