/*
 * ui/retro/UIRetroLook.h - The retro (Turbo Vision-like) look: character
 * cells, box-drawing frames and classic shadows (03 §6).
 */
#ifndef UI_RETRO_LOOK_H
#define UI_RETRO_LOOK_H

#include "ui/retro/UICellPainter.h"
#include "ui/UILook.h"

class UIRetroLook : public UILook {
public:
    UIRetroLook() : _shadow(true) {}

    virtual const char *styleId() const { return "retro"; }
    /* Of the theme's options, only SHADOW. */
    virtual void   applyTheme(const UITheme &theme);
    virtual UISize shadowSize() const { return _shadow ? UISize(2, 1) : UISize(0, 0); }
    virtual UIRect clientRect(const UIRect &frame) const;
    virtual UISize frameSize(const UISize &client) const;
    virtual UISize minWindowSize() const { return UISize(16, 5); }
    virtual int    menuBarHeight() const { return 1; }
    virtual int    statusBarHeight() const { return 1; }
    virtual int    toolBarHeight() const { return 1; }
    virtual int    toolBarStart() const { return 1; }
    virtual int    toolItemWidth(const UIToolItemView &item) const;
    virtual int    toolBarMoreWidth() const { return 3; }

    virtual UIFramePart framePartAt(const UIRect &frame, const UIFrameInfo &info, int x,
                                    int y) const;

    virtual int    menuBarStart() const { return 1; }
    virtual int    menuBarItemWidth(const UIHotkeyLabel &label) const;
    virtual UISize menuPopupSize(const UIMenuItemView *items, int count) const;
    virtual int    menuPopupItemAt(const UIMenuItemView *items, int count, int y) const;
    virtual int    menuPopupItemY(const UIMenuItemView *items, int index) const
    {
        CORE_UNUSED(items);
        return index + 1;
    }
    virtual int    statusBarStart() const { return 1; }
    virtual int    statusItemWidth(const UIStatusItemView &item) const;

    virtual UISize   spacing(UISpacing kind) const;
    virtual bool     smoothScrolling() const { return false; }
    virtual UIInsets dialogMargins() const { return UIInsets(2, 1, 2, 1); }

    virtual int    charWidth() const { return 1; }
    virtual int    lineHeight() const { return 1; }
    virtual int    fieldHeight() const { return 1; }
    virtual UISize buttonSize(const UIButtonView &view) const;
    virtual UISize checkSize(const UICheckView &view) const;
    virtual UISize labelSize(const UILabelView &view) const;
    virtual UIRect panelClientRect(const UIRect &panel) const;
    /* Lists stand out by their colors; a frame takes no room. */
    virtual UIRect listClientRect(const UIRect &list) const { return list; }
    virtual UIRect textInputTextRect(const UIRect &input) const;
    virtual int    scrollBarThickness() const { return 1; }
    virtual int    scrollBarArrowLength() const { return 1; }
    virtual int    scrollBarMinThumb() const { return 1; }
    virtual int    progressBarHeight() const { return 1; }
    virtual int    sliderHeight() const { return 1; }
    virtual int    sliderThumbWidth() const { return 1; }
    virtual int    comboArrowWidth() const { return 1; }
    virtual int    treeExpanderX(int depth) const { return 2 * depth; }
    virtual int    treeExpanderWidth() const { return 1; }
    virtual UIRect tabStripRect(const UIRect &control) const;
    virtual int    tabStripStart() const { return 1; }
    virtual int    tabWidth(const UIHotkeyLabel &label) const;
    virtual UIRect tabPageRect(const UIRect &control) const;
    virtual UISize tooltipSize(const UITooltipView &view) const;
    virtual UISize imageSize(const UITooltipImage &image) const;
    virtual int    completionRowWidth(int textChars, int detailChars) const;
    virtual int    splitterThickness(bool quiet) const { return quiet ? 0 : 1; }
    virtual int    pathSegmentWidth(const char *text, size_t len) const;
    virtual int    pathSeparatorWidth() const { return 1; }
    virtual int    pathElisionWidth() const { return 1; }
    virtual UIRect     dockStripRect(const UIRect &group, bool list) const;
    virtual int        dockTabWidth(const UIString &title) const;
    virtual UIRect     dockClientRect(const UIRect &group, const UIDockGroupView &view) const;
    virtual UIDockPart dockPartAt(const UIRect &group, const UIDockGroupView &view, int x,
                                  int y) const;
    virtual UIRect     dockButtonRect(const UIRect &group, UIDockPart part) const;
    virtual UISize     dockMinSize() const { return UISize(12, 4); }
    virtual UIRect     documentStripRect(const UIRect &area) const;
    virtual int        documentTabWidth(const UIString &title) const;
    virtual UIRect     documentCloseRect(const UIRect &tab) const;
    virtual UIRect     documentPageRect(const UIRect &area) const;
    virtual UISize     dockDragThreshold() const { return UISize(2, 1); }
    virtual int        dockEdgeZone() const { return 1; }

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
    virtual void paintToolBar(UIPaintContext &ctx, const UIRect &bar,
                              const UIToolItemView *items, int count, int pressed,
                              bool more) const;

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
                                const UIControlState &state) const
    {
        CORE_UNUSED(ctx);
        CORE_UNUSED(r);
        CORE_UNUSED(state);
    }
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
    virtual void paintDockGroup(UIPaintContext &ctx, const UIRect &r,
                                const UIDockGroupView &view) const;
    virtual void paintDockDrop(UIPaintContext &ctx, const UIRect &r) const;
    virtual UISize dockDragTabSize(const UIString &title) const;
    virtual void   paintDockDragTab(UIPaintContext &ctx, const UIRect &r,
                                    const UIString &title) const;
    virtual void paintDocumentTabs(UIPaintContext &ctx, const UIRect &r,
                                   const UIDocumentTabsView &view) const;

    /* The cell painter of a retro paint context (paired by construction). */
    static UICellPainter &cells(UIPaintContext &ctx);

private:
    bool _shadow;
};

#endif /* UI_RETRO_LOOK_H */
