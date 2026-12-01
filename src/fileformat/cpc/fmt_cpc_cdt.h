/*
 * fileformat/cpc/fmt_cpc_cdt.h - A CPC tape (CDT: TZX's format) with files,
 * as the firmware saves them (15 §9 step 6: Z51's .cdt, the tests' tapes).
 *
 * At 1000 baud, in 2 KB blocks: a header record (sync 2Ch: the name, the
 * block's number, first and last, the file's type, length, where it loads
 * and runs) and a data record (sync 16h), each of 256-byte segments with
 * the firmware's CRC; TZX turbo blocks after 3 s of silence, as 2CDT
 * writes them (the firmware lets the motor come up to speed).
 *
 * Read back, record by record, by a front end that starts a tape's program
 * at once (emu/cpc/cpc_program).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_CPC_FMT_CPC_CDT_H
#define FILEFORMAT_CPC_FMT_CPC_CDT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_CPC_CDT_BASIC  0u   /* the file's type (bits 1-3; bit 0: protected) */
#define FMT_CPC_CDT_BINARY 2u
#define FMT_CPC_CDT_TYPE   0x0Eu

#define FMT_CPC_CDT_SEGMENT     256u
#define FMT_CPC_CDT_HEADER      64u     /* a header record's bytes */
#define FMT_CPC_CDT_SYNC_HEADER 0x2Cu
#define FMT_CPC_CDT_SYNC_DATA   0x16u

/* A file: its name (up to 16 characters), its type, where it loads and runs, `length` bytes
 * of `data`. */
typedef struct FmtCpcCdtFile {
    const char    *name;
    unsigned       type;
    uint16_t       load, exec;
    const uint8_t *data;
    size_t         length;
} FmtCpcCdtFile;

/* The tape with one file; `*size` its bytes; core_free the result. */
uint8_t *fmt_cpc_cdt_file(const char *name, unsigned type, uint16_t load, uint16_t exec,
                          const uint8_t *data, size_t length, size_t *size);

/* The tape with `count` files, one after another. */
uint8_t *fmt_cpc_cdt_files(const FmtCpcCdtFile *files, unsigned count, size_t *size);

/* A header record's fields: the block's number (from 1), whether it is the file's first and
 * last, the file's type, the block's length and where it loads, the file's length and where
 * it runs. */
typedef struct FmtCpcCdtHeader {
    unsigned block;
    bool     first, last;
    unsigned type;
    uint16_t length, load;
    uint16_t file_length, exec;
} FmtCpcCdtHeader;

/* A record's bytes as a TZX data block holds them (`size`: its sync byte, the segments with
 * their CRCs, the trailer): `count` bytes to `out` if its sync is `sync` and its segments'
 * CRCs are right. */
bool fmt_cpc_cdt_record(const uint8_t *record, size_t size, uint8_t sync, size_t count,
                        uint8_t *out);

void fmt_cpc_cdt_header_read(const uint8_t header[FMT_CPC_CDT_HEADER], FmtCpcCdtHeader *out);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_CPC_FMT_CPC_CDT_H */
