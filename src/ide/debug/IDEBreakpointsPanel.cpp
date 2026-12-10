#include "ide/debug/IDEBreakpointsPanel.h"

#include "core/path.h"

#include <stdio.h>
#include <string.h>

static const char ON[] = "\xE2\x97\x8F ";        /* ● */
static const char OFF[] = "\xE2\x97\x8B ";       /* ○ */
static const char NO_CODE[] = "\xE2\x97\x8C ";   /* ◌ */

/* The panel's list: its commands' keys first; a click on a row goes to its source; a disabled
 * breakpoint's row dimmed. */
class IDEBreakpointList : public UIListBox {
public:
    explicit IDEBreakpointList(IDEBreakpointsPanel *panel) : _panel(panel)
    {
        core_array_init(&dimmed, sizeof(bool));
    }
    virtual ~IDEBreakpointList() { core_array_fini(&dimmed); }
    CoreArray dimmed;   /* bool per row */

    virtual bool onKey(const UIKeyEvent &e)
    {
        return _panel->commandKey(e) || UIListBox::onKey(e);
    }

protected:
    virtual bool pressRow(int row, int x, int clicks)
    {
        CORE_UNUSED(row);
        CORE_UNUSED(x);
        CORE_UNUSED(clicks);
        _panel->goToSource();
        return true;
    }
    virtual void paintRow(UIPaintContext &ctx, const UIRect &r, int row)
    {
        UIListRowView v;
        v.text = item(row).cStr();
        v.len = item(row).length();
        v.selected = row == selected();
        v.icon = UI_ICON_NONE;
        v.focused = hasFocus();
        v.enabled = effectivelyEnabled() && !((size_t)row < dimmed.count &&
                                              *CORE_ARRAY_AT(&dimmed, bool, (size_t)row));
        ctx.look->paintListRow(ctx, r, v);
    }

private:
    IDEBreakpointsPanel *_panel;
};

IDEBreakpointsPanel::IDEBreakpointsPanel()
    : UIDockPanel("breakpoints", "&Breakpoints", UI_DOCK_BOTTOM),
      _list(new IDEBreakpointList(this)), _shown(0)
{
    _list->setScrollBarsWhenNeeded(true);
    setContent(_list);
    _list->addItem("No breakpoints.");
}

UIListBox *IDEBreakpointsPanel::list() const
{
    return _list;
}

/* What a line says of a breakpoint after where it is: why it is off, where it is placed, its
 * condition, its hit rule, whether it suspends, its message, its hits. */
static void describe(const IDEBreakpoint &b, const RdpDescription *d, bool debugging,
                     CoreStrBuf *out)
{
    static const char *const RULES[] = { "", "hit count = %u", "hit count >= %u",
                                         "hit count a multiple of %u" };
    static const char *const ACCESS[] = { "", "read", "written", "read or written" };
    static const char *const PORT_ACCESS[] = { "", "in", "out", "in or out" };
    if (!b.enabled) {
        core_strbuf_append_cstr(out, "disabled");
    } else if (!b.placed && debugging) {
        core_strbuf_append_cstr(out, b.problem.empty() ? "no code there" : b.problem.cStr());
    } else if (b.placed && (debugging || b.kind == IDE_BREAK_ADDRESS)) {
        UIString address;
        ideFormatAddress(d, b.at, &address);
        if (b.kind == IDE_BREAK_DATA) {
            core_strbuf_append_fmt(out, "%u byte%s at %s, %s", b.size, b.size == 1 ? "" : "s",
                                   address.cStr(), ACCESS[b.access & 3]);
        } else if (b.kind == IDE_BREAK_LINE || b.kind == IDE_BREAK_ADDRESS) {
            core_strbuf_append_cstr(out, address.cStr());
        }
    }
    if (b.kind == IDE_BREAK_PORT && b.enabled) {
        core_strbuf_append_fmt(out, "%s%s", out->len ? ", " : "", PORT_ACCESS[b.access & 3]);
    }
    if (!b.condition.empty()) {
        core_strbuf_append_fmt(out, "%swhen %s", out->len ? ", " : "", b.condition.cStr());
    }
    if (b.hitMode != RDP_HITS_ALWAYS) {
        core_strbuf_append_cstr(out, out->len ? ", " : "");
        core_strbuf_append_fmt(out, RULES[b.hitMode], b.hitCount);
    }
    if (!b.suspend) {
        core_strbuf_append_fmt(out, "%sdoes not suspend", out->len ? ", " : "");
    }
    if (!b.message.empty()) {
        core_strbuf_append_fmt(out, "%slogs \"%s\"", out->len ? ", " : "", b.message.cStr());
    }
    if (debugging && b.hits > 0) {
        core_strbuf_append_fmt(out, "%shit %u time%s", out->len ? ", " : "", b.hits,
                               b.hits == 1 ? "" : "s");
    }
}

void IDEBreakpointsPanel::update(const IDEBreakpoints &breakpoints,
                                 const RdpDescription *description, bool debugging)
{
    UIStringList where;
    size_t       width = 0;
    int          chosen = _list->selected();
    _list->clear();
    core_array_clear(&_list->dimmed);
    for (int i = 0; i < breakpoints.count(); i++) {
        UIString text;
        IDEBreakpoints::where(breakpoints.at(i), description, &text);
        where.add(text.cStr());
        width = CORE_MAX(width, text.charCount());
    }
    for (int i = 0; i < breakpoints.count(); i++) {
        const IDEBreakpoint &b = breakpoints.at(i);
        bool        noCode = debugging && !b.placed;
        CoreStrBuf  note, line;
        core_strbuf_init(&note);
        core_strbuf_init(&line);
        describe(b, description, debugging, &note);
        core_strbuf_append_fmt(&line, "%s%-*s  %s", !b.enabled ? OFF : noCode ? NO_CODE : ON,
                               (int)width, where.at(i).cStr(), core_strbuf_cstr(&note));
        bool dim = !b.enabled;
        _list->addItem(core_strbuf_cstr(&line));
        core_array_append(&_list->dimmed, &dim);
        core_strbuf_fini(&note);
        core_strbuf_fini(&line);
    }
    _shown = breakpoints.count();
    if (_shown == 0) {
        CoreStrBuf hint;   /* the toggle's key as the keymap has it */
        core_strbuf_init(&hint);
        core_strbuf_append_cstr(&hint, "No breakpoints. ");
        if (_commands.table() && !_commands.table()->shortcut("run.toggleBreakpoint").empty()) {
            UICommandTable::shortcutLabel(_commands.table()->shortcut("run.toggleBreakpoint"),
                                          &hint);
            core_strbuf_append_cstr(&hint, " or a click");
        } else {
            core_strbuf_append_cstr(&hint, "A click");
        }
        core_strbuf_append_cstr(&hint, " left of a line's number sets one.");
        _list->addItem(core_strbuf_cstr(&hint));
        core_strbuf_fini(&hint);
        return;
    }
    choose(chosen);
}

int IDEBreakpointsPanel::atCursor() const
{
    int row = _list->selected();
    return row >= 0 && row < _shown ? row : -1;
}

void IDEBreakpointsPanel::choose(int i)
{
    _list->setSelected(_shown == 0 ? -1 : CORE_MAX(0, CORE_MIN(i, _shown - 1)));
}

bool IDEBreakpointsPanel::active() const
{
    return _list->hasFocus();
}

void IDEBreakpointsPanel::goToSource()
{
    UIKeyEvent enter;
    memset(&enter, 0, sizeof(enter));
    enter.key = PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_RETURN);
    enter.scancode = PLAT_SCANCODE_RETURN;
    _commands.key(enter);
}

bool IDEBreakpointsPanel::onNotify(const UINotification &n)
{
    if (n.source == _list && n.kind == UI_NOTIFY_ACTIVATED) {
        goToSource();
        return true;
    }
    return UIDockPanel::onNotify(n);
}

bool IDEBreakpointsPanel::onContextMenu(int x, int y, bool keyboard)
{
    CORE_UNUSED(keyboard);
    return _commands.contextMenu(this, x, y);
}
