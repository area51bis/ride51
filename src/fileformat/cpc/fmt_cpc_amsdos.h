/*
 * fileformat/cpc/fmt_cpc_amsdos.h - An AMSDOS disk with a program, as a DSK
 * image (15 §9 step 6: the IDE's CPC disk of a binary).
 *
 * The CPC's data format, as AMSDOS's FORMAT makes it (a CP/M disk,
 * fmt_cpm): no reserved track, sectors numbered C1h-C9h, 178 KB.
 * Each file is binary code with AMSDOS's 128-byte header (user 0, its name
 * and extension, type 2, where it loads, its length, where it starts; the
 * checksum of the header's first 67 bytes): RUN"name loads and runs the
 * first (`name`.BIN); a program loads the others (Z51's banks, D-087).
 * The header is read back too, for a front end that starts a disk's
 * program itself (emu/cpc/cpc_amsdos).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_CPC_FMT_CPC_AMSDOS_H
#define FILEFORMAT_CPC_FMT_CPC_AMSDOS_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FMT_CPC_AMSDOS_BINARY 2u   /* the header's file type */
#define FMT_CPC_AMSDOS_NAME   8u   /* a name's characters */

/* A file of binary code: its extension, its bytes, where it loads and starts. */
typedef struct FmtCpcAmsdosFile {
    const char    *ext;
    const uint8_t *data;
    size_t         length;
    uint16_t       load, entry;
} FmtCpcAmsdosFile;

/* An AMSDOS header read back: the file's type (bits 1-3; 2 binary), where it loads and starts,
 * its length. */
typedef struct FmtCpcAmsdosHeader {
    unsigned type;
    uint16_t load, entry;
    uint32_t length;
} FmtCpcAmsdosHeader;

/* The header at a file's start (128 bytes) if its checksum is right (else the file has none:
 * ASCII, or another DOS's). */
bool fmt_cpc_amsdos_header_read(const uint8_t header[128], FmtCpcAmsdosHeader *out);

/* The name AMSDOS gives `name`: its first 8 letters and digits, as capitals ("PROGRAM" if
 * none). */
void fmt_cpc_amsdos_name(const char *name, char out[FMT_CPC_AMSDOS_NAME + 1]);

/* A disk with `name`.BIN (its first 8 letters and digits, as capitals; "PROGRAM" if none)
 * of `length` bytes loading at `load`, started at `entry`, as a DSK (`*dsk` allocated with
 * core_alloc); fails when it does not fit (64 KB at most). */
CoreStatus fmt_cpc_amsdos_dsk(const char *name, const uint8_t *data, size_t length,
                              uint16_t load, uint16_t entry, uint8_t **dsk, size_t *size,
                              CoreError *error);

/* The same with several files, each `name`.its extension. */
CoreStatus fmt_cpc_amsdos_dsk_files(const char *name, const FmtCpcAmsdosFile *files,
                                    unsigned count, uint8_t **dsk, size_t *size,
                                    CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_CPC_FMT_CPC_AMSDOS_H */
