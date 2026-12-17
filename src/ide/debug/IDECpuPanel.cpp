#include "ide/debug/IDECpuPanel.h"

#include "core/path.h"
#include "ide/debug/IDEVariables.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* The roles of the panel's text: the theme's syntax colors. */
static const UIRole NAME = UI_ROLE_SYNTAX_REGISTER;
static const UIRole NUMBER = UI_ROLE_SYNTAX_NUMBER;
static const UIRole DIM = UI_ROLE_SYNTAX_COMMENT;
static const UIRole BRIGHT = UI_ROLE_SYNTAX_KEYWORD;
static const UIRole SYMBOL = UI_ROLE_SYNTAX_FUNCTION;
static const UIRole CHARS = UI_ROLE_SYNTAX_STRING;
static const UIRole CHANGED = UI_ROLE_DEBUG_CHANGED;

/* The groups, in the order they are shown, by the kinds of register they
 * hold (bit n: kind n). */
static const unsigned GROUPS[] = {
    1u << RDP_REG_GENERAL | 1u << RDP_REG_STACK | 1u << RDP_REG_POINTER,
    1u << RDP_REG_SEGMENT,
    1u << RDP_REG_FLAGS | 1u << RDP_REG_CONTROL,
};

enum { FLAGS_PER_ROW = 4, WAS_PER_ROW = 3 };

/* How far past a symbol an address still shows it: a routine's code, a
 * variable's bytes (beyond that, a symbol says nothing true). */
static const uint64_t NEAR_CODE = 0x1000, NEAR_DATA = 0x100;

/* `v` in hex, as many digits as `width` bits need. */
static void hex(uint64_t v, unsigned width, char *out, size_t size)
{
    RdpValue value = rdp_value_of(v);
    char text[40];
    ideFormatHex(value, width > 64 ? 64 : width, text);
    snprintf(out, size, "%s", text);
}

/* ---- A row being made: its text and its colored, clickable pieces ---------- */

class IDECpuPanel::Row {
public:
    struct Piece {
        int    from, to;
        UIRole role;
        int    kind;    /* ItemKind, or -1 */
        int    index;
    };

    Row()
    {
        core_strbuf_init(&text);
        core_array_init(&pieces, sizeof(Piece));
    }
    ~Row()
    {
        core_strbuf_fini(&text);
        core_array_fini(&pieces);
    }
    void put(const char *s, UIRole role, int kind = -1, int index = 0)
    {
        Piece *p = (Piece *)core_array_push(&pieces);
        p->from = (int)text.len;
        core_strbuf_append_cstr(&text, s);
        p->to = (int)text.len;
        p->role = role;
        p->kind = kind;
        p->index = index;
    }
    void column(int c)
    {
        while ((int)text.len < c) {
            core_strbuf_append_char(&text, ' ');
        }
    }

    CoreStrBuf text;
    CoreArray  pieces;   /* Piece */
};

/* A row shown after the current ones (the panel deletes it). */
void IDECpuPanel::emitLater(Row *row)
{
    core_array_append(&_later, &row);
}

void IDECpuPanel::emit(Row &row)
{
    size_t i;
    _view->add(core_strbuf_cstr(&row.text));
    for (i = 0; i < row.pieces.count; i++) {
        const Row::Piece *p = CORE_ARRAY_AT(&row.pieces, Row::Piece, i);
        _view->color(p->from, p->to, p->role);
        if (p->kind >= 0) {
            Item *it = (Item *)core_array_push(&_items);
            it->line = _view->count() - 1;
            it->from = p->from;
            it->to = p->to;
            it->kind = (ItemKind)p->kind;
            it->index = p->index;
        }
    }
}

/* ---- The panel ---------------------------------------------------------------- */

IDECpuPanel::IDECpuPanel()
    : UIDockPanel("cpu", "&CPU", UI_DOCK_RIGHT), _view(new IDEDebugView()), _listener(NULL),
      _formats(NULL), _menus(NULL), _session(NULL), _count(0), _beforeCount(0), _stopSeen(0),
      _chosenView(-1), _shownView(0), _editKind(ITEM_FIELD),
      _editIndex(0)
{
    core_array_init(&_shown, sizeof(Shown));
    core_array_init(&_items, sizeof(Item));
    core_array_init(&_later, sizeof(Row *));
    setContent(_view);
    _view->setItems(true);
    _view->setMenu(this);
    _view->begin();
    _view->add("Not debugging.");
    _view->end();
}

IDECpuPanel::~IDECpuPanel()
{
    core_array_fini(&_shown);
    core_array_fini(&_items);
    core_array_fini(&_later);
}

void IDECpuPanel::update(IDEDebugSession &session)
{
    RdpValue values[MAX_REGISTERS];
    unsigned n = 0;
    _session = &session;
    if (session.state() != IDE_DEBUG_STOPPED || session.description() == NULL ||
        rdp_client_registers(session.client(), values, MAX_REGISTERS, &n, NULL) !=
            CORE_STATUS_OK) {
        core_array_clear(&_items);
        _view->begin();
        _view->add(ideDebugStateText(session));
        _view->end();
        if (session.state() == IDE_DEBUG_IDLE || session.state() == IDE_DEBUG_ENDED) {
            _count = _beforeCount = 0;   /* the next program compares with nothing */
        }
        return;
    }
    if (session.stops() != _stopSeen) {   /* a new stop: compare with the one before */
        memcpy(_before, _now, sizeof(_now));
        _beforeCount = _count;
        _stopSeen = session.stops();
    }
    memcpy(_now, values, n * sizeof(RdpValue));
    _count = n;
    render();
}

int IDECpuPanel::defaultView(const RdpDescription *d) const
{
    return (int)rdp_default_view(d, _now, _count, _session->cpu());
}

/* The next view; one of another CPU chooses that CPU (the session then tells its change). */
void IDECpuPanel::nextView()
{
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    unsigned cpu;
    if (d != NULL && d->view_count > 1) {
        _chosenView = (_shownView + 1) % (int)d->view_count;
        cpu = d->views[_chosenView].cpu;
        if (cpu == _session->cpu() || !_session->selectCpu(cpu)) {
            render();
        }
    }
}

/* What the view shows: its fields, or every register when the target
 * names no fields. */
void IDECpuPanel::collect(const RdpDescription *d)
{
    unsigned i;
    core_array_clear(&_shown);
    if (d->field_count == 0 || d->view_count == 0) {
        for (i = 0; i < d->register_count && i < _count; i++) {
            Shown *s = (Shown *)core_array_push(&_shown);
            s->name = d->registers[i].name;
            s->reg = i;
            s->bit = 0;
            s->width = d->registers[i].bits > 64 ? 64 : d->registers[i].bits;
        }
        return;
    }
    for (i = 0; i < d->field_count; i++) {
        const RdpField &f = d->fields[i];
        if ((f.views >> _shownView & 1) && f.reg < _count) {
            Shown *s = (Shown *)core_array_push(&_shown);
            s->name = f.name;
            s->reg = f.reg;
            s->bit = f.bit;
            s->width = f.width;
        }
    }
}

/* A part: inside a wider one of the same register (AH inside AX). */
bool IDECpuPanel::isPart(unsigned index) const
{
    const Shown *a = CORE_ARRAY_AT(&_shown, Shown, index);
    size_t i;
    for (i = 0; i < _shown.count; i++) {
        const Shown *b = CORE_ARRAY_AT(&_shown, Shown, i);
        if (i != index && b->reg == a->reg && b->width > a->width && b->bit <= a->bit &&
            a->bit + a->width <= b->bit + b->width) {
            return true;
        }
    }
    return false;
}

uint64_t IDECpuPanel::value(const RdpValue *values, unsigned reg, unsigned bit,
                            unsigned width) const
{
    return rdp_register_bits(values, reg, bit, width);
}

bool IDECpuPanel::changedBytes(unsigned reg) const
{
    return _beforeCount == _count && reg < _count &&
           memcmp(_before[reg].bytes, _now[reg].bytes, sizeof(_now[reg].bytes)) != 0;
}

bool IDECpuPanel::changed(unsigned reg, unsigned bit, unsigned width) const
{
    return _beforeCount == _count && reg < _count &&
           value(_before, reg, bit, width) != value(_now, reg, bit, width);
}

void IDECpuPanel::render()
{
    const RdpDescription *d = _session->description();
    Row header;
    char text[96];
    core_array_clear(&_items);
    _shownView = _chosenView >= 0 && (unsigned)_chosenView < d->view_count &&
                         d->views[_chosenView].cpu == _session->cpu()
                     ? _chosenView
                     : defaultView(d);
    collect(d);
    _view->begin();
    if (rdp_cpu_count(d) > 1) {   /* the views name the CPUs */
        header.put(d->views[_shownView].name, BRIGHT, ITEM_VIEW, _shownView);
    } else {
        header.put(d->cpu, BRIGHT);
    }
    if (d->view_count > 0 && rdp_cpu_count(d) == 1) {
        header.put(", ", DIM);
        snprintf(text, sizeof(text), "%s", d->views[_shownView].name);
        header.put(text, SYMBOL, ITEM_VIEW, _shownView);
    }
    emit(header);
    registers(d);
    flags(d);
    floats(d);
    pointers(d);
    _view->end();
}

/* Whether shown field `index` has parts (AX has AH and AL). */
static bool hasParts(const CoreArray *shown, unsigned index)
{
    const IDECpuPanelShown *s = CORE_ARRAY_AT(shown, IDECpuPanelShown, index);
    size_t i;
    for (i = 0; i < shown->count; i++) {
        const IDECpuPanelShown *p = CORE_ARRAY_AT(shown, IDECpuPanelShown, i);
        if (i != index && p->reg == s->reg && p->width < s->width && p->bit >= s->bit &&
            p->bit + p->width <= s->bit + s->width) {
            return true;
        }
    }
    return false;
}

/* The registers by groups, without blank lines: one with parts has its
 * row (AX 0860  AH 08  AL 60), the others go two a row; names are as wide
 * as their group's widest. Then what changed, with the values it had. */
void IDECpuPanel::registers(const RdpDescription *d)
{
    size_t g, i;
    char text[64];
    Row *was = NULL;
    int changes = 0;
    for (g = 0; g < CORE_ARRAY_COUNT(GROUPS); g++) {
        int nameWidth = 0, inRow = 0;
        Row *row = NULL;
        for (i = 0; i < _shown.count; i++) {
            const Shown *s = CORE_ARRAY_AT(&_shown, Shown, i);
            int n = (int)strlen(s->name);
            if ((GROUPS[g] >> d->registers[s->reg].kind & 1) && !isPart((unsigned)i) &&
                n > nameWidth) {
                nameWidth = n;
            }
        }
        for (i = 0; i < _shown.count; i++) {
            const Shown *s = CORE_ARRAY_AT(&_shown, Shown, i);
            bool parts;
            size_t p;
            if (!(GROUPS[g] >> d->registers[s->reg].kind & 1) || isPart((unsigned)i)) {
                continue;
            }
            parts = hasParts(&_shown, (unsigned)i);
            if (row != NULL && parts) {   /* a row of its own */
                emit(*row);
                delete row;
                row = NULL;
                inRow = 0;
            }
            if (row == NULL) {
                row = new Row();
            } else {
                row->put("  ", DIM);
            }
            row->put(s->name, NAME, ITEM_FIELD, (int)i);
            row->column((int)row->text.len + nameWidth - (int)strlen(s->name) + 1);
            fieldText(*s, _now, text, sizeof(text));
            row->put(text, changed(s->reg, s->bit, s->width) ? CHANGED : NUMBER, ITEM_FIELD,
                     (int)i);
            if (changed(s->reg, s->bit, s->width)) {   /* gathered below the registers */
                if (was == NULL) {
                    was = new Row();
                    was->put("was:", DIM);
                    emitLater(was);
                    was = new Row();
                } else if (changes % WAS_PER_ROW == 0) {
                    emitLater(was);
                    was = new Row();
                } else {
                    was->put("  ", DIM);
                }
                was->put(s->name, NAME, ITEM_FIELD, (int)i);
                fieldText(*s, _before, text, sizeof(text));
                was->put(" ", DIM);
                was->put(text, DIM, ITEM_FIELD, (int)i);
                changes++;
            }
            for (p = 0; parts && p < _shown.count; p++) {
                const Shown *part = CORE_ARRAY_AT(&_shown, Shown, p);
                if (part->reg == s->reg && part->width < s->width && part->bit >= s->bit &&
                    part->bit + part->width <= s->bit + s->width) {
                    row->put("  ", DIM);
                    row->put(part->name, NAME, ITEM_FIELD, (int)p);
                    row->put(" ", DIM);
                    fieldText(*part, _now, text, sizeof(text));
                    row->put(text, changed(part->reg, part->bit, part->width) ? CHANGED : NUMBER,
                             ITEM_FIELD, (int)p);
                }
            }
            if (parts || ++inRow == 2) {
                emit(*row);
                delete row;
                row = NULL;
                inRow = 0;
            }
        }
        if (row != NULL) {
            emit(*row);
            delete row;
        }
    }
    if (was != NULL) {
        emitLater(was);
    }
    for (i = 0; i < _later.count; i++) {
        Row *r = *CORE_ARRAY_AT(&_later, Row *, i);
        emit(*r);
        delete r;
    }
    core_array_clear(&_later);
}

/* The flags, a few a row: set ones as numbers, clear ones dim, changed
 * ones in the changed color. */
void IDECpuPanel::flags(const RdpDescription *d)
{
    unsigned i, inRow = 0;
    Row *row = NULL;
    char text[32];
    for (i = 0; i < d->flag_count; i++) {
        const RdpFlag &f = d->flags[i];
        uint64_t v;
        bool moved;
        if (f.reg >= _count || !rdp_in_view(f.views, (unsigned)_shownView)) {
            continue;
        }
        v = value(_now, f.reg, f.bit, f.width);
        moved = changed(f.reg, f.bit, f.width);
        if (row == NULL) {
            row = new Row();
        } else {
            row->put("  ", DIM);
        }
        snprintf(text, sizeof(text), "%s %lu", f.name, (unsigned long)v);
        row->put(text, moved ? CHANGED : v != 0 ? NUMBER : DIM, ITEM_FLAG, (int)i);
        if (++inRow == FLAGS_PER_ROW) {
            emit(*row);
            delete row;
            row = NULL;
            inRow = 0;
        }
    }
    if (row != NULL) {
        emit(*row);
        delete row;
    }
}

/* Whether shown floating-point register `index` (ST(i): its i among them) is empty: by the
 * 387's tag word (2 bits a physical register, 3 empty) and the top of its stack (FSW bits
 * 11-13); never when the target has no such registers. */
bool IDECpuPanel::empty(const RdpDescription *d, unsigned index) const
{
    unsigned tagReg, statusReg, bit, width;
    if (!ideRegisterSlot(d, "ftw", &tagReg, &bit, &width) ||
        !ideRegisterSlot(d, "fsw", &statusReg, &bit, &width) || tagReg >= _count ||
        statusReg >= _count) {
        return false;
    }
    unsigned top = (unsigned)(rdp_value_u64(&_now[statusReg]) >> 11) & 7u;
    unsigned physical = (top + index) & 7u;
    return (rdp_value_u64(&_now[tagReg]) >> (2 * physical) & 3u) == 3u;
}

/* The floating-point registers of the view, one a row: "ST0  1.5". */
void IDECpuPanel::floats(const RdpDescription *d)
{
    unsigned n = 0;
    int      nameWidth = 0;
    size_t   i;
    for (i = 0; i < _shown.count; i++) {
        const Shown *s = CORE_ARRAY_AT(&_shown, Shown, i);
        if (d->registers[s->reg].kind == RDP_REG_FLOAT && (int)strlen(s->name) > nameWidth) {
            nameWidth = (int)strlen(s->name);
        }
    }
    for (i = 0; i < _shown.count; i++) {
        const Shown *s = CORE_ARRAY_AT(&_shown, Shown, i);
        Row          row;
        CoreStrBuf   text;
        if (d->registers[s->reg].kind != RDP_REG_FLOAT) {
            continue;
        }
        core_strbuf_init(&text);
        if (empty(d, n++)) {
            core_strbuf_append_cstr(&text, "empty");
        } else {
            ideFormatFloat(_now[s->reg].bytes, (d->registers[s->reg].bits + 7u) / 8u, &text);
        }
        row.put(s->name, NAME, ITEM_FLOAT, (int)i);
        row.column(nameWidth + 1);
        row.put(text.data, changedBytes(s->reg) ? CHANGED : NUMBER, ITEM_FLOAT, (int)i);
        core_strbuf_fini(&text);
        emit(row);
    }
}

bool IDECpuPanel::pointerAddress(const RdpDescription *d, unsigned index, RdpAddress *out) const
{
    return rdp_pointer_address(d, index, _now, _count, out);
}

void IDECpuPanel::pointers(const RdpDescription *d)
{
    unsigned i;
    for (i = 0; i < d->pointer_count; i++) {
        if (i == 0) {
            _view->add("");
        }
        if (rdp_in_view(d->pointers[i].views, (unsigned)_shownView)) {
            pointer(d, i);
        }
    }
}

/* A pointer: where it points, then what is there. */
void IDECpuPanel::pointer(const RdpDescription *d, unsigned index)
{
    const RdpPointer &p = d->pointers[index];
    const IDESymbols &symbols = _session->symbols();
    RdpAddress at;
    UIString address, symbol;
    Row head;
    uint8_t bytes[16];
    RdpRead read;
    char text[64];
    unsigned i, word;
    if (!pointerAddress(d, index, &at)) {
        return;
    }
    pointerText(d, index, at, &address);
    symbols.describe(at, &symbol, p.kind == RDP_POINT_CODE ? NEAR_CODE : NEAR_DATA);
    head.put(p.name, NAME, ITEM_POINTER, (int)index);
    head.put(" ", DIM);
    head.put(address.cStr(), NUMBER, ITEM_POINTER, (int)index);
    if (symbol.length() > 0) {
        head.put("  ", DIM);
        head.put(symbol.cStr(), SYMBOL, ITEM_POINTER, (int)index);
    }
    emit(head);
    if (p.kind == RDP_POINT_CODE) {
        const IDESourceLine *line = symbols.lineAt(at);
        RdpInsn insn;
        unsigned got = 0;
        Row row;
        row.put("  ", DIM);
        if (line != NULL) {
            CoreStr name = core_path_filename(core_str_from_cstr(symbols.file(line->file).cStr()));
            snprintf(text, sizeof(text), "%.*s:%d  ", (int)name.len, name.ptr, line->line);
            row.put(text, DIM);
        }
        if (rdp_client_disassemble(_session->client(), &at, &insn, 1, &got, NULL) ==
                CORE_STATUS_OK && got == 1) {
            row.put(insn.text, UI_ROLE_EDITOR_FG);
        }
        emit(row);
        return;
    }
    word = p.space < d->space_count ? (d->spaces[p.space].offset_bits + 7u) / 8u : 2u;
    word = word == 0 || word > 8 ? 2 : word;
    read.at = at;
    read.size = p.kind == RDP_POINT_STACK ? (unsigned)STACK_WORDS * word : (unsigned)DATA_BYTES;
    read.out = bytes;
    read.ok = false;
    if (rdp_client_read(_session->client(), &read, 1, NULL) != CORE_STATUS_OK || !read.ok) {
        Row row;
        row.put("  (cannot be read)", DIM);
        emit(row);
        return;
    }
    if (p.kind == RDP_POINT_STACK) {
        /* a word a row; a return address shows its routine */
        RdpAddress code = at;
        bool haveCode = false;
        for (i = 0; i < d->pointer_count && !haveCode; i++) {
            haveCode = d->pointers[i].kind == RDP_POINT_CODE &&
                       rdp_in_view(d->pointers[i].views, (unsigned)_shownView) &&
                       pointerAddress(d, i, &code);
        }
        for (i = 0; i < STACK_WORDS; i++) {
            RdpAddress slot = at, target = code;
            uint64_t v = 0;
            unsigned b;
            Row row;
            for (b = 0; b < word; b++) {
                v |= (uint64_t)bytes[i * word + b] << (8 * b);
            }
            slot.offset = (at.offset + i * word) & ideWidthMask(word * 8);
            hex(slot.offset, word * 8, text, sizeof(text));
            row.put("  ", DIM);
            row.put(text, DIM);
            row.put(" ", DIM);
            hex(v, word * 8, text, sizeof(text));
            row.put(text, NUMBER);
            target.offset = v;
            symbol.set("");
            if (haveCode) {
                symbols.describe(target, &symbol, NEAR_CODE);
            }
            if (symbol.length() > 0) {
                row.put("  ", DIM);
                row.put(symbol.cStr(), SYMBOL);
            }
            emit(row);
        }
        return;
    }
    {
        /* data: the bytes and their characters */
        Row row;
        char chars[DATA_BYTES + 1];
        row.put(" ", DIM);
        for (i = 0; i < DATA_BYTES; i++) {
            snprintf(text, sizeof(text), " %02X", bytes[i]);
            row.put(text, NUMBER);
            chars[i] = bytes[i] >= 0x20 && bytes[i] < 0x7F ? (char)bytes[i] : '.';
        }
        chars[DATA_BYTES] = '\0';
        row.put("  ", DIM);
        row.put(chars, CHARS);
        emit(row);
    }
}

/* ---- Acting on what is under the cursor ---------------------------------------- */

const IDECpuPanel::Item *IDECpuPanel::itemAtCursor() const
{
    int line = _view->cursor().line, column = _view->editor().column(_view->cursor());
    const Item *first = NULL;
    size_t i;
    for (i = 0; i < _items.count; i++) {
        const Item *it = CORE_ARRAY_AT(&_items, Item, i);
        if (it->line != line) {
            continue;
        }
        if (column >= it->from && column < it->to) {
            return it;
        }
        first = first != NULL ? first : it;
    }
    return first;   /* the row's first, when the cursor is between */
}

bool IDECpuPanel::editAtCursor()
{
    const Item           *it = itemAtCursor();
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    UIString              text;
    int                   column = -1, pieces = 0;
    if (it == NULL || d == NULL || _session->state() != IDE_DEBUG_STOPPED) {
        return false;
    }
    for (size_t i = 0; i < _items.count && pieces < 2; i++) {   /* its value: after its name */
        const Item *other = CORE_ARRAY_AT(&_items, Item, i);
        if (other->line == it->line && other->kind == it->kind && other->index == it->index) {
            column = other->from;
            pieces++;
        }
    }
    switch (it->kind) {
    case ITEM_FIELD:
        editText(*CORE_ARRAY_AT(&_shown, Shown, (size_t)it->index), _now, &text);
        break;
    case ITEM_FLOAT: {
        const Shown &s = *CORE_ARRAY_AT(&_shown, Shown, (size_t)it->index);
        CoreStrBuf   now;
        core_strbuf_init(&now);
        ideFormatFloat(_now[s.reg].bytes, (d->registers[s.reg].bits + 7u) / 8u, &now);
        text.set(core_strbuf_cstr(&now), now.len);
        core_strbuf_fini(&now);
        break;
    }
    case ITEM_POINTER: {   /* of one register (SP): that register */
        UIString expression;
        if (!pointerRegister(d, (unsigned)it->index, &expression)) {
            return false;
        }
        unsigned reg = d->pointers[it->index].offset;
        Shown    whole = { d->registers[reg].name, reg, 0, d->registers[reg].bits };
        editText(whole, _now, &text);
        break;
    }
    case ITEM_FLAG: {
        const RdpFlag &f = d->flags[it->index];
        char           now[24];
        if (f.width == 1) {
            return false;   /* toggled, not edited */
        }
        snprintf(now, sizeof(now), "%lu", (unsigned long)value(_now, f.reg, f.bit, f.width));
        text.set(now);
        column += (int)strlen(f.name) + 1;   /* "IOPL 0" */
        break;
    }
    default:
        return false;
    }
    _editKind = it->kind;
    _editIndex = it->index;
    return _view->editAt(it->line, column, text.cStr(), this);
}

void IDECpuPanel::inlineEdited(const char *text)
{
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    if (d == NULL || _session->state() != IDE_DEBUG_STOPPED) {
        return;
    }
    if (_editKind == ITEM_FLAG) {
        const RdpFlag &f = d->flags[_editIndex];
        setField(f.reg, f.bit, f.width, text);
        return;
    }
    if (_editKind == ITEM_POINTER) {
        unsigned reg = d->pointers[_editIndex].offset;
        setField(reg, 0, d->registers[reg].bits, text);
        return;
    }
    const Shown &s = *CORE_ARRAY_AT(&_shown, Shown, (size_t)_editIndex);
    if (_editKind == ITEM_FLOAT) {
        setFloat(s.reg, text);
    } else {
        setField(s.reg, s.bit, s.width, text);
    }
}

/* Bits [bit, bit + width) of register `reg` to the number `text` gives, if it fits. */
bool IDECpuPanel::setField(unsigned reg, unsigned bit, unsigned width, const char *text)
{
    UIString why;
    int64_t  n = 0;
    uint64_t mask = ideWidthMask(width);
    if (_listener == NULL || !_listener->number(text, &n, &why)) {
        UIMessageBox::show(this, "CPU", why.empty() ? "not a number" : why.cStr(),
                           UI_MESSAGE_OK);
        return false;
    }
    /* a negative one as its bits (-1: all of them), but no more bits than it has */
    if (((uint64_t)n & ~mask) != 0 && (n >= 0 || ((uint64_t)n | mask) != ~(uint64_t)0)) {
        char tooWide[48];
        snprintf(tooWide, sizeof(tooWide), "%s does not fit in %u bits", text, width);
        UIMessageBox::show(this, "CPU", tooWide, UI_MESSAGE_OK);
        return false;
    }
    return write(reg, bit, width, (uint64_t)n & mask);
}

/* Floating-point register `reg` to the number `text` says, read exactly into its format. */
bool IDECpuPanel::setFloat(unsigned reg, const char *text)
{
    const RdpDescription *d = _session->description();
    unsigned              size = (d->registers[reg].bits + 7u) / 8u;
    RdpValue              next = _now[reg];
    CoreFloatKind         kind;
    size_t                n = strlen(text);
    while (n > 0 && text[n - 1] == ' ') {
        n--;
    }
    while (n > 0 && *text == ' ') {
        text++, n--;
    }
    if (!ideFloatKind(size, &kind) || !core_float_parse(kind, text, n, next.bytes)) {
        UIMessageBox::show(this, "CPU", "not a number", UI_MESSAGE_OK);
        return false;
    }
    return store(reg, next);
}

/* Gives register `reg` its value `next`, and shows it. */
bool IDECpuPanel::store(unsigned reg, const RdpValue &next)
{
    UIString why;
    if (!_session->setRegister(reg, next, &why)) {
        UIMessageBox::show(this, "CPU", why.cStr(), UI_MESSAGE_OK);
        return false;
    }
    if (_listener != NULL) {
        _listener->registersWritten();
    } else {
        update(*_session);
    }
    return true;
}

bool IDECpuPanel::write(unsigned reg, unsigned bit, unsigned width, uint64_t v)
{
    const RdpDescription *d = _session->description();
    uint64_t whole = rdp_value_u64(&_now[reg]), mask = ideWidthMask(width) << bit;
    RdpValue next = _now[reg];
    unsigned i;
    if (d->registers[reg].bits > 64) {
        return false;
    }
    whole = (whole & ~mask) | ((v << bit) & mask);
    for (i = 0; i < 8; i++) {
        next.bytes[i] = (uint8_t)(whole >> (8 * i));
    }
    return store(reg, next);
}

bool IDECpuPanel::actOnCursor()
{
    const Item *it = itemAtCursor();
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    RdpAddress at;
    if (it == NULL || d == NULL || _session->state() != IDE_DEBUG_STOPPED) {
        return false;
    }
    switch (it->kind) {
    case ITEM_VIEW:
        nextView();
        return true;
    case ITEM_FIELD:
    case ITEM_FLOAT:
        return editAtCursor();
    case ITEM_FLAG: {
        const RdpFlag &f = d->flags[it->index];
        if (f.width == 1) {
            return write(f.reg, f.bit, 1, value(_now, f.reg, f.bit, 1) ^ 1u);
        }
        return editAtCursor();
    }
    case ITEM_POINTER:
        if (_listener != NULL && pointerAddress(d, (unsigned)it->index, &at)) {
            _listener->showInMemory(at);
        }
        return true;
    }
    return false;
}

void IDECpuPanel::registerExpression(const char *name, UIString *out)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    core_strbuf_append_char(&text, '$');
    for (const char *c = name; *c != '\0'; c++) {
        core_strbuf_append_char(&text, (char)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c));
    }
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

void IDECpuPanel::fieldText(const Shown &s, const RdpValue *values, char *out,
                            size_t size) const
{
    UIString       expression;
    IDEValueFormat format = IDE_FORMAT_DEFAULT;
    uint64_t       v = value(values, s.reg, s.bit, s.width);
    if (_formats != NULL && s.width <= 64) {
        registerExpression(s.name, &expression);
        format = _formats->of(expression.cStr());
    }
    if (format == IDE_FORMAT_DEFAULT) {   /* a register's: hex */
        hex(v, s.width, out, size);
        return;
    }
    CoreStrBuf text;
    core_strbuf_init(&text);
    ideFormatBits(v, s.width, false, format, &text);
    snprintf(out, size, "%s", core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

/* What Set value starts from for field `s`: its value as it shows, a default's in hexadecimal
 * (0FFFEh). */
void IDECpuPanel::editText(const Shown &s, const RdpValue *values, UIString *out) const
{
    UIString       expression;
    IDEValueFormat format = IDE_FORMAT_HEX;
    CoreStrBuf     text;
    if (_formats != NULL) {
        registerExpression(s.name, &expression);
        format = _formats->resolve(expression.cStr(), IDE_FORMAT_HEX);
    }
    core_strbuf_init(&text);
    ideEditBits(value(values, s.reg, s.bit, s.width), s.width, false, format, &text);
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

/* A pointer of one register (no segment) is that register: "$sp". */
bool IDECpuPanel::pointerRegister(const RdpDescription *d, unsigned index,
                                  UIString *expression) const
{
    const RdpPointer &p = d->pointers[index];
    if (p.segment != RDP_NO_REGISTER || p.offset >= d->register_count) {
        return false;
    }
    registerExpression(d->registers[p.offset].name, expression);
    return true;
}

/* A pointer's address as its register's format shows it (its address by default). */
void IDECpuPanel::pointerText(const RdpDescription *d, unsigned index, const RdpAddress &at,
                              UIString *out) const
{
    UIString       expression;
    IDEValueFormat format = IDE_FORMAT_DEFAULT;
    if (_formats != NULL && pointerRegister(d, index, &expression)) {
        format = _formats->of(expression.cStr());
    }
    if (format == IDE_FORMAT_DEFAULT) {
        ideFormatAddress(d, at, out);
        return;
    }
    CoreStrBuf text;
    core_strbuf_init(&text);
    ideFormatBits(at.offset, d->registers[d->pointers[index].offset].bits, false, format, &text);
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

bool IDECpuPanel::valueAtCursor(IDEValueRef *out) const
{
    const Item           *it = itemAtCursor();
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    char                  text[80];
    out->clear();
    if (it == NULL || d == NULL || _session->state() != IDE_DEBUG_STOPPED) {
        return false;
    }
    if (it->kind == ITEM_FIELD) {
        const Shown &s = *CORE_ARRAY_AT(&_shown, Shown, (size_t)it->index);
        registerExpression(s.name, &out->expression);
        out->name.set(s.name);
        fieldText(s, _now, text, sizeof(text));
        out->value.set(text);
        editText(s, _now, &out->edit);
        out->settable = out->formats = true;
        out->view = _formats;
        out->isAddress = s.width >= 16 &&
                         ideAddressFromNumber(*_session, value(_now, s.reg, s.bit, s.width),
                                              &out->target);
        return true;
    }
    if (it->kind == ITEM_POINTER && pointerAddress(d, (unsigned)it->index, &out->target)) {
        out->name.set(d->pointers[it->index].name);
        pointerText(d, (unsigned)it->index, out->target, &out->value);
        out->isAddress = true;
        out->settable = out->formats = pointerRegister(d, (unsigned)it->index, &out->expression);
        out->view = _formats;
        return true;
    }
    return false;
}

/* The context menu of the register or pointer clicked on: the debugger's value menu. */
bool IDECpuPanel::viewMenu(IDEDebugView *view, int x, int y)
{
    IDEValueRef value;
    return _menus != NULL && valueAtCursor(&value) &&
           _menus->openValueMenu(view, x, y, IDE_VALUE_IN_REGISTERS, value, NULL);
}

bool IDECpuPanel::onNotify(const UINotification &n)
{
    if (n.source == _view && n.kind == UI_NOTIFY_ACTIVATED) {
        actOnCursor();
        return true;
    }
    return UIDockPanel::onNotify(n);
}
