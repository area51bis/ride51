#include "ide/debug/IDECallStackPanel.h"

#include "core/path.h"

#include <stdio.h>
#include <string.h>

static const char CHOSEN[] = "\xE2\x96\xBA ";   /* ► */

IDECallStackPanel::Listener::~Listener() {}

IDECallStackPanel::IDECallStackPanel()
    : _list(new UIListBox()), _listener(NULL), _frames(0)
{
    addChild(_list);
    _list->setScrollBarsWhenNeeded(true);
    _list->addItem("Not debugging.");
}

void IDECallStackPanel::layout()
{
    _list->setRect(localRect());
}

IDECallStackPanel::~IDECallStackPanel() {}

void IDECallStackPanel::update(IDEDebugSession &session, const IDEFrames &frames, int chosen)
{
    _list->clear();
    _frames = 0;
    if (session.state() != IDE_DEBUG_STOPPED || frames.count() == 0) {
        _list->addItem(ideDebugStateText(session));
        return;
    }
    /* columns: the names, then the lines, as wide as the widest */
    size_t nameWidth = 0, lineWidth = 0;
    UIStringList names, lines;
    for (int i = 0; i < frames.count(); i++) {
        UIString name, where;
        const IDESourceLine *l = session.symbols().lineAt(frames.frame(i).lookup);
        frames.name(i, &name);
        if (l != NULL) {
            CoreStr file = core_path_filename(
                core_str_from_cstr(session.symbols().file(l->file).cStr()));
            char text[200];
            snprintf(text, sizeof(text), "%.*s:%d", (int)file.len, file.ptr, l->line);
            where.set(text);
        }
        names.add(name.cStr());
        lines.add(where.cStr());
        nameWidth = CORE_MAX(nameWidth, name.charCount());
        lineWidth = CORE_MAX(lineWidth, where.charCount());
    }
    for (int i = 0; i < frames.count(); i++) {
        UIString   address;
        CoreStrBuf text;
        ideFormatAddress(session.description(), frames.frame(i).pc, &address);
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s%-*s  %-*s  %s", i == chosen ? CHOSEN : "  ",
                               (int)nameWidth, names.at(i).cStr(), (int)lineWidth,
                               lines.at(i).cStr(), address.cStr());
        _list->addItem(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
    }
    _frames = frames.count();
    _list->setSelected(chosen);
}

bool IDECallStackPanel::choose(int row)
{
    if (row < 0 || row >= _frames) {
        return false;
    }
    if (_listener != NULL) {
        _listener->frameChosen(row);
    }
    return true;
}

/* A frame chosen by the user (a click, the keys, Enter). */
bool IDECallStackPanel::onNotify(const UINotification &n)
{
    if (n.source == _list && (n.kind == UI_NOTIFY_CHANGED || n.kind == UI_NOTIFY_ACTIVATED)) {
        choose(_list->selected());
        return true;
    }
    return UIWidget::onNotify(n);
}
