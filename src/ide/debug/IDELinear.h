/*
 * ide/debug/IDELinear.h - A DOS extender's program, as the debugger needs
 * it (08 §5): the LE executable Open Watcom links for DOS/4GW and PMODE/W
 * (an MZ stub, then the LE header its offset at 3Ch names), or the
 * COFF-GO32 one DJGPP links (an MZ stub, the go32 loader, then a COFF
 * image: IDECoff.h).
 *
 * An LE's extender loads each object where it finds memory, not where the
 * linker placed it, and applies the fixups. To find them the debugger
 * knows from here: each object's size and link address; the entry point
 * (object and offset); an object's bytes as they are loaded, with the
 * bytes fixups change masked out (to look for them in memory); and the
 * 32-bit offsets one object holds of another (to read, once one object is
 * found, where the others went).
 * DJGPP's stub loads the COFF image whole, its sections (the objects
 * here: .text, .data, .bss) at their link addresses from each other and
 * without fixups (whole()); the DWARF's addresses are those link
 * addresses (origin() 0; an LE's count from its first object's).
 *
 * Limits: LE only (not LX's other page map); imported fixups are only
 * masked.
 * Ownership: owns a copy of what it read. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_LINEAR_H
#define IDE_DEBUG_LINEAR_H

#include "core/array.h"
#include "ui/UIString.h"

struct IDELeObject {
    uint32_t size;       /* in memory */
    uint32_t base;       /* where the linker placed it */
    uint32_t flags;
    uint32_t firstPage;  /* in the program's pages, from 0 */
    uint32_t pages;
};

/* A 32-bit offset in object `from` at `at` that is of object `to` plus `offset`: as it is
 * (an offset, a 16:32 pointer's offset), or relative to the end of its 4 bytes (a call or a
 * jump into the other object). */
struct IDELeReference {
    int      from, to;
    uint32_t at, offset;
    bool     relative;
};

class IDELinearExecutable {
public:
    IDELinearExecutable();
    ~IDELinearExecutable();

    /* `data` is the whole file; false (with why) when it is no LE or COFF program. */
    bool read(const uint8_t *data, size_t size, UIString *why);

    /* The objects are loaded together, each at its link address from the others. */
    bool                  whole() const { return _whole; }
    /* Where the DWARF's addresses count from (a link address). */
    uint32_t              origin() const { return _origin; }

    int                   objectCount() const { return (int)_objects.count; }
    const IDELeObject    &object(int i) const;
    int                   entryObject() const { return _entryObject; }   /* from 0 */
    uint32_t              entryOffset() const { return _entryOffset; }
    int                   referenceCount() const { return (int)_references.count; }
    const IDELeReference &reference(int i) const;
    /* Bytes [offset, offset + n) of object `i` as loaded (beyond its data: zeros), and the
     * mask of those its fixups do not change (FFh) or do (00h). */
    void image(int i, uint32_t offset, unsigned n, uint8_t *bytes, uint8_t *mask) const;

private:
    CoreArray _objects;      /* IDELeObject */
    CoreArray _references;   /* IDELeReference */
    CoreArray _pages;        /* uint8_t: the program's pages, one after another */
    CoreArray _fixed;        /* uint8_t: 1 where a fixup changes the byte */
    uint32_t  _pageSize;
    int       _entryObject;
    uint32_t  _entryOffset;
    bool      _whole;
    uint32_t  _origin;

    bool readLe(const uint8_t *data, size_t size, UIString *why);
    bool readCoff(const uint8_t *data, size_t size, UIString *why);

    IDELinearExecutable(const IDELinearExecutable &);
    IDELinearExecutable &operator=(const IDELinearExecutable &);
};

#endif /* IDE_DEBUG_LINEAR_H */
