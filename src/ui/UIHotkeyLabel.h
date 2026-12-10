/*
 * ui/UIHotkeyLabel.h - A label with an optional hotkey letter (03 §8-9).
 *
 * '&' marks the hotkey letter ("&File"); "&&" is a literal ampersand.
 * Menus, buttons, check boxes and labels show the letter highlighted, and
 * Alt+letter (or the letter alone, see UIWidget) activates them.
 */
#ifndef UI_HOTKEY_LABEL_H
#define UI_HOTKEY_LABEL_H

#include "core/str.h"
#include "ui/UIString.h"

class UIHotkeyLabel {
public:
    UIHotkeyLabel() : _hotkeyIndex(-1), _hotkey(0) {}
    explicit UIHotkeyLabel(const char *marked);

    void set(const char *marked);
    const UIString &text() const { return _text; }       /* without the marks */
    int      hotkeyIndex() const { return _hotkeyIndex; }  /* code point index, -1 = none */
    uint32_t hotkey() const { return _hotkey; }             /* lowercase code point, 0 = none */

    /* The case folding used for hotkeys and letter shortcuts (ASCII and
     * Latin-1 capitals to lowercase), so every comparison agrees. */
    static uint32_t fold(uint32_t cp);
    /* Appends `text` to `out` with every '&' made literal ("&&"): a name as a label. */
    static void     appendEscaped(const char *text, CoreStrBuf *out);

private:
    UIString _text;
    int      _hotkeyIndex;
    uint32_t _hotkey;
};

#endif /* UI_HOTKEY_LABEL_H */
