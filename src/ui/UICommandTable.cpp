#include "ui/UICommandTable.h"

#include "core/assert.h"
#include "core/str.h"

#include <string.h>

/* ---- UICommandHandler -------------------------------------------------- */

UICommandHandler::~UICommandHandler()
{
}

bool UICommandHandler::commandEnabled(UICommandId id)
{
    CORE_UNUSED(id);
    return true;
}

/* ---- UICommandTable ---------------------------------------------------- */

struct UICommandTable::Entry {
    UIString          id;
    UIHotkeyLabel     label;
    UIShortcut        shortcut;
    UIShortcut        defaultShortcut;   /* the one it was added with */
    UIIcon            icon;
    UICommandHandler *handler;
};

UICommandTable::UICommandTable()
{
    core_array_init(&_entries, sizeof(Entry *));
}

UICommandTable::~UICommandTable()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        delete *CORE_ARRAY_AT(&_entries, Entry *, i);
    }
    core_array_fini(&_entries);
}

UICommandTable::Entry *UICommandTable::find(UICommandId id) const
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        Entry *e = *CORE_ARRAY_AT(&_entries, Entry *, i);
        if (e->id.equals(id.text())) {
            return e;
        }
    }
    return NULL;
}

UICommandId UICommandTable::add(UICommandId id, const char *label, UIShortcut shortcut,
                                UICommandHandler *handler)
{
    Entry *e;
    CORE_VERIFY(!id.empty() && !id.isStandard() && !find(id));   /* ids are unique */
    e = new Entry();
    e->id.set(id.text());
    e->label.set(label);
    e->shortcut = shortcut;
    e->defaultShortcut = shortcut;
    e->icon = UI_ICON_NONE;
    e->handler = handler;
    core_array_append(&_entries, &e);
    return UICommandId(e->id.cStr());
}

bool UICommandTable::exists(UICommandId id) const
{
    return find(id) != NULL;
}

UICommandId UICommandTable::setHandler(UICommandId id, UICommandHandler *handler)
{
    Entry *e = find(id);
    CORE_VERIFY(e);
    e->handler = handler;
    return UICommandId(e->id.cStr());
}

const UIHotkeyLabel &UICommandTable::label(UICommandId id) const
{
    Entry *e = find(id);
    CORE_VERIFY(e);
    return e->label;
}

UIShortcut UICommandTable::shortcut(UICommandId id) const
{
    Entry *e = find(id);
    return e ? e->shortcut : UIShortcut();
}

UIIcon UICommandTable::icon(UICommandId id) const
{
    Entry *e = find(id);
    return e ? e->icon : UI_ICON_NONE;
}

void UICommandTable::setIcon(UICommandId id, UIIcon icon)
{
    Entry *e = find(id);
    CORE_VERIFY(e);
    e->icon = icon;
}

void UICommandTable::setShortcut(UICommandId id, UIShortcut shortcut)
{
    Entry *e = find(id);
    if (e) {
        e->shortcut = shortcut;
    }
}

bool UICommandHandler::commandChecked(UICommandId id)
{
    CORE_UNUSED(id);
    return false;
}

bool UICommandTable::checked(UICommandId id) const
{
    Entry *e = find(id);
    return e && e->handler && e->handler->commandChecked(id);
}

bool UICommandTable::enabled(UICommandId id) const
{
    Entry *e = find(id);
    return e && e->handler && e->handler->commandEnabled(id);
}

bool UICommandTable::execute(UICommandId id) const
{
    Entry *e = find(id);
    if (!e || !e->handler || !e->handler->commandEnabled(id)) {
        return false;
    }
    e->handler->commandExecute(id);
    return true;
}

/* Only the modifiers that make a shortcut distinct are compared. */
static const uint32_t SHORTCUT_MODS = PLAT_MOD_CTRL | PLAT_MOD_SHIFT | PLAT_MOD_ALT;

UICommandId UICommandTable::findShortcut(PlatKey key, uint32_t modifiers) const
{
    size_t i;
    PlatKey k = PLAT_KEY_IS_CHAR(key) ? UIHotkeyLabel::fold(key) : key;
    for (i = 0; i < _entries.count; i++) {
        Entry *e = *CORE_ARRAY_AT(&_entries, Entry *, i);
        PlatKey ek = PLAT_KEY_IS_CHAR(e->shortcut.key) ? UIHotkeyLabel::fold(e->shortcut.key)
                                                       : e->shortcut.key;
        if (!e->shortcut.empty() && ek == k &&
            (e->shortcut.modifiers & SHORTCUT_MODS) == (modifiers & SHORTCUT_MODS)) {
            return UICommandId(e->id.cStr());
        }
    }
    return UICommandId();
}

static const struct { uint32_t mod; const char *text; } MOD_NAMES[] = {
    { PLAT_MOD_CTRL, "Ctrl+" }, { PLAT_MOD_ALT, "Alt+" }, { PLAT_MOD_SHIFT, "Shift+" },
};

/* Keys whose scancode name is not how menus show them. */
static const struct { PlatScancode sc; const char *text; } KEY_NAMES[] = {
    { PLAT_SCANCODE_ESCAPE, "Esc" },    { PLAT_SCANCODE_RETURN, "Enter" },
    { PLAT_SCANCODE_PAGEUP, "PgUp" },   { PLAT_SCANCODE_PAGEDOWN, "PgDn" },
    { PLAT_SCANCODE_DELETE, "Del" },    { PLAT_SCANCODE_INSERT, "Ins" },
    { PLAT_SCANCODE_BACKSPACE, "Backspace" }, { PLAT_SCANCODE_LEFT, "Left" },
    { PLAT_SCANCODE_RIGHT, "Right" },   { PLAT_SCANCODE_UP, "Up" },
    { PLAT_SCANCODE_DOWN, "Down" },     { PLAT_SCANCODE_TAB, "Tab" },
    { PLAT_SCANCODE_HOME, "Home" },     { PLAT_SCANCODE_END, "End" },
    { PLAT_SCANCODE_RCTRL, "Right Ctrl" },
};

/* Whether the first `n` bytes of `a` and `b` are the same, ASCII letters in any case
 * (`n` past both ends: the whole strings). */
static bool sameAscii(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int x = (unsigned char)a[i], y = (unsigned char)b[i];
        x = x >= 'A' && x <= 'Z' ? x + 32 : x;
        y = y >= 'A' && y <= 'Z' ? y + 32 : y;
        if (x != y) {
            return false;
        }
        if (x == 0) {
            return true;
        }
    }
    return true;
}

static const char *keyName(PlatScancode sc)
{
    const char *text = plat_scancode_name(sc);
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(KEY_NAMES); i++) {
        text = KEY_NAMES[i].sc == sc ? KEY_NAMES[i].text : text;
    }
    return text;
}

void UICommandTable::formatShortcut(UIShortcut shortcut, CoreStrBuf *out)
{
    size_t i;

    if (shortcut.empty()) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(MOD_NAMES); i++) {
        if (shortcut.modifiers & MOD_NAMES[i].mod) {
            core_strbuf_append_cstr(out, MOD_NAMES[i].text);
        }
    }
    if (PLAT_KEY_IS_CHAR(shortcut.key)) {
        uint32_t cp = shortcut.key;
        core_strbuf_append_codepoint(out, cp >= 'a' && cp <= 'z' ? cp - 32 : cp);
    } else {
        core_strbuf_append_cstr(out, keyName(static_cast<PlatScancode>(shortcut.key &
                                                                       ~PLAT_KEY_SPECIAL)));
    }
}

/* macOS's modifier symbols in its order (Control, Option, Shift, Command), each ours: Ctrl is
 * Command, Super Control (plat's keys on macOS). */
static const struct { uint32_t mod; const char *text; } MAC_MOD_SYMBOLS[] = {
    { PLAT_MOD_SUPER, "\xE2\x8C\x83" }, { PLAT_MOD_ALT, "\xE2\x8C\xA5" },
    { PLAT_MOD_SHIFT, "\xE2\x87\xA7" }, { PLAT_MOD_CTRL, "\xE2\x8C\x98" },
};

/* The keys macOS's programs show as arrows. */
static const struct { PlatScancode sc; const char *text; } MAC_KEY_SYMBOLS[] = {
    { PLAT_SCANCODE_LEFT, "\xE2\x86\x90" }, { PLAT_SCANCODE_RIGHT, "\xE2\x86\x92" },
    { PLAT_SCANCODE_UP, "\xE2\x86\x91" },   { PLAT_SCANCODE_DOWN, "\xE2\x86\x93" },
};

void UICommandTable::shortcutLabel(UIShortcut shortcut, CoreStrBuf *out, bool mac)
{
    size_t i;

    if (!mac) {
        formatShortcut(shortcut, out);
        return;
    }
    if (shortcut.empty()) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(MAC_MOD_SYMBOLS); i++) {
        if (shortcut.modifiers & MAC_MOD_SYMBOLS[i].mod) {
            core_strbuf_append_cstr(out, MAC_MOD_SYMBOLS[i].text);
        }
    }
    if (!PLAT_KEY_IS_CHAR(shortcut.key)) {
        PlatScancode sc = static_cast<PlatScancode>(shortcut.key & ~PLAT_KEY_SPECIAL);
        for (i = 0; i < CORE_ARRAY_COUNT(MAC_KEY_SYMBOLS); i++) {
            if (MAC_KEY_SYMBOLS[i].sc == sc) {
                core_strbuf_append_cstr(out, MAC_KEY_SYMBOLS[i].text);
                return;
            }
        }
    }
    formatShortcut(UIShortcut(shortcut.key, 0), out);   /* the key, as files name it */
}

bool UICommandTable::parseShortcut(const char *text, UIShortcut *out)
{
    uint32_t mods = 0;
    size_t   i;
    bool     more = true;
    int      sc;

    *out = UIShortcut();
    if (!text || !text[0]) {
        return true;   /* none */
    }
    while (more) {   /* the modifiers, any case, in any order */
        more = false;
        for (i = 0; i < CORE_ARRAY_COUNT(MOD_NAMES); i++) {
            size_t n = strlen(MOD_NAMES[i].text);
            if (sameAscii(text, MOD_NAMES[i].text, n) && text[n]) {
                mods |= MOD_NAMES[i].mod;
                text += n;
                more = true;
            }
        }
    }
    if (text[0] && !text[1] && (unsigned char)text[0] > ' ' && (unsigned char)text[0] < 0x7F) {
        uint32_t cp = (unsigned char)text[0];
        *out = UIShortcut(cp >= 'A' && cp <= 'Z' ? cp + 32 : cp, mods);
        return true;
    }
    for (sc = 1; sc < PLAT_SCANCODE_COUNT; sc++) {
        const char *name = keyName(static_cast<PlatScancode>(sc));
        if (name && name[0] && sameAscii(name, text, (size_t)-1)) {
            *out = UIShortcut(PLAT_KEY_FROM_SCANCODE(sc), mods);
            return true;
        }
    }
    return false;
}

int UICommandTable::count() const
{
    return (int)_entries.count;
}

UICommandId UICommandTable::idAt(int index) const
{
    return UICommandId((*CORE_ARRAY_AT(&_entries, Entry *, (size_t)index))->id.cStr());
}

UIShortcut UICommandTable::defaultShortcut(UICommandId id) const
{
    Entry *e = find(id);
    return e ? e->defaultShortcut : UIShortcut();
}

void UICommandTable::resetShortcuts()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        Entry *e = *CORE_ARRAY_AT(&_entries, Entry *, i);
        e->shortcut = e->defaultShortcut;
    }
}
