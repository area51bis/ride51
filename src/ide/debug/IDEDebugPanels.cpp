#include "ide/debug/IDEDebugPanels.h"

#include "ide/build/IDEOutputPanel.h"

#include "ui/widgets/UIPopupMenu.h"

#include "ui/widgets/UIBox.h"

#include <stdio.h>
#include <string.h>

/* ---- The view ------------------------------------------------------------------ */

struct IDEDebugView::Line {
    UIRole fg, bg;
};

struct IDEDebugView::Span {
    int    line, from, to;
    UIRole role;
};

IDEDebugView::IDEDebugView() : _items(false), _menu(NULL)
{
    core_array_init(&_roles, sizeof(Line));
    core_array_init(&_spans, sizeof(Span));
    core_array_init(&_starts, sizeof(size_t));
    core_strbuf_init(&_text);
    setReadOnly(true);
    setShowLineNumbers(false);
}

IDEDebugView::~IDEDebugView()
{
    _edit.cancel();
    core_array_fini(&_roles);
    core_array_fini(&_spans);
    core_array_fini(&_starts);
    core_strbuf_fini(&_text);
}

void IDEDebugView::begin()
{
    _edit.cancel();   /* what it was over goes */
    core_array_clear(&_roles);
    core_array_clear(&_spans);
    core_array_clear(&_starts);
    core_strbuf_clear(&_text);
}

void IDEDebugView::add(const char *text, UIRole fg, UIRole bg)
{
    Line *l = (Line *)core_array_push(&_roles);
    l->fg = fg;
    l->bg = bg;
    if (_roles.count > 1) {
        core_strbuf_append_char(&_text, '\n');
    }
    *(size_t *)core_array_push(&_starts) = _text.len;
    core_strbuf_append_cstr(&_text, text);
}

void IDEDebugView::color(int from, int to, UIRole role)
{
    Span *sp;
    if (_roles.count == 0 || to <= from) {
        return;
    }
    sp = (Span *)core_array_push(&_spans);
    sp->line = (int)_roles.count - 1;
    sp->from = from;
    sp->to = to;
    sp->role = role;
}

UIRole IDEDebugView::roleAt(int line, int column) const
{
    UIRole role = line >= 0 && line < count() ? CORE_ARRAY_AT(&_roles, Line, (size_t)line)->fg
                                              : UI_ROLE_EDITOR_FG;
    for (size_t i = 0; i < _spans.count; i++) {
        const Span *sp = CORE_ARRAY_AT(&_spans, Span, i);
        if (sp->line == line && column >= sp->from && column < sp->to) {
            role = sp->role;
        }
    }
    return role;
}

/* The line's color, then its spans' (added in line order). */
void IDEDebugView::lineColors(int line, int columns, CoreArray *out)
{
    const Line *l;
    size_t i;
    bool any = false;
    int c;
    if (line < 0 || line >= count()) {
        return;
    }
    l = CORE_ARRAY_AT(&_roles, Line, (size_t)line);
    for (i = 0; i < _spans.count; i++) {
        const Span *sp = CORE_ARRAY_AT(&_spans, Span, i);
        if (sp->line != line) {
            continue;
        }
        if (!any) {
            for (c = 0; c < columns; c++) {
                core_array_append(out, &l->fg);
            }
            any = true;
        }
        for (c = sp->from; c < sp->to && c < columns; c++) {
            *CORE_ARRAY_AT(out, UIRole, (size_t)c) = sp->role;
        }
    }
}

void IDEDebugView::end()
{
    int line = cursor().line;
    setText(core_strbuf_cstr(&_text));
    if (line >= count()) {
        line = count() - 1;
    }
    goTo(line < 0 ? 0 : line, 0);
}

UIString IDEDebugView::lineText(int line) const
{
    size_t start, end;
    if (line < 0 || line >= count()) {
        return UIString();
    }
    start = *CORE_ARRAY_AT(&_starts, size_t, (size_t)line);
    end = line + 1 < count() ? *CORE_ARRAY_AT(&_starts, size_t, (size_t)line + 1) - 1 : _text.len;
    return UIString(core_strbuf_cstr(&_text) + start, end - start);
}

void IDEDebugView::lineStyle(int line, UITextLineView &v, bool *showSelection) const
{
    UICodeEditor::lineStyle(line, v, showSelection);
    if (line >= 0 && line < count()) {
        const Line *l = CORE_ARRAY_AT(&_roles, Line, (size_t)line);
        v.fg = l->fg;
        v.bg = l->bg;
    }
}

/* Enter chooses the line (a read-only text does not break lines). */
bool IDEDebugView::onKey(const UIKeyEvent &e)
{
    if ((e.scancode == PLAT_SCANCODE_RETURN || e.scancode == PLAT_SCANCODE_KP_ENTER) &&
        !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
        notify(UI_NOTIFY_ACTIVATED);
        return true;
    }
    return UICodeEditor::onKey(e);
}

PlatCursor IDEDebugView::cursorAt(int x, int y) const
{
    return _items ? PLAT_CURSOR_ARROW : UICodeEditor::cursorAt(x, y);
}

bool IDEDebugView::onContextMenu(int x, int y, bool keyboard)
{
    if (_menu != NULL) {
        if (!keyboard && textRect().contains(x, y)) {
            UITextPos at = positionAt(x, y);
            goTo(at.line, at.column);
        }
        if (_menu->viewMenu(this, x, y)) {
            return true;
        }
    }
    return UICodeEditor::onContextMenu(x, y, keyboard);
}

bool IDEDebugView::editAt(int line, int column, const char *text,
                          UIInlineEdit::Listener *listener)
{
    UIRect at = cellRect(uiTextPos(line, column));
    return _edit.open(this, at.x, at.y, textRect().right(), text, listener);
}

bool IDEDebugView::onMouse(const UIMouseEvent &e)
{
    if (e.kind == UI_MOUSE_DOWN || e.kind == UI_MOUSE_WHEEL) {
        _edit.cancel();   /* another place chosen, or the text moves under it */
    }
    bool handled = UICodeEditor::onMouse(e);
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT && e.clicks == 2) {
        notify(UI_NOTIFY_ACTIVATED);
        return true;
    }
    return handled;
}

/* ---- Shared -------------------------------------------------------------------- */

void ideFormatAddress(const RdpDescription *d, const RdpAddress &a, UIString *out)
{
    char text[48];
    unsigned segment = 4, offset = 8;
    if (d != NULL && a.space < d->space_count) {
        segment = (d->spaces[a.space].segment_bits + 3u) / 4u;
        offset = (d->spaces[a.space].offset_bits + 3u) / 4u;
    }
    if (segment > 0) {
        snprintf(text, sizeof(text), "%0*X:%0*lX", (int)segment, (unsigned)a.segment, (int)offset,
                 (unsigned long)a.offset);
    } else {
        snprintf(text, sizeof(text), "%0*lX", (int)offset, (unsigned long)a.offset);
    }
    out->set(text);
}

void ideFormatHex(const RdpValue &v, unsigned bits, char *out)
{
    unsigned digits = (bits + 3u) / 4u, i;
    for (i = 0; i < digits; i++) {
        unsigned nibble = digits - 1 - i;
        unsigned byte = v.bytes[nibble / 2] >> ((nibble & 1) * 4);
        out[i] = "0123456789ABCDEF"[byte & 15];
    }
    out[digits] = '\0';
}

bool ideAddressFromNumber(const IDEDebugSession &session, uint64_t value, RdpAddress *out)
{
    const RdpDescription *d = session.description();
    const RdpAddress     &at = session.position();
    unsigned bits = d != NULL && at.space < d->space_count ? d->spaces[at.space].offset_bits : 0;
    if (bits == 0 || (bits < 64 && (value >> bits) != 0)) {
        return false;
    }
    *out = at;
    out->offset = value;
    return true;
}

bool IDEPanelCommands::key(const UIKeyEvent &e) const
{
    bool ours = false;
    for (int i = 0; _table != NULL && i < _count; i++) {
        const IDEPanelKey &k = _keys[i];
        if (e.key == k.key &&
            (e.modifiers & (PLAT_MOD_SHIFT | PLAT_MOD_CTRL | PLAT_MOD_ALT)) == k.modifiers) {
            ours = true;
            if (_table->enabled(k.command)) {
                _table->execute(k.command);
                return true;
            }
        }
    }
    return ours;
}

bool IDEPanelCommands::activate() const
{
    for (int i = 0; _table != NULL && i < _activateCount; i++) {
        if (_table->enabled(_activate[i])) {
            _table->execute(_activate[i]);
            return true;
        }
    }
    return false;
}

bool IDEPanelCommands::contextMenu(UIWidget *widget, int x, int y) const
{
    if (_table == NULL || _count == 0) {
        return false;
    }
    UIMenu *menu = new UIMenu("");
    for (int i = 0; i < _count; i++) {
        bool again = false;
        for (int j = 0; j < i && !again; j++) {
            again = strcmp(_keys[j].command, _keys[i].command) == 0;
        }
        if (!again) {
            menu->addCommand(_keys[i].command);
        }
    }
    return UIPopupMenu::show(widget, menu, UIPoint(x, y));
}

const char *ideDebugStateText(const IDEDebugSession &session)
{
    switch (session.state()) {
    case IDE_DEBUG_STARTING: return "Starting...";
    case IDE_DEBUG_RUNNING:  return session.debugging() ? "Running..." : "Running (not debugged)";
    case IDE_DEBUG_ENDED:    return "The program has ended.";
    default:                 return "Not debugging. Run > Debug (Shift+F9) starts.";
    }
}

/* ---- Disassembly ----------------------------------------------------------------- */

IDEDisassemblyPanel::IDEDisassemblyPanel()
    : UIDockPanel("disassembly", "&Disassembly", UI_DOCK_RIGHT), _view(new IDEDebugView()),
      _shown(false), _followedStop(0)
{
    core_array_init(&_addresses, sizeof(RdpAddress));
    memset(&_start, 0, sizeof(_start));
    setContent(_view);
    _view->begin();
    _view->add("Not debugging.");
    _view->end();
}

IDEDisassemblyPanel::~IDEDisassemblyPanel()
{
    core_array_fini(&_addresses);
}

static bool hasBreakpoint(const IDESymbols &symbols, const RdpBreakpoint *list, unsigned count,
                          const RdpAddress &a)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        if (list[i].b.kind == RDP_BREAK_EXEC && symbols.isAt(list[i].b.at, a)) {
            return true;
        }
    }
    return false;
}

/* Disassembles from `start`; true if `position` is among the instructions. */
static bool disassemble(IDEDebugSession &s, const RdpAddress &start, const RdpAddress &position,
                        RdpInsn *out, unsigned *got)
{
    unsigned i;
    *got = 0;
    if (rdp_client_disassemble(s.client(), &start, out, IDEDisassemblyPanel::INSTRUCTIONS, got,
                               NULL) != CORE_STATUS_OK) {
        return false;
    }
    for (i = 0; i < *got; i++) {
        if (rdp_address_same(out[i].at, position)) {
            return true;
        }
    }
    return false;
}

void IDEDisassemblyPanel::update(IDEDebugSession &s, const RdpBreakpoint *breakpoints,
                                 unsigned count)
{
    const RdpDescription *d = s.description();
    const RdpAddress &pos = s.position();
    RdpInsn insns[INSTRUCTIONS];
    unsigned got = 0, i;
    int execLine = -1;
    if (s.state() != IDE_DEBUG_STOPPED || d == NULL) {
        if (!_shown) {
            _view->begin();
            _view->add(ideDebugStateText(s));
            _view->end();
        }
        return;
    }
    /* Keep the window while the program stops inside it (or showAt()'s, at the stop it was
     * asked at); else from the symbol before the stop, or from the stop. */
    if (_followedStop != 0 && _followedStop == s.stops()) {
        disassemble(s, _start, pos, insns, &got);
    } else if (!_shown || !disassemble(s, _start, pos, insns, &got)) {
        _followedStop = 0;
        uint64_t distance = 0;
        const IDESymbol *sym = s.symbols().nearest(pos, &distance);
        _start = sym != NULL && distance <= 0x40 ? sym->at : pos;
        if (!disassemble(s, _start, pos, insns, &got)) {
            _start = pos;
            disassemble(s, _start, pos, insns, &got);
        }
    }
    _shown = true;
    core_array_clear(&_addresses);
    _view->begin();
    for (i = 0; i < got; i++) {
        const RdpInsn &in = insns[i];
        uint64_t distance = 0;
        const IDESymbol *sym = s.symbols().nearest(in.at, &distance);
        bool exec = rdp_address_same(in.at, pos);
        bool brk = hasBreakpoint(s.symbols(), breakpoints, count, in.at);
        UIString address;
        char bytes[40], text[192];
        unsigned b, n = 0;
        if (sym != NULL && distance == 0) {
            RdpAddress *label = (RdpAddress *)core_array_push(&_addresses);
            memset(label, 0, sizeof(*label));
            label->space = 0xFF;
            snprintf(text, sizeof(text), "%s:", sym->name.cStr());
            _view->add(text, UI_ROLE_SYNTAX_LABEL);
        }
        for (b = 0; b < in.length && b < 6; b++) {
            n += (unsigned)snprintf(bytes + n, sizeof(bytes) - n, "%02X ", in.bytes[b]);
        }
        bytes[n] = '\0';
        ideFormatAddress(d, in.at, &address);
        /* the marks: U+25BA where it stopped, U+25CF a breakpoint */
        snprintf(text, sizeof(text), "%s %s  %-18s %s",
                 exec ? "\xE2\x96\xBA" : brk ? "\xE2\x97\x8F" : " ", address.cStr(), bytes,
                 in.text);
        *(RdpAddress *)core_array_push(&_addresses) = in.at;
        if (exec) {
            execLine = _view->count();
        }
        _view->add(text, exec ? UI_ROLE_DEBUG_EXEC_FG : brk ? UI_ROLE_DEBUG_BREAK_FG
                                                            : UI_ROLE_EDITOR_FG,
                   exec ? UI_ROLE_DEBUG_EXEC_BG : brk ? UI_ROLE_DEBUG_BREAK_BG : UI_ROLE_EDITOR_BG);
    }
    if (got == 0) {
        _view->add("(no code can be read here)");
    }
    _view->end();
    if (execLine >= 0) {
        _view->goTo(execLine, 0);
    }
}

void IDEDisassemblyPanel::showAt(IDEDebugSession &s, const RdpAddress &at,
                                 const RdpBreakpoint *breakpoints, unsigned count)
{
    _start = at;
    _shown = true;
    _followedStop = s.stops();
    update(s, breakpoints, count);
    for (size_t i = 0; i < _addresses.count; i++) {
        if (rdp_address_same(*CORE_ARRAY_AT(&_addresses, RdpAddress, i), at)) {
            _view->goTo((int)i, 0);
            return;
        }
    }
}

bool IDEDisassemblyPanel::addressAtCursor(RdpAddress *out) const
{
    int line = _view->cursor().line;
    const RdpAddress *a;
    if (line < 0 || (size_t)line >= _addresses.count) {
        return false;
    }
    a = CORE_ARRAY_AT(&_addresses, RdpAddress, (size_t)line);
    if (a->space == 0xFF) {
        a = (size_t)line + 1 < _addresses.count ? a + 1 : NULL;   /* a label: its instruction */
    }
    if (a == NULL) {
        return false;
    }
    *out = *a;
    return true;
}

/* ---- Memory ------------------------------------------------------------------------ */

IDEMemoryPanel::IDEMemoryPanel()
    : UIDockPanel("memory", "&Memory", UI_DOCK_BOTTOM), _address(new UITextInput()),
      _view(new IDEDebugView()), _session(NULL)
{
    UIBox *box = new UIBox(UI_VERTICAL, UI_SPACING_NONE);
    box->add(_address, 0);
    box->add(_view, 1);
    setContent(box);
    _view->begin();
    _view->add("Not debugging.");
    _view->end();
}

static int hexDigit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = (char)(c | 0x20);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

uint64_t ideWidthMask(unsigned width)
{
    return width >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << width) - 1u;
}

uint64_t ideRegisterBits(const RdpValue *values, unsigned reg, unsigned bit, unsigned width)
{
    return (rdp_value_u64(&values[reg]) >> bit) & ideWidthMask(width);
}

int ideDefaultView(const RdpDescription *d, const RdpValue *values, unsigned count)
{
    for (unsigned i = 0; d != NULL && i < d->view_count; i++) {
        const RdpView &v = d->views[i];
        if (v.flag == RDP_ALWAYS) {
            return (int)i;
        }
        if (v.flag < d->flag_count) {
            const RdpFlag &f = d->flags[v.flag];
            if (f.reg < count && ideRegisterBits(values, f.reg, f.bit, f.width) == v.value) {
                return (int)i;
            }
        }
    }
    return 0;
}

int ideSpaceNamed(const RdpDescription *d, const char *name)
{
    for (unsigned i = 0; d != NULL && i < d->space_count; i++) {
        if (strcmp(d->spaces[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

bool ideRegisterSlot(const RdpDescription *d, const char *name, unsigned *reg, unsigned *bit,
                     unsigned *width)
{
    CoreStr wanted = core_str_from_cstr(name != NULL ? name : "");
    if (d == NULL || name == NULL) {
        return false;
    }
    for (unsigned i = 0; i < d->register_count; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(d->registers[i].name), wanted)) {
            *reg = i, *bit = 0, *width = d->registers[i].bits;
            return true;
        }
    }
    for (unsigned i = 0; i < d->field_count; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(d->fields[i].name), wanted)) {
            *reg = d->fields[i].reg, *bit = d->fields[i].bit, *width = d->fields[i].width;
            return true;
        }
    }
    return false;
}

bool ideParseHex(const char *text, size_t n, uint64_t *out)
{
    size_t i;
    if (n > 0 && (text[n - 1] == 'h' || text[n - 1] == 'H')) {
        n--;
    }
    *out = 0;
    for (i = 0; i < n; i++) {
        int v = hexDigit(text[i]);
        if (v < 0) {
            return false;
        }
        *out = *out << 4 | (uint64_t)v;
    }
    return n > 0;
}

/* An address in the panel: "[space:]segment:offset", "[space:]offset" (hex) or a symbol; a
 * space other than the program's by its name first ("bank:5:0000", "ay:0", "io:00FE"). */
bool IDEMemoryPanel::parse(IDEDebugSession &session, RdpAddress *out) const
{
    const char *text = _address->text().cStr();
    const char *colon = strchr(text, ':');
    const IDESymbol *sym;
    uint64_t segment, offset;
    *out = session.position();
    if (colon != NULL) {
        UIString name(text, (int)(colon - text));
        int space = ideSpaceNamed(session.description(), name.cStr());
        if (space >= 0) {
            out->space = (uint8_t)space;
            out->segment = 0;
            text = colon + 1;
            colon = strchr(text, ':');
        }
    }
    if (colon != NULL && ideParseHex(text, (size_t)(colon - text), &segment) &&
        ideParseHex(colon + 1, strlen(colon + 1), &offset)) {
        out->segment = (uint32_t)segment;
        out->offset = offset;
        return true;
    }
    if (ideParseHex(text, strlen(text), &offset)) {
        out->offset = offset;
        return true;
    }
    sym = session.symbols().find(text);
    if (sym != NULL) {
        *out = sym->at;
        return true;
    }
    return false;
}

/* A line's address: as everywhere, with its space's name first when it is not the
 * program's. */
static void memoryAddress(const RdpDescription *d, const RdpAddress &a, unsigned home,
                          UIString *out)
{
    UIString address;
    ideFormatAddress(d, a, &address);
    if (a.space != home && d != NULL && a.space < d->space_count) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s:%s", d->spaces[a.space].name, address.cStr());
        out->set(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
    } else {
        out->set(address.cStr());
    }
}

void IDEMemoryPanel::update(IDEDebugSession &session)
{
    const RdpDescription *d = session.description();
    uint8_t bytes[LINES * BYTES];
    RdpRead read;
    RdpAddress at;
    unsigned line, i;
    _session = &session;
    _view->begin();
    if (session.state() != IDE_DEBUG_STOPPED || d == NULL) {
        _view->add(ideDebugStateText(session));
        _view->end();
        return;
    }
    if (_address->text().length() == 0) {
        UIString start;
        at = session.position();
        at.offset = 0;
        ideFormatAddress(d, at, &start);
        _address->setText(start.cStr());
    }
    if (!parse(session, &at)) {
        _view->add("Type an address: segment:offset or an offset in hex, or a symbol; "
                   "another space by its name first (io:00FE).");
        _view->end();
        return;
    }
    read.at = at;
    read.size = sizeof(bytes);
    if (at.space < d->space_count && d->spaces[at.space].offset_bits < 32) {
        uint64_t end = (uint64_t)1 << d->spaces[at.space].offset_bits;   /* a small space */
        read.size = at.offset < end ? (uint32_t)CORE_MIN((uint64_t)sizeof(bytes), end - at.offset)
                                    : 0;
    }
    read.out = bytes;
    if (read.size == 0 || rdp_client_read(session.client(), &read, 1, NULL) != CORE_STATUS_OK ||
        !read.ok) {
        _view->add("(this memory cannot be read)");
        _view->end();
        return;
    }
    for (line = 0; line * BYTES < read.size; line++) {
        UIString address;
        RdpAddress a = at;
        char text[128];
        unsigned n, count = CORE_MIN((unsigned)BYTES, (unsigned)(read.size - line * BYTES));
        a.offset += line * BYTES;
        memoryAddress(d, a, session.position().space, &address);
        n = (unsigned)snprintf(text, sizeof(text), "%s ", address.cStr());
        for (i = 0; i < count; i++) {
            n += (unsigned)snprintf(text + n, sizeof(text) - n, " %02X", bytes[line * BYTES + i]);
        }
        n += (unsigned)snprintf(text + n, sizeof(text) - n, "  ");
        for (i = 0; i < count; i++) {
            uint8_t c = bytes[line * BYTES + i];
            text[n++] = c >= 0x20 && c < 0x7F ? (char)c : '.';
        }
        text[n] = '\0';
        _view->add(text);
    }
    _view->end();
}

bool IDEMemoryPanel::onNotify(const UINotification &n)
{
    if (n.source == _address && n.kind == UI_NOTIFY_CHANGED && _session != NULL) {
        update(*_session);
        return true;
    }
    return UIDockPanel::onNotify(n);
}

/* ---- Run ---------------------------------------------------------------------------- */

IDERunPanel::IDERunPanel()
    : UIDockPanel("run", "&Run", UI_DOCK_BOTTOM), _view(new IDEDebugView())
{
    core_array_init(&_lineRoles, sizeof(UIRole));
    setContent(ideConsoleContent(_view));
}

bool IDERunPanel::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(IDE_CLEAR_ALL)) {
        clear();
        return true;
    }
    return UIDockPanel::onNotify(n);
}

IDERunPanel::~IDERunPanel()
{
    core_array_fini(&_lineRoles);
}

void IDERunPanel::clear()
{
    _lines.clear();
    core_array_clear(&_lineRoles);
    _view->begin();
    _view->end();
}

void IDERunPanel::add(const char *text, UIRole role)
{
    _lines.add(text);
    *(UIRole *)core_array_push(&_lineRoles) = role;
}

void IDERunPanel::say(const char *text, UIRole role)
{
    add(text, role);
    show();
}

void IDERunPanel::say(const UIStringList &lines, UIRole role)
{
    for (int i = 0; i < lines.count(); i++) {
        add(lines.at(i).cStr(), role);
    }
    show();
}

/* The lines kept (the last MAX_LINES), the last one at the cursor. */
void IDERunPanel::show()
{
    int i, over = _lines.count() - MAX_LINES;
    if (over > 0) {
        UIStringList kept;
        for (i = over; i < _lines.count(); i++) {
            kept.add(_lines.at(i).cStr());
        }
        _lines.assign(kept);
        memmove(_lineRoles.data, CORE_ARRAY_AT(&_lineRoles, UIRole, (size_t)over),
                (size_t)MAX_LINES * sizeof(UIRole));
        core_array_resize(&_lineRoles, (size_t)MAX_LINES);
    }
    _view->begin();
    for (i = 0; i < _lines.count(); i++) {
        _view->add(_lines.at(i).cStr(), *CORE_ARRAY_AT(&_lineRoles, UIRole, (size_t)i));
    }
    _view->end();
    _view->goTo(_lines.count() - 1, 0);
}
