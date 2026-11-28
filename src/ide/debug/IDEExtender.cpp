#include "ide/debug/IDEExtender.h"

#include "core/alloc.h"
#include "ide/debug/IDEDebugPanels.h"
#include "plat/fs.h"
#include "rdp/rdp_cond.h"

#include <string.h>

IDEExtender::IDEExtender() : _state(NONE)
{
    memset(_bases, 0, sizeof(_bases));
    memset(_found, 0, sizeof(_found));
}

bool IDEExtender::open(const char *program)
{
    char  *data = NULL;
    size_t size = 0;
    UIString why;
    _state = NONE;
    if (plat_file_read_all(program, &data, &size, NULL) != CORE_STATUS_OK) {
        return false;
    }
    bool ok = _le.read((const uint8_t *)data, size, &why) && _le.objectCount() <= MAX_OBJECTS &&
              _le.entryObject() >= 0 && _le.entryObject() < _le.objectCount();
    core_free(data);
    if (ok) {
        _state = STARTING;
        memset(_found, 0, sizeof(_found));
    }
    return ok;
}

static void put(CoreArray *code, unsigned byte)
{
    uint8_t b = (uint8_t)byte;
    core_array_append(code, &b);
}

static void constant(CoreArray *code, uint64_t v)
{
    put(code, RDP_OP_CONST);
    for (unsigned i = 0; i < 8; i++) {
        put(code, (unsigned)(v >> (8 * i)) & 0xFF);
    }
}

bool IDEExtender::entryCondition(const RdpDescription *d, CoreArray *code) const
{
    enum { WORDS = 4 };
    uint8_t  bytes[WORDS * 8], mask[WORDS * 8];
    unsigned eip, eipBit, eipWidth, cs, csBit, csWidth;
    int      space = ideSpaceNamed(d, "protected");
    if (space < 0 || !ideRegisterSlot(d, "eip", &eip, &eipBit, &eipWidth) ||
        !ideRegisterSlot(d, "cs", &cs, &csBit, &csWidth)) {
        return false;
    }
    _le.image(_le.entryObject(), _le.entryOffset(), sizeof(bytes), bytes, mask);
    core_array_clear(code);
    for (unsigned w = 0; w < WORDS; w++) {   /* each 8 bytes at CS:EIP + 8w, masked, are these */
        uint64_t b = 0, m = 0;
        for (unsigned i = 8; i > 0; i--) {
            b = b << 8 | bytes[w * 8 + i - 1];
            m = m << 8 | mask[w * 8 + i - 1];
        }
        put(code, RDP_OP_REG), put(code, eip), put(code, eipBit), put(code, eipWidth);
        constant(code, w * 8u), put(code, RDP_OP_ADD), put(code, RDP_OP_ZEXT), put(code, 32);
        put(code, RDP_OP_REG), put(code, cs), put(code, csBit), put(code, csWidth);
        constant(code, 32), put(code, RDP_OP_SHL), put(code, RDP_OP_OR);
        put(code, RDP_OP_LOAD), put(code, (unsigned)space), put(code, 8), put(code, 0);
        constant(code, m), put(code, RDP_OP_AND), constant(code, b & m), put(code, RDP_OP_EQ);
        if (w > 0) {
            put(code, RDP_OP_LAND);
        }
    }
    return true;
}

/* Where selector `selector` starts in linear memory (its offset 0). */
static bool selectorBase(IDEDebugSession &s, unsigned protectedSpace, unsigned linear,
                         uint64_t selector, uint64_t *out)
{
    RdpAddress at, to;
    bool       ok = false;
    memset(&at, 0, sizeof(at));
    at.space = (uint8_t)protectedSpace;
    at.segment = (uint32_t)selector;
    if (rdp_client_translate(s.client(), &at, linear, &to, &ok, NULL) != CORE_STATUS_OK || !ok) {
        return false;
    }
    *out = to.offset;
    return true;
}

bool IDEExtender::relocate(IDEDebugSession &s, const IDEFrames &frames, UIString *why)
{
    int        space = ideSpaceNamed(s.description(), "linear");
    int        protectedSpace = ideSpaceNamed(s.description(), "protected");
    uint64_t   cs = 0, ds = 0;
    IDERelocation rows[MAX_OBJECTS * 2];
    unsigned   n = 0;
    RdpAddress entry;
    bool       ok = false;
    if (space < 0 || protectedSpace < 0 || !frames.registerValue("cs", &cs) ||
        !frames.registerValue("ds", &ds) ||
        rdp_client_translate(s.client(), &s.position(), (unsigned)space, &entry, &ok, NULL) !=
            CORE_STATUS_OK ||
        !ok) {
        why->set("The emulator has no linear memory or no selectors: no symbols");
        return false;
    }
    uint64_t csBase = 0, dsBase = 0;
    if (!selectorBase(s, (unsigned)protectedSpace, (unsigned)space, cs, &csBase) ||
        !selectorBase(s, (unsigned)protectedSpace, (unsigned)space, ds, &dsBase)) {
        why->set("The emulator cannot say where the program's selectors start: no symbols");
        return false;
    }
    memset(_found, 0, sizeof(_found));
    _bases[_le.entryObject()] = entry.offset - _le.entryOffset();   /* where it stands */
    _found[_le.entryObject()] = true;
    /* the others: where they are from it (loaded whole), or by the 32-bit offsets of them
     * that those found hold */
    for (int k = 0; _le.whole() && k < _le.objectCount(); k++) {
        _bases[k] = _bases[_le.entryObject()] + _le.object(k).base -
                    _le.object(_le.entryObject()).base;
        _found[k] = true;
    }
    for (int round = 0; round < _le.objectCount(); round++) {
        for (int i = 0; i < _le.referenceCount(); i++) {
            const IDELeReference &r = _le.reference(i);
            uint8_t               value[4];
            RdpRead               read;
            if (!_found[r.from] || _found[r.to]) {
                continue;
            }
            memset(&read.at, 0, sizeof(read.at));
            read.at.space = (uint8_t)space;
            read.at.offset = _bases[r.from] + r.at;
            read.size = 4;
            read.out = value;
            read.ok = false;
            if (rdp_client_read(s.client(), &read, 1, NULL) == CORE_STATUS_OK && read.ok) {
                uint32_t v = (uint32_t)value[0] | (uint32_t)value[1] << 8 |
                             (uint32_t)value[2] << 16 | (uint32_t)value[3] << 24;
                if (r.relative) {   /* from the end of its 4 bytes */
                    v += (uint32_t)(_bases[r.from] + r.at + 4u);
                }
                _bases[r.to] = (uint64_t)(uint32_t)(v - r.offset);
                _found[r.to] = true;
            }
        }
    }
    for (int k = 0; k < _le.objectCount(); k++) {
        const IDELeObject &o = _le.object(k);
        if (!_found[k]) {
            continue;
        }
        IDERelocation r;
        memset(&r, 0, sizeof(r));
        r.base.space = (uint8_t)protectedSpace;
        bool     code = (o.flags & 0x04) != 0;   /* executable: by CS, else by DS */
        uint64_t selectorAt = code ? csBase : dsBase;
        r.base.segment = (uint32_t)(code ? cs : ds);
        /* the DWARF's addresses: link addresses from the origin */
        r.segment = 0;
        r.low = o.base - _le.origin();
        r.high = r.low + o.size;
        r.delta = (int64_t)_bases[k] - (int64_t)selectorAt - (int64_t)r.low;
        rows[n++] = r;
        /* the map's: object:offset */
        r.segment = (uint32_t)k + 1;
        r.low = 0;
        r.high = o.size;
        r.delta = (int64_t)_bases[k] - (int64_t)selectorAt;
        rows[n++] = r;
    }
    s.relocateSymbols(rows, n);
    _state = DONE;
    return true;
}
