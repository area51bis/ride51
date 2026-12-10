#include "ide/debug/IDEBreakpoints.h"

#include "core/path.h"
#include "ide/debug/IDEDebugPanels.h"
#include "ide/debug/IDEExpression.h"

#include <stdio.h>
#include <string.h>

IDEBreakpoint::IDEBreakpoint()
    : id(0), kind(IDE_BREAK_LINE), line(0), number(0), length(0), access(RDP_ACCESS_WRITE),
      suspend(true), hitMode(RDP_HITS_ALWAYS), hitCount(0), hits(0), enabled(true), placed(false),
      size(0)
{
    memset(&at, 0, sizeof(at));
    core_array_init(&code, 1);
}

IDEBreakpoint::~IDEBreakpoint()
{
    core_array_fini(&code);
}

IDEBreakpoints::IDEBreakpoints() : _nextId(1)
{
    core_array_init(&_list, sizeof(IDEBreakpoint *));
}

IDEBreakpoints::~IDEBreakpoints()
{
    clear();
    core_array_fini(&_list);
}

const IDEBreakpoint &IDEBreakpoints::at(int i) const
{
    return **CORE_ARRAY_AT(&_list, IDEBreakpoint *, (size_t)i);
}

void IDEBreakpoints::clear()
{
    for (size_t i = 0; i < _list.count; i++) {
        delete *CORE_ARRAY_AT(&_list, IDEBreakpoint *, i);
    }
    core_array_clear(&_list);
}

IDEBreakpoint *IDEBreakpoints::make(IDEBreakpointKind kind)
{
    IDEBreakpoint *b = new IDEBreakpoint;
    b->id = _nextId++;
    b->kind = kind;
    core_array_append(&_list, &b);
    return b;
}

int IDEBreakpoints::add(IDEBreakpointKind kind)
{
    IDEBreakpoint *b = make(kind);
    b->access = kind == IDE_BREAK_PORT ? RDP_ACCESS_READ | RDP_ACCESS_WRITE : RDP_ACCESS_WRITE;
    b->length = kind == IDE_BREAK_DATA ? 0 : 1;
    return count() - 1;
}

void IDEBreakpoints::remove(int i)
{
    if (i >= 0 && i < count()) {
        delete &edit(i);
        core_array_remove(&_list, (size_t)i);
    }
}

int IDEBreakpoints::find(uint32_t id) const
{
    for (int i = 0; i < count(); i++) {
        if (at(i).id == id) {
            return i;
        }
    }
    return -1;
}

int IDEBreakpoints::findLine(const char *file, int line) const
{
    for (int i = 0; i < count(); i++) {
        if (at(i).kind == IDE_BREAK_LINE && at(i).line == line && at(i).file.equals(file)) {
            return i;
        }
    }
    return -1;
}

int IDEBreakpoints::findAddress(const RdpAddress &cpu, const IDESymbols &symbols) const
{
    for (int i = 0; i < count(); i++) {
        if ((at(i).kind == IDE_BREAK_LINE || at(i).kind == IDE_BREAK_ADDRESS) && at(i).placed &&
            symbols.isAt(at(i).at, cpu)) {
            return i;
        }
    }
    return -1;
}

void IDEBreakpoints::toggleLine(const char *file, int line)
{
    int i = findLine(file, line);
    if (i >= 0) {
        remove(i);
        return;
    }
    IDEBreakpoint *b = make(IDE_BREAK_LINE);
    b->file.set(file);
    b->line = line;
}

void IDEBreakpoints::toggleAddress(const RdpAddress &a, const char *symbol,
                                   const IDESymbols &symbols)
{
    int i = findAddress(a, symbols);
    if (i >= 0) {
        remove(i);
        return;
    }
    IDEBreakpoint *b = make(IDE_BREAK_ADDRESS);
    b->at = a;
    b->symbol.set(symbol);
    b->placed = true;
}

void IDEBreakpoints::setEnabled(int i, bool enabled)
{
    if (i >= 0 && i < count()) {
        edit(i).enabled = enabled;
    }
}

/* ---- Placing --------------------------------------------------------------------------- */

/* What the expression names, where the program stands: its address and bytes. */
void IDEBreakpoints::placeData(IDEBreakpoint *b, const IDEFrames &frames)
{
    IDEExpression e;
    IDEExprValue  v;
    UIString      why;
    if (frames.count() == 0) {
        b->problem.set("set when the program stops");
        return;
    }
    if (!e.parse(b->expression.cStr(), &frames.session()->symbols().variables(), &why) ||
        !e.evaluate(frames, 0, &v, &why)) {
        b->problem = why;
        return;
    }
    if (v.kind == IDEExprValue::OBJECT && v.inMemory) {
        b->at = v.at;
        b->size = frames.session()->symbols().variables().type(v.type).size;
    } else if (v.kind == IDEExprValue::POINTER) {
        b->at = v.address;
        b->size = v.type >= 0 ? frames.session()->symbols().variables().type(v.type).size : 1;
    } else {
        b->problem.set("not something in memory");
        return;
    }
    b->size = b->length > 0 ? b->length : (b->size > 0 ? b->size : 1);
    b->placed = true;
}

/* Its condition and its message (without Suspend) for the emulator, compiled where it is: its
 * memory read in the space of its address (a line's, an address's, a data breakpoint's), or
 * `space` (a port's, an interrupt's: the program's). */
void IDEBreakpoints::compile(IDEBreakpoint *b, const IDESymbols &symbols,
                             const RdpDescription *d, unsigned space)
{
    IDEExpression e;
    UIString      why;
    core_array_clear(&b->code);
    b->log.set(b->message.cStr());
    if (!b->placed) {
        return;
    }
    bool code = b->kind == IDE_BREAK_LINE || b->kind == IDE_BREAK_ADDRESS;
    int  scope = code ? symbols.variables().scopeAt(b->at) : -1;
    if (code || b->kind == IDE_BREAK_DATA) {
        space = b->at.space;
    }
    if (!b->suspend && !b->log.compile(symbols.variables(), d, scope, space, &why)) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "its message: %s", why.cStr());
        b->problem.set(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        b->placed = false;
        return;
    }
    if (b->condition.empty()) {
        return;
    }
    if (!e.parse(b->condition.cStr(), &symbols.variables(), &why) ||
        !e.compile(symbols.variables(), d, scope, space, &b->code, &why)) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "its condition: %s", why.cStr());
        b->problem.set(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        b->placed = false;
    }
}

void IDEBreakpoints::place(const IDESymbols &symbols, const IDESourceEdits &edits,
                           const IDEFrames &frames, const RdpDescription *d)
{
    unsigned programSpace = frames.session() != NULL ? frames.session()->position().space : 0;
    for (int i = 0; i < count(); i++) {
        IDEBreakpoint *b = &edit(i);
        int file, actual, built;
        b->problem.set("");
        switch (b->kind) {
        case IDE_BREAK_ADDRESS:
            /* by its symbol in a new program; as set in the one it was set in */
            if (!b->symbol.empty()) {
                b->placed = symbols.resolve(b->symbol.cStr(), &b->at);
            }
            break;
        case IDE_BREAK_LINE:
            file = symbols.fileOf(b->file.cStr());
            built = edits.built(b->file.cStr(), b->line - 1);
            b->placed = file >= 0 && symbols.addressOf(file, built + 1, &b->at, &actual);
            if (b->placed) {   /* on the first line with code from it */
                int now = edits.current(b->file.cStr(), actual - 1);
                if (now >= 0 && findLine(b->file.cStr(), now + 1) < 0) {
                    b->line = now + 1;
                }
            } else if (symbols.lineCount() > 0) {
                b->problem.set("no code there");
            }
            break;
        case IDE_BREAK_DATA:
            b->placed = false;
            placeData(b, frames);
            break;
        case IDE_BREAK_PORT:
        case IDE_BREAK_INTERRUPT:
            b->placed = d != NULL &&
                        (d->can & (b->kind == IDE_BREAK_PORT ? (uint32_t)RDP_CAN_BREAK_IO
                                                             : (uint32_t)RDP_CAN_BREAK_INTERRUPT));
            if (b->placed && b->kind == IDE_BREAK_PORT) {
                b->placed = ideSpaceNamed(d, "io") >= 0;
            }
            if (d != NULL && !b->placed) {
                b->problem.set("the emulator has none of them");
            }
            break;
        }
        if (b->kind == IDE_BREAK_DATA && b->placed && d != NULL &&
            !(d->can & RDP_CAN_BREAK_MEMORY)) {
            b->placed = false;
            b->problem.set("the emulator has none of them");
        }
        compile(b, symbols, d, programSpace);
    }
}

void IDEBreakpoints::collect(CoreArray *out, const RdpDescription *d) const
{
    int io = ideSpaceNamed(d, "io");
    for (int i = 0; i < count(); i++) {
        const IDEBreakpoint &b = at(i);
        if (!b.enabled || !b.placed) {
            continue;
        }
        RdpBreakpoint *r = (RdpBreakpoint *)core_array_push(out);
        r->id = b.id;
        r->b = rdp_break_exec(b.at);
        switch (b.kind) {
        case IDE_BREAK_DATA:
            r->b.kind = RDP_BREAK_MEMORY;
            r->b.length = b.size;
            r->b.access = (uint8_t)b.access;
            break;
        case IDE_BREAK_PORT:
            r->b.kind = RDP_BREAK_IO;
            r->b.at.space = (uint8_t)(io >= 0 ? io : 0);
            r->b.at.segment = 0;
            r->b.at.offset = b.number;
            r->b.length = b.length ? b.length : 1;
            r->b.access = (uint8_t)b.access;
            break;
        case IDE_BREAK_INTERRUPT:
            r->b.kind = RDP_BREAK_INTERRUPT;
            r->b.at.space = 0;
            r->b.at.segment = 0;
            r->b.at.offset = b.number;
            r->b.length = b.length ? b.length : 1;
            break;
        default:
            break;
        }
        r->b.hit_mode = (uint8_t)b.hitMode;
        r->b.hit_count = b.hitCount;
        r->b.condition = b.code.count > 0 ? CORE_ARRAY_DATA(&b.code, const uint8_t) : NULL;
        r->b.condition_size = (uint32_t)b.code.count;
        r->b.trace = !b.suspend && b.log.traceSize() > 0 ? b.log.trace() : NULL;
        r->b.trace_size = r->b.trace != NULL ? (uint32_t)b.log.traceSize() : 0;
    }
}

void IDEBreakpoints::textChanged(const char *file, const UITextChange &change)
{
    for (int i = 0; i < count(); i++) {
        IDEBreakpoint *b = &edit(i);
        if (b->kind != IDE_BREAK_LINE || !b->file.equals(file)) {
            continue;
        }
        int line = IDESourceEdits::moved(change, b->line - 1);
        b->line = (line >= 0 ? line : change.start.line) + 1;
    }
    /* two that met on one line are one */
    for (int i = count() - 1; i > 0; i--) {
        for (int j = 0; j < i; j++) {
            if (at(i).kind == IDE_BREAK_LINE && at(j).kind == IDE_BREAK_LINE &&
                at(i).line == at(j).line && at(i).file.equals(at(j).file.cStr())) {
                remove(i);
                break;
            }
        }
    }
}

void IDEBreakpoints::where(const IDEBreakpoint &b, const RdpDescription *d, UIString *out)
{
    char text[300];
    switch (b.kind) {
    case IDE_BREAK_LINE: {
        CoreStr file = core_path_filename(core_str_from_cstr(b.file.cStr()));
        snprintf(text, sizeof(text), "%.*s:%d", (int)file.len, file.ptr, b.line);
        break;
    }
    case IDE_BREAK_ADDRESS:
        if (!b.symbol.empty()) {
            snprintf(text, sizeof(text), "%s", b.symbol.cStr());
        } else {
            UIString address;
            ideFormatAddress(d, b.at, &address);
            snprintf(text, sizeof(text), "%s", address.cStr());
        }
        break;
    case IDE_BREAK_DATA:
        snprintf(text, sizeof(text), "%s", b.expression.cStr());
        break;
    case IDE_BREAK_PORT:
        snprintf(text, sizeof(text), b.length > 1 ? "ports %Xh-%Xh" : "port %Xh", b.number,
                 b.number + b.length - 1);
        break;
    case IDE_BREAK_INTERRUPT:
        snprintf(text, sizeof(text), b.length > 1 ? "INT %02Xh-%02Xh" : "INT %02Xh", b.number,
                 b.number + b.length - 1);
        break;
    }
    out->set(text);
}

/* ---- JSON ------------------------------------------------------------------------------- */

static const char *const ACCESS_NAMES[] = { "", "read", "write", "both" };
static const char *const HIT_NAMES[] = { "always", "equal", "atLeast", "multiple" };

static void writeText(CoreJsonWriter *w, const char *key, const char *text)
{
    core_json_write_key(w, core_str_from_cstr(key));
    core_json_write_string(w, core_str_from_cstr(text));
}

static void writeNumber(CoreJsonWriter *w, const char *key, int64_t n)
{
    core_json_write_key(w, core_str_from_cstr(key));
    core_json_write_integer(w, n);
}

void IDEBreakpoints::write(CoreJsonWriter *w, const char *base) const
{
    core_json_write_begin_array(w);
    for (int i = 0; i < count(); i++) {
        const IDEBreakpoint &b = at(i);
        if (b.kind == IDE_BREAK_ADDRESS && b.symbol.empty()) {
            continue;   /* an address without a symbol is the session's only */
        }
        core_json_write_begin_object(w);
        switch (b.kind) {
        case IDE_BREAK_LINE: {   /* inside the project: relative to it */
            CoreStr file = core_path_inside(core_str_make(b.file.cStr(), b.file.length()),
                                            core_str_from_cstr(base));
            core_json_write_key(w, CORE_STR_LIT("file"));
            core_json_write_string(w, file);
            writeNumber(w, "line", b.line);
            break;
        }
        case IDE_BREAK_ADDRESS:   writeText(w, "symbol", b.symbol.cStr()); break;
        case IDE_BREAK_DATA:      writeText(w, "data", b.expression.cStr()); break;
        case IDE_BREAK_PORT:      writeNumber(w, "port", b.number); break;
        case IDE_BREAK_INTERRUPT: writeNumber(w, "interrupt", b.number); break;
        }
        if ((b.kind == IDE_BREAK_DATA && b.length > 0) ||
            ((b.kind == IDE_BREAK_PORT || b.kind == IDE_BREAK_INTERRUPT) && b.length > 1)) {
            writeNumber(w, "length", b.length);
        }
        if (b.kind == IDE_BREAK_DATA || b.kind == IDE_BREAK_PORT) {
            writeText(w, "access", ACCESS_NAMES[b.access & 3]);
        }
        if (!b.condition.empty()) {
            writeText(w, "condition", b.condition.cStr());
        }
        if (!b.message.empty()) {
            writeText(w, "message", b.message.cStr());
        }
        if (!b.suspend) {
            core_json_write_key(w, CORE_STR_LIT("suspend"));
            core_json_write_bool(w, false);
        }
        if (b.hitMode != RDP_HITS_ALWAYS) {
            writeText(w, "hitMode", HIT_NAMES[b.hitMode]);
            writeNumber(w, "hitCount", b.hitCount);
        }
        if (!b.enabled) {
            core_json_write_key(w, CORE_STR_LIT("enabled"));
            core_json_write_bool(w, false);
        }
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
}

static const CoreJsonValue *member(const CoreJsonValue *o, const char *key, CoreJsonType type)
{
    const CoreJsonValue *v = core_json_object_get(o, key);
    return v != NULL && v->type == type ? v : NULL;
}

/* The index of `v` (a string) in `names`, or `otherwise`. */
static unsigned named(const CoreJsonValue *v, const char *const *names, unsigned count,
                      unsigned otherwise)
{
    for (unsigned i = 0; v != NULL && i < count; i++) {
        if (strlen(names[i]) == v->as.string.len &&
            strncmp(names[i], v->as.string.ptr, v->as.string.len) == 0) {
            return i;
        }
    }
    return otherwise;
}

void IDEBreakpoints::read(const CoreJsonValue *list, const char *base)
{
    clear();
    for (size_t i = 0; list != NULL && list->type == CORE_JSON_ARRAY && i < list->as.array.count;
         i++) {
        const CoreJsonValue *o = list->as.array.items[i];
        if (o->type != CORE_JSON_OBJECT) {
            continue;
        }
        const CoreJsonValue *file = member(o, "file", CORE_JSON_STRING);
        const CoreJsonValue *line = member(o, "line", CORE_JSON_NUMBER);
        const CoreJsonValue *symbol = member(o, "symbol", CORE_JSON_STRING);
        const CoreJsonValue *data = member(o, "data", CORE_JSON_STRING);
        const CoreJsonValue *port = member(o, "port", CORE_JSON_NUMBER);
        const CoreJsonValue *vector = member(o, "interrupt", CORE_JSON_NUMBER);
        const CoreJsonValue *length = member(o, "length", CORE_JSON_NUMBER);
        const CoreJsonValue *enabled = member(o, "enabled", CORE_JSON_BOOL);
        const CoreJsonValue *condition = member(o, "condition", CORE_JSON_STRING);
        const CoreJsonValue *message = member(o, "message", CORE_JSON_STRING);
        const CoreJsonValue *suspend = member(o, "suspend", CORE_JSON_BOOL);
        const CoreJsonValue *hitCount = member(o, "hitCount", CORE_JSON_NUMBER);
        IDEBreakpoint       *b = NULL;
        if (file != NULL && line != NULL && line->as.number.integer > 0) {
            CoreStrBuf path;
            core_strbuf_init(&path);
            core_path_resolve(&path, core_str_from_cstr(base),
                              core_str_make(file->as.string.ptr, file->as.string.len));
            b = make(IDE_BREAK_LINE);
            b->file.set(core_strbuf_cstr(&path));
            b->line = (int)line->as.number.integer;
            core_strbuf_fini(&path);
        } else if (symbol != NULL) {
            b = make(IDE_BREAK_ADDRESS);
            b->symbol.set(symbol->as.string.ptr, symbol->as.string.len);
        } else if (data != NULL) {
            b = &edit(add(IDE_BREAK_DATA));
            b->expression.set(data->as.string.ptr, data->as.string.len);
        } else if (port != NULL || vector != NULL) {
            b = &edit(add(port != NULL ? IDE_BREAK_PORT : IDE_BREAK_INTERRUPT));
            b->number = (unsigned)(port != NULL ? port : vector)->as.number.integer;
        }
        if (b == NULL) {
            continue;
        }
        if (length != NULL && length->as.number.integer >= 0) {
            b->length = (unsigned)length->as.number.integer;
        }
        b->access = named(member(o, "access", CORE_JSON_STRING), ACCESS_NAMES, 4, b->access);
        b->hitMode = (RdpHitMode)named(member(o, "hitMode", CORE_JSON_STRING), HIT_NAMES, 4,
                                       RDP_HITS_ALWAYS);
        b->hitCount = hitCount != NULL ? (uint32_t)hitCount->as.number.integer : 0;
        if (condition != NULL) {
            b->condition.set(condition->as.string.ptr, condition->as.string.len);
        }
        if (message != NULL) {
            b->message.set(message->as.string.ptr, message->as.string.len);
        }
        b->suspend = suspend == NULL || suspend->as.boolean;
        if (enabled != NULL) {
            b->enabled = enabled->as.boolean;
        }
    }
}
