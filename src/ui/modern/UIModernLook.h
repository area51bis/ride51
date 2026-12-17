/*
 * ui/modern/UIModernLook.h - The modern look (D-034): flat surfaces, thin
 * borders, an accent color, antialiased rounded corners and soft shadows,
 * drawn in logical pixels with the modern font (UIPixelFont: the built-in
 * 8x16 one or a system font, D-077) (03 §7).
 *
 * Its shape comes from the theme's options (UI_OPTION_LIST): corner radii,
 * the shadow (on or off), tab styles, focus ring width, scroll bars and
 * the line spacing (added to the font's height). applyTheme() takes them; every metric derives from
 * them, so a theme can make the look denser or rounder without code.
 *
 * Layout of the main parts (units = logical pixels; L = line height):
 *   window      1-unit border, title bar L + 4 high with the title at the
 *               left and the zoom and close buttons at the right; resized
 *               from a band along the sides and the bottom
 *   menus       rows L high, separators 9 high, 4 units of padding
 *   panels      a header L + 6 high with the tabs (drawn as a tab
 *               control's), menu and hide buttons
 *   controls    rows one line high; fields, combos and buttons L + 4
 *
 * Windows, dialogs and menus cast a drop shadow (when the theme's SHADOW
 * option is on): their shape moved right and down, blurred, inside the
 * room the window manager reserves for it (shadowSize()).
 */
#ifndef UI_MODERN_LOOK_H
#define UI_MODERN_LOOK_H

#include "ui/modern/UIPixelPainter.h"
#include "ui/UILook.h"
#include "ui/UITheme.h"

class UIModernLook : public UILook {
public:
    /* Text cells of `font`'s size (the painter draws with that font). */
    explicit UIModernLook(const UIFontMetrics &font = UIPixelFont::builtinMetrics());

    virtual const char *styleId() const { return "modern"; }
    virtual void applyTheme(const UITheme &theme);

    virtual UISize shadowSize() const;
    virtual UIRect clientRect(const UIRect &frame) const;
    virtual UISize frameSize(const UISize &client) const;
    virtual UISize minWindowSize() const;
    virtual int    menuBarHeight() const { return _line + 4; }
    virtual int    statusBarHeight() const { return _line; }

    virtual UIFramePart framePartAt(const UIRect &frame, const UIFrameInfo &info, int x,
                                    int y) const;

    virtual int    menuBarStart() const { return 6; }
    virtual int    menuBarItemWidth(const UIHotkeyLabel &label) const;
    virtual UISize menuPopupSize(const UIMenuItemView *items, int count) const;
    virtual int    menuPopupItemAt(const UIMenuItemView *items, int count, int y) const;
    virtual int    menuPopupItemY(const UIMenuItemView *items, int index) const;
    virtual int    statusBarStart() const { return 4; }
    virtual int    statusItemWidth(const UIStatusItemView &item) const;

    virtual UISize   spacing(UISpacing kind) const;
    virtual bool     smoothScrolling() const { return true; }
    virtual UIInsets dialogMargins() const { return UIInsets(16, 16, 16, 16); }

    virtual int    charWidth() const { return _glyphW; }
    virtual int    lineHeight() const { return _line; }
    virtual int    fieldHeight() const { return _line + 4; }
    virtual UISize buttonSize(const UIButtonView &view) const;
    virtual UISize checkSize(const UICheckView &view) const;
    virtual UISize labelSize(const UILabelView &view) const;
    virtual UIRect panelClientRect(const UIRect &panel) const;
    virtual UIRect listClientRect(const UIRect &list) const;
    virtual UIRect textInputTextRect(const UIRect &input) const;
    virtual int    scrollBarThickness() const { return _scrollBar; }
    virtual int    scrollBarArrowLength() const { return _scrollArrows ? _scrollBar : 0; }
    virtual int    scrollBarMinThumb() const { return 16; }
    virtual int    progressBarHeight() const { return _line; }
    virtual int    sliderHeight() const { return _line + 2 * (_ring + 1); }
    virtual int    sliderThumbWidth() const { return _line + 2 * (_ring + 1); }   /* its ring */
    virtual int    comboArrowWidth() const { return 24; }
    virtual int    treeExpanderX(int depth) const { return 4 + 16 * depth; }
    virtual int    treeExpanderWidth() const { return 16; }
    virtual UIRect tabStripRect(const UIRect &control) const;
    virtual int    tabStripStart() const { return 0; }
    virtual int    tabWidth(const UIHotkeyLabel &label) const;
    virtual UIRect tabPageRect(const UIRect &control) const;
    virtual UISize tooltipSize(const UITooltipView &view) const;
    virtual UISize imageSize(const UITooltipImage &image) const;
    virtual int    completionRowWidth(int textChars, int detailChars) const;
    virtual int    splitterThickness(bool quiet) const
    {
        CORE_UNUSED(quiet);
        return 3;
    }
    virtual int    toolBarHeight() const { return _line + 8; }
    virtual int    toolBarStart() const { return 6; }
    virtual int    toolItemWidth(const UIToolItemView &item) const;
    virtual int    toolBarMoreWidth() const { return 24; }
    virtual int    pathSegmentWidth(const char *text, size_t len) const;
    virtual int    pathSeparatorWidth() const { return 12; }
    virtual int    pathElisionWidth() const { return 16; }
    virtual UIRect     dockStripRect(const UIRect &group, bool list) const;
    virtual int        dockTabWidth(const UIString &title) const;
    virtual UIRect     dockClientRect(const UIRect &group, const UIDockGroupView &view) const;
    virtual UIDockPart dockPartAt(const UIRect &group, const UIDockGroupView &view, int x,
                                  int y) const;
    virtual UIRect     dockButtonRect(const UIRect &group, UIDockPart part) const;
    virtual UISize     dockMinSize() const;
    virtual UIRect     documentStripRect(const UIRect &area) const;
    virtual int        documentTabWidth(const UIString &title) const;
    virtual UIRect     documentCloseRect(const UIRect &tab) const;
    virtual UIRect     documentPageRect(const UIRect &area) const;
    virtual UISize     dockDragThreshold() const { return UISize(6, 6); }
    virtual int        dockEdgeZone() const { return 16; }

    virtual void paintDesktop(UIPaintContext &ctx, const UIRect &area) const;
    virtual void paintShadow(UIPaintContext &ctx, const UIRect &frame) const;
    virtual void paintFrame(UIPaintContext &ctx, const UIRect &frame,
                            const UIFrameInfo &info) const;
    virtual void paintMenuBar(UIPaintContext &ctx, const UIRect &bar,
                              const UIHotkeyLabel *const *labels, int count,
                              int selected) const;
    virtual void paintMenuPopup(UIPaintContext &ctx, const UIRect &frame,
                                const UIMenuItemView *items, int count, int selected) const;
    virtual void paintStatusBar(UIPaintContext &ctx, const UIRect &bar,
                                const UIStatusItemView *items, int count,
                                int pressed) const;

    virtual void paintButton(UIPaintContext &ctx, const UIRect &r,
                             const UIButtonView &view) const;
    virtual void paintCheck(UIPaintContext &ctx, const UIRect &r, const UICheckView &view) const;
    virtual void paintLabel(UIPaintContext &ctx, const UIRect &r, const UILabelView &view) const;
    virtual void paintText(UIPaintContext &ctx, const UIRect &r, const UITextView &view) const;
    virtual void paintPanel(UIPaintContext &ctx, const UIRect &r, const UIPanelView &view) const;
    virtual void paintControlBar(UIPaintContext &ctx, const UIRect &r) const;
    virtual void paintTextInput(UIPaintContext &ctx, const UIRect &r,
                                const UITextInputView &view) const;
    virtual void paintScrollBar(UIPaintContext &ctx, const UIRect &r,
                                const UIScrollBarView &view) const;
    virtual void paintListRow(UIPaintContext &ctx, const UIRect &r,
                              const UIListRowView &view) const;
    virtual void paintListEmpty(UIPaintContext &ctx, const UIRect &r, bool enabled) const;
    virtual void paintListFrame(UIPaintContext &ctx, const UIRect &r,
                                const UIControlState &state) const;
    virtual void paintProgressBar(UIPaintContext &ctx, const UIRect &r,
                                  const UIProgressView &view) const;
    virtual void paintSlider(UIPaintContext &ctx, const UIRect &r,
                             const UISliderView &view) const;
    virtual void paintComboField(UIPaintContext &ctx, const UIRect &r,
                                 const UIComboView &view) const;
    virtual void paintComboArrow(UIPaintContext &ctx, const UIRect &r,
                                 const UIComboView &view) const;
    virtual int    treeTextX(const UITreeRowView &view) const;
    virtual void paintTreeRow(UIPaintContext &ctx, const UIRect &r,
                              const UITreeRowView &view) const;
    virtual void paintCompletionRow(UIPaintContext &ctx, const UIRect &r,
                                    const UICompletionRowView &view) const;
    virtual void paintTextLine(UIPaintContext &ctx, const UIRect &r,
                               const UITextLineView &view) const;
    virtual int  gutterWidth(int digits, int noteChars) const;
    virtual int  gutterMarkWidth() const;
    virtual int  gutterFoldWidth() const;
    virtual void paintGutterRow(UIPaintContext &ctx, const UIRect &r,
                                const UIGutterRowView &view) const;
    virtual void paintScrollCorner(UIPaintContext &ctx, const UIRect &r) const;
    virtual void paintTabControl(UIPaintContext &ctx, const UIRect &r,
                                 const UITabStripView &view) const;
    virtual void paintTooltip(UIPaintContext &ctx, const UIRect &r,
                              const UITooltipView &view) const;
    virtual void paintImage(UIPaintContext &ctx, const UIRect &r,
                            const UITooltipImage &image) const;
    virtual void paintSplitter(UIPaintContext &ctx, const UIRect &r,
                               const UISplitterView &view) const;
    virtual void paintSectionHeader(UIPaintContext &ctx, const UIRect &r,
                                    const UISectionHeaderView &view) const;
    virtual void paintPathBar(UIPaintContext &ctx, const UIRect &r,
                              const UIPathBarView &view) const;
    virtual void paintToolBar(UIPaintContext &ctx, const UIRect &bar,
                              const UIToolItemView *items, int count, int pressed,
                              bool more) const;
    virtual void paintDockGroup(UIPaintContext &ctx, const UIRect &r,
                                const UIDockGroupView &view) const;
    virtual void paintDockDrop(UIPaintContext &ctx, const UIRect &r) const;
    virtual UISize dockDragTabSize(const UIString &title) const;
    virtual void   paintDockDragTab(UIPaintContext &ctx, const UIRect &r,
                                    const UIString &title) const;
    virtual void paintDocumentTabs(UIPaintContext &ctx, const UIRect &r,
                                   const UIDocumentTabsView &view) const;

    /* The pixel painter of a modern paint context (paired by construction). */
    static UIPixelPainter &pixels(UIPaintContext &ctx);

private:
    /* The font's cell. */
    int  _glyphW;
    int  _glyphH;
    /* From the theme's options. */
    int  _line;          /* line height (rows, fields, text) */
    int  _corner;        /* radius of windows, popups */
    int  _control;       /* radius of controls */
    bool _shadow;
    int  _ring;          /* focus ring width */
    int  _scrollBar;
    bool _scrollArrows;
    int  _tabStyle;

    /* Tabs: what they lie on (TabRoles), and how one is drawn. */
    enum TabSurface { TABS_ON_DIALOG, TABS_ON_PANEL };
    struct TabText {
        const char *text;
        size_t      len;
        int         hotkey;   /* index of the underlined letter, -1 = none */
    };
    struct TabState {
        TabSurface on;
        bool       current;
        bool       lit;       /* current and focused */
        bool       enabled;
    };

    int titleHeight() const { return _line + 4; }
    /* Every row of tabs (tab controls, panel headers) is this high. */
    int tabRowHeight() const { return _line + 6; }
    int headerHeight() const { return tabRowHeight(); }
    int separatorHeight() const { return 9; }
    /* y of one line of text centred in `r`. */
    int textY(const UIRect &r) const;
    /* A kind's letter in a circle of `role`'s color at `x`, centred in row `r`. */
    void drawBadge(UIPixelPainter &p, const UITheme &t, int x, const UIRect &r, uint32_t badge,
                   UIRole role) const;
    /* A tab's width with `chars` characters. */
    int tabWidthFor(size_t chars) const;
    /* A filled box with a border `borderWidth` thick (the focus ring is a
     * thicker border in the ring color, inside the box). */
    void paintProblemWave(UIPixelPainter &p, const UIRect &r, const UITextLineView &view,
                          const UIProblemSpan &s, UIColor color) const;
    void paintBox(UIPixelPainter &p, const UIRect &r, int radius, UIColor fill, UIColor border,
                  int borderWidth) const;
    void paintTab(UIPixelPainter &p, const UITheme &t, const UIRect &tab, const TabText &text,
                  const TabState &state) const;
    void paintTabRowEdges(UIPixelPainter &p, const UITheme &t, const UIRect &row, int width,
                          bool moreBefore, bool moreAfter) const;
};

#endif /* UI_MODERN_LOOK_H */
