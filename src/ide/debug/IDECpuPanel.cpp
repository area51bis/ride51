#include "ide/debug/IDECpuPanel.h"

#include "core/path.h"
#include "ide/debug/IDEVariables.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* The roles of the panel's text: the theme's syntax colours. */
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

/* ---- A row being made: its text and its coloured, clickable pieces ---------- */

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
      _session(NULL), _count(0), _beforeCount(0), _stopSeen(0), _chosenView(-1), _shownView(0)
{
    core_array_init(&_shown, sizeof(Shown));
    core_array_init(&_items, sizeof(Item));
    core_array_init(&_later, sizeof(Row *));
    setContent(_view);
    _view->setItems(true);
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
    return ideDefaultView(d, _now, _count);
}

void IDECpuPanel::nextView()
{
    const RdpDescription *d = _session != NULL ? _session->description() : NULL;
    if (d != NULL && d->view_count > 1) {
        _chosenView = (_shownView + 1) % (int)d->view_count;
        render();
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
    return ideRegisterBits(values, reg, bit, width);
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
    _shownView = _chosenView >= 0 && (unsigned)_chosenView < d->view_count ? _chosenView
                                                                            : defaultView(d);
    collect(d);
    _view->begin();
    header.put(d->cpu, BRIGHT);
    if (d->view_count > 0) {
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
            hex(value(_now, s->reg, s->bit, s->width), s->width, text, sizeof(text));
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
                hex(value(_before, s->reg, s->bit, s->width), s->width, text, sizeof(text));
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
                    hex(value(_now, part->reg, part->bit, part->width), part->width, text,
                        sizeof(text));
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
 * ones in the changed colour. */
void IDECpuPanel::flags(const RdpDescription *d)
{
    unsigned i, inRow = 0;
    Row *row = NULL;
    char text[32];
    for (i = 0; i < d->flag_count; i++) {
        const RdpFlag &f = d->flags[i];
        uint64_t v;
        bool moved;
        if (f.reg >= _count) {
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
    const RdpPointer &p = d->pointers[index];
    unsigned bits = p.space < d->space_count ? d->spaces[p.space].offset_bits : 16;
    if (p.offset >= _count || (p.segment != RDP_NO_REGISTER && p.segment >= _count)) {
        return false;
    }
    out->space = p.space;
    out->segment = p.segment != RDP_NO_REGISTER ? (uint32_t)rdp_value_u64(&_now[p.segment]) : 0;
    out->offset = rdp_value_u64(&_now[p.offset]) & ideWidthMask(bits);
    return true;
}

void IDECpuPanel::pointers(const RdpDescription *d)
{
    unsigned i;
    for (i = 0; i < d->pointer_count; i++) {
        if (i == 0) {
            _view->add("");
        }
        if (d->pointers[i].views == RDP_ALWAYS || (d->pointers[i].views >> _shownView & 1)) {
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
    ideFormatAddress(d, at, &address);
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
                       (d->pointers[i].views == RDP_ALWAYS ||
                        (d->pointers[i].views >> _shownView & 1)) &&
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

/* A new value for a register or part: hex that fits. */
class RegisterDialog : public UIInputDialog {
public:
    RegisterDialog(const UIString &title, const char *now, unsigned width)
        : UIInputDialog(title.cStr(), "&Value (hex):", now, 20, 20), _width(width), _value(0)
    {
    }
    uint64_t value() const { return _value; }

protected:
    virtual bool accept(const char *text)
    {
        return ideParseHex(text, strlen(text), &_value) && (_value & ~ideWidthMask(_width)) == 0;
    }

private:
    unsigned _width;
    uint64_t _value;
};

bool IDECpuPanel::edit(const char *name, unsigned reg, unsigned bit, unsigned width)
{
    char now[24], text[48];
    snprintf(text, sizeof(text), "Set %s", name);
    UIString title(text);
    hex(value(_now, reg, bit, width), width, now, sizeof(now));
    RegisterDialog ask(title, now, width);
    return ask.exec(this) == UI_COMMAND_OK && write(reg, bit, width, ask.value());
}

/* Asks for a floating-point register's value as a number, read exactly into its format. */
class FloatDialog : public UIInputDialog {
public:
    FloatDialog(const UIString &title, const char *now, CoreFloatKind kind)
        : UIInputDialog(title.cStr(), "&Value:", now, 30, 40), _kind(kind)
    {
        memset(_value, 0, sizeof(_value));
    }
    const uint8_t *value() const { return _value; }

protected:
    virtual bool accept(const char *text)
    {
        size_t n = strlen(text);
        while (n > 0 && text[n - 1] == ' ') {
            n--;
        }
        while (n > 0 && *text == ' ') {
            text++, n--;
        }
        return core_float_parse(_kind, text, n, _value);
    }

private:
    CoreFloatKind _kind;
    uint8_t       _value[10];
};

bool IDECpuPanel::editFloat(const char *name, unsigned reg)
{
    const RdpDescription *d = _session->description();
    unsigned      size = (d->registers[reg].bits + 7u) / 8u;
    char          text[48];
    CoreStrBuf    now;
    RdpValue      next = _now[reg];
    CoreFloatKind kind;
    if (!ideFloatKind(size, &kind)) {
        return false;
    }
    snprintf(text, sizeof(text), "Set %s", name);
    UIString title(text);
    core_strbuf_init(&now);
    ideFormatFloat(_now[reg].bytes, size, &now);
    FloatDialog ask(title, now.data, kind);
    core_strbuf_fini(&now);
    if (ask.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    memcpy(next.bytes, ask.value(), size);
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
    case ITEM_FIELD: {
        const Shown s = *CORE_ARRAY_AT(&_shown, Shown, (size_t)it->index);
        return edit(s.name, s.reg, s.bit, s.width);
    }
    case ITEM_FLOAT: {
        const Shown s = *CORE_ARRAY_AT(&_shown, Shown, (size_t)it->index);
        return editFloat(s.name, s.reg);
    }
    case ITEM_FLAG: {
        const RdpFlag &f = d->flags[it->index];
        if (f.width == 1) {
            return write(f.reg, f.bit, 1, value(_now, f.reg, f.bit, 1) ^ 1u);
        }
        return edit(f.name, f.reg, f.bit, f.width);
    }
    case ITEM_POINTER:
        if (_listener != NULL && pointerAddress(d, (unsigned)it->index, &at)) {
            _listener->showInMemory(at);
        }
        return true;
    }
    return false;
}

bool IDECpuPanel::onNotify(const UINotification &n)
{
    if (n.source == _view && n.kind == UI_NOTIFY_ACTIVATED) {
        actOnCursor();
        return true;
    }
    return UIDockPanel::onNotify(n);
}
