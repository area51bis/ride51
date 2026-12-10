/*
 * ui/UIMask.h - A small monochrome picture (an icon, a mark), and reading
 * one from the programs' own files (D-078): data/icons/<style>/<name>.pbm,
 * binary PBM (P4: a bit a pixel, 1 = ink), the name an entry's in lower
 * case with '-' for '_' ("chevron-right.pbm"). Each look has its own set
 * (D-107): the modern look's in data/icons/modern, the retro look's, a
 * character cell each, in data/icons/retro.
 *
 * Thread-safety: none needed (no state).
 */
#ifndef UI_MASK_H
#define UI_MASK_H

#include "core/status.h"

/* A monochrome image of at most 16 columns: a row a word, a bit a pixel (bit 15: the left
 * column; 1 = ink). */
struct UIMask {
    uint8_t         width;
    uint8_t         height;
    const uint16_t *rows;
};

class UIMaskFile {
public:
    enum { MAX_SIZE = 16 };

    /* Reads a binary PBM of at most `maxW` x `maxH` (each at most MAX_SIZE) into `out`, its
     * rows in `rows` (`maxH` of them). */
    static bool parsePbm(const char *data, size_t size, int maxW, int maxH, UIMask *out,
                         uint16_t *rows);
    /* data/icons/<dir>/<name>.pbm (the name as above) into `out`; false, and `err` names the
     * file, if it cannot be read or is not such a PBM. */
    static bool load(const char *dir, const char *name, int maxW, int maxH, UIMask *out,
                     uint16_t *rows, CoreError *err);
};

#endif /* UI_MASK_H */
