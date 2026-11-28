#include "ui/widgets/UICompletionPopup.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"
#include "ui/text/UINameMatch.h"
#include "ui/widgets/UICodeEditor.h"

UICompletionPopup::UICompletionPopup(UICodeEditor *editor)
    : _editor(editor), _list(new UICompletionList()), _line(editor->cursor().line),
      _shortest(0), _automatic(false), _closed(false)
{
    core_array_init(&_order, sizeof(int));
    setTransient(true);
    _list->setFramed(true);
    _list->setFocusable(false);   /* the editor keeps the keys */
    _list->setActive(true);
    addChild(_list);
}

UICompletionPopup::~UICompletionPopup()
{
    if (!_closed && _editor) {
        _editor->completionClosed(this);   /* deleted with the root */
    }
    core_array_fini(&_order);
}

UICompletionPopup *UICompletionPopup::open(UICodeEditor *editor, UICodeAssist *assist,
                                           bool automatic)
{
    UICompletionPopup *p = new UICompletionPopup(editor);
    UIWidget          *root = editor->screen() ? editor->screen()->root() : NULL;

    p->_automatic = automatic;
    assist->complete(editor->cursor(), &p->_items);
    p->_shortest = editor->cursor().column > p->_items.start() ? 1 : 0;
    if (!root || !p->filter()) {
        delete p;
        return NULL;
    }
    if (!automatic && p->_order.count == 1) {
        p->_closed = true;   /* the only one: inserted at once */
        p->accept(false);
        delete p;
        return NULL;
    }
    root->addChild(p);
    p->place();
    return p;
}

void UICompletionPopup::close()
{
    UIScreen *s = screen();
    if (_closed) {
        return;
    }
    _closed = true;
    if (_editor) {
        _editor->completionClosed(this);
        _editor = NULL;
    }
    if (s) {
        s->destroyLater(this);
    } else {
        if (parent()) {
            parent()->removeChild(this);
        }
        delete this;
    }
}

/* ---- The word and the candidates ----------------------------------------- */

bool UICompletionPopup::typed(CoreStr *word) const
{
    UITextPos at = _editor->cursor();
    CoreStr   line;
    int       i;

    if (at.line != _line || at.column < _items.start() || _editor->hasSelection()) {
        return false;
    }
    line = _editor->buffer().line(at.line);
    for (i = _items.start(); i < at.column; i++) {
        if (!UINameMatch::isNameByte(line.ptr[i])) {
            return false;
        }
    }
    *word = core_str_make(line.ptr + _items.start(), (size_t)(at.column - _items.start()));
    return true;
}

bool UICompletionPopup::filter()
{
    CoreStr word;
    if (!_editor || !typed(&word)) {
        return false;
    }
    if (word.len < (size_t)_shortest) {
        return false;   /* deleted back past the start of the name */
    }
    UINameMatch::filter(_items, word, &_order);
    if (_order.count == 0) {
        return false;
    }
    if (_automatic && _order.count == 1) {   /* nothing more than what was typed */
        const UICompletion &only = _items.at(*CORE_ARRAY_AT(&_order, int, 0));
        if (core_str_eq(core_str_make(only.label, only.labelLength), word)) {
            return false;
        }
    }
    _list->setItems(&_items, &_order, 0);
    return true;
}

const UICompletion *UICompletionPopup::selectedItem() const
{
    int item = _list->itemOf(_list->selected());
    return item >= 0 ? &_items.at(item) : NULL;
}

/* Under the word's first character, or above it; as wide as its rows. */
void UICompletionPopup::place()
{
    const UILook *l = _editor->look();
    UIWidget     *root = parent();
    UIRect        cell, probe(0, 0, 100, 100), area;
    UIPoint       origin = _editor->screenOrigin();
    UISize        shadow;
    int           rows, text, detail, w, h, frame;

    if (!l || !root) {
        return;
    }
    area = root->localRect();
    cell = _editor->cellRect(uiTextPos(_line, _items.start()));
    cell = cell.translated(origin.x, origin.y);
    rows = CORE_MIN(_list->rowCount(), (int)MAX_ROWS);
    _list->widest(-1, &text, &detail);
    frame = probe.w - l->listClientRect(probe).w;
    text = CORE_MIN(text, (int)MAX_CHARS);
    detail = CORE_MIN(detail, (int)MAX_CHARS / 2);
    w = l->completionRowWidth(text, detail) + l->scrollBarThickness() + frame;
    h = rows * l->lineHeight() + probe.h - l->listClientRect(probe).h;
    shadow = l->shadowSize();
    w = CORE_MIN(w, area.w);
    setRect(UIRect(CORE_MAX(CORE_MIN(cell.x, area.w - w - shadow.w), 0),
                   cell.bottom() + h + shadow.h <= area.h ? cell.bottom()
                                                          : CORE_MAX(cell.y - h - shadow.h, 0),
                   w + shadow.w, h + shadow.h));
    _list->setRect(UIRect(0, 0, w, h));
}

/* ---- What the editor gives it ------------------------------------------- */

void UICompletionPopup::wordChanged()
{
    if (!filter()) {
        close();
        return;
    }
    place();
}

bool UICompletionPopup::editorKey(const UIKeyEvent &e)
{
    int rows = _list->rowCount(), at = _list->selected();
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_ESCAPE:
        close();
        return true;
    case PLAT_SCANCODE_UP:
        _list->setSelected(at <= 0 ? rows - 1 : at - 1);
        return true;
    case PLAT_SCANCODE_DOWN:
        _list->setSelected(at + 1 >= rows ? 0 : at + 1);
        return true;
    case PLAT_SCANCODE_PAGEUP:
    case PLAT_SCANCODE_PAGEDOWN:
        return _list->onKey(e);
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        accept(false);
        return true;
    case PLAT_SCANCODE_TAB:
        accept(true);
        return true;
    default:
        return false;
    }
}

void UICompletionPopup::accept(bool wholeWord)
{
    const UICompletion *c = selectedItem();
    UICodeEditor       *editor = _editor;
    if (c && editor) {
        editor->insertCompletion(uiTextPos(_line, _items.start()), wholeWord, c->insert,
                                 c->caret);
    }
    close();
}

/* ---- Painting and the mouse ---------------------------------------------- */

void UICompletionPopup::paint(UIPaintContext &ctx)
{
    ctx.look->paintShadow(ctx, _list->rect());
}

bool UICompletionPopup::onNotify(const UINotification &n)
{
    if (n.source == _list && n.kind == UI_NOTIFY_ACTIVATED) {
        accept(false);
    }
    return true;   /* the list's notifications are the popup's own */
}

bool UICompletionPopup::onMouse(const UIMouseEvent &e)
{
    CORE_UNUSED(e);
    return true;   /* the shadow takes no click through */
}
