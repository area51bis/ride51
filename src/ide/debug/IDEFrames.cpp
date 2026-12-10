#include "ide/debug/IDEFrames.h"

#include "ide/debug/IDEDebugPanels.h"

#include <string.h>

IDEFrames::IDEFrames() : _session(NULL), _registerCount(0), _atReturn(false)
{
    core_array_init(&_frames, sizeof(IDEFrame));
    memset(_registers, 0, sizeof(_registers));
}

IDEFrames::~IDEFrames()
{
    core_array_fini(&_frames);
}

void IDEFrames::clear()
{
    core_array_clear(&_frames);
    _registerCount = 0;
    _atReturn = false;
}

const IDEFrame &IDEFrames::frame(int i) const
{
    return *CORE_ARRAY_AT(&_frames, IDEFrame, (size_t)i);
}

/* ---- Registers and memory --------------------------------------------------------------- */

bool IDEFrames::registerSlot(const char *name, unsigned *reg, unsigned *bit,
                             unsigned *width) const
{
    return _session != NULL &&
           ideRegisterSlot(_session->description(), name, reg, bit, width) &&
           *reg < _registerCount;
}

bool IDEFrames::registerValue(const char *name, uint64_t *out) const
{
    unsigned reg, bit, width;
    if (!registerSlot(name, &reg, &bit, &width)) {
        return false;
    }
    *out = ideRegisterBits(_registers, reg, bit, width);
    return true;
}

bool IDEFrames::registersValue(const char *names, uint64_t *out) const
{
    unsigned shift = 0;
    *out = 0;
    while (*names != '\0' && shift < 64) {   /* "c,b": the first the lowest bits */
        const char *comma = strchr(names, ',');
        size_t      length = comma ? (size_t)(comma - names) : strlen(names);
        char        name[16];
        unsigned    reg, bit, width;
        if (length == 0 || length >= sizeof(name)) {
            return false;
        }
        memcpy(name, names, length);
        name[length] = '\0';
        if (!registerSlot(name, &reg, &bit, &width)) {
            return false;
        }
        *out |= ideRegisterBits(_registers, reg, bit, width) << shift;
        shift += width;
        names += length + (comma ? 1 : 0);
    }
    return shift > 0;
}

/* The low bits of an offset in `space` (an offset wraps in its segment). */
static uint64_t offsetMask(const RdpDescription *d, unsigned space)
{
    return d != NULL && space < d->space_count ? ideWidthMask(d->spaces[space].offset_bits)
                                               : ~(uint64_t)0;
}

bool IDEFrames::read(const RdpAddress &at, unsigned size, uint64_t *out) const
{
    uint8_t bytes[8];
    RdpRead r;
    r.at = at;
    r.size = size;
    r.out = bytes;
    r.ok = false;
    if (size > sizeof(bytes) ||
        rdp_client_read(_session->client(), &r, 1, NULL) != CORE_STATUS_OK || !r.ok) {
        return false;
    }
    *out = 0;
    for (unsigned i = size; i > 0; i--) {
        *out = *out << 8 | bytes[i - 1];
    }
    return true;
}

/* Where the stack pointer points: the description's first stack pointer (SS:SP). */
bool IDEFrames::stackPointer(RdpAddress *out) const
{
    const RdpDescription *d = _session->description();
    int view = ideDefaultView(d, _registers, _registerCount);
    for (unsigned i = 0; d != NULL && i < d->pointer_count; i++) {
        const RdpPointer &p = d->pointers[i];
        if (p.kind == RDP_POINT_STACK && p.offset < _registerCount &&
            (p.views == RDP_ALWAYS || (p.views >> view & 1))) {
            out->space = p.space;
            out->segment = p.segment != RDP_NO_REGISTER && p.segment < _registerCount
                               ? (uint32_t)rdp_value_u64(&_registers[p.segment])
                               : 0;
            out->offset = (p.base + rdp_value_u64(&_registers[p.offset])) & offsetMask(d, p.space);
            return true;
        }
    }
    return false;
}

/* ---- Unwinding ---------------------------------------------------------------------------- */

void IDEFrames::locate(IDEFrame *f, bool caller) const
{
    const IDEVariables &v = _session->symbols().variables();
    f->lookup = _session->symbols().own(f->pc);   /* (banked code: in its bank) */
    if (caller && f->lookup.offset > 0) {
        f->lookup.offset--;   /* the call: a call that ends a block is in it */
    }
    f->scope = v.scopeAt(f->lookup);
    f->function = v.functionOf(f->scope);
}

/* The caller of `f` whose return address is at `slot` (offset, then the segment when far). */
bool IDEFrames::returnInto(const RdpAddress &slot, unsigned size, bool far, const IDEFrame &f,
                           IDEFrame *out) const
{
    uint64_t offset, segment = f.pc.segment;
    RdpAddress at = slot;
    if (!read(slot, size, &offset)) {
        return false;
    }
    if (far) {
        at.offset += size;
        if (!read(at, 2, &segment)) {
            return false;
        }
    }
    memset(out, 0, sizeof(*out));
    out->pc.space = f.pc.space;
    out->pc.segment = (uint32_t)segment;
    out->pc.offset = offset;
    locate(out, true);
    return out->function >= 0;
}

/* Code without unwinding rows: the first stack slot from SP that holds a return address into
 * the program's functions (near, then far), the frame register still the caller's. */
bool IDEFrames::scan(const IDEFrame &f, IDEFrame *out) const
{
    const RdpDescription *d = _session->description();
    RdpAddress            sp;
    uint8_t               bytes[SCAN_SLOTS * 4 + 4];
    if ((f.sp == 0 && &f != &frame(0)) || !stackPointer(&sp)) {
        return false;   /* a caller's stack pointer is not known */
    }
    sp.offset = f.sp;
    unsigned slot = d->spaces[sp.space].offset_bits > 16 ? 4 : 2;
    RdpRead  r;
    r.at = sp;
    r.size = (uint32_t)(SCAN_SLOTS * slot + 2);
    r.out = bytes;
    r.ok = false;
    if (rdp_client_read(_session->client(), &r, 1, NULL) != CORE_STATUS_OK || !r.ok) {
        return false;
    }
    for (unsigned k = 0; k < SCAN_SLOTS; k++) {
        uint64_t offset = 0;
        for (unsigned i = slot; i > 0; i--) {
            offset = offset << 8 | bytes[k * slot + i - 1];
        }
        for (int far = 0; far < 2; far++) {
            IDEFrame c;
            memset(&c, 0, sizeof(c));
            c.pc.space = f.pc.space;
            c.pc.segment = far ? (uint32_t)(bytes[k * slot + slot] |
                                            bytes[k * slot + slot + 1] << 8)
                               : f.pc.segment;
            c.pc.offset = offset;
            locate(&c, true);
            if (c.function >= 0) {
                c.base = f.base;
                c.hasBase = f.hasBase || f.function < 0;
                c.sp = (sp.offset + (k + 1) * slot + (far ? 2u : 0u)) &
                       offsetMask(d, sp.space);
                *out = c;
                return true;
            }
        }
    }
    return false;
}

bool IDEFrames::caller(const IDEFrame &f, IDEFrame *out) const
{
    /* at a return the frame is taken down: the return address at SP, the frame base the
     * caller's (one return of many: sccz80's after l_debug_pop_frame) */
    static const IDEUnwind AT_RETURN = { 0, 0, false, 0, -1 };
    const IDEVariables &v = _session->symbols().variables();
    const IDEUnwind    *row = f.function >= 0 ? v.unwindAt(f.function, f.pc) : NULL;
    if (_atReturn && &f == &frame(0)) {
        row = &AT_RETURN;
    }
    RdpAddress          sp;
    if (row == NULL) {
        return scan(f, out);
    }
    const IDEScope &fn = v.scope(f.function);
    uint64_t        segment = 0, from, callerBase = f.base;
    if (!stackPointer(&sp)) {
        return false;
    }
    if (fn.frameSegment != NULL) {
        registerValue(fn.frameSegment, &segment);
        sp.segment = (uint32_t)segment;
    }
    if (row->fromFrame) {
        if (!f.hasBase) {
            return false;
        }
        from = f.base;
    } else if (f.sp != 0) {   /* where the program stopped, or a caller's from its callee */
        from = f.sp;
    } else {
        return false;
    }
    RdpAddress at = sp;
    if (row->callerAt >= 0 || row->fromFrame) {
        at.offset = (from + (uint64_t)(int64_t)row->callerAt) & offsetMask(_session->description(),
                                                                           at.space);
        if (!read(at, fn.slot, &callerBase)) {
            return false;
        }
    }
    at.offset = (from + (uint64_t)(int64_t)row->returnAt) &
                offsetMask(_session->description(), at.space);
    if (!returnInto(at, fn.slot, fn.farReturn, f, out)) {
        return false;
    }
    out->base = callerBase;
    out->hasBase = true;
    /* the caller's stack pointer: past the return address (DWARF's CFA) */
    out->sp = (at.offset + fn.slot + (fn.farReturn ? 2u : 0u)) &
              offsetMask(_session->description(), at.space);
    return true;
}

void IDEFrames::update(IDEDebugSession &session)
{
    _session = &session;
    clear();
    if (session.state() != IDE_DEBUG_STOPPED || session.client() == NULL ||
        session.description() == NULL) {
        return;
    }
    if (rdp_client_registers(session.client(), _registers, MAX_REGISTERS, &_registerCount,
                             NULL) != CORE_STATUS_OK) {
        _registerCount = 0;
        return;
    }
    const IDEVariables &v = session.symbols().variables();
    IDEFrame            top;
    RdpAddress          sp;
    memset(&top, 0, sizeof(top));
    top.pc = session.position();
    locate(&top, false);
    top.sp = stackPointer(&sp) ? sp.offset : 0;
    if (top.function >= 0 && (v.scope(top.function).frameRegister != NULL ||
                              v.scope(top.function).frameInMemory)) {
        const IDEScope  &fn = v.scope(top.function);
        const IDEUnwind *row = v.unwindAt(top.function, top.pc);
        RdpAddress       at = fn.frameAt;
        at.space = top.pc.space;
        bool known = fn.frameInMemory ? read(at, fn.slot, &top.base)
                                      : registerValue(fn.frameRegister, &top.base);
        RdpInsn  insn;
        unsigned got = 0;
        _atReturn = rdp_client_disassemble(session.client(), &top.pc, &insn, 1, &got, NULL) ==
                        CORE_STATUS_OK && got == 1 && insn.flow == RDP_FLOW_RETURN;
        top.hasBase = known && !_atReturn && (row != NULL ? row->fromFrame : true);
    }
    core_array_append(&_frames, &top);
    while (count() < MAX_FRAMES) {
        IDEFrame next;
        if (!caller(frame(count() - 1), &next)) {
            break;
        }
        core_array_append(&_frames, &next);
    }
}

void IDEFrames::name(int i, UIString *out) const
{
    const IDEFrame &f = frame(i);
    if (f.function >= 0) {
        out->set(_session->symbols().variables().scope(f.function).name);
        return;
    }
    _session->symbols().describe(f.pc, out);
    if (out->empty()) {
        ideFormatAddress(_session->description(), f.pc, out);
    }
}

/* ---- Where variables are ------------------------------------------------------------------- */

void IDEFrames::place(const IDEVariable &v, int index, IDEValuePlace *out) const
{
    const IDEVariables &vars = _session->symbols().variables();
    const IDEFrame     &f = frame(index);
    memset(out, 0, sizeof(*out));
    out->kind = IDE_PLACE_NONE;
    if (v.gone) {
        out->note = "optimized out";
        return;
    }
    switch (v.where) {
    case IDE_IN_MEMORY:
        out->kind = IDE_PLACE_MEMORY;
        out->at = v.at;
        return;
    case IDE_IN_FRAME: {
        const IDEScope *fn = f.function >= 0 ? &vars.scope(f.function) : NULL;
        uint64_t        segment = 0;
        if (fn == NULL || !f.hasBase ||
            (index == 0 && f.pc.offset < fn->low.offset + fn->ready)) {
            out->note = "not set up yet";
            return;
        }
        if (fn->frameSegment != NULL) {
            registerValue(fn->frameSegment, &segment);
        }
        uint64_t base = f.base, mask = offsetMask(_session->description(), f.pc.space);
        out->at.space = f.pc.space;
        out->at.segment = (uint32_t)segment;
        if (v.baseIndirect) {   /* the frame base saved in the frame */
            out->at.offset = (f.base + (uint64_t)v.baseAt) & mask;
            if (!read(out->at, fn->slot, &base)) {
                out->note = "its frame cannot be read";
                return;
            }
        }
        out->kind = IDE_PLACE_MEMORY;
        out->at.offset = (base + (uint64_t)v.frameOffset) & mask;
        return;
    }
    case IDE_IN_REGISTER: {
        uint64_t value;
        if (index != 0) {
            out->note = "in a register (not known in this frame)";
        } else if (!IDEVariables::inRegister(v, f.pc)) {
            out->note = "not in a register here";
        } else if (!registersValue(v.reg, &value)) {
            out->note = "in a register the target does not have";
        } else {
            out->kind = IDE_PLACE_BYTES;
            out->size = vars.type(v.type).size < 8 ? vars.type(v.type).size : 8;
            for (unsigned i = 0; i < out->size; i++) {
                out->bytes[i] = (uint8_t)(value >> (8 * i));
            }
        }
        return;
    }
    }
}

bool IDEFrames::pointee(const IDEType &t, const uint8_t *bytes, RdpAddress *out) const
{
    uint64_t value = 0, segment;
    unsigned size = t.size < 8 ? t.size : 8;
    for (unsigned i = size; i > 0; i--) {
        value = value << 8 | bytes[i - 1];
    }
    if (value == 0 || t.kind != IDE_TYPE_POINTER) {
        return false;
    }
    *out = _session->position();   /* the CPU's space (and a flat program's segment) */
    if (t.far) {
        out->segment = (uint32_t)(value >> 16 & 0xFFFF);
        out->offset = value & 0xFFFF;
        return true;
    }
    if (t.segment != NULL && registerValue(t.segment, &segment)) {
        out->segment = (uint32_t)segment;
    }
    out->offset = value;
    return true;
}
