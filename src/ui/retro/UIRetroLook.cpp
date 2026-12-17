#include "ui/retro/UIRetroLook.h"

#include "core/str.h"
#include "ui/UIWrappedText.h"
#include "ui/retro/UIRetroIcons.h"

#include <limits.h>
#include <string.h>

/* Box-drawing characters for one frame style. */
struct FrameChars {
    uint32_t h, v, topLeft, topRight, bottomLeft, bottomRight;
};

static const FrameChars SINGLE = { 0x2500, 0x2502, 0x250C, 0x2510, 0x2514, 0x2518 };
static const FrameChars DOUBLE = { 0x2550, 0x2551, 0x2554, 0x2557, 0x255A, 0x255D };

/* Positions of the frame buttons on the top row: "[■]" at the left, "[↑]"
 * at the right (Turbo Vision layout). */
enum { CLOSE_X = 2, BUTTON_WIDTH = 3, ZOOM_FROM_RIGHT = 5 };

/* Colors of painted text. `over` keeps the background already painted
 * (text on a dialog), so `bg` is then unused. */
struct Ink {
    UIColor fg;
    UIColor bg;
    bool    over;

    Ink(UIColor f, UIColor b) : fg(f), bg(b), over(false) {}
    static Ink onParent(UIColor f)
    {
        Ink ink(f, 0);
        ink.over = true;
        return ink;
    }
};

static void putInk(UICellPainter &p, int x, int y, uint32_t cp, UIColor fg, const Ink &ink)
{
    if (ink.over) {
        p.putOver(x, y, cp, fg);
    } else {
        p.put(x, y, cp, fg, ink.bg);
    }
}

/* The same with an icon of the look's (UIRetroIcons). */
static void putIconInk(UICellPainter &p, int x, int y, const UIMask &icon, const Ink &ink)
{
    if (ink.over) {
        p.putIconOver(x, y, icon, ink.fg);
    } else {
        p.putIcon(x, y, icon, ink.fg, ink.bg);
    }
}

/* Draws UTF-8 text from x, at most `maxChars` characters; the character at
 * `hotIndex` (a hotkey letter; -1 = none) gets the `hot` color. Returns the
 * x after the text. */
static int putText(UICellPainter &p, int x, int y, const char *text, size_t len, const Ink &ink,
                   int maxChars, int hotIndex = -1, UIColor hot = 0)
{
    size_t i = 0;
    int n = 0;
    while (i < len && n < maxChars) {
        uint32_t cp;
        i += core_utf8_decode(text + i, len - i, &cp);
        putInk(p, x++, y, cp, n == hotIndex ? hot : ink.fg, ink);
        n++;
    }
    return x;
}

/* Draws the lines of a box around `r` (at least 2 x 2). */
static void drawBox(UICellPainter &p, const UIRect &r, const FrameChars &fc, UIColor line,
                    const Ink &ink)
{
    int x0 = r.x, y0 = r.y, x1 = r.right() - 1, y1 = r.bottom() - 1, x, y;
    for (x = x0 + 1; x < x1; x++) {
        putInk(p, x, y0, fc.h, line, ink);
        putInk(p, x, y1, fc.h, line, ink);
    }
    for (y = y0 + 1; y < y1; y++) {
        putInk(p, x0, y, fc.v, line, ink);
        putInk(p, x1, y, fc.v, line, ink);
    }
    putInk(p, x0, y0, fc.topLeft, line, ink);
    putInk(p, x1, y0, fc.topRight, line, ink);
    putInk(p, x0, y1, fc.bottomLeft, line, ink);
    putInk(p, x1, y1, fc.bottomRight, line, ink);
}

UICellPainter &UIRetroLook::cells(UIPaintContext &ctx)
{
    CORE_ASSERT(ctx.painter->kind() == UI_PAINTER_CELLS);
    return *static_cast<UICellPainter *>(ctx.painter);
}

void UIRetroLook::applyTheme(const UITheme &theme)
{
    _shadow = theme.option(UI_OPTION_SHADOW) != 0;
}

UIRect UIRetroLook::clientRect(const UIRect &frame) const
{
    return UIRect(frame.x + 1, frame.y + 1, CORE_MAX(frame.w - 2, 0), CORE_MAX(frame.h - 2, 0));
}

UISize UIRetroLook::frameSize(const UISize &client) const
{
    return UISize(client.w + 2, client.h + 2);
}

UIFramePart UIRetroLook::framePartAt(const UIRect &frame, const UIFrameInfo &info, int x,
                                     int y) const
{
    if (!frame.contains(x, y)) {
        return UI_FRAME_PART_NONE;
    }
    x -= frame.x;
    y -= frame.y;
    if (y == 0) {
        if (info.closable && x >= CLOSE_X && x < CLOSE_X + BUTTON_WIDTH) {
            return UI_FRAME_PART_CLOSE;
        }
        if (info.zoomable && x >= frame.w - ZOOM_FROM_RIGHT &&
            x < frame.w - ZOOM_FROM_RIGHT + BUTTON_WIDTH) {
            return UI_FRAME_PART_ZOOM;
        }
        return UI_FRAME_PART_TITLE;
    }
    if (x > 0 && y < frame.h - 1 && x < frame.w - 1) {
        return UI_FRAME_PART_CLIENT;
    }
    if (!info.resizable) {
        return UI_FRAME_PART_BORDER;
    }
    if (y == frame.h - 1) {   /* the corners take two cells */
        return x <= 1 ? UI_FRAME_PART_RESIZE_BOTTOM_LEFT
             : x >= frame.w - 2 ? UI_FRAME_PART_RESIZE_BOTTOM_RIGHT
                                : UI_FRAME_PART_RESIZE_BOTTOM;
    }
    return x == 0 ? UI_FRAME_PART_RESIZE_LEFT : UI_FRAME_PART_RESIZE_RIGHT;
}

void UIRetroLook::paintDesktop(UIPaintContext &ctx, const UIRect &area) const
{
    cells(ctx).fillChar(area, 0x2591, ctx.theme->color(UI_ROLE_DESKTOP_FG),
                        ctx.theme->color(UI_ROLE_DESKTOP_BG));   /* ░ */
}

void UIRetroLook::paintShadow(UIPaintContext &ctx, const UIRect &frame) const
{
    UICellPainter &p = cells(ctx);
    UIColor fg = ctx.theme->color(UI_ROLE_SHADOW_FG), bg = ctx.theme->color(UI_ROLE_SHADOW_BG);
    UISize s = shadowSize();
    if (!_shadow) {
        return;
    }
    p.shade(UIRect(frame.right(), frame.y + 1, s.w, frame.h), fg, bg);
    p.shade(UIRect(frame.x + s.w, frame.bottom(), frame.w, s.h), fg, bg);
}

/* Draws a frame button "[c]" at (x, y). */
static void paintFrameButton(UICellPainter &p, int x, int y, uint32_t c, UIColor bracket,
                             UIColor icon, UIColor bg)
{
    p.put(x, y, '[', bracket, bg);
    p.put(x + 1, y, c, icon, bg);
    p.put(x + 2, y, ']', bracket, bg);
}

void UIRetroLook::paintFrame(UIPaintContext &ctx, const UIRect &frame,
                             const UIFrameInfo &info) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    bool dialog = info.kind == UI_FRAME_DIALOG;
    bool active = info.state != UI_FRAME_INACTIVE;
    const FrameChars &fc = active ? DOUBLE : SINGLE;
    UIColor bg = t.color(dialog ? UI_ROLE_DIALOG_BG : UI_ROLE_WINDOW_BG);
    UIColor line = t.color(info.state == UI_FRAME_DRAGGING ? UI_ROLE_FRAME_DRAGGING
                           : dialog                       ? UI_ROLE_DIALOG_FRAME
                           : active                       ? UI_ROLE_FRAME_ACTIVE
                                                          : UI_ROLE_FRAME_INACTIVE);
    UIColor titleFg = dialog ? line : t.color(active ? UI_ROLE_TITLE_ACTIVE
                                                      : UI_ROLE_TITLE_INACTIVE);
    UIColor icon = t.color(UI_ROLE_FRAME_ICON);
    int x0 = frame.x, y0 = frame.y, x1 = frame.right() - 1, y1 = frame.bottom() - 1;
    int x, titleChars, titleRoom, titleX;

    p.fillRect(UIRect(x0 + 1, y0 + 1, frame.w - 2, frame.h - 2), bg);
    drawBox(p, frame, fc, line, Ink(line, bg));

    /* Buttons appear only on the active frame, as in the classic look. */
    if (active && info.closable) {
        paintFrameButton(p, x0 + CLOSE_X, y0,
                         info.pressed == UI_FRAME_PART_CLOSE ? 0x25A1 : 0x25A0, line, icon, bg);
    }
    if (active && info.zoomable) {
        paintFrameButton(p, frame.right() - ZOOM_FROM_RIGHT, y0, info.zoomed ? 0x2195 : 0x2191,
                         line, icon, bg);
    }
    if (active && info.resizable) {
        p.put(x1 - 1, y1, 0x2500, line, bg);   /* "─┘" resize grip, single-line */
        p.put(x1, y1, 0x2518, line, bg);
    }
    if (info.number > 0 && info.number < 10 && frame.w > 12) {
        p.put(frame.right() - ZOOM_FROM_RIGHT - 2, y0, (uint32_t)('0' + info.number), line, bg);
    }

    /* Title centred between the buttons, truncated if needed. */
    titleChars = (int)core_utf8_count(info.title, info.titleLen);
    titleRoom = frame.w - 2 * (CLOSE_X + BUTTON_WIDTH + 2);
    if (titleRoom > 0 && titleChars > 0) {
        int shown = CORE_MIN(titleChars, titleRoom - 2);
        titleX = x0 + (frame.w - shown - 2) / 2;
        p.put(titleX, y0, ' ', titleFg, bg);
        x = putText(p, titleX + 1, y0, info.title, info.titleLen, Ink(titleFg, bg), shown);
        p.put(x, y0, ' ', titleFg, bg);
    }
}

/* ---- Menus and status bar ---------------------------------------------- */

/* Draws a hotkey label from x, at most `maxChars` characters; the hotkey
 * letter gets the `hot` color. Returns the x after the text. */
static int putLabel(UICellPainter &p, int x, int y, const UIHotkeyLabel &label, const Ink &ink,
                    UIColor hot, int maxChars = INT_MAX)
{
    const UIString &text = label.text();
    return putText(p, x, y, text.cStr(), text.length(), ink, maxChars, label.hotkeyIndex(), hot);
}

static int putLabel(UICellPainter &p, int x, int y, const UIHotkeyLabel &label, UIColor fg,
                    UIColor hot, UIColor bg)
{
    return putLabel(p, x, y, label, Ink(fg, bg), hot);
}

int UIRetroLook::menuBarItemWidth(const UIHotkeyLabel &label) const
{
    return (int)label.text().charCount() + 2;   /* " Label " */
}

void UIRetroLook::paintMenuBar(UIPaintContext &ctx, const UIRect &bar,
                               const UIHotkeyLabel *const *labels, int count,
                               int selected) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    int i, x = bar.x + menuBarStart();

    p.fillRect(bar, t.color(UI_ROLE_MENU_BG));
    for (i = 0; i < count; i++) {
        bool sel = i == selected;
        UIColor fg = t.color(sel ? UI_ROLE_MENU_SELECTED_FG : UI_ROLE_MENU_FG);
        UIColor bg = t.color(sel ? UI_ROLE_MENU_SELECTED_BG : UI_ROLE_MENU_BG);
        p.put(x, bar.y, ' ', fg, bg);
        x = putLabel(p, x + 1, bar.y, *labels[i], fg, t.color(UI_ROLE_MENU_HOTKEY), bg);
        p.put(x++, bar.y, ' ', fg, bg);
    }
}

/* Inner layout of a popup row: " Label   Shortcut ►" with one space of
 * padding on each side. */
static int itemContentWidth(const UIMenuItemView &item)
{
    int w = 0;
    if (!item.label) {
        return 0;
    }
    w = (int)item.label->text().charCount();
    if (item.shortcut && item.shortcut[0]) {
        w += 3 + (int)core_utf8_count(item.shortcut, strlen(item.shortcut));
    }
    if (item.submenu) {
        w += 2;
    }
    return w;
}

UISize UIRetroLook::menuPopupSize(const UIMenuItemView *items, int count) const
{
    int i, inner = 0;
    for (i = 0; i < count; i++) {
        inner = CORE_MAX(inner, itemContentWidth(items[i]));
    }
    return UISize(inner + 4, count + 2);   /* frame (2) + padding (2) */
}

int UIRetroLook::menuPopupItemAt(const UIMenuItemView *items, int count, int y) const
{
    CORE_UNUSED(items);
    return (y >= 1 && y <= count) ? y - 1 : -1;
}

void UIRetroLook::paintMenuPopup(UIPaintContext &ctx, const UIRect &frame,
                                 const UIMenuItemView *items, int count, int selected) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(UI_ROLE_MENU_FG), bg = t.color(UI_ROLE_MENU_BG);
    int x0 = frame.x, x1 = frame.right() - 1, i, x;

    paintShadow(ctx, frame);
    p.fillRect(frame, bg);
    for (x = x0 + 1; x < x1; x++) {
        p.put(x, frame.y, SINGLE.h, fg, bg);
        p.put(x, frame.bottom() - 1, SINGLE.h, fg, bg);
    }
    p.put(x0, frame.y, SINGLE.topLeft, fg, bg);
    p.put(x1, frame.y, SINGLE.topRight, fg, bg);
    p.put(x0, frame.bottom() - 1, SINGLE.bottomLeft, fg, bg);
    p.put(x1, frame.bottom() - 1, SINGLE.bottomRight, fg, bg);

    for (i = 0; i < count; i++) {
        const UIMenuItemView &it = items[i];
        int y = frame.y + menuPopupItemY(items, i);
        bool sel = i == selected && it.label;
        UIColor ifg = t.color(!it.enabled ? UI_ROLE_MENU_DISABLED
                              : sel       ? UI_ROLE_MENU_SELECTED_FG
                                          : UI_ROLE_MENU_FG);
        UIColor ibg = t.color(sel ? UI_ROLE_MENU_SELECTED_BG : UI_ROLE_MENU_BG);

        p.put(x0, y, it.label ? SINGLE.v : 0x251C, fg, bg);   /* │ or ├ */
        p.put(x1, y, it.label ? SINGLE.v : 0x2524, fg, bg);   /* │ or ┤ */
        if (!it.label) {
            for (x = x0 + 1; x < x1; x++) {
                p.put(x, y, SINGLE.h, fg, bg);
            }
            continue;
        }
        p.fillRect(UIRect(x0 + 1, y, frame.w - 2, 1), ibg);
        if (it.checked) {
            p.put(x0 + 1, y, 0x2713, ifg, ibg);   /* ✓ in the padding */
        }
        putLabel(p, x0 + 2, y, *it.label, ifg,
                 it.enabled ? t.color(UI_ROLE_MENU_HOTKEY) : ifg, ibg);
        if (it.submenu) {
            p.put(x1 - 2, y, 0x25BA, ifg, ibg);   /* ► */
        } else if (it.shortcut && it.shortcut[0]) {
            size_t len = strlen(it.shortcut);
            p.drawText(x1 - 1 - (int)core_utf8_count(it.shortcut, len), y, it.shortcut, len, ifg,
                       ibg);
        }
    }
}

int UIRetroLook::statusItemWidth(const UIStatusItemView &item) const
{
    /* " Key Label " */
    return (int)core_utf8_count(item.key, strlen(item.key)) + (int)item.label->text().charCount() +
           3;
}

void UIRetroLook::paintStatusBar(UIPaintContext &ctx, const UIRect &bar,
                                 const UIStatusItemView *items, int count,
                                 int pressed) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    int i, x = bar.x + statusBarStart();

    p.fillRect(bar, t.color(UI_ROLE_STATUS_BG));
    for (i = 0; i < count; i++) {
        const UIStatusItemView &it = items[i];
        bool sel = i == pressed;
        UIColor fg = t.color(!it.enabled ? UI_ROLE_MENU_DISABLED
                             : sel       ? UI_ROLE_MENU_SELECTED_FG
                                         : UI_ROLE_STATUS_FG);
        UIColor bg = t.color(sel ? UI_ROLE_MENU_SELECTED_BG : UI_ROLE_STATUS_BG);
        UIColor key = it.enabled ? t.color(UI_ROLE_STATUS_HOTKEY) : fg;
        size_t keyLen = strlen(it.key);

        p.put(x, bar.y, ' ', fg, bg);
        x = p.drawText(x + 1, bar.y, it.key, keyLen, key, bg);
        p.put(x, bar.y, ' ', fg, bg);
        x = p.drawText(x + 1, bar.y, it.label->text().cStr(), it.label->text().length(), fg,
                       bg);
        p.put(x++, bar.y, ' ', fg, bg);
    }
}

/* ---- Controls ---------------------------------------------------------- */

/* Characters of the controls (Turbo Vision shapes). */
enum {
    HALF_LOWER = 0x2584,   /* ▄ button shadow, right of the face */
    HALF_UPPER = 0x2580,   /* ▀ button shadow, under the face */
    FULL_BLOCK = 0x2588,   /* █ */
    LEFT_HALF = 0x258C,    /* ▌ */
    LIGHT_SHADE = 0x2591,  /* ░ */
    MEDIUM_SHADE = 0x2592, /* ▒ scroll bar track, as in Turbo Vision */
    SQUARE = 0x25A0,       /* ■ */
    BULLET = 0x2022,       /* • */
    UP = 0x25B2, DOWN = 0x25BC, LEFT = 0x25C4, RIGHT = 0x25BA
};

/* Cells: controls of a group side by side keep one column apart and sit on
 * consecutive lines, as in Turbo Vision; groups keep a blank line. */
UISize UIRetroLook::spacing(UISpacing kind) const
{
    static const UISize GAPS[] = { UISize(0, 0), UISize(1, 0), UISize(2, 1) };   /* by kind */
    return GAPS[kind];
}

/* ---- Toolbar: a row under the menu bar, each command its icon (a cell) ------------- */

int UIRetroLook::toolItemWidth(const UIToolItemView &item) const
{
    return item.separator        ? 1                                       /* │ */
         : item.widget > 0       ? item.widget + 2                         /* a blank each side */
         : UIRetroIcons::mask(item.icon) ? 3                               /* " ► " */
                                 : (int)core_utf8_count(item.text, item.len) + 2;
}

void UIRetroLook::paintToolBar(UIPaintContext &ctx, const UIRect &bar,
                               const UIToolItemView *items, int count, int pressed,
                               bool more) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor        bg = t.color(UI_ROLE_MENU_BG);
    int            x = bar.x + toolBarStart();

    p.fillRect(bar, bg);
    for (int i = 0; i < count; i++) {
        const UIToolItemView &it = items[i];
        int                   w = toolItemWidth(it);
        bool                  sel = i == pressed;
        UIColor fg = t.color(!it.enabled ? UI_ROLE_MENU_DISABLED
                             : sel       ? UI_ROLE_MENU_SELECTED_FG
                                         : UI_ROLE_MENU_FG);
        UIColor ibg = t.color(sel ? UI_ROLE_MENU_SELECTED_BG : UI_ROLE_MENU_BG);
        if (it.separator) {
            p.put(x, bar.y, SINGLE.v, t.color(UI_ROLE_MENU_DISABLED), bg);
        } else if (it.widget == 0) {
            p.fillRect(UIRect(x, bar.y, w, 1), ibg);
            if (const UIMask *icon = UIRetroIcons::mask(it.icon)) {
                p.putIcon(x + 1, bar.y, *icon, fg, ibg);
            } else {
                p.drawText(x + 1, bar.y, it.text, it.len, fg, ibg);
            }
        }
        x += w;
    }
    if (more) {
        int  mx = bar.right() - toolBarMoreWidth();
        bool sel = pressed == count;
        UIColor fg = t.color(sel ? UI_ROLE_MENU_SELECTED_FG : UI_ROLE_MENU_FG);
        UIColor mbg = t.color(sel ? UI_ROLE_MENU_SELECTED_BG : UI_ROLE_MENU_BG);
        p.fillRect(UIRect(mx, bar.y, toolBarMoreWidth(), 1), mbg);
        p.put(mx + 1, bar.y, 0x00BB, fg, mbg);   /* » */
    }
}

UISize UIRetroLook::buttonSize(const UIButtonView &view) const
{
    int chars = UIRetroIcons::mask(view.icon) ? 1 : (int)view.label->text().charCount();
    return view.kind == UI_BUTTON_PUSH ? UISize(chars + 5, 2)   /* "  OK  " + shadow */
                                       : UISize(chars + 2, 1);  /* " OK " */
}

UISize UIRetroLook::checkSize(const UICheckView &view) const
{
    return UISize((int)view.label->text().charCount() + 6, 1);   /* " [X] Label " */
}

UISize UIRetroLook::labelSize(const UILabelView &view) const
{
    /* an icon: its cell and a blank before what follows */
    return UISize(UIRetroIcons::mask(view.icon) ? 2 : (int)view.label->text().charCount(), 1);
}

UIRect UIRetroLook::panelClientRect(const UIRect &panel) const
{
    return clientRect(panel);
}

UIRect UIRetroLook::textInputTextRect(const UIRect &input) const
{
    /* One cell at each side for the ◄ ► scroll marks. */
    return UIRect(input.x + 1, input.y, CORE_MAX(input.w - 2, 0), CORE_MIN(input.h, 1));
}

void UIRetroLook::paintButton(UIPaintContext &ctx, const UIRect &r,
                              const UIButtonView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    int chars = (int)view.label->text().charCount();
    UIColor fg = t.color(!st.enabled      ? UI_ROLE_BUTTON_DISABLED
                         : st.focused     ? UI_ROLE_BUTTON_FOCUSED_FG
                         : view.isDefault ? UI_ROLE_BUTTON_DEFAULT_FG
                                          : UI_ROLE_BUTTON_FG);
    UIColor hot = st.enabled ? t.color(UI_ROLE_BUTTON_HOTKEY) : fg;
    int x;

    if (view.kind == UI_BUTTON_TEXT) {
        bool lit = st.enabled && (st.focused || st.pressed);
        Ink ink = lit ? Ink(t.color(UI_ROLE_BUTTON_FOCUSED_FG), t.color(UI_ROLE_BUTTON_BG))
                      : Ink::onParent(t.color(!st.enabled    ? UI_ROLE_LABEL_DISABLED
                                              : view.onDialog ? UI_ROLE_LABEL_FG
                                                              : UI_ROLE_WINDOW_FG));
        for (x = r.x; x < r.right(); x++) {
            putInk(p, x, r.y, ' ', ink.fg, ink);
        }
        if (const UIMask *icon = UIRetroIcons::mask(view.icon)) {
            putIconInk(p, r.x + (r.w - 1) / 2, r.y, *icon, ink);
            return;
        }
        putLabel(p, r.x + (r.w - chars) / 2, r.y, *view.label, ink,
                 st.enabled ? t.color(UI_ROLE_LABEL_HOTKEY) : ink.fg, r.w);
        return;
    }

    {
        /* Face one cell narrower than the widget; pressed, it moves right
         * over its shadow. */
        int faceW = CORE_MAX(r.w - 1, 0);
        int faceX = r.x + (st.pressed ? 1 : 0);
        UIColor shadow = t.color(UI_ROLE_BUTTON_SHADOW);

        p.fillRect(UIRect(faceX, r.y, faceW, 1), t.color(UI_ROLE_BUTTON_BG));
        putLabel(p, faceX + (faceW - chars) / 2, r.y, *view.label,
                 Ink(fg, t.color(UI_ROLE_BUTTON_BG)), hot, faceW);
        if (st.pressed) {
            p.putOver(r.x, r.y, ' ', shadow);
            for (x = r.x; x < r.right(); x++) {
                p.putOver(x, r.y + 1, ' ', shadow);
            }
        } else {
            p.putOver(r.x + faceW, r.y, HALF_LOWER, shadow);
            p.putOver(r.x, r.y + 1, ' ', shadow);
            for (x = r.x + 1; x < r.right(); x++) {
                p.putOver(x, r.y + 1, HALF_UPPER, shadow);
            }
        }
    }
}

void UIRetroLook::paintCheck(UIPaintContext &ctx, const UIRect &r, const UICheckView &view) const
{
    static const uint32_t MARKS[] = { ' ', 'X', '-' };   /* by UICheckState */
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIColor bg = t.color(UI_ROLE_CLUSTER_BG);
    UIColor fg = t.color(!st.enabled  ? UI_ROLE_CLUSTER_DISABLED
                         : st.focused ? UI_ROLE_CLUSTER_FOCUSED_FG
                                      : UI_ROLE_CLUSTER_FG);
    uint32_t mark = view.radio ? (view.check == UI_CHECK_ON ? (uint32_t)BULLET : ' ')
                               : MARKS[view.check];

    p.fillRect(r, bg);
    p.put(r.x + 1, r.y, view.radio ? '(' : '[', fg, bg);
    p.put(r.x + 2, r.y, mark, fg, bg);
    p.put(r.x + 3, r.y, view.radio ? ')' : ']', fg, bg);
    putLabel(p, r.x + 5, r.y, *view.label, Ink(fg, bg),
             st.enabled ? t.color(UI_ROLE_CLUSTER_HOTKEY) : fg, CORE_MAX(r.w - 5, 0));
}

void UIRetroLook::paintLabel(UIPaintContext &ctx, const UIRect &r, const UILabelView &view) const
{
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(!view.enabled   ? UI_ROLE_LABEL_DISABLED
                         : view.onDialog ? UI_ROLE_LABEL_FG
                                         : UI_ROLE_WINDOW_FG);
    if (const UIMask *icon = UIRetroIcons::mask(view.icon)) {
        putIconInk(cells(ctx), r.x, r.y, *icon, Ink::onParent(fg));
        return;
    }
    putLabel(cells(ctx), r.x, r.y, *view.label, Ink::onParent(fg),
             view.enabled ? t.color(UI_ROLE_LABEL_HOTKEY) : fg, r.w);
}

void UIRetroLook::paintText(UIPaintContext &ctx, const UIRect &r, const UITextView &view) const
{
    UIColor fg = ctx.theme->color(!view.enabled   ? UI_ROLE_LABEL_DISABLED
                                  : view.onDialog ? UI_ROLE_LABEL_FG
                                                  : UI_ROLE_WINDOW_FG);
    putText(cells(ctx), r.x, r.y, view.text, view.len, Ink::onParent(fg), r.w);
}

void UIRetroLook::paintPanel(UIPaintContext &ctx, const UIRect &r, const UIPanelView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor line = t.color(view.enabled ? UI_ROLE_PANEL_FRAME : UI_ROLE_LABEL_DISABLED);
    UIColor title = t.color(view.enabled ? UI_ROLE_PANEL_TITLE : UI_ROLE_LABEL_DISABLED);
    int x0 = r.x, y0 = r.y, x;

    if (r.w < 2 || r.h < 2) {
        return;
    }
    drawBox(p, r, SINGLE, line, Ink::onParent(line));
    if (view.titleLen > 0 && r.w > 6) {
        /* " Title " from the third column, truncated to the frame. */
        p.putOver(x0 + 2, y0, ' ', title);
        x = putText(p, x0 + 3, y0, view.title, view.titleLen, Ink::onParent(title), r.w - 6);
        p.putOver(x, y0, ' ', title);
    }
}

void UIRetroLook::paintControlBar(UIPaintContext &ctx, const UIRect &r) const
{
    cells(ctx).fillRect(r, ctx.theme->color(UI_ROLE_DIALOG_BG));
}

void UIRetroLook::paintTextInput(UIPaintContext &ctx, const UIRect &r,
                                 const UITextInputView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIRect text = textInputTextRect(r);
    UIColor bg = t.color(UI_ROLE_INPUT_BG);
    UIColor fg = t.color(st.enabled ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED);
    UIColor arrow = t.color(UI_ROLE_INPUT_ARROW);
    size_t i = 0;
    int n = 0, x;

    p.fillChar(r, ' ', fg, bg);   /* real fg: the block cursor inverts it */
    while (i < view.len && n < view.first + text.w) {
        uint32_t cp;
        i += core_utf8_decode(view.text + i, view.len - i, &cp);
        if (n >= view.first) {
            bool sel = st.focused && n >= view.selBegin && n < view.selEnd;
            x = text.x + n - view.first;
            if (sel) {
                p.put(x, text.y, cp, t.color(UI_ROLE_INPUT_SELECTED_FG),
                      t.color(UI_ROLE_INPUT_SELECTED_BG));
            } else {
                p.put(x, text.y, cp, fg, bg);
            }
        }
        n++;
    }
    if (view.first > 0) {
        p.put(r.x, r.y, LEFT, arrow, bg);
    }
    if (i < view.len) {
        p.put(r.right() - 1, r.y, RIGHT, arrow, bg);
    }
    if (st.focused && view.cursor >= view.first && view.cursor - view.first < text.w) {
        p.invert(text.x + view.cursor - view.first, text.y);   /* block cursor */
    }
}

void UIRetroLook::paintScrollBar(UIPaintContext &ctx, const UIRect &r,
                                 const UIScrollBarView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(UI_ROLE_SCROLLBAR_FG), bg = t.color(UI_ROLE_SCROLLBAR_BG);
    UIColor thumbFg = t.color(UI_ROLE_SCROLLBAR_THUMB);
    bool vertical = view.orientation == UI_VERTICAL;
    int len = vertical ? r.h : r.w, i;

    for (i = 0; i < len; i++) {
        bool thumb = view.thumbLen > 0 && i >= view.thumbPos &&
                     i < view.thumbPos + view.thumbLen;
        uint32_t ch = i == 0         ? (vertical ? UP : LEFT)
                    : i == len - 1   ? (vertical ? DOWN : RIGHT)
                    : thumb          ? (view.thumbLen > 1 ? FULL_BLOCK : SQUARE)
                                     : MEDIUM_SHADE;
        bool lit = (i == 0 && view.pressed == UI_SCROLL_BACK_ARROW) ||
                   (i == len - 1 && view.pressed == UI_SCROLL_FWD_ARROW);
        int x = vertical ? r.x : r.x + i, y = vertical ? r.y + i : r.y;
        bool onThumb = thumb && i > 0 && i < len - 1;
        p.put(x, y, ch, lit ? bg : onThumb ? thumbFg : fg, lit ? fg : bg);
    }
}

/* A scroll bar's track and a block for the thumb, brighter while focused. */
void UIRetroLook::paintSlider(UIPaintContext &ctx, const UIRect &r,
                              const UISliderView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(UI_ROLE_SCROLLBAR_FG), bg = t.color(UI_ROLE_SCROLLBAR_BG);
    UIColor thumb = t.color(!view.state.enabled ? UI_ROLE_LABEL_DISABLED
                            : view.state.focused ? UI_ROLE_CLUSTER_FOCUSED_FG
                                                 : UI_ROLE_SCROLLBAR_THUMB);
    int at = (r.w - 1) * CORE_CLAMP(view.permille, 0, 1000) / 1000, i;
    for (i = 0; i < r.w; i++) {
        bool on = i == at;
        p.put(r.x + i, r.y, on ? FULL_BLOCK : MEDIUM_SHADE, on ? thumb : fg, bg);
    }
}

/* Colors of a list or tree row's text: the selection shows brighter
 * while the list has the focus. */
static Ink listRowInk(const UITheme &t, bool selected, bool listFocused, bool enabled)
{
    bool focused = selected && listFocused;
    UIColor bg = t.color(focused    ? UI_ROLE_LIST_FOCUSED_BG
                         : selected ? UI_ROLE_LIST_SELECTED_BG
                                    : UI_ROLE_LIST_BG);
    UIColor fg = t.color(!enabled   ? UI_ROLE_LIST_DISABLED
                         : focused  ? UI_ROLE_LIST_FOCUSED_FG
                         : selected ? UI_ROLE_LIST_SELECTED_FG
                                    : UI_ROLE_LIST_FG);
    return Ink(fg, bg);
}

void UIRetroLook::paintListRow(UIPaintContext &ctx, const UIRect &r,
                               const UIListRowView &view) const
{
    UICellPainter &p = cells(ctx);
    Ink ink = listRowInk(*ctx.theme, view.selected, view.focused, view.enabled);

    const UIMask *mark = UIRetroIcons::mask(view.icon);
    p.fillRect(r, ink.bg);
    putText(p, r.x + 1, r.y, view.text, view.len, ink, r.w - (mark ? 4 : 1));
    if (mark && r.w > 4) {
        putIconInk(p, r.right() - 2, r.y, *mark, ink);
    }
}

void UIRetroLook::paintListEmpty(UIPaintContext &ctx, const UIRect &r, bool enabled) const
{
    CORE_UNUSED(enabled);   /* an empty area looks the same */
    cells(ctx).fillRect(r, ctx.theme->color(UI_ROLE_LIST_BG));
}

void UIRetroLook::paintProgressBar(UIPaintContext &ctx, const UIRect &r,
                                   const UIProgressView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(view.enabled ? UI_ROLE_PROGRESS_FG : UI_ROLE_LABEL_DISABLED);
    UIColor bg = t.color(UI_ROLE_PROGRESS_BG);
    int halves = view.permille * 2 * r.w / 1000;   /* resolution: half a cell */
    int full = halves / 2, i, y;

    for (y = r.y; y < r.bottom(); y++) {
        for (i = 0; i < r.w; i++) {
            uint32_t ch = i < full ? FULL_BLOCK
                        : (i == full && (halves & 1)) ? LEFT_HALF
                                                      : LIGHT_SHADE;
            p.put(r.x + i, y, ch, fg, bg);
        }
    }
    if (view.showText && r.h > 0) {
        CoreStrBuf text;
        int x, n = 0;
        size_t k;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%d%%", view.permille / 10);
        x = (r.w - (int)text.len) / 2;
        for (k = 0; k < text.len; k++, n++) {
            bool onBar = x + n < full;   /* text over the filled part is inverted */
            p.put(r.x + x + n, r.y + r.h / 2, (uint8_t)core_strbuf_cstr(&text)[k],
                  onBar ? bg : fg, onBar ? fg : bg);
        }
        core_strbuf_fini(&text);
    }
}

/* Like a text field; with the focus the whole field shows selected, as the
 * text of a focused input does. */
void UIRetroLook::paintComboField(UIPaintContext &ctx, const UIRect &r,
                                  const UIComboView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIRect text = textInputTextRect(r);
    UIColor bg = t.color(st.focused ? UI_ROLE_INPUT_SELECTED_BG : UI_ROLE_INPUT_BG);
    UIColor fg = t.color(!st.enabled  ? UI_ROLE_INPUT_DISABLED
                         : st.focused ? UI_ROLE_INPUT_SELECTED_FG
                                      : UI_ROLE_INPUT_FG);

    p.fillChar(r, ' ', fg, bg);
    putText(p, text.x, text.y, view.text, view.len, Ink(fg, bg), text.w);
}

/* Drawn like a scroll bar arrow, lit while the list is open. */
void UIRetroLook::paintComboArrow(UIPaintContext &ctx, const UIRect &r,
                                  const UIComboView &view) const
{
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(UI_ROLE_SCROLLBAR_FG), bg = t.color(UI_ROLE_SCROLLBAR_BG);
    cells(ctx).put(r.x, r.y, DOWN, view.open ? bg : fg, view.open ? fg : bg);
}

/* ---- Trees, text areas, tabs ------------------------------------------- */

/* "│ ├─+ Text": a guide per ancestor level that goes on, the connector to
 * the parent's line, the expander (+ collapsed, - expanded, ─ leaf), then
 * the text. Top-level rows have no connector. */
/* A completion row: " b name tail  detail " (badge, name, its tail, a
 * gap of COMPLETION_GAP cells, the detail). */
enum { COMPLETION_GAP = 2 };

int UIRetroLook::completionRowWidth(int textChars, int detailChars) const
{
    return 4 + textChars + (detailChars > 0 ? COMPLETION_GAP + detailChars : 0);
}

void UIRetroLook::paintCompletionRow(UIPaintContext &ctx, const UIRect &r,
                                     const UICompletionRowView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    Ink ink = listRowInk(t, view.selected, view.focused, view.enabled);
    Ink kind(view.selected ? ink.fg : t.color(view.role), ink.bg);
    Ink dim(view.selected ? ink.fg : t.color(UI_ROLE_LIST_DISABLED), ink.bg);
    int x = r.x + 1, right = r.right() - 1;
    int detail = (int)core_utf8_count(view.detail, view.detailLen);
    int textEnd = detail > 0 ? right - detail - COMPLETION_GAP : right;

    p.fillRect(r, ink.bg);
    if (view.badge) {
        putInk(p, x, r.y, view.badge, kind.fg, kind);
    }
    x += 2;
    x = putText(p, x, r.y, view.label, view.labelLen, kind, CORE_MAX(textEnd - x, 0));
    x = putText(p, x, r.y, view.tail, view.tailLen, dim, CORE_MAX(textEnd - x, 0));
    if (detail > 0) {
        int dx = CORE_MAX(right - detail, x + COMPLETION_GAP);
        putText(p, dx, r.y, view.detail, view.detailLen, dim, CORE_MAX(right - dx, 0));
    }
}

/* After the expander and a blank: "+ name"; a badge and a blank before it: "+ f name". */
int UIRetroLook::treeTextX(const UITreeRowView &view) const
{
    return treeExpanderX(view.depth) + 2 + (view.badge ? 2 : 0);
}

void UIRetroLook::paintTreeRow(UIPaintContext &ctx, const UIRect &r,
                               const UITreeRowView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    Ink lines = listRowInk(t, false, view.focused, view.enabled);
    Ink text = listRowInk(t, view.selected, view.focused, view.enabled);
    UIColor fg = lines.fg, bg = lines.bg;
    int mark = r.x + treeExpanderX(view.depth), k;
    uint32_t expander = view.expandable ? (view.expanded ? '-' : '+')
                      : view.depth > 0  ? SINGLE.h
                                        : ' ';

    p.fillRect(UIRect(r.x, r.y, CORE_MIN(mark + 1 - r.x, r.w), 1), bg);
    for (k = 1; k < view.depth && k < 32; k++) {
        if (view.guides & (1u << k)) {
            p.put(r.x + treeExpanderX(k - 1), r.y, SINGLE.v, fg, bg);
        }
    }
    if (view.depth > 0) {
        p.put(mark - 2, r.y, view.last ? SINGLE.bottomLeft : 0x251C, fg, bg);   /* └ ├ */
        p.put(mark - 1, r.y, SINGLE.h, fg, bg);
    }
    p.put(mark, r.y, expander, fg, bg);
    if (mark + 1 < r.right()) {
        int x = mark + 2;
        p.fillRect(UIRect(mark + 1, r.y, r.right() - mark - 1, 1), text.bg);
        if (view.badge && x + 2 < r.right()) {   /* "f name", as a completion row's */
            Ink kind(view.selected && view.focused ? text.fg : t.color(view.badgeRole), text.bg);
            putInk(p, x, r.y, view.badge, kind.fg, kind);
        }
        x = r.x + treeTextX(view);
        x = putText(p, x, r.y, view.text, view.accentFrom, text, r.right() - x);
        if (!(view.selected && view.focused)) {
            text.fg = t.color(view.accent);
        }
        putText(p, x, r.y, view.text + view.accentFrom, view.len - view.accentFrom, text,
                r.right() - x);
    }
}

/* The color of a problem's text at column `c` (the worst problem's there); false: none. */
static bool problemInk(const UITextLineView &view, int c, UIRole *role)
{
    int worst = -1;
    for (int k = 0; k < view.problemCount && view.problems[k].begin <= c; k++) {
        if (c < view.problems[k].end && (int)view.problems[k].severity > worst) {
            worst = view.problems[k].severity;
        }
    }
    if (worst >= 0) {
        *role = uiProblemRole((UIProblemSeverity)worst);
    }
    return worst >= 0;
}

/* Whether `c` is one of the `count` columns of `list`. */
static bool hasColumn(const int *list, int count, int c)
{
    for (int i = 0; i < count; i++) {
        if (list[i] == c) {
            return true;
        }
    }
    return false;
}

/* Problems color their text: a text-mode cell has no underline. Guides
 * (indentation, the right margin) are a line drawn in a blank cell. */
void UIRetroLook::paintTextLine(UIPaintContext &ctx, const UIRect &r,
                                const UITextLineView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIColor bg = t.color(view.bg), fg = t.color(view.fg);
    UIColor selFg = t.color(view.selFg), selBg = t.color(view.selBg);
    int i;

    UIColor match = t.color(UI_ROLE_EDITOR_MATCH_BG), brace = t.color(UI_ROLE_EDITOR_BRACE_BG);
    int k = 0;

    for (i = 0; i < r.w; i++) {
        int c = view.first + i;
        uint32_t cp = c < view.len ? view.chars[c] : ' ';
        bool sel = uiTextLineSelected(view, c);
        while (k < view.markCount && view.marks[2 * k + 1] <= c) {
            k++;
        }
        UIColor ink = view.colors && c < view.len ? t.color(view.colors[c]) : fg;
        UIColor back = k < view.markCount && view.marks[2 * k] <= c ? match : bg;
        UIRole  problem;
        if (problemInk(view, c, &problem)) {
            ink = t.color(problem);
        }
        if (hasColumn(view.braces, view.braceCount, c)) {
            back = brace;
        }
        if (!sel && cp == ' ' && hasColumn(view.guides, view.guideCount, c)) {
            cp = SINGLE.v;
            ink = t.color(UI_ROLE_EDITOR_INDENT_GUIDE);
        } else if (!sel && cp == ' ' && c == view.margin) {
            cp = SINGLE.v;
            ink = t.color(UI_ROLE_EDITOR_MARGIN);
        }
        p.put(r.x + i, r.y, cp, sel ? selFg : ink, sel ? selBg : back);
    }
    for (i = 0; st.focused && i < view.cursorCount; i++) {
        int cursor = view.cursors[i];
        if (cursor >= view.first && cursor - view.first < r.w) {
            p.invert(r.x + cursor - view.first, r.y);   /* block cursor */
        }
    }
}

/* A cell of marks, the numbers, the fold markers' cell before the text. */
int UIRetroLook::gutterWidth(int digits, int noteChars) const
{
    return digits + 2 + (noteChars > 0 ? noteChars + 1 : 0);
}

int UIRetroLook::gutterMarkWidth() const
{
    return 1;
}

int UIRetroLook::gutterFoldWidth() const
{
    return 1;
}

/* One cell for the marks: a breakpoint's. The stop has no arrow (as Borland
 * C++'s): its line's colors show it, and the breakpoint stays seen. A fold
 * marker is '▼' (a block that folds) or '►' (folded), as the modern look's
 * chevrons. */
void UIRetroLook::paintGutterRow(UIPaintContext &ctx, const UIRect &r,
                                 const UIGutterRowView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor bg = t.color(UI_ROLE_GUTTER_BG);
    UIColor fg = t.color(view.current ? UI_ROLE_GUTTER_CURRENT : UI_ROLE_GUTTER_FG);
    int notes = view.noteChars > 0 ? view.noteChars + 1 : 0;
    int x = r.right() - 2 - notes, n = view.number;

    p.fillChar(r, ' ', fg, bg);
    if (notes > 0) {   /* the notes' column in its colors, a note right-aligned (ASCII) */
        UIColor nbg = t.color(UI_ROLE_GUTTER_NOTE_BG);
        p.fillChar(UIRect(r.right() - 1 - notes, r.y, notes, 1), ' ', fg, nbg);
        if (view.note != NULL) {
            int w = CORE_MIN((int)strlen(view.note), view.noteChars);
            p.drawText(r.right() - 1 - w, r.y, view.note, (size_t)w,
                       t.color(UI_ROLE_GUTTER_NOTE_FG), nbg);
        }
    }
    for (; n > 0 && x > r.x; n /= 10, x--) {
        p.put(x, r.y, (uint32_t)('0' + n % 10), fg, bg);
    }
    if (view.marks & (UI_GUTTER_BREAKPOINT | UI_GUTTER_BREAKPOINT_UNPLACED)) {
        bool     placed = (view.marks & UI_GUTTER_BREAKPOINT_UNPLACED) == 0;
        uint32_t mark = !placed ? 0x25CB : view.marks & UI_GUTTER_CONDITIONAL ? 0x2666 : 0x25CF;
        UIRole   role = view.marks & UI_GUTTER_NO_SUSPEND ? UI_ROLE_GUTTER_NO_SUSPEND
                                                          : UI_ROLE_GUTTER_BREAKPOINT;
        p.put(r.x, r.y, mark, t.color(role), bg);   /* ○ ♦ ● */
    }
    if (view.fold != UI_GUTTER_FOLD_NONE) {
        p.put(r.right() - 1, r.y, view.fold == UI_GUTTER_FOLD_FOLDED ? 0x25BA : 0x25BC,
              t.color(UI_ROLE_GUTTER_FG), bg);
    }
}

void UIRetroLook::paintScrollCorner(UIPaintContext &ctx, const UIRect &r) const
{
    cells(ctx).fillRect(r, ctx.theme->color(UI_ROLE_SCROLLBAR_BG));
}

UIRect UIRetroLook::tabStripRect(const UIRect &control) const
{
    return UIRect(control.x, control.y, control.w, CORE_MIN(control.h, 1));
}

int UIRetroLook::tabWidth(const UIHotkeyLabel &label) const
{
    return (int)label.text().charCount() + 2;   /* " Label " or "┌Label┐" */
}

UIRect UIRetroLook::tabPageRect(const UIRect &control) const
{
    /* Inside the frame that starts below the strip, a column away from
     * its sides. */
    return UIRect(control.x + 2, control.y + 2, CORE_MAX(control.w - 4, 0),
                  CORE_MAX(control.h - 3, 0));
}

/* The current tab opens into the frame below it:
 *     Uno ┌Dos┐ Tres
 *    ┌────┘   └──────┐
 *    │ page          │
 *    └───────────────┘   */
void UIRetroLook::paintTabControl(UIPaintContext &ctx, const UIRect &r,
                                  const UITabStripView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIColor line = t.color(st.enabled ? UI_ROLE_PANEL_FRAME : UI_ROLE_LABEL_DISABLED);
    UIColor fg = t.color(st.enabled ? UI_ROLE_LABEL_FG : UI_ROLE_LABEL_DISABLED);
    UIColor hot = st.enabled ? t.color(UI_ROLE_LABEL_HOTKEY) : fg;
    int x0 = r.x, x1 = r.right() - 1, top = r.y + 1, x, i;

    if (r.w < 4 || r.h < 3) {
        return;
    }
    drawBox(p, UIRect(x0, top, r.w, r.h - 1), SINGLE, line, Ink::onParent(line));

    x = r.x + tabStripStart();
    for (i = 0; i < view.count; i++) {
        const UIHotkeyLabel &label = *view.labels[i];
        int w = tabWidth(label);
        if (i != view.current) {
            putLabel(p, x + 1, r.y, label, Ink::onParent(fg), hot, w - 2);
        } else {
            bool lit = st.focused && st.enabled;
            Ink ink = lit ? Ink(t.color(UI_ROLE_TAB_FOCUSED_FG), t.color(UI_ROLE_TAB_FOCUSED_BG))
                          : Ink::onParent(st.enabled ? t.color(UI_ROLE_TAB_SELECTED_FG) : fg);
            int k;
            p.putOver(x, r.y, SINGLE.topLeft, line);
            putLabel(p, x + 1, r.y, label, ink, hot, w - 2);
            p.putOver(x + w - 1, r.y, SINGLE.topRight, line);
            p.putOver(x, top, SINGLE.bottomRight, line);
            for (k = x + 1; k < x + w - 1; k++) {
                p.putOver(k, top, ' ', line);
            }
            p.putOver(x + w - 1, top, SINGLE.bottomLeft, line);
        }
        x += w;
    }
    if (view.moreBefore) {
        p.putOver(x0, r.y, LEFT, line);
    }
    if (view.moreAfter) {
        p.putOver(x1, r.y, RIGHT, line);
    }
}

/* ---- Tooltips, splitters --------------------------------------------- */

/* A tooltip: its parts (code, text, footer) one under the other, a line
 * of '─' between them, a cell of room at each side. */
/* A tooltip's image in cells: as a VGA's 8 x 16 cells (the screen's own are scaled from them). */
static UISize tipImage(const UITooltipView &view)
{
    return view.image ? view.image->size(8, 16) : UISize(0, 0);
}

/* The rows of the tooltip's parts, the image's with the text's; *parts how many are shown. */
static int tipRows(const UITooltipView &view, const UITooltipLines &lines, int *parts)
{
    const UIWrappedText *all[3] = { &lines.code, &lines.text, &lines.footer };
    int                  i, rows = 0;
    *parts = 0;
    for (i = 0; i < 3; i++) {
        int n = all[i]->lineCount() + (i == 1 ? tipImage(view).h : 0);
        if (n > 0) {
            rows += n;
            ++*parts;
        }
    }
    return rows;
}

UISize UIRetroLook::tooltipSize(const UITooltipView &view) const
{
    UITooltipLines lines(view, TOOLTIP_CHARS);
    int            parts, rows = tipRows(view, lines, &parts);
    return UISize(CORE_MAX(lines.widest(), tipImage(view).w) + 2,
                  CORE_MAX(rows + CORE_MAX(parts - 1, 0), 1));
}

UISize UIRetroLook::imageSize(const UITooltipImage &image) const
{
    return image.size(8, 16);   /* as a tooltip's */
}

void UIRetroLook::paintImage(UIPaintContext &ctx, const UIRect &r,
                             const UITooltipImage &image) const
{
    UIColor bg = ctx.theme->color(UI_ROLE_DIALOG_BG);
    cells(ctx).fillChar(r, ' ', ctx.theme->color(UI_ROLE_DIALOG_FG), bg);
    if (!image.empty()) {
        UISize s = imageSize(image);
        cells(ctx).drawImage(UIRect(r.x, r.y, s.w, s.h), image.on(bg));
    }
}

void UIRetroLook::paintTooltip(UIPaintContext &ctx, const UIRect &r,
                               const UITooltipView &view) const
{
    UICellPainter       &p = cells(ctx);
    const UITheme       &t = *ctx.theme;
    UIColor              fg = t.color(UI_ROLE_TOOLTIP_FG), bg = t.color(UI_ROLE_TOOLTIP_BG);
    UIColor              em = t.color(UI_ROLE_MENU_HOTKEY);
    UITooltipLines       lines(view, TOOLTIP_CHARS);
    const UIWrappedText *all[3] = { &lines.code, &lines.text, &lines.footer };
    const char          *texts[3] = { view.code, view.text, view.footer };
    UISize               image = tipImage(view);
    int                  y = r.y, k, i, x;
    bool                 first = true;

    p.fillChar(r, ' ', fg, bg);
    for (k = 0; k < 3; k++) {
        if (all[k]->lineCount() == 0 && (k != 1 || image.h == 0)) {
            continue;
        }
        if (!first) {
            for (x = r.x; x < r.right(); x++) {
                p.put(x, y, SINGLE.h, fg, bg);
            }
            y++;
        }
        first = false;
        for (i = 0; i < all[k]->lineCount(); i++, y++) {
            UITextSpan line = all[k]->line(i);
            size_t     at = line.offset, end = line.offset + line.len;
            for (x = r.x + 1; at < end && x < r.right() - 1; x++) {
                uint32_t cp;
                size_t   n = core_utf8_decode(texts[k] + at, end - at, &cp);
                bool     lit = k == 0 && (int)at >= view.emBegin && (int)at < view.emEnd;
                p.put(x, y, cp, lit ? em : fg, bg);
                at += n;
            }
        }
        if (k == 1 && image.h > 0) {   /* the image under the text */
            p.drawImage(UIRect(r.x + 1, y, image.w, image.h), view.image->on(bg));
            y += image.h;
        }
    }
}

/* A single line along the bar, lit while it is focused or dragged (quiet
 * bars take no room, so they are never painted). */
void UIRetroLook::paintSplitter(UIPaintContext &ctx, const UIRect &r,
                                const UISplitterView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    bool across = view.orientation == UI_HORIZONTAL;   /* a column between panes */
    UIColor bg = t.color(view.lined ? UI_ROLE_LIST_BG : UI_ROLE_SPLITTER_BG);
    UIColor fg = t.color(!view.enabled  ? UI_ROLE_LABEL_DISABLED
                         : view.active ? UI_ROLE_SPLITTER_ACTIVE
                         : view.lined  ? UI_ROLE_PANEL_FRAME
                                       : UI_ROLE_SPLITTER_FG);
    p.fillChar(r, across ? SINGLE.v : SINGLE.h, fg, bg);
}

/* "─ Call Stack ───┬─ Variables ───┬─ Watches ──": one line, the bars' joints on it. */
void UIRetroLook::paintSectionHeader(UIPaintContext &ctx, const UIRect &r,
                                     const UISectionHeaderView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor bg = t.color(UI_ROLE_LIST_BG);
    UIColor line = t.color(view.enabled ? UI_ROLE_PANEL_FRAME : UI_ROLE_LABEL_DISABLED);
    UIColor title = t.color(view.enabled ? UI_ROLE_PANEL_TITLE : UI_ROLE_LABEL_DISABLED);
    p.fillChar(r, SINGLE.h, line, bg);
    for (int k = 0; k < view.count; k++) {
        int end = k + 1 < view.count && view.bars[k + 1] >= 0 ? view.bars[k + 1] : r.right();
        if (view.bars[k] >= 0) {
            p.put(view.bars[k], r.y, 0x252C, line, bg);   /* ┬ */
        }
        if (view.titleLens[k] > 0 && end - view.starts[k] > 4) {
            int x = view.starts[k] + 1;
            p.put(x, r.y, ' ', title, bg);
            x = putText(p, x + 1, r.y, view.titles[k], view.titleLens[k], Ink(title, bg),
                        end - x - 2);
            p.put(x, r.y, ' ', title, bg);
        }
    }
}

int UIRetroLook::pathSegmentWidth(const char *text, size_t len) const
{
    return (int)core_utf8_count(text, len);
}

/* "…/home/user/project" on an input field's colors; the part pointed at
 * (or chosen with the keys) shows selected. */
void UIRetroLook::paintPathBar(UIPaintContext &ctx, const UIRect &r,
                               const UIPathBarView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(view.state.enabled ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED);
    UIColor bg = t.color(UI_ROLE_INPUT_BG);
    UIColor arrow = t.color(UI_ROLE_INPUT_ARROW);
    int i;

    p.fillChar(r, ' ', fg, bg);
    if (view.elided) {
        p.put(r.x, r.y, 0x2026, arrow, bg);   /* … */
    }
    for (i = 0; i < view.count; i++) {
        const UIPathSegmentView &sg = view.segments[i];
        bool hot = i == view.hot;
        UIColor sfg = hot ? t.color(UI_ROLE_INPUT_SELECTED_FG) : fg;
        UIColor sbg = hot ? t.color(UI_ROLE_INPUT_SELECTED_BG) : bg;
        putText(p, r.x + sg.x, r.y, sg.text, sg.len, Ink(sfg, sbg), sg.w);
        if (sg.separatorAfter) {
            p.put(r.x + sg.x + sg.w, r.y, '/', arrow, bg);
        }
    }
}

/* ---- Docking ----------------------------------------------------------- */

/* A group (docked or floating) is a frame whose top row holds the tabs
 * from the second column, and the buttons "[≡][■]" (panel menu, hide) at
 * its right end:
 *     ╔ Project  Symbols ═════[≡][■]╗
 *     ║ panel                       ║
 *     ╚═════════════════════════════╝ */
enum { DOCK_HIDE_FROM_RIGHT = 4, DOCK_MENU_FROM_RIGHT = 7, DOCK_LIST_FROM_RIGHT = 10 };

UIRect UIRetroLook::dockStripRect(const UIRect &group, bool list) const
{
    int buttons = list ? DOCK_LIST_FROM_RIGHT : DOCK_MENU_FROM_RIGHT;
    return UIRect(group.x + 1, group.y, CORE_MAX(group.w - buttons - 1, 0), CORE_MIN(group.h, 1));
}

int UIRetroLook::dockTabWidth(const UIString &title) const
{
    return (int)title.charCount() + 2;   /* " Title " */
}

/* A group keeps its whole frame, also above another group: a box without
 * its bottom row looks cut off in text (openBottom is the flat look's). */
UIRect UIRetroLook::dockClientRect(const UIRect &group, const UIDockGroupView &view) const
{
    CORE_UNUSED(view);
    return clientRect(group);
}

UIDockPart UIRetroLook::dockPartAt(const UIRect &group, const UIDockGroupView &view, int x,
                                   int y) const
{
    if (!group.contains(x, y)) {
        return UI_DOCK_PART_NONE;
    }
    x -= group.x;
    y -= group.y;
    if (y == 0) {
        if (view.active && dockButtonRect(group, UI_DOCK_PART_HIDE).contains(x + group.x,
                                                                             group.y)) {
            return UI_DOCK_PART_HIDE;
        }
        if (view.active && dockButtonRect(group, UI_DOCK_PART_MENU).contains(x + group.x,
                                                                             group.y)) {
            return UI_DOCK_PART_MENU;
        }
        if (view.list && dockButtonRect(group, UI_DOCK_PART_LIST).contains(x + group.x,
                                                                           group.y)) {
            return UI_DOCK_PART_LIST;
        }
        return UI_DOCK_PART_STRIP;
    }
    if (x == 0 || x == group.w - 1 || y == group.h - 1) {
        return UI_DOCK_PART_BORDER;
    }
    return UI_DOCK_PART_CLIENT;
}

UIRect UIRetroLook::dockButtonRect(const UIRect &group, UIDockPart part) const
{
    int fromRight = part == UI_DOCK_PART_HIDE   ? DOCK_HIDE_FROM_RIGHT
                    : part == UI_DOCK_PART_MENU ? DOCK_MENU_FROM_RIGHT
                                                : DOCK_LIST_FROM_RIGHT;
    return UIRect(group.right() - fromRight, group.y, BUTTON_WIDTH, 1);
}

void UIRetroLook::paintDockGroup(UIPaintContext &ctx, const UIRect &r,
                                 const UIDockGroupView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    bool lit = view.active && view.enabled;
    const FrameChars &fc = lit ? DOUBLE : SINGLE;
    UIColor bg = t.color(UI_ROLE_WINDOW_BG);
    UIColor line = t.color(lit ? UI_ROLE_FRAME_ACTIVE : UI_ROLE_FRAME_INACTIVE);
    UIColor other = t.color(view.enabled ? UI_ROLE_TITLE_INACTIVE : UI_ROLE_LABEL_DISABLED);
    UIRect strip = dockStripRect(r, view.list);
    int x, i;

    p.fillRect(dockClientRect(r, view), bg);
    if (r.w < 2 || r.h < 2) {
        return;
    }
    drawBox(p, r, fc, line, Ink(line, bg));
    x = strip.x;
    for (i = 0; i < view.count && x < strip.right(); i++) {
        const UIString &title = *view.titles[i];
        int w = CORE_MIN(dockTabWidth(title), strip.right() - x);
        Ink ink(other, bg);
        if (i == view.current) {
            ink = lit ? Ink(t.color(UI_ROLE_TAB_FOCUSED_FG), t.color(UI_ROLE_TAB_FOCUSED_BG))
                      : Ink(t.color(view.enabled ? UI_ROLE_TITLE_ACTIVE : UI_ROLE_LABEL_DISABLED),
                            bg);
        }
        p.put(x, r.y, ' ', ink.fg, ink.bg);
        putText(p, x + 1, r.y, title.cStr(), title.length(), ink, w - 2);
        if (w >= 2) {
            p.put(x + w - 1, r.y, ' ', ink.fg, ink.bg);
        }
        x += w;
    }
    if (view.list && r.w > DOCK_LIST_FROM_RIGHT + 1) {
        paintFrameButton(p, dockButtonRect(r, UI_DOCK_PART_LIST).x, r.y, 0x25BC, line,
                         t.color(UI_ROLE_FRAME_ICON), bg);
    }
    if (lit && r.w > DOCK_MENU_FROM_RIGHT + 1) {
        UIColor icon = t.color(UI_ROLE_FRAME_ICON);
        paintFrameButton(p, dockButtonRect(r, UI_DOCK_PART_MENU).x, r.y, 0x2261, line, icon, bg);
        paintFrameButton(p, dockButtonRect(r, UI_DOCK_PART_HIDE).x, r.y,
                         view.pressed == UI_DOCK_PART_HIDE ? 0x25A1 : 0x25A0, line, icon, bg);
    }
}

/* ---- Document tabs ------------------------------------------------------ */

/* One row of tabs " title × " on the window color, the documents below:
 *      main.c ×  *util.c ×  ◄ ►                                         */
UIRect UIRetroLook::documentStripRect(const UIRect &area) const
{
    return UIRect(area.x + 1, area.y, CORE_MAX(area.w - 2, 0), CORE_MIN(area.h, 1));
}

int UIRetroLook::documentTabWidth(const UIString &title) const
{
    return (int)title.charCount() + 4;
}

UIRect UIRetroLook::documentCloseRect(const UIRect &tab) const
{
    return UIRect(tab.right() - 2, tab.y, 1, 1);
}

UIRect UIRetroLook::documentPageRect(const UIRect &area) const
{
    return UIRect(area.x, area.y + 1, area.w, CORE_MAX(area.h - 1, 0));
}

void UIRetroLook::paintDocumentTabs(UIPaintContext &ctx, const UIRect &r,
                                    const UIDocumentTabsView &view) const
{
    UICellPainter &p = cells(ctx);
    const UITheme &t = *ctx.theme;
    bool lit = view.active && view.enabled;
    UIColor bg = t.color(UI_ROLE_WINDOW_BG);
    UIColor line = t.color(lit ? UI_ROLE_FRAME_ACTIVE : UI_ROLE_FRAME_INACTIVE);
    UIColor other = t.color(view.enabled ? UI_ROLE_TITLE_INACTIVE : UI_ROLE_LABEL_DISABLED);
    UIRect strip = documentStripRect(r);
    int x = strip.x, i;

    p.fillChar(UIRect(r.x, r.y, r.w, strip.h), ' ', line, bg);
    for (i = 0; i < view.count && x < strip.right(); i++) {
        const UIString &title = *view.titles[i];
        int w = CORE_MIN(documentTabWidth(title), strip.right() - x);
        Ink ink(other, bg);
        if (i == view.current) {
            ink = lit ? Ink(t.color(UI_ROLE_TAB_FOCUSED_FG), t.color(UI_ROLE_TAB_FOCUSED_BG))
                      : Ink(t.color(view.enabled ? UI_ROLE_TITLE_ACTIVE : UI_ROLE_LABEL_DISABLED),
                            bg);
        }
        p.fillChar(UIRect(x, r.y, w, 1), ' ', ink.fg, ink.bg);
        putText(p, x + 1, r.y, title.cStr(), title.length(), ink, w - 4);
        if (w == documentTabWidth(title)) {
            p.put(x + w - 2, r.y, i == view.pressedClose ? 0x25A0 : 0x00D7,
                  t.color(UI_ROLE_FRAME_ICON), ink.bg);
        }
        x += w;
    }
    if (view.moreBefore) {
        p.put(r.x, r.y, LEFT, line, bg);
    }
    if (view.moreAfter) {
        p.put(r.right() - 1, r.y, RIGHT, line, bg);
    }
}

/* A double line around the place, over the cells already painted. */
void UIRetroLook::paintDockDrop(UIPaintContext &ctx, const UIRect &r) const
{
    UICellPainter &p = cells(ctx);
    UIColor line = ctx.theme->color(UI_ROLE_FRAME_DRAGGING);
    if (r.w >= 2 && r.h >= 2) {
        drawBox(p, r, DOUBLE, line, Ink::onParent(line));
    } else {
        int x, y;
        for (y = r.y; y < r.bottom(); y++) {
            for (x = r.x; x < r.right(); x++) {
                p.putOver(x, y, r.w == 1 ? DOUBLE.v : DOUBLE.h, line);
            }
        }
    }
}

UISize UIRetroLook::dockDragTabSize(const UIString &title) const
{
    return UISize(dockTabWidth(title), 1);
}

/* " Title ": its letters alone, in the color of a drag, over what lies under it (cells
 * cannot be see-through). */
void UIRetroLook::paintDockDragTab(UIPaintContext &ctx, const UIRect &r,
                                   const UIString &title) const
{
    UICellPainter &p = cells(ctx);
    putText(p, r.x + 1, r.y, title.cStr(), title.length(),
            Ink::onParent(ctx.theme->color(UI_ROLE_FRAME_DRAGGING)), r.w - 2);
}
