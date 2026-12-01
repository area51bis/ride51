/*
 * emu/cpc/cpc_program.c - The program RUN" loads (see cpc_program.h).
 */
#include "emu/cpc/cpc_program.h"

#include "fileformat/cpc/fmt_cpc_cdt.h"

/* The next record from block `*block` on (quiet blocks skipped): its sync byte, segments
 * and trailer; `*block` the block after it. False at the end or at a block of another kind
 * (another signal, a jump, a loop). */
static bool next_record(const Tape *tape, size_t *block, const uint8_t **bytes, size_t *length)
{
    while (tape_block_quiet(tape, *block)) {
        (*block)++;
    }
    if (!tape_block_bytes(tape, *block, bytes, length)) {
        return false;
    }
    (*block)++;
    return true;
}

bool cpc_program_from_tape(const Tape *tape, CpcProgram *p, size_t *after)
{
    size_t block = tape->cursor.block, length;
    unsigned number = 1;
    const uint8_t *bytes;
    for (;;) {
        uint8_t record[FMT_CPC_CDT_HEADER];
        FmtCpcCdtHeader h;
        if (!next_record(tape, &block, &bytes, &length) ||
            !fmt_cpc_cdt_record(bytes, length, FMT_CPC_CDT_SYNC_HEADER, sizeof record,
                                record)) {
            return false;
        }
        fmt_cpc_cdt_header_read(record, &h);
        if (h.block != number || h.first != (number == 1) ||
            (h.type & FMT_CPC_CDT_TYPE) != FMT_CPC_CDT_BINARY) {
            return false;
        }
        if (h.first) {
            p->load = h.load;
            p->exec = h.exec;
            p->length = 0;
        }
        if (h.load != (unsigned)p->load + p->length || p->length + h.length > CPC_PROGRAM_MAX ||
            !next_record(tape, &block, &bytes, &length) ||
            !fmt_cpc_cdt_record(bytes, length, FMT_CPC_CDT_SYNC_DATA, h.length,
                                p->data + p->length)) {
            return false;
        }
        p->length += h.length;
        if (h.last) {
            *after = block;
            return true;
        }
        number++;
    }
}
