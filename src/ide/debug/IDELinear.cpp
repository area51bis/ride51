#include "ide/debug/IDELinear.h"

#include "ide/debug/IDECoff.h"

#include <string.h>

IDELinearExecutable::IDELinearExecutable()
    : _pageSize(4096), _entryObject(0), _entryOffset(0), _whole(false), _origin(0)
{
    core_array_init(&_objects, sizeof(IDELeObject));
    core_array_init(&_references, sizeof(IDELeReference));
    core_array_init(&_pages, 1);
    core_array_init(&_fixed, 1);
}

IDELinearExecutable::~IDELinearExecutable()
{
    core_array_fini(&_objects);
    core_array_fini(&_references);
    core_array_fini(&_pages);
    core_array_fini(&_fixed);
}

const IDELeObject &IDELinearExecutable::object(int i) const
{
    return *CORE_ARRAY_AT(&_objects, IDELeObject, (size_t)i);
}

const IDELeReference &IDELinearExecutable::reference(int i) const
{
    return *CORE_ARRAY_AT(&_references, IDELeReference, (size_t)i);
}

static uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned u16(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

/* Bytes a fixup of source type `type` changes. */
static unsigned fixupBytes(unsigned type)
{
    static const uint8_t SIZES[16] = { 1, 0, 2, 4, 0, 2, 6, 4, 4, 0, 0, 0, 0, 0, 0, 0 };
    return SIZES[type & 0x0F];
}

bool IDELinearExecutable::read(const uint8_t *data, size_t size, UIString *why)
{
    core_array_clear(&_objects);
    core_array_clear(&_references);
    core_array_clear(&_pages);
    core_array_clear(&_fixed);
    _whole = false;
    _origin = 0;
    if (size < 0x40 || data[0] != 'M' || data[1] != 'Z') {
        why->set("not an MZ program");
        return false;
    }
    uint32_t le = u32(data + 0x3C);
    if ((uint64_t)le + 0xB0 <= size && data[le] == 'L' && data[le + 1] == 'E') {
        return readLe(data, size, why);
    }
    return readCoff(data, size, why);
}

/* DJGPP's: the sections loaded, their bytes one after another (a "page" a byte), nothing
 * fixed up. */
bool IDELinearExecutable::readCoff(const uint8_t *data, size_t size, UIString *why)
{
    IDECoffImage   c;
    IDECoffSection section;
    if (!ideCoffOpen(data, size, &c, why)) {
        why->set("no LE or COFF program after its stub");
        return false;
    }
    _pageSize = 1;
    _whole = true;
    _entryObject = -1;
    for (unsigned i = 0; ideCoffSection(c, i, &section); i++) {
        if ((section.flags & (IDE_COFF_TEXT | IDE_COFF_DATA | IDE_COFF_BSS)) == 0) {
            continue;   /* debugging information: not loaded */
        }
        uint32_t    stored = section.offset != 0 ? section.size : 0;
        IDELeObject obj = { section.size, section.address,
                            section.flags & IDE_COFF_TEXT ? 0x04u : 0u,
                            (uint32_t)_pages.count, stored };
        if (c.entry >= section.address && c.entry - section.address < section.size) {
            _entryObject = objectCount();
            _entryOffset = c.entry - section.address;
        }
        core_array_append(&_objects, &obj);
        core_array_resize(&_pages, _pages.count + stored);
        if (stored > 0) {
            memcpy(CORE_ARRAY_DATA(&_pages, uint8_t) + obj.firstPage, data + section.offset,
                   stored);
        }
    }
    core_array_resize(&_fixed, _pages.count);
    memset(_fixed.data, 0, _fixed.count);
    if (_entryObject < 0) {
        why->set("the COFF program's entry is in none of its sections");
        return false;
    }
    return true;
}

bool IDELinearExecutable::readLe(const uint8_t *data, size_t size, UIString *why)
{
    uint32_t le = u32(data + 0x3C);
    const uint8_t *h = data + le;
    uint32_t pageCount = u32(h + 0x14), objects = u32(h + 0x44), lastPage = u32(h + 0x2C);
    uint32_t objectTable = le + u32(h + 0x40), pageMap = le + u32(h + 0x48);
    uint32_t fixupPages = le + u32(h + 0x68), fixupRecords = le + u32(h + 0x6C);
    uint32_t dataPages = u32(h + 0x80);
    _pageSize = u32(h + 0x28);
    _entryObject = (int)u32(h + 0x18) - 1;
    _entryOffset = u32(h + 0x1C);
    if (_pageSize == 0 || _pageSize > 0x10000 || objects == 0 || objects > 256 ||
        pageCount > 0x10000 || (uint64_t)objectTable + objects * 24u > size ||
        (uint64_t)pageMap + pageCount * 4u > size ||
        (uint64_t)fixupPages + (pageCount + 1) * 4u > size) {
        why->set("a broken LE header");
        return false;
    }
    for (uint32_t i = 0; i < objects; i++) {
        const uint8_t *o = data + objectTable + i * 24;
        IDELeObject    obj = { u32(o), u32(o + 4), u32(o + 8), u32(o + 12) - 1, u32(o + 16) };
        core_array_append(&_objects, &obj);
    }
    _origin = object(0).base;
    /* the pages, as loaded: LE's page map names each page's index in the data pages */
    core_array_resize(&_pages, (size_t)pageCount * _pageSize);
    core_array_resize(&_fixed, (size_t)pageCount * _pageSize);
    memset(_pages.data, 0, _pages.count);
    memset(_fixed.data, 0, _fixed.count);
    for (uint32_t p = 0; p < pageCount; p++) {
        const uint8_t *e = data + pageMap + p * 4;
        uint32_t       index = (uint32_t)e[0] << 16 | (uint32_t)e[1] << 8 | e[2];
        uint32_t       bytes = p + 1 == pageCount && lastPage > 0 ? lastPage : _pageSize;
        uint64_t       at = dataPages + (uint64_t)(index - 1) * _pageSize;
        if (index == 0 || at >= size) {
            continue;
        }
        if (at + bytes > size) {
            bytes = (uint32_t)(size - at);
        }
        memcpy(CORE_ARRAY_DATA(&_pages, uint8_t) + (size_t)p * _pageSize, data + at, bytes);
    }
    /* the fixups: the bytes they change, and the offsets of objects one holds */
    for (uint32_t p = 0; p < pageCount; p++) {
        uint32_t from = fixupRecords + u32(data + fixupPages + p * 4);
        uint32_t to = fixupRecords + u32(data + fixupPages + (p + 1) * 4);
        int      owner = -1;
        for (int k = 0; k < objectCount(); k++) {
            if (p >= object(k).firstPage && p < object(k).firstPage + object(k).pages) {
                owner = k;
            }
        }
        while (from + 4 <= to && to <= size) {
            const uint8_t *r = data + from;
            unsigned src = r[0], flags = r[1], n = 1, at = 2;
            int      offsets[256];
            if (src & 0x20) {
                n = r[at++];
            } else {
                offsets[0] = (int16_t)u16(r + at);
                at += 2;
            }
            unsigned target = 0;
            uint32_t targetOffset = 0;
            if ((flags & 3) == 0) {   /* internal: an object and an offset */
                target = flags & 0x40 ? u16(r + at) : r[at];
                at += flags & 0x40 ? 2 : 1;
                if ((src & 0x0F) != 2) {
                    targetOffset = flags & 0x10 ? u32(r + at) : u16(r + at);
                    at += flags & 0x10 ? 4 : 2;
                }
            } else if ((flags & 3) == 1 || (flags & 3) == 2) {   /* imports: module, name */
                at += flags & 0x40 ? 2 : 1;
                at += (flags & 3) == 2 ? (flags & 0x10 ? 4 : 2) : (flags & 0x80 ? 1 : 2);
            } else {   /* an entry: its ordinal */
                at += flags & 0x40 ? 2 : 1;
            }
            if (flags & 0x04) {
                at += flags & 0x20 ? 4 : 2;
            }
            if (src & 0x20) {
                for (unsigned k = 0; k < n; k++) {
                    offsets[k] = (int16_t)u16(r + at + k * 2);
                }
                at += n * 2;
            }
            for (unsigned k = 0; k < n; k++) {
                int64_t place = (int64_t)p * _pageSize + offsets[k];
                for (unsigned b = 0; b < fixupBytes(src); b++) {
                    if (place + b >= 0 && (size_t)(place + b) < _fixed.count) {
                        CORE_ARRAY_DATA(&_fixed, uint8_t)[place + b] = 1;
                    }
                }
                /* offset 32, 16:32 pointer (its offset first), self-relative 32 */
                unsigned kind = src & 0x0F;
                if ((kind == 7 || kind == 6 || kind == 8) && (flags & 3) == 0 && owner >= 0 &&
                    target >= 1 && (int)target <= objectCount() && !(src & 0x10)) {
                    int64_t        start = (int64_t)object(owner).firstPage * _pageSize;
                    IDELeReference ref = { owner, (int)target - 1, (uint32_t)(place - start),
                                           targetOffset, kind == 8 };
                    core_array_append(&_references, &ref);
                }
            }
            from += at;
        }
    }
    return true;
}

void IDELinearExecutable::image(int i, uint32_t offset, unsigned n, uint8_t *bytes,
                                uint8_t *mask) const
{
    const IDELeObject &o = object(i);
    for (unsigned k = 0; k < n; k++) {
        size_t at = (size_t)o.firstPage * _pageSize + offset + k;
        bool   in = offset + k < (uint64_t)o.pages * _pageSize && at < _pages.count;
        bytes[k] = in ? CORE_ARRAY_DATA(&_pages, const uint8_t)[at] : 0;
        mask[k] = in && CORE_ARRAY_DATA(&_fixed, const uint8_t)[at] ? 0x00 : 0xFF;
    }
}
