#include "ui/UIThemeRegistry.h"
#include "ui/modern/UIModernLook.h"

#include "core/str.h"
#include "ui/UIWrappedText.h"
#include "ui/modern/UIModernIcons.h"

#include <string.h>

/* Draws a mask centred in `r`. */
static void drawMaskIn(UIPixelPainter &p, const UIRect &r, const UIMask &mask, UIColor color)
{
    p.drawMask(r.x + (r.w - mask.width) / 2, r.y + (r.h - mask.height) / 2, mask, color);
}

static void drawMaskIn(UIPixelPainter &p, const UIRect &r, UIModernMark mark, UIColor color)
{
    drawMaskIn(p, r, UIModernIcons::mark(mark), color);
}

/* An icon centred in `r`, in its color role, or in `override` when not 0
 * (a selected row, a disabled item). */
static void drawIcon(UIPixelPainter &p, const UITheme &t, const UIRect &r, UIIcon icon,
                     UIColor override = 0, bool useOverride = false)
{
    const UIMask *mask = UIModernIcons::mask(icon);
    if (mask != NULL) {
        drawMaskIn(p, r, *mask, useOverride ? override : t.color(UIIcons::role(icon)));
    }
}

/* ---- Text -------------------------------------------------------------- */

/* Items with an icon show only the icon (their label is the tooltip). */
enum { TOOL_SEPARATOR_W = 9, TOOL_ICON_W = 28 };

static int chars(const char *text, size_t len)
{
    return (int)core_utf8_count(text, len);
}

/* Text whose letter `hotkey` (index, -1 = none) is underlined in the
 * text's color, as modern UIs do. Returns the x after the text. */
static int drawHotkeyText(UIPixelPainter &p, int x, int y, const char *text, size_t len,
                          int hotkey, UIColor fg, int maxChars = 0x7FFFFFFF)
{
    const UIFontMetrics &m = p.fontMetrics();
    int end = p.drawTextOver(x, y, text, len, fg, maxChars);
    if (hotkey >= 0 && hotkey < maxChars) {
        p.fillRect(UIRect(x + hotkey * m.width, y + m.underline, m.width - 1, 1), fg);
    }
    return end;
}

/* A hotkey label, its letter underlined when `showHot`. */
static int drawLabel(UIPixelPainter &p, int x, int y, const UIHotkeyLabel &label, UIColor fg,
                     bool showHot, int maxChars = 0x7FFFFFFF)
{
    const UIString &text = label.text();
    return drawHotkeyText(p, x, y, text.cStr(), text.length(),
                          showHot ? label.hotkeyIndex() : -1, fg, maxChars);
}

static UIRect inset(const UIRect &r, int dx, int dy)
{
    return UIRect(r.x + dx, r.y + dy, CORE_MAX(r.w - 2 * dx, 0), CORE_MAX(r.h - 2 * dy, 0));
}

/* ---- Look -------------------------------------------------------------- */

/* Until the screen applies its theme, the default one. */
UIModernLook::UIModernLook(const UIFontMetrics &font)
    : _glyphW(font.width), _glyphH(font.height)
{
    applyTheme(UIThemeRegistry::defaultTheme());
}

/* y of one line of text centred in `r`. */
int UIModernLook::textY(const UIRect &r) const
{
    return r.y + (r.h - _glyphH) / 2;
}

UIPixelPainter &UIModernLook::pixels(UIPaintContext &ctx)
{
    CORE_ASSERT(ctx.painter->kind() == UI_PAINTER_PIXELS);
    return *static_cast<UIPixelPainter *>(ctx.painter);
}

void UIModernLook::applyTheme(const UITheme &theme)
{
    _line = _glyphH + theme.option(UI_OPTION_LINE_SPACING);
    _corner = theme.option(UI_OPTION_CORNER_RADIUS);
    _control = theme.option(UI_OPTION_CONTROL_RADIUS);
    _shadow = theme.option(UI_OPTION_SHADOW) != 0;
    _ring = theme.option(UI_OPTION_FOCUS_RING);
    _scrollBar = theme.option(UI_OPTION_SCROLLBAR_SIZE);
    _scrollArrows = theme.option(UI_OPTION_SCROLLBAR_ARROWS) != 0;
    _tabStyle = theme.option(UI_OPTION_TAB_STYLE);
}

void UIModernLook::paintBox(UIPixelPainter &p, const UIRect &r, int radius, UIColor fill,
                            UIColor border, int borderWidth) const
{
    p.fillRounded(r, radius, fill);
    p.strokeRounded(r, radius, borderWidth, border);
}

/* ---- Windows ----------------------------------------------------------- */

/* The bottom border is as thick as the rounded corners need, so the
 * client's square corners stay inside them. */
UIRect UIModernLook::clientRect(const UIRect &frame) const
{
    int bottom = CORE_MAX(1, (_corner + 1) / 2);
    return UIRect(frame.x + 1, frame.y + titleHeight(), CORE_MAX(frame.w - 2, 0),
                  CORE_MAX(frame.h - titleHeight() - bottom, 0));
}

UISize UIModernLook::frameSize(const UISize &client) const
{
    return UISize(client.w + 2, client.h + titleHeight() + CORE_MAX(1, (_corner + 1) / 2));
}

UISize UIModernLook::minWindowSize() const
{
    return UISize(160, titleHeight() + 2 * _line);
}

/* Frame buttons: close at the right end, zoom left of it. */
enum { FRAME_BUTTON_W = 24, FRAME_BUTTON_MARGIN = 4, RESIZE_BAND = 4, RESIZE_CORNER = 12 };

static UIRect frameButton(const UIRect &frame, int slot, int titleH)
{
    int x = frame.right() - FRAME_BUTTON_MARGIN - (slot + 1) * FRAME_BUTTON_W;
    return UIRect(x, frame.y + 3, FRAME_BUTTON_W, titleH - 6);
}

UIFramePart UIModernLook::framePartAt(const UIRect &frame, const UIFrameInfo &info, int x,
                                      int y) const
{
    int lx = x - frame.x, ly = y - frame.y, t = titleHeight();
    if (!frame.contains(x, y)) {
        return UI_FRAME_PART_NONE;
    }
    if (ly < t) {
        if (info.closable && frameButton(frame, 0, t).contains(x, y)) {
            return UI_FRAME_PART_CLOSE;
        }
        if (info.zoomable && frameButton(frame, 1, t).contains(x, y)) {
            return UI_FRAME_PART_ZOOM;
        }
        return UI_FRAME_PART_TITLE;
    }
    if (info.resizable) {
        if (ly >= frame.h - RESIZE_BAND) {
            return lx < RESIZE_CORNER              ? UI_FRAME_PART_RESIZE_BOTTOM_LEFT
                 : lx >= frame.w - RESIZE_CORNER ? UI_FRAME_PART_RESIZE_BOTTOM_RIGHT
                                                 : UI_FRAME_PART_RESIZE_BOTTOM;
        }
        if (lx < RESIZE_BAND) {
            return UI_FRAME_PART_RESIZE_LEFT;
        }
        if (lx >= frame.w - RESIZE_BAND) {
            return UI_FRAME_PART_RESIZE_RIGHT;
        }
    }
    return clientRect(frame).contains(x, y) ? UI_FRAME_PART_CLIENT : UI_FRAME_PART_BORDER;
}

void UIModernLook::paintDesktop(UIPaintContext &ctx, const UIRect &area) const
{
    pixels(ctx).fillRect(area, ctx.theme->color(UI_ROLE_DESKTOP_BG));
}

/* The drop shadow: a thin one, the frame moved SHADOW_OFFSET right and
 * down and blurred over as much again, so its fade starts at the frame's
 * own left and top edges (nothing is cut there) and it ends
 * 2 * SHADOW_OFFSET beyond the right and bottom edges. */
enum { SHADOW_OFFSET = 2, SHADOW_ALPHA = 120 };

UISize UIModernLook::shadowSize() const
{
    return _shadow ? UISize(2 * SHADOW_OFFSET, 2 * SHADOW_OFFSET) : UISize(0, 0);
}

void UIModernLook::paintShadow(UIPaintContext &ctx, const UIRect &frame) const
{
    if (_shadow) {
        pixels(ctx).shadow(frame, _corner, SHADOW_OFFSET, SHADOW_OFFSET,
                           ctx.theme->color(UI_ROLE_SHADOW_BG), SHADOW_ALPHA);
    }
}

void UIModernLook::paintFrame(UIPaintContext &ctx, const UIRect &frame,
                              const UIFrameInfo &info) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    bool dialog = info.kind == UI_FRAME_DIALOG;
    bool active = info.state != UI_FRAME_INACTIVE;
    int th = titleHeight(), room, shown, x;
    UIColor body = t.color(dialog ? UI_ROLE_DIALOG_BG : UI_ROLE_WINDOW_BG);
    UIColor bar = body;   /* the title on the window's own color */
    UIColor border = t.color(info.state == UI_FRAME_DRAGGING ? UI_ROLE_FRAME_DRAGGING
                             : dialog                        ? UI_ROLE_DIALOG_FRAME
                             : active                        ? UI_ROLE_FRAME_ACTIVE
                                                             : UI_ROLE_FRAME_INACTIVE);
    UIColor title = t.color(dialog   ? UI_ROLE_DIALOG_FG
                            : active ? UI_ROLE_TITLE_ACTIVE
                                     : UI_ROLE_TITLE_INACTIVE);
    UIColor icon = t.color(UI_ROLE_FRAME_ICON);

    /* Body, then the title bar with its top corners rounded. */
    p.fillRounded(frame, _corner, body);
    p.fillRounded(UIRect(frame.x, frame.y, frame.w, CORE_MIN(th + _corner, frame.h)), _corner,
                  bar);
    p.fillRect(UIRect(frame.x, frame.y + th, frame.w, CORE_MIN(_corner, frame.h - th - _corner)),
               body);
    if (!dialog) {
        p.fillRect(UIRect(frame.x + 1, frame.y + th - 1, frame.w - 2, 1),
                   t.color(UI_ROLE_SEPARATOR));
    }
    p.strokeRounded(frame, _corner, 1, border);

    if (info.closable) {
        UIRect b = frameButton(frame, 0, th);
        if (info.pressed == UI_FRAME_PART_CLOSE) {
            p.fillRounded(b, _control, t.color(UI_ROLE_HOVER_BG));
        }
        drawMaskIn(p, b, UI_MARK_CLOSE, icon);
    }
    if (info.zoomable) {
        UIRect b = frameButton(frame, 1, th);
        if (info.pressed == UI_FRAME_PART_ZOOM) {
            p.fillRounded(b, _control, t.color(UI_ROLE_HOVER_BG));
        }
        if (info.zoomed) {
            drawMaskIn(p, b, UI_MARK_RESTORE, icon);
        } else {
            drawMaskIn(p, b, UI_MARK_ZOOM, icon);
        }
    }

    /* Title from the left, cut before the buttons; then the number. */
    x = frame.x + 12;
    room = (frameButton(frame, info.zoomable ? 1 : 0, th).x - 8 - x) / _glyphW;
    shown = CORE_MIN(chars(info.title, info.titleLen), room);
    if (shown > 0) {
        x = p.drawTextOver(x, frame.y + (th - _glyphH) / 2, info.title, info.titleLen, title,
                           shown);
        if (info.number > 0 && info.number < 10 && room - shown >= 4) {
            char num[4] = { '[', (char)('0' + info.number), ']', 0 };
            p.drawTextOver(x + _glyphW, frame.y + (th - _glyphH) / 2, num, 3,
                           t.color(UI_ROLE_TITLE_INACTIVE));
        }
    }
}

/* ---- Menus and status bar ---------------------------------------------- */

int UIModernLook::menuBarItemWidth(const UIHotkeyLabel &label) const
{
    return (int)label.text().charCount() * _glyphW + 16;
}

void UIModernLook::paintMenuBar(UIPaintContext &ctx, const UIRect &bar,
                                const UIHotkeyLabel *const *labels, int count,
                                int selected) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    int i, x = bar.x + menuBarStart();

    p.fillRect(bar, t.color(UI_ROLE_MENU_BG));
    for (i = 0; i < count; i++) {
        int w = menuBarItemWidth(*labels[i]);
        if (i == selected) {
            p.fillRounded(UIRect(x, bar.y + 2, w, bar.h - 4), _control, t.color(UI_ROLE_HOVER_BG));
        }
        drawLabel(p, x + 8, textY(bar), *labels[i], t.color(UI_ROLE_MENU_FG), true);
        x += w;
    }
}

/* Popup rows: a column for the check mark, the label, then the shortcut
 * or the submenu chevron at the right. */
enum { POPUP_PAD = 4, POPUP_LABEL_X = 32, POPUP_GAP = 32, POPUP_RIGHT = 14 };

UISize UIModernLook::menuPopupSize(const UIMenuItemView *items, int count) const
{
    int i, w = 0, h = 2 * POPUP_PAD;
    for (i = 0; i < count; i++) {
        const UIMenuItemView &it = items[i];
        if (!it.label) {
            h += separatorHeight();
            continue;
        }
        h += _line;
        {
            int iw = POPUP_LABEL_X + (int)it.label->text().charCount() * _glyphW + POPUP_RIGHT;
            if (it.shortcut && it.shortcut[0]) {
                iw += POPUP_GAP + chars(it.shortcut, strlen(it.shortcut)) * _glyphW;
            }
            if (it.submenu) {
                iw += POPUP_GAP;
            }
            w = CORE_MAX(w, iw);
        }
    }
    return UISize(CORE_MAX(w, 120), h);
}

int UIModernLook::menuPopupItemY(const UIMenuItemView *items, int index) const
{
    int i, y = POPUP_PAD;
    for (i = 0; i < index; i++) {
        y += items[i].label ? _line : separatorHeight();
    }
    return y;
}

int UIModernLook::menuPopupItemAt(const UIMenuItemView *items, int count, int y) const
{
    int i, top = POPUP_PAD;
    for (i = 0; i < count; i++) {
        int h = items[i].label ? _line : separatorHeight();
        if (y >= top && y < top + h) {
            return i;
        }
        top += h;
    }
    return -1;
}

void UIModernLook::paintMenuPopup(UIPaintContext &ctx, const UIRect &frame,
                                  const UIMenuItemView *items, int count, int selected) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    int i, y = frame.y + POPUP_PAD;

    paintShadow(ctx, frame);
    paintBox(p, frame, _corner, t.color(UI_ROLE_MENU_BG), t.color(UI_ROLE_DIALOG_FRAME), 1);
    for (i = 0; i < count; i++) {
        const UIMenuItemView &it = items[i];
        UIRect row(frame.x + POPUP_PAD, y, frame.w - 2 * POPUP_PAD, it.label ? _line : 0);
        bool chosen = i == selected && it.label != NULL;   /* by the keyboard too */
        bool sel = chosen && it.enabled;
        UIColor fg, key;
        if (!it.label) {
            p.fillRect(UIRect(frame.x + 10, y + separatorHeight() / 2, frame.w - 20, 1),
                       t.color(UI_ROLE_SEPARATOR));
            y += separatorHeight();
            continue;
        }
        if (chosen) {   /* a disabled one too, its text still dimmed (as the retro look) */
            p.fillRounded(row, _control, t.color(UI_ROLE_MENU_SELECTED_BG));
        }
        fg = t.color(!it.enabled ? UI_ROLE_MENU_DISABLED
                     : sel       ? UI_ROLE_MENU_SELECTED_FG
                                 : UI_ROLE_MENU_FG);
        key = sel || !it.enabled ? fg : t.color(UI_ROLE_MENU_DISABLED);   /* dimmed, on the menu */
        if (it.checked) {
            drawMaskIn(p, UIRect(frame.x + POPUP_PAD, y, POPUP_LABEL_X - POPUP_PAD, _line),
                       UI_MARK_CHECK, fg);
        } else if (it.icon != UI_ICON_NONE) {
            drawIcon(p, t, UIRect(frame.x + POPUP_PAD, y, POPUP_LABEL_X - POPUP_PAD, _line),
                     it.icon, fg, sel || !it.enabled);
        }
        drawLabel(p, frame.x + POPUP_LABEL_X, textY(row), *it.label, fg, it.enabled);
        if (it.submenu) {
            drawMaskIn(p, UIRect(frame.right() - POPUP_RIGHT - 8, y, 8, _line),
                       UI_MARK_CHEVRON_RIGHT, key);
        } else if (it.shortcut && it.shortcut[0]) {
            size_t len = strlen(it.shortcut);
            p.drawTextOver(frame.right() - POPUP_RIGHT - chars(it.shortcut, len) * _glyphW,
                           textY(row), it.shortcut, len, key);
        }
        y += _line;
    }
}

int UIModernLook::statusItemWidth(const UIStatusItemView &item) const
{
    return (chars(item.key, strlen(item.key)) + (int)item.label->text().charCount()) * _glyphW +
           24;
}

void UIModernLook::paintStatusBar(UIPaintContext &ctx, const UIRect &bar,
                                  const UIStatusItemView *items, int count,
                                  int pressed) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    int i, x = bar.x + statusBarStart();

    p.fillRect(bar, t.color(UI_ROLE_STATUS_BG));
    p.fillRect(UIRect(bar.x, bar.y, bar.w, 1), t.color(UI_ROLE_SEPARATOR));
    for (i = 0; i < count; i++) {
        const UIStatusItemView &it = items[i];
        int w = statusItemWidth(it);
        UIColor fg = t.color(it.enabled ? UI_ROLE_STATUS_FG : UI_ROLE_MENU_DISABLED);
        UIColor key = it.enabled ? t.color(UI_ROLE_STATUS_HOTKEY) : fg;
        size_t keyLen = strlen(it.key);
        int tx;
        if (i == pressed) {
            p.fillRounded(UIRect(x, bar.y + 2, w, bar.h - 3), _control, t.color(UI_ROLE_HOVER_BG));
        }
        tx = p.drawTextOver(x + 8, textY(bar), it.key, keyLen, key);
        p.drawTextOver(tx + _glyphW, textY(bar), it.label->text().cStr(),
                       it.label->text().length(), fg);
        x += w;
    }
}

/* ---- Controls ---------------------------------------------------------- */

UISize UIModernLook::spacing(UISpacing kind) const
{
    static const UISize GAPS[] = { UISize(0, 0), UISize(8, 8), UISize(16, 16) };   /* by kind */
    return GAPS[kind];
}

UISize UIModernLook::buttonSize(const UIButtonView &view) const
{
    int w = (int)view.label->text().charCount() * _glyphW;
    if (view.icon != UI_ICON_NONE) {
        return UISize(TOOL_ICON_W, _line);
    }
    return view.kind == UI_BUTTON_PUSH ? UISize(CORE_MAX(w + 32, 72), _line + 4)
                                       : UISize(w + 16, _line);
}

UISize UIModernLook::checkSize(const UICheckView &view) const
{
    return UISize(2 * _ring + 16 + 8 + (int)view.label->text().charCount() * _glyphW, _line);
}

UISize UIModernLook::labelSize(const UILabelView &view) const
{
    if (view.icon != UI_ICON_NONE) {
        return UISize(UIModernIcons::ICON_SIZE + 2, _line);   /* (a gap before what follows) */
    }
    return UISize((int)view.label->text().charCount() * _glyphW, _line);
}

/* Under the title line, indented. */
enum { PANEL_INDENT = 12, PANEL_GAP = 4 };

UIRect UIModernLook::panelClientRect(const UIRect &panel) const
{
    return UIRect(panel.x + PANEL_INDENT, panel.y + _line + PANEL_GAP,
                  CORE_MAX(panel.w - PANEL_INDENT, 0), CORE_MAX(panel.h - _line - PANEL_GAP, 0));
}

UIRect UIModernLook::textInputTextRect(const UIRect &input) const
{
    return UIRect(input.x + 6, input.y, CORE_MAX(input.w - 12, 0), input.h);
}

void UIModernLook::paintButton(UIPaintContext &ctx, const UIRect &r,
                               const UIButtonView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    int w = (int)view.label->text().charCount() * _glyphW;

    if (view.kind == UI_BUTTON_TEXT) {
        UIColor fg = t.color(st.enabled ? UI_ROLE_LABEL_FG : UI_ROLE_LABEL_DISABLED);
        if (st.enabled && (st.focused || st.pressed)) {
            p.fillRounded(r, _control, t.color(UI_ROLE_HOVER_BG));
        }
        if (view.icon != UI_ICON_NONE) {
            drawIcon(p, t, r, view.icon, fg, !st.enabled);
            return;
        }
        drawLabel(p, r.x + (r.w - w) / 2, textY(r), *view.label, fg, st.enabled, r.w / _glyphW);
        return;
    }
    {
        int h = CORE_MIN(r.h, _line + 4);
        UIRect face(r.x, r.y + (r.h - h) / 2, r.w, h);
        bool accent = view.isDefault && st.enabled;
        UIColor fg = t.color(!st.enabled ? UI_ROLE_BUTTON_DISABLED
                             : accent    ? UI_ROLE_ACCENT_FG
                             : st.focused ? UI_ROLE_BUTTON_FOCUSED_FG
                                         : UI_ROLE_BUTTON_FG);
        if (accent) {
            p.fillRounded(face, _control, t.color(UI_ROLE_ACCENT));
            if (st.pressed) {
                p.fillRounded(face, _control, 0x000000, 50);
            }
        } else {
            paintBox(p, face, _control,
                     t.color(st.pressed ? UI_ROLE_HOVER_BG : UI_ROLE_BUTTON_BG),
                     t.color(UI_ROLE_BORDER), 1);
        }
        if (st.focused && st.enabled && _ring > 0) {
            p.strokeRounded(face, _control, _ring, t.color(UI_ROLE_FOCUS_RING));
            if (accent) {   /* keep the ring apart from the accent face */
                p.strokeRounded(inset(face, _ring, _ring), CORE_MAX(_control - _ring, 0), 1,
                                t.color(UI_ROLE_ACCENT_FG));
            }
        }
        drawLabel(p, face.x + (face.w - w) / 2, textY(face), *view.label, fg, st.enabled,
                  face.w / _glyphW);
    }
}

void UIModernLook::paintCheck(UIPaintContext &ctx, const UIRect &r, const UICheckView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIRect box(r.x + _ring, r.y + (r.h - 16) / 2, 16, 16);
    int radius = view.radio ? 8 : CORE_MIN(_control, 4);
    bool on = view.check != UI_CHECK_OFF;
    UIColor fg = t.color(!st.enabled  ? UI_ROLE_CLUSTER_DISABLED
                         : st.focused ? UI_ROLE_CLUSTER_FOCUSED_FG
                                      : UI_ROLE_CLUSTER_FG);

    /* Checked: filled with the accent and marked; unchecked: only its
     * outline, so the two never look alike whatever the theme. */
    if (on) {
        UIColor mark = t.color(st.enabled ? UI_ROLE_ACCENT_FG : UI_ROLE_LABEL_DISABLED);
        p.fillRounded(box, radius, t.color(st.enabled ? UI_ROLE_ACCENT : UI_ROLE_HOVER_BG));
        if (view.radio) {
            p.fillRounded(UIRect(box.x + 5, box.y + 5, 6, 6), 3, mark);
        } else if (view.check == UI_CHECK_ON) {
            drawMaskIn(p, box, UI_MARK_CHECK, mark);
        } else {
            drawMaskIn(p, box, UI_MARK_DASH, mark);
        }
    } else {
        p.strokeRounded(box, radius, 1, t.color(st.enabled ? UI_ROLE_BORDER
                                                           : UI_ROLE_LABEL_DISABLED));
    }
    if (st.focused && st.enabled && _ring > 0) {
        p.strokeRounded(inset(box, -_ring, -_ring), radius + _ring, _ring,
                        t.color(UI_ROLE_FOCUS_RING));
    }
    drawLabel(p, box.right() + _ring + 8, textY(r), *view.label, fg, st.enabled,
              CORE_MAX(r.right() - box.right() - _ring - 8, 0) / _glyphW);
}

void UIModernLook::paintLabel(UIPaintContext &ctx, const UIRect &r, const UILabelView &view) const
{
    const UITheme &t = *ctx.theme;
    if (view.icon != UI_ICON_NONE) {
        drawIcon(pixels(ctx), t, r, view.icon, t.color(UI_ROLE_LABEL_DISABLED), !view.enabled);
        return;
    }
    drawLabel(pixels(ctx), r.x, textY(r), *view.label,
              t.color(view.enabled ? UI_ROLE_LABEL_FG : UI_ROLE_LABEL_DISABLED), view.enabled,
              r.w / _glyphW);
}

void UIModernLook::paintText(UIPaintContext &ctx, const UIRect &r, const UITextView &view) const
{
    pixels(ctx).drawTextOver(r.x, textY(r), view.text, view.len,
                             ctx.theme->color(view.enabled ? UI_ROLE_LABEL_FG
                                                           : UI_ROLE_LABEL_DISABLED),
                             r.w / _glyphW);
}

/* A titled separator: the title, then a line to the right end. */
/* The dialog's color with a separator line under it. */
void UIModernLook::paintControlBar(UIPaintContext &ctx, const UIRect &r) const
{
    UIPixelPainter &p = pixels(ctx);
    p.fillRect(r, ctx.theme->color(UI_ROLE_DIALOG_BG));
    p.fillRect(UIRect(r.x, r.bottom() - 1, r.w, 1), ctx.theme->color(UI_ROLE_SEPARATOR));
}

void UIModernLook::paintPanel(UIPaintContext &ctx, const UIRect &r, const UIPanelView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    UIRect head(r.x, r.y, r.w, CORE_MIN(_line, r.h));
    int x = r.x;
    if (view.titleLen > 0) {
        x = p.drawTextOver(r.x, textY(head), view.title, view.titleLen,
                           t.color(view.enabled ? UI_ROLE_PANEL_TITLE : UI_ROLE_LABEL_DISABLED),
                           r.w / _glyphW) + 8;
    }
    if (x < r.right()) {
        p.fillRect(UIRect(x, head.y + head.h / 2, r.right() - x, 1), t.color(UI_ROLE_PANEL_FRAME));
    }
}

void UIModernLook::paintTextInput(UIPaintContext &ctx, const UIRect &r,
                                  const UITextInputView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIRect box(r.x, r.y, r.w + (view.arrowAfter ? comboArrowWidth() : 0), r.h);
    UIRect text = textInputTextRect(r);
    UIColor fg = t.color(st.enabled ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED);
    int ty = textY(r), room = text.w / _glyphW, n = 0;
    size_t i = 0;
    bool focusRing = st.focused && st.enabled;

    paintBox(p, box, _control, t.color(UI_ROLE_INPUT_BG),
             t.color(focusRing ? UI_ROLE_FOCUS_RING : UI_ROLE_BORDER),
             focusRing ? CORE_MAX(_ring, 1) : 1);
    while (i < view.len && n < view.first + room) {
        uint32_t cp;
        i += core_utf8_decode(view.text + i, view.len - i, &cp);
        if (n >= view.first) {
            int x = text.x + (n - view.first) * _glyphW;
            bool sel = st.focused && n >= view.selBegin && n < view.selEnd;
            if (sel) {
                p.fillRect(UIRect(x, ty - 1, _glyphW, _glyphH + 2),
                           t.color(UI_ROLE_INPUT_SELECTED_BG));
            }
            p.drawGlyphOver(x, ty, cp, sel ? t.color(UI_ROLE_INPUT_SELECTED_FG) : fg);
        }
        n++;
    }
    if (view.first > 0) {
        drawMaskIn(p, UIRect(r.x + 1, r.y, 5, r.h), UI_MARK_CHEVRON_LEFT,
                   t.color(UI_ROLE_INPUT_ARROW));
    }
    if (i < view.len) {
        drawMaskIn(p, UIRect(text.right() + 1, r.y, 5, r.h), UI_MARK_CHEVRON_RIGHT,
                   t.color(UI_ROLE_INPUT_ARROW));
    }
    if (st.focused && view.cursor >= view.first && view.cursor - view.first <= room) {
        p.fillRect(UIRect(text.x + (view.cursor - view.first) * _glyphW, ty - 1, 1, _glyphH + 2),
                   fg);
    }
}

/* As in IntelliJ: no track of its own (the owner's color shows through)
 * and nothing at all while there is nothing to scroll; a rounded thumb,
 * and arrows only when the theme asks. */
void UIModernLook::paintScrollBar(UIPaintContext &ctx, const UIRect &r,
                                  const UIScrollBarView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    bool vertical = view.orientation == UI_VERTICAL;
    int arrow = scrollBarArrowLength(), len = vertical ? r.h : r.w;
    UIColor fg = t.color(UI_ROLE_SCROLLBAR_FG);

    p.fillRect(r, t.color(view.background));
    if (view.thumbLen <= 0) {
        return;
    }
    if (arrow > 0) {
        UIRect back = vertical ? UIRect(r.x, r.y, r.w, arrow) : UIRect(r.x, r.y, arrow, r.h);
        UIRect fwd = vertical ? UIRect(r.x, r.bottom() - arrow, r.w, arrow)
                              : UIRect(r.right() - arrow, r.y, arrow, r.h);
        if (view.pressed == UI_SCROLL_BACK_ARROW) {
            p.fillRounded(back, _control, t.color(UI_ROLE_HOVER_BG));
        }
        if (view.pressed == UI_SCROLL_FWD_ARROW) {
            p.fillRounded(fwd, _control, t.color(UI_ROLE_HOVER_BG));
        }
        if (vertical) {
            drawMaskIn(p, back, UI_MARK_CHEVRON_UP, fg);
            drawMaskIn(p, fwd, UI_MARK_CHEVRON_DOWN, fg);
        } else {
            drawMaskIn(p, back, UI_MARK_CHEVRON_LEFT, fg);
            drawMaskIn(p, fwd, UI_MARK_CHEVRON_RIGHT, fg);
        }
    }
    if (view.thumbLen > 0 && len > 0) {
        int across = (vertical ? r.w : r.h) - 4;
        UIRect thumb = vertical ? UIRect(r.x + 2, r.y + view.thumbPos + 1, across,
                                         view.thumbLen - 2)
                                : UIRect(r.x + view.thumbPos + 1, r.y + 2, view.thumbLen - 2,
                                         across);
        p.fillRounded(thumb, across / 2,
                      view.pressed == UI_SCROLL_THUMB ? fg : t.color(UI_ROLE_SCROLLBAR_THUMB));
    }
}

/* Colors of a list or tree row. */
static void rowColors(const UITheme &t, bool selected, bool focused, bool enabled, UIColor *fg,
                      UIColor *bg)
{
    bool lit = selected && focused;
    *bg = t.color(lit ? UI_ROLE_LIST_FOCUSED_BG : UI_ROLE_LIST_SELECTED_BG);
    *fg = t.color(!enabled  ? UI_ROLE_LIST_DISABLED
                  : lit      ? UI_ROLE_LIST_FOCUSED_FG
                  : selected ? UI_ROLE_LIST_SELECTED_FG
                             : UI_ROLE_LIST_FG);
}

void UIModernLook::paintListRow(UIPaintContext &ctx, const UIRect &r,
                                const UIListRowView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    UIColor fg, bg;
    rowColors(*ctx.theme, view.selected, view.focused, view.enabled, &fg, &bg);
    p.fillRect(r, ctx.theme->color(UI_ROLE_LIST_BG));
    int x = r.x + 8;
    if (view.selected) {
        p.fillRounded(inset(r, 2, 0), _control, bg);
    }
    if (view.icon != UI_ICON_NONE) {
        UIRect icon(x, r.y, UIModernIcons::ICON_SIZE, r.h);
        drawIcon(p, *ctx.theme, icon, view.icon, fg, view.selected && view.focused);
        x = icon.right() + 6;
    }
    p.drawTextOver(x, textY(r), view.text, view.len, fg, CORE_MAX(r.right() - 4 - x, 0) / _glyphW);
}

void UIModernLook::paintListEmpty(UIPaintContext &ctx, const UIRect &r, bool enabled) const
{
    CORE_UNUSED(enabled);
    pixels(ctx).fillRect(r, ctx.theme->color(UI_ROLE_LIST_BG));
}

/* Inside a rounded border, far enough that the rows' square corners stay
 * within its curve. */
static int listFrameInset(int radius)
{
    return 1 + radius / 4;
}

UIRect UIModernLook::listClientRect(const UIRect &list) const
{
    int d = listFrameInset(_control);
    return inset(list, d, d);
}

void UIModernLook::paintListFrame(UIPaintContext &ctx, const UIRect &r,
                                  const UIControlState &state) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    CORE_UNUSED(state);
    p.strokeRounded(r, _control, listFrameInset(_control), t.color(UI_ROLE_LIST_BG));
    p.strokeRounded(r, _control, 1, t.color(UI_ROLE_BORDER));
}

/* A thin rounded bar centred in the control; the percentage at its right. */
void UIModernLook::paintProgressBar(UIPaintContext &ctx, const UIRect &r,
                                    const UIProgressView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    enum { THICK = 6, TEXT_W = 48 };
    int w = r.w - (view.showText ? TEXT_W : 0);
    UIRect track(r.x, r.y + (r.h - THICK) / 2, CORE_MAX(w, 0), CORE_MIN(THICK, r.h));
    int filled = track.w * CORE_CLAMP(view.permille, 0, 1000) / 1000;

    p.fillRounded(track, THICK / 2, t.color(UI_ROLE_PROGRESS_BG));
    if (filled > 0) {
        p.fillRounded(UIRect(track.x, track.y, filled, track.h), THICK / 2,
                      t.color(view.enabled ? UI_ROLE_PROGRESS_FG : UI_ROLE_LABEL_DISABLED));
    }
    if (view.showText) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%d%%", view.permille / 10);
        p.drawTextOver(r.right() - (int)text.len * _glyphW, textY(r), core_strbuf_cstr(&text),
                       text.len, t.color(view.enabled ? UI_ROLE_LABEL_FG
                                                      : UI_ROLE_LABEL_DISABLED));
        core_strbuf_fini(&text);
    }
}

/* A thin rounded track, the accent up to a round thumb; the focus ring around the thumb. */
void UIModernLook::paintSlider(UIPaintContext &ctx, const UIRect &r,
                               const UISliderView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    enum { THICK = 4 };
    int slot = sliderThumbWidth(), d = CORE_MIN(_line, r.h);
    int x = r.x + (r.w - slot) * CORE_CLAMP(view.permille, 0, 1000) / 1000 + (slot - d) / 2;
    UIRect track(r.x + slot / 2, r.y + (r.h - THICK) / 2, CORE_MAX(r.w - slot, 0), THICK);
    UIRect thumb(x, r.y + (r.h - d) / 2, d, d);
    UIColor on = t.color(view.state.enabled ? UI_ROLE_ACCENT : UI_ROLE_LABEL_DISABLED);
    p.fillRounded(track, THICK / 2, t.color(UI_ROLE_PROGRESS_BG));
    p.fillRounded(UIRect(track.x, track.y, x + d / 2 - track.x, THICK), THICK / 2, on);
    p.fillRounded(thumb, d / 2, on);
    if (view.state.focused && view.state.enabled) {
        p.strokeRounded(inset(thumb, -_ring - 1, -_ring - 1), d / 2 + _ring + 1, CORE_MAX(_ring, 1),
                        t.color(UI_ROLE_FOCUS_RING));
    }
}

/* The field box spans the arrow too (painted next, over it). */
void UIModernLook::paintComboField(UIPaintContext &ctx, const UIRect &r,
                                   const UIComboView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    bool focusRing = st.focused && st.enabled;
    UIRect text = textInputTextRect(r);

    paintBox(p, UIRect(r.x, r.y, r.w + comboArrowWidth(), r.h), _control,
             t.color(UI_ROLE_INPUT_BG), t.color(focusRing ? UI_ROLE_FOCUS_RING : UI_ROLE_BORDER),
             focusRing ? CORE_MAX(_ring, 1) : 1);
    p.drawTextOver(text.x, textY(r), view.text, view.len,
                   t.color(st.enabled ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED),
                   text.w / _glyphW);
}

void UIModernLook::paintComboArrow(UIPaintContext &ctx, const UIRect &r,
                                   const UIComboView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    UIColor c = ctx.theme->color(UI_ROLE_INPUT_ARROW);
    if (view.open) {
        drawMaskIn(p, r, UI_MARK_CHEVRON_UP, c);
    } else {
        drawMaskIn(p, r, UI_MARK_CHEVRON_DOWN, c);
    }
}

/* ---- Trees, text areas, tabs ------------------------------------------- */

/* Rows without guide lines: a chevron for nodes with children, the text
 * after it. */
/* A completion row: a margin, the badge, a gap, the name and its tail,
 * a gap of COMPLETION_GAP characters, the detail, a margin. */
enum { BADGE_W = 16, ROW_PAD = 6, COMPLETION_GAP = 3 };

/* A kind's letter in a circle of its color, at `x` in row `r` (completion's, a tree's). */
void UIModernLook::drawBadge(UIPixelPainter &p, const UITheme &t, int x, const UIRect &r,
                             uint32_t badge, UIRole role) const
{
    char   letter[4];
    size_t n = core_utf8_encode(badge, letter);
    UIRect b(x, r.y + (r.h - BADGE_W) / 2, BADGE_W, BADGE_W);
    p.fillRounded(b, BADGE_W / 2, t.color(role));
    p.drawTextOver(b.x + (BADGE_W - _glyphW) / 2, textY(r), letter, n, t.color(UI_ROLE_LIST_BG),
                   1);
}

int UIModernLook::completionRowWidth(int textChars, int detailChars) const
{
    return 3 * ROW_PAD + BADGE_W + textChars * _glyphW +
           (detailChars > 0 ? (COMPLETION_GAP + detailChars) * _glyphW : 0);
}

void UIModernLook::paintCompletionRow(UIPaintContext &ctx, const UIRect &r,
                                      const UICompletionRowView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme  &t = *ctx.theme;
    UIColor         fg, bg, kind, dim;
    int             x = r.x + ROW_PAD, y = textY(r), right = r.right() - ROW_PAD;
    int             detailW = chars(view.detail, view.detailLen) * _glyphW;
    int             textEnd = view.detailLen > 0 ? right - detailW - COMPLETION_GAP * _glyphW
                                                 : right;

    rowColors(t, view.selected, view.focused, view.enabled, &fg, &bg);
    kind = view.selected ? fg : t.color(view.role);
    dim = view.selected ? fg : t.color(UI_ROLE_LIST_DISABLED);
    p.fillRect(r, t.color(UI_ROLE_LIST_BG));
    if (view.selected) {
        p.fillRounded(inset(r, 2, 0), _control, bg);
    }
    if (view.badge) {
        drawBadge(p, t, x, r, view.badge, view.role);
    }
    x += BADGE_W + ROW_PAD;
    x = p.drawTextOver(x, y, view.label, view.labelLen, kind, CORE_MAX(textEnd - x, 0) / _glyphW);
    x = p.drawTextOver(x, y, view.tail, view.tailLen, dim, CORE_MAX(textEnd - x, 0) / _glyphW);
    if (view.detailLen > 0) {
        int dx = CORE_MAX(right - detailW, x + COMPLETION_GAP * _glyphW);
        p.drawTextOver(dx, y, view.detail, view.detailLen, dim, CORE_MAX(right - dx, 0) / _glyphW);
    }
}

int UIModernLook::treeTextX(const UITreeRowView &view) const
{
    int x = treeExpanderX(view.depth) + treeExpanderWidth() + 2;
    if (view.icon != UI_ICON_NONE) {
        x += UIModernIcons::ICON_SIZE + 6;
    }
    return view.badge ? x + BADGE_W + ROW_PAD : x;
}

void UIModernLook::paintTreeRow(UIPaintContext &ctx, const UIRect &r,
                                const UITreeRowView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg, bg;
    UIRect mark(r.x + treeExpanderX(view.depth), r.y, treeExpanderWidth(), r.h);
    int x = mark.right() + 2;
    UIRect icon(x, r.y, UIModernIcons::ICON_SIZE, r.h);

    rowColors(t, view.selected, view.focused, view.enabled, &fg, &bg);
    p.fillRect(r, t.color(UI_ROLE_LIST_BG));
    if (view.selected) {
        p.fillRounded(inset(r, 2, 0), _control, bg);
    }
    if (view.expandable) {
        UIColor c = view.selected ? fg : t.color(UI_ROLE_INPUT_ARROW);
        if (view.expanded) {
            drawMaskIn(p, mark, UI_MARK_CHEVRON_DOWN, c);
        } else {
            drawMaskIn(p, mark, UI_MARK_CHEVRON_RIGHT, c);
        }
    }
    if (view.icon != UI_ICON_NONE) {
        drawIcon(p, t, icon, view.icon, fg, view.selected && view.focused);
        x = icon.right() + 6;
    }
    if (view.badge && x + BADGE_W < r.right()) {
        drawBadge(p, t, x, r, view.badge, view.badgeRole);
    }
    x = r.x + treeTextX(view);
    if (x < r.right()) {
        x = p.drawTextOver(x, textY(r), view.text, view.accentFrom, fg, (r.right() - x) / _glyphW);
    }
    if (x < r.right() && view.accentFrom < view.len) {
        p.drawTextOver(x, textY(r), view.text + view.accentFrom, view.len - view.accentFrom,
                       view.selected && view.focused ? fg : t.color(view.accent),
                       (r.right() - x) / _glyphW);
    }
}

void UIModernLook::paintTextLine(UIPaintContext &ctx, const UIRect &r,
                                 const UITextLineView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIColor fg = t.color(view.fg), selFg = t.color(view.selFg);
    int ty = textY(UIRect(r.x, r.y, r.w, _line)), cols = (r.w + _glyphW - 1) / _glyphW, i;

    p.fillRect(r, t.color(view.bg));
    for (i = 0; i < view.markCount; i++) {
        int a = CORE_MAX(view.marks[2 * i] - view.first, 0);
        int b = CORE_MIN(view.marks[2 * i + 1] - view.first, cols);
        if (b > a) {
            p.fillRect(UIRect(r.x + a * _glyphW, r.y, (b - a) * _glyphW, _line),
                       t.color(UI_ROLE_EDITOR_MATCH_BG));
        }
    }
    for (i = 0; i < view.braceCount; i++) {
        int c = view.braces[i] - view.first;
        if (c >= 0 && c < cols) {
            p.fillRect(UIRect(r.x + c * _glyphW, r.y, _glyphW, _line),
                       t.color(UI_ROLE_EDITOR_BRACE_BG));
        }
    }
    /* Guides: a line at the left of their column, behind the text (IntelliJ's). */
    if (view.margin >= view.first && view.margin - view.first < cols) {
        p.fillRect(UIRect(r.x + (view.margin - view.first) * _glyphW, r.y, 1, _line),
                   t.color(UI_ROLE_EDITOR_MARGIN));
    }
    for (i = 0; i < view.guideCount; i++) {
        int c = view.guides[i] - view.first;
        if (c >= 0 && c < cols) {
            p.fillRect(UIRect(r.x + c * _glyphW, r.y, 1, _line),
                       t.color(UI_ROLE_EDITOR_INDENT_GUIDE));
        }
    }
    for (i = 0; i < cols; i++) {
        int c = view.first + i, x = r.x + i * _glyphW;
        bool sel = uiTextLineSelected(view, c);
        if (sel) {
            p.fillRect(UIRect(x, r.y, _glyphW, _line), t.color(view.selBg));
        }
        if (c < view.len) {
            p.drawGlyphOver(x, ty, view.chars[c],
                            sel ? selFg : view.colors ? t.color(view.colors[c]) : fg);
        }
    }
    for (int k = 0; k < UI_PROBLEM_SEVERITY_COUNT; k++) { /* the least first: the worst over */
        for (i = 0; i < view.problemCount; i++) {
            const UIProblemSpan &s = view.problems[i];
            if (s.severity == k) {
                paintProblemWave(p, r, view, s, t.color(uiProblemRole(s.severity)));
            }
        }
    }
    for (i = 0; st.focused && i < view.cursorCount; i++) {
        int cursor = view.cursors[i];
        if (cursor >= view.first && cursor - view.first < cols) {
            p.fillRect(UIRect(r.x + (cursor - view.first) * _glyphW, ty - 1, 1, _glyphH + 2), fg);
        }
    }
}

/* A problem's wave under its columns, as IntelliJ's: two pixels up, two down, at the line's
 * foot. */
void UIModernLook::paintProblemWave(UIPixelPainter &p, const UIRect &r, const UITextLineView &view,
                                    const UIProblemSpan &s, UIColor color) const
{
    int a = CORE_MAX(s.begin - view.first, 0) * _glyphW, b = (s.end - view.first) * _glyphW;
    int foot = r.y + _line - 2;
    b = CORE_MIN(b, r.w);
    for (int x = a; x < b; x++) {
        p.fillRect(UIRect(r.x + x, foot - ((x >> 1) & 1), 1, 1), color);
    }
}

/* The numbers right-aligned, with room for a glyph at each side. */
/* The marks' column (two characters wide), the numbers, a character's
 * room before the text. */
/* GUTTER_GAP: pixels between the fold markers and the text. */
enum { GUTTER_MARK_CHARS = 2, GUTTER_DOT = 12, GUTTER_GAP = 6 };

/* The '?' in a conditional breakpoint's dot. */
static const uint16_t QUESTION_ROWS[] = { 0x7000, 0x8800, 0x0800, 0x3000, 0x2000, 0x0000,
                                          0x2000 };
static const UIMask   QUESTION = { 5, 7, QUESTION_ROWS };
/* Fold markers, IntelliJ's chevrons: down on a block that folds, right on a folded one. */
static const uint16_t FOLD_OPEN_ROWS[] = { 0x8200, 0x4400, 0x2800, 0x1000 };
static const UIMask   FOLD_OPEN = { 7, 4, FOLD_OPEN_ROWS };
static const uint16_t FOLD_FOLDED_ROWS[] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x2000, 0x4000,
                                             0x8000 };
static const UIMask   FOLD_FOLDED = { 4, 7, FOLD_FOLDED_ROWS };

int UIModernLook::gutterWidth(int digits, int noteChars) const
{
    return (GUTTER_MARK_CHARS + digits + 1 + (noteChars > 0 ? noteChars + 1 : 0)) * _glyphW +
           GUTTER_GAP;
}

int UIModernLook::gutterFoldWidth() const
{
    return _glyphW + GUTTER_GAP;
}

int UIModernLook::gutterMarkWidth() const
{
    return GUTTER_MARK_CHARS * _glyphW;
}

/* A breakpoint is a round dot (a ring where no code is), as IntelliJ's;
 * the stop's arrow shows over it. */
void UIModernLook::paintGutterRow(UIPaintContext &ctx, const UIRect &r,
                                  const UIGutterRowView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(view.current ? UI_ROLE_GUTTER_CURRENT : UI_ROLE_GUTTER_FG);
    UIColor bg = t.color(UI_ROLE_GUTTER_BG);
    UIRect line(r.x, r.y, r.w, _line);
    int right = r.right() - GUTTER_GAP;   /* the fold markers' column's end */
    int notes = view.noteChars > 0 ? view.noteChars + 1 : 0;
    int x = right - (2 + notes) * _glyphW, n = view.number;
    int d = CORE_MIN((int)GUTTER_DOT, _line - 4);

    p.fillRect(r, bg);
    if (notes > 0) {   /* the notes' column in its colors, a note right-aligned (ASCII) */
        UIColor nbg = t.color(UI_ROLE_GUTTER_NOTE_BG);
        p.fillRect(UIRect(right - (1 + notes) * _glyphW, r.y, notes * _glyphW, r.h), nbg);
        if (view.note != NULL) {
            int w = CORE_MIN((int)strlen(view.note), view.noteChars);
            p.drawText(right - (1 + w) * _glyphW, textY(line), view.note, (size_t)w,
                       t.color(UI_ROLE_GUTTER_NOTE_FG), nbg);
        }
    }
    for (; n > 0 && x >= r.x + GUTTER_MARK_CHARS * _glyphW; n /= 10, x -= _glyphW) {
        p.drawGlyphOver(x, textY(line), (uint32_t)('0' + n % 10), fg);
    }
    if (view.marks & (UI_GUTTER_BREAKPOINT | UI_GUTTER_BREAKPOINT_UNPLACED)) {
        UIRect dot(r.x + (GUTTER_MARK_CHARS * _glyphW - d) / 2, r.y + (_line - d) / 2, d, d);
        UIRole role = view.marks & UI_GUTTER_NO_SUSPEND ? UI_ROLE_GUTTER_NO_SUSPEND
                                                        : UI_ROLE_GUTTER_BREAKPOINT;
        p.fillRounded(dot, d / 2, t.color(role));
        if (!(view.marks & UI_GUTTER_BREAKPOINT)) {   /* a ring */
            p.fillRounded(UIRect(dot.x + 2, dot.y + 2, d - 4, d - 4), d / 2 - 2, bg);
        } else if (view.marks & UI_GUTTER_CONDITIONAL && d >= QUESTION.height + 2) {
            p.drawMask(dot.x + (d - QUESTION.width) / 2, dot.y + (d - QUESTION.height) / 2,
                       QUESTION, bg);
        }
    }
    if (view.marks & UI_GUTTER_EXECUTION) {
        p.drawGlyphOver(r.x + (GUTTER_MARK_CHARS * _glyphW - _glyphW) / 2, textY(line), 0x25BA,
                        t.color(UI_ROLE_GUTTER_EXECUTION));
    }
    if (view.fold != UI_GUTTER_FOLD_NONE) {   /* centered in the last column */
        const UIMask &m = view.fold == UI_GUTTER_FOLD_FOLDED ? FOLD_FOLDED : FOLD_OPEN;
        p.drawMask(right - _glyphW + (_glyphW - m.width) / 2, r.y + (_line - m.height) / 2,
                   m, fg);
    }
}

/* Between a text area's bars: the text's color, as the bars show it. */
void UIModernLook::paintScrollCorner(UIPaintContext &ctx, const UIRect &r) const
{
    pixels(ctx).fillRect(r, ctx.theme->color(UI_ROLE_INPUT_BG));
}

/* ---- Tabs (tab controls and panel headers alike) ------------------------ */

/* A tab: its text with TAB_PAD at each side. */
enum { TAB_PAD = 12 };

int UIModernLook::tabWidthFor(size_t chars) const
{
    return (int)chars * _glyphW + 2 * TAB_PAD;
}

UIRect UIModernLook::tabStripRect(const UIRect &control) const
{
    return UIRect(control.x, control.y, control.w, CORE_MIN(tabRowHeight(), control.h));
}

int UIModernLook::tabWidth(const UIHotkeyLabel &label) const
{
    return tabWidthFor(label.text().charCount());
}

/* Below the strip, kept apart from its line as related controls are. */
UIRect UIModernLook::tabPageRect(const UIRect &control) const
{
    int top = tabRowHeight() + spacing(UI_SPACING_RELATED).h;
    return UIRect(control.x, control.y + top, control.w, CORE_MAX(control.h - top, 0));
}

/* Text colors of tabs by what they lie on: a tab control on a dialog, or
 * a panel's header on the list color. The marks are the same on both. */
struct TabRoles {
    UIRole current, other;
};

static const TabRoles TAB_ROLES[] = {
    { UI_ROLE_TAB_SELECTED_FG, UI_ROLE_PANEL_TITLE },   /* UIModernLook::TABS_ON_DIALOG */
    { UI_ROLE_LIST_FG, UI_ROLE_LIST_DISABLED }           /* UIModernLook::TABS_ON_PANEL */
};

/* One tab: the mark of the current one (TAB_STYLE: an accent line along
 * its bottom, or its background filled), then its text. `hotkey` is the index of
 * the underlined letter, -1 for none. Every row of tabs paints them here,
 * so tab controls and panels look alike. */
void UIModernLook::paintTab(UIPixelPainter &p, const UITheme &t, const UIRect &tab,
                            const TabText &text, const TabState &state) const
{
    bool filled = _tabStyle == UI_TAB_FILLED;
    UIRole fg = !state.enabled            ? UI_ROLE_LABEL_DISABLED
              : state.lit && filled       ? UI_ROLE_TAB_FOCUSED_FG
              : state.current             ? TAB_ROLES[state.on].current
                                          : TAB_ROLES[state.on].other;
    int maxChars = CORE_MAX(tab.w - 2 * TAB_PAD, 0) / _glyphW;

    if (state.current) {
        /* The face fills the tab down to the row's line; the accent line
         * lies inside it, along its bottom, clear of its round corners. */
        UIRect face(tab.x + 1, tab.y + 1, tab.w - 2, tab.h - 2);
        if (filled || state.lit) {
            p.fillRounded(face, _control,
                          t.color(state.lit && filled ? UI_ROLE_TAB_FOCUSED_BG
                                                      : UI_ROLE_HOVER_BG));
        }
        if (!filled) {
            p.fillRounded(UIRect(face.x + _control, face.bottom() - 3, face.w - 2 * _control, 3),
                          1, t.color(UI_ROLE_ACCENT));
        }
    }
    drawHotkeyText(p, tab.x + TAB_PAD, textY(tab), text.text, text.len, text.hotkey,
                   t.color(fg), maxChars);
}

/* The line under a row of tabs, and the marks of tabs hidden at its ends. */
void UIModernLook::paintTabRowEdges(UIPixelPainter &p, const UITheme &t, const UIRect &row,
                                    int width, bool moreBefore, bool moreAfter) const
{
    UIColor arrow = t.color(UI_ROLE_INPUT_ARROW);
    p.fillRect(UIRect(row.x, row.bottom() - 1, width, 1), t.color(UI_ROLE_SEPARATOR));
    if (moreBefore) {
        drawMaskIn(p, UIRect(row.x - 6, row.y, 6, row.h), UI_MARK_CHEVRON_LEFT, arrow);
    }
    if (moreAfter) {
        drawMaskIn(p, UIRect(row.right(), row.y, 6, row.h), UI_MARK_CHEVRON_RIGHT, arrow);
    }
}

void UIModernLook::paintTabControl(UIPaintContext &ctx, const UIRect &r,
                                   const UITabStripView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    const UIControlState &st = view.state;
    UIRect strip = tabStripRect(r);
    int x = strip.x + tabStripStart(), i;

    paintTabRowEdges(p, t, UIRect(strip.x + 6, strip.y, strip.w - 12, strip.h), r.w,
                     view.moreBefore, view.moreAfter);
    for (i = 0; i < view.count; i++) {
        const UIHotkeyLabel &label = *view.labels[i];
        UIRect tab(x, strip.y, tabWidth(label), strip.h);
        TabText text = { label.text().cStr(), label.text().length(),
                         st.enabled ? label.hotkeyIndex() : -1 };
        TabState state = { TABS_ON_DIALOG, i == view.current,
                           i == view.current && st.focused && st.enabled, st.enabled };
        paintTab(p, t, tab, text, state);
        x += tab.w;
    }
}

/* ---- Tooltips, splitters, toolbars ------------------------------------ */

/* A tooltip: its parts (code, text, footer) one under the other, a line
 * between them, in a rounded box (its shadow painted by the widget). A
 * plain line of text gets less room above and below. */
enum { TIP_PAD_X = 12, TIP_PAD_Y = 8, TIP_PLAIN_PAD_Y = 3, TIP_GAP = 6, TIP_RADIUS = 6 };

/* The parts that have lines, in order. */
/* The tooltip's image in pixels (1 x 1 units). */
static UISize tipImage(const UITooltipView &view)
{
    return view.image ? view.image->size(1, 1) : UISize(0, 0);
}

/* The parts shown (the text's also for the image alone, which goes under it) and their rows
 * of text. */
static int tipParts(const UITooltipView &view, const UITooltipLines &lines,
                    const UIWrappedText **parts, int *rows)
{
    const UIWrappedText *all[3] = { &lines.code, &lines.text, &lines.footer };
    int                  i, n = 0;
    *rows = 0;
    for (i = 0; i < 3; i++) {
        if (all[i]->lineCount() > 0 || (i == 1 && view.image)) {
            parts[n++] = all[i];
            *rows += all[i]->lineCount();
        }
    }
    return n;
}

static bool tipIsPlain(const UITooltipView &view, int rows)
{
    return view.codeLen == 0 && view.footerLen == 0 && rows <= 1 && !view.image;
}

UISize UIModernLook::tooltipSize(const UITooltipView &view) const
{
    UITooltipLines       lines(view, TOOLTIP_CHARS);
    const UIWrappedText *parts[3];
    int                  rows, n = tipParts(view, lines, parts, &rows);
    int                  padY = tipIsPlain(view, rows) ? TIP_PLAIN_PAD_Y : TIP_PAD_Y;
    UISize               image = tipImage(view);
    return UISize(CORE_MAX(lines.widest() * _glyphW, image.w) + 2 * TIP_PAD_X,
                  (rows > 0 || image.h == 0 ? CORE_MAX(rows, 1) * _line : 0) + image.h +
                      2 * padY + CORE_MAX(n - 1, 0) * (2 * TIP_GAP + 1));
}

/* A line of code: each character in its role's color, the emphasized
 * ones bold (drawn twice, a pixel apart). */
static void drawCodeLine(UIPixelPainter &p, const UITheme &t, int x, int y,
                         const UITooltipView &view, UITextSpan line, UIColor plain)
{
    size_t i = line.offset, end = line.offset + line.len;
    while (i < end) {
        uint32_t cp;
        size_t   n = core_utf8_decode(view.code + i, end - i, &cp);
        UIColor  c = view.roles ? t.color(view.roles[i]) : plain;
        p.drawGlyphOver(x, y, cp, c);
        if ((int)i >= view.emBegin && (int)i < view.emEnd) {
            p.drawGlyphOver(x + 1, y, cp, c);
        }
        x += p.fontMetrics().width;
        i += n;
    }
}

UISize UIModernLook::imageSize(const UITooltipImage &image) const
{
    return image.size(1, 1);
}

void UIModernLook::paintImage(UIPaintContext &ctx, const UIRect &r,
                              const UITooltipImage &image) const
{
    UIColor bg = ctx.theme->color(UI_ROLE_DIALOG_BG);
    if (!image.empty()) {
        UISize s = imageSize(image);
        pixels(ctx).drawImage(UIRect(r.x, r.y, s.w, s.h), image.on(bg));
    }
}

void UIModernLook::paintTooltip(UIPaintContext &ctx, const UIRect &r,
                                const UITooltipView &view) const
{
    UIPixelPainter      &p = pixels(ctx);
    const UITheme       &t = *ctx.theme;
    UITooltipLines       lines(view, TOOLTIP_CHARS);
    const UIWrappedText *parts[3];
    UIColor              fg = t.color(UI_ROLE_TOOLTIP_FG);
    int                  rows, n = tipParts(view, lines, parts, &rows), k, i;
    UISize               image = tipImage(view);
    int                  y = r.y + (tipIsPlain(view, rows) ? TIP_PLAIN_PAD_Y : TIP_PAD_Y);
    int                  x = r.x + TIP_PAD_X, maxChars = CORE_MAX(r.w - 2 * TIP_PAD_X, 0) / _glyphW;

    paintBox(p, r, TIP_RADIUS, t.color(UI_ROLE_TOOLTIP_BG), t.color(UI_ROLE_DIALOG_FRAME), 1);
    for (k = 0; k < n; k++) {
        const UIWrappedText *part = parts[k];
        const char *text = part == &lines.code ? view.code
                         : part == &lines.text ? view.text
                                               : view.footer;
        UIColor color = part == &lines.footer ? t.color(UI_ROLE_PANEL_TITLE) : fg;
        if (k > 0) {
            y += TIP_GAP;
            p.fillRect(UIRect(r.x + 1, y, CORE_MAX(r.w - 2, 0), 1), t.color(UI_ROLE_BORDER));
            y += TIP_GAP + 1;
        }
        for (i = 0; i < part->lineCount(); i++, y += _line) {
            UITextSpan line = part->line(i);
            int        ty = textY(UIRect(r.x, y, r.w, _line));
            if (part == &lines.code) {
                drawCodeLine(p, t, x, ty, view, line, fg);
            } else {
                p.drawTextOver(x, ty, text + line.offset, line.len, color, maxChars);
            }
        }
        if (part == &lines.text && image.h > 0) {   /* the image under the text */
            p.drawImage(UIRect(x, y, image.w, image.h),
                        view.image->on(t.color(UI_ROLE_TOOLTIP_BG)));
            y += image.h;
        }
    }
}

void UIModernLook::paintSplitter(UIPaintContext &ctx, const UIRect &r,
                                 const UISplitterView &view) const
{
    const UITheme &t = *ctx.theme;
    UIPixelPainter &p = pixels(ctx);
    if (view.lined) {   /* a hairline in the middle, the panel's background around it */
        bool across = view.orientation == UI_HORIZONTAL;
        p.fillRect(r, t.color(UI_ROLE_LIST_BG));
        p.fillRect(across ? UIRect(r.x + r.w / 2, r.y, 1, r.h) : UIRect(r.x, r.y + r.h / 2, r.w, 1),
                   t.color(view.active ? UI_ROLE_SPLITTER_ACTIVE : UI_ROLE_PANEL_FRAME));
        return;
    }
    p.fillRect(r, t.color(!view.enabled  ? UI_ROLE_SPLITTER_FG
                          : view.active ? UI_ROLE_SPLITTER_ACTIVE
                                        : UI_ROLE_SPLITTER_FG));
}

/* IntelliJ's sections' titles: each at its section's start, a hairline under the row and
 * one where each bar's goes on. */
void UIModernLook::paintSectionHeader(UIPaintContext &ctx, const UIRect &r,
                                      const UISectionHeaderView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    UIColor line = t.color(UI_ROLE_PANEL_FRAME);
    UIColor title = t.color(view.enabled ? UI_ROLE_PANEL_TITLE : UI_ROLE_LABEL_DISABLED);
    p.fillRect(r, t.color(UI_ROLE_LIST_BG));
    p.fillRect(UIRect(r.x, r.bottom() - 1, r.w, 1), line);
    for (int k = 0; k < view.count; k++) {
        int end = k + 1 < view.count && view.bars[k + 1] >= 0 ? view.bars[k + 1] : r.right();
        if (view.bars[k] >= 0) {
            p.fillRect(UIRect(view.bars[k] + view.barWidth / 2, r.y, 1, r.h), line);
        }
        if (view.titleLens[k] > 0 && end - view.starts[k] > 16) {
            p.drawTextOver(view.starts[k] + 8, textY(r), view.titles[k], view.titleLens[k], title,
                           (end - view.starts[k] - 16) / _glyphW);
        }
    }
}


int UIModernLook::toolItemWidth(const UIToolItemView &item) const
{
    return item.separator           ? TOOL_SEPARATOR_W
         : item.widget > 0           ? item.widget + TOOL_SEPARATOR_W
         : item.icon != UI_ICON_NONE ? TOOL_ICON_W
                                     : chars(item.text, item.len) * _glyphW + 16;
}

void UIModernLook::paintToolBar(UIPaintContext &ctx, const UIRect &bar,
                                const UIToolItemView *items, int count, int pressed,
                                bool more) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    int i, x = bar.x + toolBarStart();

    p.fillRect(bar, t.color(UI_ROLE_MENU_BG));
    p.fillRect(UIRect(bar.x, bar.bottom() - 1, bar.w, 1), t.color(UI_ROLE_SEPARATOR));
    for (i = 0; i < count; i++) {
        const UIToolItemView &it = items[i];
        int w = toolItemWidth(it);
        if (it.separator) {
            p.fillRect(UIRect(x + TOOL_SEPARATOR_W / 2, bar.y + 8, 1, bar.h - 16),
                       t.color(UI_ROLE_SEPARATOR));
        } else if (it.widget == 0) {
            if (i == pressed) {
                p.fillRounded(UIRect(x, bar.y + 4, w, bar.h - 8), _control,
                              t.color(UI_ROLE_HOVER_BG));
            }
            if (it.icon != UI_ICON_NONE) {
                drawIcon(p, t, UIRect(x, bar.y, w, bar.h), it.icon,
                         t.color(UI_ROLE_MENU_DISABLED), !it.enabled);
            } else {
                p.drawTextOver(x + 8, textY(bar), it.text, it.len,
                               t.color(it.enabled ? UI_ROLE_MENU_FG : UI_ROLE_MENU_DISABLED));
            }
        }
        x += w;
    }
    if (more) {
        UIRect m(bar.right() - toolBarMoreWidth(), bar.y + 4, toolBarMoreWidth(), bar.h - 8);
        if (pressed == count) {
            p.fillRounded(m, _control, t.color(UI_ROLE_HOVER_BG));
        }
        p.drawGlyphOver(m.x + (m.w - _glyphW) / 2, textY(m), 0x00BB, t.color(UI_ROLE_MENU_FG));
    }
}

int UIModernLook::pathSegmentWidth(const char *text, size_t len) const
{
    return chars(text, len) * _glyphW + 8;
}

/* A field with the parts of the path; the part pointed at shows selected. */
void UIModernLook::paintPathBar(UIPaintContext &ctx, const UIRect &r,
                                const UIPathBarView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    UIColor fg = t.color(view.state.enabled ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED);
    UIColor arrow = t.color(UI_ROLE_INPUT_ARROW);
    bool focusRing = view.state.focused && view.state.enabled;
    int i;

    paintBox(p, r, _control, t.color(UI_ROLE_INPUT_BG),
             t.color(focusRing ? UI_ROLE_FOCUS_RING : UI_ROLE_BORDER),
             focusRing ? CORE_MAX(_ring, 1) : 1);
    if (view.elided) {
        p.drawGlyphOver(r.x + 4, textY(r), 0x2026, arrow);   /* … */
    }
    for (i = 0; i < view.count; i++) {
        const UIPathSegmentView &sg = view.segments[i];
        UIRect seg(r.x + sg.x, r.y + 3, sg.w, r.h - 6);
        bool hot = i == view.hot;
        if (hot) {
            p.fillRounded(seg, _control, t.color(UI_ROLE_INPUT_SELECTED_BG));
        }
        p.drawTextOver(seg.x + 4, textY(r), sg.text, sg.len,
                       hot ? t.color(UI_ROLE_INPUT_SELECTED_FG) : fg,
                       CORE_MAX(sg.w - 8, 0) / _glyphW);
        if (sg.separatorAfter) {
            drawMaskIn(p, UIRect(seg.right(), r.y, pathSeparatorWidth(), r.h),
                       UI_MARK_CHEVRON_RIGHT, arrow);
        }
    }
}

/* ---- Docking ----------------------------------------------------------- */

/* A group is a header with the tabs (from the left) and, while it is
 * active, the menu and hide buttons at the right; the panel lies below,
 * inset by a band that resizes a floating group. A floating group is
 * outlined, with rounded corners. */
enum { DOCK_BUTTON_W = 24, DOCK_BUTTONS = 2 * DOCK_BUTTON_W + 8, DOCK_EDGE = 3 };

UIRect UIModernLook::dockStripRect(const UIRect &group, bool list) const
{
    int buttons = DOCK_BUTTONS + (list ? DOCK_BUTTON_W : 0);
    return UIRect(group.x + 4, group.y, CORE_MAX(group.w - 4 - buttons, 0),
                  CORE_MIN(headerHeight(), group.h));
}

int UIModernLook::dockTabWidth(const UIString &title) const
{
    return tabWidthFor(title.charCount());
}

UIRect UIModernLook::dockClientRect(const UIRect &group, const UIDockGroupView &view) const
{
    int bottom = view.openBottom ? 0 : DOCK_EDGE;
    return UIRect(group.x + DOCK_EDGE, group.y + headerHeight(),
                  CORE_MAX(group.w - 2 * DOCK_EDGE, 0),
                  CORE_MAX(group.h - headerHeight() - bottom, 0));
}

/* Hide at the right end, the menu left of it, the list left of that. */
UIRect UIModernLook::dockButtonRect(const UIRect &group, UIDockPart part) const
{
    int slot = part == UI_DOCK_PART_HIDE ? 0 : part == UI_DOCK_PART_MENU ? 1 : 2;
    return UIRect(group.right() - 4 - (slot + 1) * DOCK_BUTTON_W, group.y + 3, DOCK_BUTTON_W,
                  headerHeight() - 6);
}

UIDockPart UIModernLook::dockPartAt(const UIRect &group, const UIDockGroupView &view, int x,
                                    int y) const
{
    if (!group.contains(x, y)) {
        return UI_DOCK_PART_NONE;
    }
    if (y - group.y < headerHeight()) {
        if (view.active && dockButtonRect(group, UI_DOCK_PART_HIDE).contains(x, y)) {
            return UI_DOCK_PART_HIDE;
        }
        if (view.active && dockButtonRect(group, UI_DOCK_PART_MENU).contains(x, y)) {
            return UI_DOCK_PART_MENU;
        }
        if (view.list && dockButtonRect(group, UI_DOCK_PART_LIST).contains(x, y)) {
            return UI_DOCK_PART_LIST;
        }
        return UI_DOCK_PART_STRIP;
    }
    return dockClientRect(group, view).contains(x, y) ? UI_DOCK_PART_CLIENT : UI_DOCK_PART_BORDER;
}

UISize UIModernLook::dockMinSize() const
{
    return UISize(120, headerHeight() + 2 * _line);
}

void UIModernLook::paintDockGroup(UIPaintContext &ctx, const UIRect &r,
                                  const UIDockGroupView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    bool lit = view.active && view.enabled;
    UIRect strip = dockStripRect(r, view.list);
    int x = strip.x, i;

    /* Floating: a box of its own, outlined like a window. */
    if (view.floating) {
        paintBox(p, r, _corner, t.color(UI_ROLE_LIST_BG),
                 t.color(lit ? UI_ROLE_FRAME_ACTIVE : UI_ROLE_FRAME_INACTIVE), 1);
    } else {
        p.fillRect(r, t.color(UI_ROLE_LIST_BG));
    }
    paintTabRowEdges(p, t, UIRect(strip.x + 2, r.y, strip.w, strip.h), r.w, false, false);
    for (i = 0; i < view.count && x < strip.right(); i++) {
        const UIString &title = *view.titles[i];
        UIRect tab(x, r.y, CORE_MIN(dockTabWidth(title), strip.right() - x), strip.h);
        TabText text = { title.cStr(), title.length(), -1 };
        TabState state = { TABS_ON_PANEL, i == view.current, lit && i == view.current,
                           view.enabled };
        paintTab(p, t, tab, text, state);
        x += tab.w;
    }
    if (lit) {
        UIColor icon = t.color(UI_ROLE_FRAME_ICON);
        UIRect menu = dockButtonRect(r, UI_DOCK_PART_MENU);
        UIRect hide = dockButtonRect(r, UI_DOCK_PART_HIDE);
        if (view.pressed == UI_DOCK_PART_MENU) {
            p.fillRounded(menu, _control, t.color(UI_ROLE_HOVER_BG));
        }
        if (view.pressed == UI_DOCK_PART_HIDE) {
            p.fillRounded(hide, _control, t.color(UI_ROLE_HOVER_BG));
        }
        drawMaskIn(p, menu, UI_MARK_MORE, icon);
        drawMaskIn(p, hide, UI_MARK_HIDE, icon);
    }
    if (view.list) {
        UIRect list = dockButtonRect(r, UI_DOCK_PART_LIST);
        if (view.pressed == UI_DOCK_PART_LIST) {
            p.fillRounded(list, _control, t.color(UI_ROLE_HOVER_BG));
        }
        drawMaskIn(p, list, UI_MARK_CHEVRON_DOWN,
                   t.color(view.enabled ? UI_ROLE_FRAME_ICON : UI_ROLE_LABEL_DISABLED));
    }
}

/* ---- Document tabs ------------------------------------------------------ */

/* A header of tabs as a panel's, each with a close button after its text;
 * the document fills the rest. */
enum { DOC_CLOSE_W = 16, DOC_CLOSE_GAP = 4 };

UIRect UIModernLook::documentStripRect(const UIRect &area) const
{
    return UIRect(area.x + 4, area.y, CORE_MAX(area.w - 8, 0),
                  CORE_MIN(headerHeight(), area.h));
}

int UIModernLook::documentTabWidth(const UIString &title) const
{
    return tabWidthFor(title.charCount()) + DOC_CLOSE_W - DOC_CLOSE_GAP;
}

UIRect UIModernLook::documentCloseRect(const UIRect &tab) const
{
    return UIRect(tab.right() - TAB_PAD - DOC_CLOSE_W + DOC_CLOSE_GAP,
                  tab.y + (tab.h - DOC_CLOSE_W) / 2, DOC_CLOSE_W, DOC_CLOSE_W);
}

UIRect UIModernLook::documentPageRect(const UIRect &area) const
{
    return UIRect(area.x, area.y + headerHeight(), area.w,
                  CORE_MAX(area.h - headerHeight(), 0));
}

void UIModernLook::paintDocumentTabs(UIPaintContext &ctx, const UIRect &r,
                                     const UIDocumentTabsView &view) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    bool lit = view.active && view.enabled;
    UIRect strip = documentStripRect(r);
    int x = strip.x, i;

    p.fillRect(UIRect(r.x, r.y, r.w, strip.h), t.color(UI_ROLE_LIST_BG));
    paintTabRowEdges(p, t, UIRect(strip.x + 2, r.y, strip.w - 4, strip.h), r.w,
                     view.moreBefore, view.moreAfter);
    for (i = 0; i < view.count && x < strip.right(); i++) {
        const UIString &title = *view.titles[i];
        int full = documentTabWidth(title);
        UIRect tab(x, r.y, CORE_MIN(full, strip.right() - x), strip.h);
        TabText text = { title.cStr(), title.length(), -1 };
        TabState state = { TABS_ON_PANEL, i == view.current, lit && i == view.current,
                           view.enabled };
        paintTab(p, t, tab, text, state);   /* the text keeps clear of the button */
        if (tab.w == full) {
            UIRect close = documentCloseRect(UIRect(tab.x, tab.y, full, tab.h));
            if (i == view.pressedClose) {
                p.fillRounded(close, _control, t.color(UI_ROLE_HOVER_BG));
            }
            drawMaskIn(p, close, UI_MARK_CLOSE, t.color(UI_ROLE_FRAME_ICON));
        }
        x += tab.w;
    }
}

/* The place, tinted with the accent and outlined. */
void UIModernLook::paintDockDrop(UIPaintContext &ctx, const UIRect &r) const
{
    UIPixelPainter &p = pixels(ctx);
    UIColor accent = ctx.theme->color(UI_ROLE_ACCENT);
    p.blendRect(r, accent, 48);
    p.strokeRounded(r, _control, 2, accent);
}

UISize UIModernLook::dockDragTabSize(const UIString &title) const
{
    return UISize(dockTabWidth(title), headerHeight());
}

/* The tab, see-through (what lies under it shows), outlined in the accent. */
void UIModernLook::paintDockDragTab(UIPaintContext &ctx, const UIRect &r,
                                    const UIString &title) const
{
    UIPixelPainter &p = pixels(ctx);
    const UITheme &t = *ctx.theme;
    p.blendRect(r, t.color(UI_ROLE_LIST_BG), 160);
    p.strokeRounded(r, _control, 1, t.color(UI_ROLE_ACCENT));
    drawHotkeyText(p, r.x + TAB_PAD, textY(r), title.cStr(), title.length(), -1,
                   t.color(TAB_ROLES[TABS_ON_PANEL].current),
                   CORE_MAX(r.w - 2 * TAB_PAD, 0) / _glyphW);
}
