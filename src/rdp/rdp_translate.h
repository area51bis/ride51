/*
 * rdp/rdp_translate.h - A target's TRANSLATE from a table (D-050, D-110):
 * the part the targets of a CPU with a flat memory (space 0: 64 KB, the
 * 65816's 16 MB) share.
 *
 * A row says where the CPU's address goes in one of the target's spaces
 * (its RAM by its own addresses, a cartridge's ROM by its offsets), as the
 * machine is paged now. The way back is the first of the CPU's windows of
 * the row's size whose address with the offset's low bits goes there.
 *
 * Thread-safety: none (on the target's thread).
 */
#ifndef RDP_RDP_TRANSLATE_H
#define RDP_RDP_TRANSLATE_H

#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

/* Where the CPU's address `a` is in the row's space `space` now: false where none of it is
 * there. */
typedef bool (*RdpTranslateFn)(const void *machine, unsigned space, uint32_t a, uint32_t *out);

typedef struct RdpTranslation {
    uint8_t        space;         /* the space the CPU's addresses go to */
    uint8_t        window_bits;   /* the CPU sees it in windows of 2^window_bits bytes */
    RdpTranslateFn to_space;
} RdpTranslation;

/* RdpTarget.translate by `rows` (segment 0 only) for a CPU of `cpu_size` bytes; a space to
 * itself as it is. */
bool rdp_translate_in(const RdpTranslation *rows, unsigned count, const void *machine,
                      uint32_t cpu_size, const RdpAddress *from, unsigned space,
                      RdpAddress *out);

/* The same for a CPU of 64 KB. */
bool rdp_translate_by(const RdpTranslation *rows, unsigned count, const void *machine,
                      const RdpAddress *from, unsigned space, RdpAddress *out);

CORE_EXTERN_C_END

#endif /* RDP_RDP_TRANSLATE_H */
