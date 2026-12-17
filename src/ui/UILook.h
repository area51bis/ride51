/*
 * ui/UILook.h - How each widget kind is drawn and measured in a style
 * (03 §2, §4). Widgets keep the behaviour; the look keeps the appearance.
 *
 * Frame coordinates are local to the window widget: the frame occupies
 * (0, 0, w - shadow.w, h - shadow.h), and the shadow lies beyond it.
 */
#ifndef UI_LOOK_H
#define UI_LOOK_H

#include "ui/UICommandTable.h"
#include "ui/UIIcon.h"
#include "ui/UITheme.h"
#include "ui/UITooltipContent.h"
#include "ui/UIWidget.h"

/* The two styles (D-032, D-034): how things are drawn, chosen apart from
 * the theme. */
enum UIStyle {
    UI_STYLE_RETRO,
    UI_STYLE_MODERN
};

enum UIFrameState {
    UI_FRAME_INACTIVE,
    UI_FRAME_ACTIVE,
    UI_FRAME_DRAGGING
};

enum UIFrameKind {
    UI_FRAME_WINDOW,
    UI_FRAME_DIALOG
};

enum UIFramePart {
    UI_FRAME_PART_NONE,
    UI_FRAME_PART_CLIENT,
    UI_FRAME_PART_TITLE,     /* drag to move */
    UI_FRAME_PART_CLOSE,
    UI_FRAME_PART_ZOOM,
    /* Drag to resize: the edges and corners a window resizes from (the
     * top row is the title). */
    UI_FRAME_PART_RESIZE_LEFT,
    UI_FRAME_PART_RESIZE_RIGHT,
    UI_FRAME_PART_RESIZE_BOTTOM,
    UI_FRAME_PART_RESIZE_BOTTOM_LEFT,
    UI_FRAME_PART_RESIZE_BOTTOM_RIGHT,
    UI_FRAME_PART_BORDER
};

struct UIFrameInfo {
    const char  *title;      /* UTF-8 */
    size_t       titleLen;
    int          number;     /* window number shown in the frame; 0 = none */
    UIFrameKind  kind;
    UIFrameState state;
    bool         closable;
    bool         zoomable;
    bool         resizable;
    bool         zoomed;
    UIFramePart  pressed;    /* frame button drawn pressed, or NONE */
};

/* One entry of an open menu, as the look needs it. */
struct UIMenuItemView {
    const UIHotkeyLabel *label;      /* NULL for a separator */
    const char          *shortcut;   /* formatted ("Ctrl+S"), may be empty */
    bool                 enabled;
    bool                 submenu;
    bool                 checked;    /* a ✓ before the label */
    UIIcon               icon;       /* the command's, or UI_ICON_NONE */
};

/* One item of the status bar: the shortcut text and the command label. */
struct UIStatusItemView {
    const char          *key;        /* "F1", "Alt+X" */
    const UIHotkeyLabel *label;
    bool                 enabled;
};

/* ---- Controls (spec §4.3) ---------------------------------------------- */

/* The states every control shows. */
struct UIControlState {
    bool enabled;
    bool focused;
    bool pressed;   /* held down by the mouse or the keyboard */
};

enum UIButtonKind {
    UI_BUTTON_PUSH,   /* face with a shadow */
    UI_BUTTON_TEXT    /* only the text (toolbars, inline actions) */
};

struct UIButtonView {
    const UIHotkeyLabel *label;
    UIIcon               icon;        /* a text button shows it instead of its label (a
                                       * panel's tool row); UI_ICON_NONE: the label */
    UIButtonKind         kind;
    UIControlState       state;
    bool                 isDefault;   /* runs on Enter in its dialog */
    bool                 onDialog;    /* on a dialog's face, else on a panel or a window (a text
                                       * button takes that surface's colors) */
};

enum UICheckState {
    UI_CHECK_OFF,
    UI_CHECK_ON,
    UI_CHECK_MIXED    /* indeterminate */
};

struct UICheckView {
    const UIHotkeyLabel *label;
    UICheckState         check;
    bool                 radio;   /* round mark, ON or OFF only */
    UIControlState       state;
};

struct UILabelView {
    const UIHotkeyLabel *label;
    UIIcon               icon;      /* shown instead of the text (UILabel::setIcon); NONE */
    bool                 enabled;
    bool                 onDialog;  /* on a dialog's face, else on a panel or a window */
};

/* One line of plain text (no hotkey), e.g. of a UIStaticText. */
struct UITextView {
    const char *text;   /* UTF-8 */
    size_t      len;
    bool        enabled;
    bool        onDialog;   /* on a dialog's face, else on a panel or a window */
};

struct UIPanelView {
    const char *title;      /* UTF-8, may be empty */
    size_t      titleLen;
    bool        enabled;
};

/* A single-line text field. Positions are code point indices into `text`. */
struct UITextInputView {
    const char    *text;
    size_t         len;
    int            first;       /* first visible character */
    int            cursor;
    int            selBegin;   /* selection [selBegin, selEnd), may be empty */
    int            selEnd;
    UIControlState state;
    bool           arrowAfter;  /* a drop-down arrow follows the field (combo) */
};

/* A combo box: the chosen text (non-editable field) and the arrow that
 * opens its list. */
struct UIComboView {
    const char    *text;   /* UTF-8; unused when painting only the arrow */
    size_t         len;
    UIControlState state;
    bool           open;   /* the list is shown */
};

enum UIScrollPart {
    UI_SCROLL_NONE,
    UI_SCROLL_BACK_ARROW,    /* up / left */
    UI_SCROLL_FWD_ARROW,     /* down / right */
    UI_SCROLL_BACK_PAGE,     /* track before the thumb */
    UI_SCROLL_FWD_PAGE,      /* track after the thumb */
    UI_SCROLL_THUMB
};

/* Scroll bar geometry along its length (units), computed by the widget from
 * the look's metrics: arrows at both ends, the thumb inside the track. */
struct UIScrollBarView {
    UIOrientation  orientation;
    int            thumbPos;   /* from the start of the bar */
    int            thumbLen;   /* 0 = no thumb (nothing to scroll) */
    UIScrollPart   pressed;
    bool           enabled;
    UIRole         background;   /* what the bar lies on (its owner's color) */
};

struct UIListRowView {
    const char *text;
    size_t      len;
    bool        selected;
    bool        focused;    /* the list has the focus */
    bool        enabled;
    UIIcon      icon;       /* UI_ICON_NONE: none; the modern look draws it before the text,
                             * the retro one its character (if it has one) at the right end */
};

/* One row of a tree: indentation guides, expander and text. */
struct UITreeRowView {
    const char *text;         /* UTF-8 */
    size_t      len;
    UIIcon      icon;         /* before the text, in looks that draw icons */
    uint32_t    badge;        /* a letter before the text in `badgeRole`'s color; 0: none */
    UIRole      badgeRole;
    size_t      accentFrom;   /* the text from this byte on in `accent`'s color (unless
                               * selected with the focus); `len`: none */
    UIRole      accent;
    int         depth;        /* 0 = top level */
    uint32_t    guides;       /* bit k (1 <= k < depth): the line of the
                               * ancestor at depth k goes on below this row */
    bool        last;         /* last child of its parent */
    bool        expandable;   /* shows an expander */
    bool        expanded;
    bool        selected;
    bool        focused;      /* the tree has the focus */
    bool        enabled;
};

/* One row of a list of names (completion, symbols; D-047): a badge (a
 * letter in the color of the name's kind), the name in that color, a
 * dimmed tail after it ("(int x, int y)") and a dimmed detail at the
 * right edge ("int"). */
struct UICompletionRowView {
    uint32_t    badge;       /* a letter; 0 = none */
    UIRole      role;        /* the kind's color (SYNTAX_*) */
    const char *label;
    size_t      labelLen;
    const char *tail;
    size_t      tailLen;
    const char *detail;
    size_t      detailLen;
    bool        selected;
    bool        focused;     /* the list is the one in use */
    bool        enabled;
};

/* A problem's severity, the least first (VS Code's error, warning and
 * information); its role: DIAG_NOTE, DIAG_WARNING, DIAG_ERROR. */
enum UIProblemSeverity {
    UI_PROBLEM_INFO,
    UI_PROBLEM_WARNING,
    UI_PROBLEM_ERROR,
    UI_PROBLEM_SEVERITY_COUNT
};
UIRole uiProblemRole(UIProblemSeverity severity);

/* A problem the code editor marks in a line: display columns [begin, end)
 * and its severity (the modern look waves a line under it, the retro look
 * colors its text). */
struct UIProblemSpan {
    int               begin, end;
    UIProblemSeverity severity;
};

/* One line of a text area or of the code editor, as display columns (a
 * tab already turned into spaces). The widget chooses the roles (fields
 * and editor differ, the current line may have its own background) and
 * whether a selection shows (an empty one when not). */
struct UITextLineView;
/* Whether column `c` of the line is selected (any of its selections). */
bool uiTextLineSelected(const UITextLineView &view, int c);

struct UITextLineView {
    const uint32_t *chars;      /* the line from its start, at least to the */
    int             len;        /* last column shown (len < its length then) */
    int             first;      /* first visible column */
    const int      *selections; /* selected columns, pairs [begin, end) in order; len */
    int             selectionCount;   /* stands for the line break */
    const int      *cursors;    /* the columns of the cursors on the line (shown with */
    int             cursorCount;      /* the focus; several carets: several) */
    UIRole          fg;
    UIRole          bg;
    UIRole          selFg;
    UIRole          selBg;
    const UIRole   *colors;     /* text role of each column [0, len); NULL: all fg */
    const int      *marks;      /* column pairs [start, end) shown in EDITOR_MATCH_BG */
    int             markCount;  /* pairs (the selection shows over them) */
    const UIProblemSpan *problems;  /* by begin; NULL: none */
    int             problemCount;
    const int      *guides;     /* columns of indent guides (blank columns of the */
    int             guideCount; /* indentation), in EDITOR_INDENT_GUIDE */
    int             margin;     /* the right margin's guide: left of this column (-1: none), */
                                /* in EDITOR_MARGIN, behind the text */
    const int      *braces;     /* columns of matched braces, on EDITOR_BRACE_BG */
    int             braceCount;
    UIControlState  state;
};

/* Marks in the code editor's gutter, left of the line numbers (flags). */
enum UIGutterMark {
    UI_GUTTER_BREAKPOINT = 1,          /* a breakpoint on the line */
    UI_GUTTER_BREAKPOINT_UNPLACED = 2, /* one where no code is (hollow) */
    UI_GUTTER_EXECUTION = 4,           /* where the program stopped */
    UI_GUTTER_CONDITIONAL = 8,         /* the breakpoint has a condition (retro: a diamond; */
                                       /* modern: a '?' in the dot) */
    UI_GUTTER_NO_SUSPEND = 16          /* it does not stop the program (GUTTER_NO_SUSPEND) */
};

/* A fold marker in the code editor's gutter, in its last column, before the text. */
enum UIGutterFold {
    UI_GUTTER_FOLD_NONE,
    UI_GUTTER_FOLD_OPEN,     /* a block that can be folded starts on the line */
    UI_GUTTER_FOLD_FOLDED    /* ... and it is folded */
};

/* One line's row of the code editor's gutter: its marks, its number and
 * its note (a language's count for the line: T-states), right of the
 * number in a column of its own, and its fold marker. */
struct UIGutterRowView {
    int         number;     /* from 1; 0: below the text, no number */
    int         digits;     /* the width of the widest number; 0: no numbers */
    bool        current;    /* the cursor's line */
    unsigned    marks;      /* UIGutterMark flags */
    const char *note;       /* NULL or "": none on this line */
    int         noteChars;  /* the notes' column, in characters; 0: no column */
    UIGutterFold fold;
};

/* The tab strip and page frame of a tab control. */
struct UITabStripView {
    const UIHotkeyLabel *const *labels;   /* the tabs shown, left to right */
    int                         count;
    int                         current;    /* index into labels; -1 = not shown */
    bool                        moreBefore; /* tabs hidden at either side */
    bool                        moreAfter;
    UIControlState              state;
};

/* A splitter's bar. UI_HORIZONTAL: panes side by side, the bar is a
 * column between them; UI_VERTICAL: panes one above the other. */
struct UISplitterView {
    UIOrientation orientation;
    bool          active;    /* focused or being dragged */
    bool          enabled;
    bool          lined;     /* a line between sections (UISections), in the panel's frame
                              * color, not a bar */
};

/* The header row of sections side by side (UISections): each section's title at its start,
 * a line along the row, a joint over each bar between them:
 *   ─ Call Stack ──────┬─ Variables ─────────┬─ Watches ──── */
struct UISectionHeaderView {
    enum { MAX_SECTIONS = 8 };
    const char *titles[MAX_SECTIONS];   /* UTF-8 */
    size_t      titleLens[MAX_SECTIONS];
    int         starts[MAX_SECTIONS];   /* where each section starts (x in the row) */
    int         bars[MAX_SECTIONS];     /* where the bar before each starts (none: -1) */
    int         barWidth;               /* of every bar */
    int         count;
    bool        enabled;
};

/* One item of a toolbar. */
struct UIToolItemView {
    const char *text;        /* UTF-8; unused for a separator or a widget */
    size_t      len;
    UIIcon      icon;        /* the command's; a look may show it instead */
    bool        separator;
    bool        enabled;
    int         widget;      /* a widget item's width (the widget paints itself); 0: none */
};

/* One part of a path bar ("/", "home", "user"), laid out by the widget. */
struct UIPathSegmentView {
    const char *text;          /* UTF-8 */
    size_t      len;
    int         x;             /* local, in units */
    int         w;
    bool        separatorAfter;  /* a separator follows at x + w */
};

/* A path whose parts can be chosen (file choosers). */
struct UIPathBarView {
    const UIPathSegmentView *segments;   /* the parts shown */
    int                      count;
    bool                     elided;     /* parts before the first are hidden */
    int                      hot;        /* index into segments: pointed at,
                                          * pressed or keyboard-selected; -1 */
    UIControlState           state;
};

/* A slider (UISlider): where its value lies between its ends. */
struct UISliderView {
    int            permille;   /* 0..1000 */
    UIControlState state;      /* pressed: its thumb dragged */
};

struct UIProgressView {
    int  permille;    /* 0..1000 */
    bool showText;   /* "42%" over the bar */
    bool enabled;
};

/* ---- Docking (03 §6) --------------------------------------------------- */

/* Parts of a dock group (a tab group of panels). The tabs themselves are
 * found by the widget in the strip (UITabStrip). */
enum UIDockPart {
    UI_DOCK_PART_NONE,
    UI_DOCK_PART_CLIENT,     /* the current panel */
    UI_DOCK_PART_STRIP,      /* the row of tabs: tabs, or the empty part */
    UI_DOCK_PART_MENU,       /* button: the panel menu */
    UI_DOCK_PART_HIDE,       /* button: hide the current panel */
    UI_DOCK_PART_LIST,       /* button: the list of the group's panels, while
                              * their tabs do not all fit (Android Studio's) */
    UI_DOCK_PART_BORDER
};

/* A dock group, docked or floating (both look the same): a frame whose
 * top row has the tabs and the buttons. */
struct UIDockGroupView {
    const UIString *const *titles;   /* the tabs shown, left to right */
    int                    count;
    int                    current;  /* index into titles; -1 = not shown */
    bool                   list;     /* the tabs do not all fit: the list button */
    bool                   active;   /* the focus is inside */
    bool                   maximized;
    bool                   floating; /* not docked: above the documents */
    UIDockPart             pressed;  /* button held down, or NONE */
    bool                   enabled;
    bool                   openBottom;   /* docked with a framed group right
                                          * below: a look may leave out its
                                          * bottom edge (that one's row of
                                          * tabs parts them), so its panel
                                          * reaches as low as the documents
                                          * beside it (modern; retro keeps
                                          * its box whole) */
};

/* The tabs of the document area (D-035): the documents shown in the strip,
 * from the first one that fits, each with its close button. */
struct UIDocumentTabsView {
    const UIString *const *titles;   /* the tabs shown, left to right */
    int                    count;
    int                    current;      /* index into titles; -1 = not shown */
    bool                   moreBefore;   /* tabs hidden at either side */
    bool                   moreAfter;
    bool                   active;       /* the focus is inside */
    int                    pressedClose; /* index into titles, -1 = none */
    bool                   enabled;
};

/* Standard gaps between laid out controls (UIGrid, UIBox, UIDialog). */
enum UISpacing {
    UI_SPACING_NONE,      /* touching */
    UI_SPACING_RELATED,   /* controls of one group: a label and its field, the
                           * rows of a form, the buttons of a row */
    UI_SPACING_GROUP      /* between groups, and before a dialog's buttons */
};

class UILook {
public:
    virtual ~UILook();

    /* The state of a control as every look shows it. */
    static UIControlState controlState(const UIWidget &w, bool pressed);

    /* The style's name ("retro", "modern"): names its layout files. */
    virtual const char *styleId() const = 0;

    /* The theme in use changed (and once before the look is used). A look
     * whose metrics depend on the theme's options (D-034) keeps what it
     * needs; the screen lays everything out again afterwards. */
    virtual void applyTheme(const UITheme &theme);

    /* ---- Metrics (units) ----------------------------------------------- */

    virtual UISize shadowSize() const = 0;
    virtual UIRect clientRect(const UIRect &frame) const = 0;
    /* Frame size (shadow excluded) of a window whose client area is `client`:
     * the inverse of clientRect. */
    virtual UISize frameSize(const UISize &client) const = 0;
    virtual UISize minWindowSize() const = 0;
    virtual int    menuBarHeight() const = 0;
    virtual int    statusBarHeight() const = 0;

    /* ---- Hit testing --------------------------------------------------- */

    virtual UIFramePart framePartAt(const UIRect &frame, const UIFrameInfo &info, int x,
                                    int y) const = 0;

    /* Menu bar: items are laid out left to right from menuBarStart(), each
     * menuBarItemWidth() wide. */
    virtual int menuBarStart() const = 0;
    virtual int menuBarItemWidth(const UIHotkeyLabel &label) const = 0;

    /* Menu popup: frame size for the items (shadow excluded), the item at a
     * local y (or -1), and the y of an item (separators may be thinner
     * than items). */
    virtual UISize menuPopupSize(const UIMenuItemView *items, int count) const = 0;
    virtual int    menuPopupItemAt(const UIMenuItemView *items, int count, int y) const = 0;
    virtual int    menuPopupItemY(const UIMenuItemView *items, int index) const = 0;

    /* Status bar: items laid out like the menu bar. */
    virtual int statusBarStart() const = 0;
    virtual int statusItemWidth(const UIStatusItemView &item) const = 0;

    /* ---- Layout (units) ------------------------------------------------ */

    /* The gap of `kind` between two things side by side (w) and one above
     * the other (h). Every layout takes its gaps from here, so all dialogs
     * are spaced alike. */
    virtual UISize   spacing(UISpacing kind) const = 0;
    /* Whether views slide to where they are scrolled (UIScroller) or jump
     * there (by whole cells, in a text mode). */
    virtual bool     smoothScrolling() const = 0;
    /* Room between a dialog's frame and its controls. */
    virtual UIInsets dialogMargins() const = 0;

    /* The size of a rectangle whose part given by `inner` (one of the
     * rect members below, e.g. &UILook::listClientRect) is `content`:
     * the inverse of those members, for preferred sizes. */
    typedef UIRect (UILook::*InnerRect)(const UIRect &outer) const;
    UISize outerSize(InnerRect inner, const UISize &content) const;

    /* ---- Control metrics (units) --------------------------------------- */

    /* Width of one character of UI text; height of a line, the same for
     * rows, fields and text (a control that needs more adds to it). */
    virtual int    charWidth() const = 0;
    virtual int    lineHeight() const = 0;
    /* Height of a field (text inputs, combo boxes, path bars): a line and
     * the room its border needs. */
    virtual int    fieldHeight() const = 0;
    virtual UISize buttonSize(const UIButtonView &view) const = 0;
    virtual UISize checkSize(const UICheckView &view) const = 0;
    virtual UISize labelSize(const UILabelView &view) const = 0;
    virtual UIRect panelClientRect(const UIRect &panel) const = 0;
    /* A framed list or tree (UIListControl::setFramed): where its rows and
     * scroll bar go inside the frame. */
    virtual UIRect listClientRect(const UIRect &list) const = 0;
    /* Where the characters of a text input go. */
    virtual UIRect textInputTextRect(const UIRect &input) const = 0;
    virtual int    scrollBarThickness() const = 0;
    virtual int    scrollBarArrowLength() const = 0;
    virtual int    scrollBarMinThumb() const = 0;
    virtual int    progressBarHeight() const = 0;
    /* A slider's height, and its thumb's width: the thumb's middle is at the value, the
     * thumb inside the slider at both ends. */
    virtual int    sliderHeight() const = 0;
    virtual int    sliderThumbWidth() const = 0;
    /* Width of a combo box's drop-down arrow, at its right end. */
    virtual int    comboArrowWidth() const = 0;
    /* Where the expander of a tree row at `depth` lies (x and width). */
    virtual int    treeExpanderX(int depth) const = 0;
    virtual int    treeExpanderWidth() const = 0;
    /* Where a tree row's text starts, from the row's left (after its expander, icon and
     * badge): what paintTreeRow draws it at (an editor over it starts there). */
    virtual int    treeTextX(const UITreeRowView &view) const = 0;
    /* Tab control: tabs are laid out left to right from tabStripStart(),
     * each tabWidth() wide, within tabStripRect(); the current page fills
     * tabPageRect(). */
    virtual UIRect tabStripRect(const UIRect &control) const = 0;
    virtual int    tabStripStart() const = 0;
    virtual int    tabWidth(const UIHotkeyLabel &label) const = 0;
    virtual UIRect tabPageRect(const UIRect &control) const = 0;
    /* Size of a tooltip's box for what it shows (its shadow, shadowSize,
     * goes beyond): its code, text and footer, each broken at '\n' and
     * wrapped at TOOLTIP_CHARS characters, the parts apart. */
    enum { TOOLTIP_CHARS = 80 };
    virtual UISize tooltipSize(const UITooltipView &view) const = 0;
    /* Size of a picture in a dialog (UIImageBox): as a tooltip's (UITooltipImage::size). */
    virtual UISize imageSize(const UITooltipImage &image) const = 0;
    /* Width of a completion row whose name and tail take `textChars`
     * characters and its detail `detailChars`, all shown. */
    virtual int    completionRowWidth(int textChars, int detailChars) const = 0;
    /* Room a splitter's bar takes between its panes. A quiet bar (between
     * dock panels) can take none: the frames of the panels are then the
     * handles that move it (UIDockGroup). */
    virtual int    splitterThickness(bool quiet) const = 0;
    /* Toolbar: items are laid out left to right from toolBarStart(), each
     * toolItemWidth() wide (a widget item's room, around its width); when
     * they do not all fit, the last part of the bar, toolBarMoreWidth()
     * wide, holds a mark that lists the others. A command shows its icon
     * (the retro look: its own, a cell, UIRetroIcons). */
    virtual int    toolBarHeight() const = 0;
    virtual int    toolBarStart() const = 0;
    virtual int    toolItemWidth(const UIToolItemView &item) const = 0;
    virtual int    toolBarMoreWidth() const = 0;
    /* Path bar: each part as wide as pathSegmentWidth(), a separator of
     * pathSeparatorWidth() between the parts after the root, and a mark of
     * pathElisionWidth() first when leading parts do not fit. */
    virtual int    pathSegmentWidth(const char *text, size_t len) const = 0;
    virtual int    pathSeparatorWidth() const = 0;
    virtual int    pathElisionWidth() const = 0;

    /* Docking: a group's row of tabs (tabs are laid out from its left,
     * each dockTabWidth() wide), the area of its current panel, and its
     * parts; the smallest size of a group; how far the pointer moves
     * before pressing a tab becomes a drag; how thick the bands along the
     * edges of the dock area are (dropping there docks along the whole
     * edge). With `list` the row leaves room for the list button. */
    virtual UIRect     dockStripRect(const UIRect &group, bool list) const = 0;
    virtual int        dockTabWidth(const UIString &title) const = 0;
    virtual UIRect     dockClientRect(const UIRect &group, const UIDockGroupView &view) const = 0;
    virtual UIDockPart dockPartAt(const UIRect &group, const UIDockGroupView &view, int x,
                                  int y) const = 0;
    /* Where a group's button (UI_DOCK_PART_MENU, _HIDE or _LIST) is; its
     * menu opens below it. */
    virtual UIRect     dockButtonRect(const UIRect &group, UIDockPart part) const = 0;
    virtual UISize     dockMinSize() const = 0;
    /* Document tabs (D-035): the strip, a tab's width, the close button
     * inside a tab, and where the current document goes. */
    virtual UIRect     documentStripRect(const UIRect &area) const = 0;
    virtual int        documentTabWidth(const UIString &title) const = 0;
    virtual UIRect     documentCloseRect(const UIRect &tab) const = 0;
    virtual UIRect     documentPageRect(const UIRect &area) const = 0;
    virtual UISize     dockDragThreshold() const = 0;
    virtual int        dockEdgeZone() const = 0;

    /* ---- Painting ------------------------------------------------------ */

    virtual void paintDesktop(UIPaintContext &ctx, const UIRect &area) const = 0;
    /* Darkens what lies under the shadow of `frame`. */
    virtual void paintShadow(UIPaintContext &ctx, const UIRect &frame) const = 0;
    virtual void paintFrame(UIPaintContext &ctx, const UIRect &frame,
                            const UIFrameInfo &info) const = 0;
    /* `selected` = highlighted item, -1 for none. */
    virtual void paintMenuBar(UIPaintContext &ctx, const UIRect &bar,
                              const UIHotkeyLabel *const *labels, int count,
                              int selected) const = 0;
    virtual void paintMenuPopup(UIPaintContext &ctx, const UIRect &frame,
                                const UIMenuItemView *items, int count, int selected) const = 0;
    virtual void paintStatusBar(UIPaintContext &ctx, const UIRect &bar,
                                const UIStatusItemView *items, int count,
                                int pressed) const = 0;

    /* Controls paint inside `r`, local to the control. Controls without a
     * background of their own (labels, check boxes, text buttons) paint over
     * what their parent painted. */
    virtual void paintButton(UIPaintContext &ctx, const UIRect &r,
                             const UIButtonView &view) const = 0;
    virtual void paintCheck(UIPaintContext &ctx, const UIRect &r,
                            const UICheckView &view) const = 0;
    virtual void paintLabel(UIPaintContext &ctx, const UIRect &r,
                            const UILabelView &view) const = 0;
    virtual void paintText(UIPaintContext &ctx, const UIRect &r,
                           const UITextView &view) const = 0;
    virtual void paintPanel(UIPaintContext &ctx, const UIRect &r,
                            const UIPanelView &view) const = 0;
    /* The background of a bar of controls inside a document (the find
     * bar): controls on it look as on a dialog. */
    virtual void paintControlBar(UIPaintContext &ctx, const UIRect &r) const = 0;
    virtual void paintTextInput(UIPaintContext &ctx, const UIRect &r,
                                const UITextInputView &view) const = 0;
    virtual void paintScrollBar(UIPaintContext &ctx, const UIRect &r,
                                const UIScrollBarView &view) const = 0;
    /* One list row; `r` is the row. */
    virtual void paintListRow(UIPaintContext &ctx, const UIRect &r,
                              const UIListRowView &view) const = 0;
    /* The list area below the last row. */
    virtual void paintListEmpty(UIPaintContext &ctx, const UIRect &r, bool enabled) const = 0;
    /* The frame of a framed list, around listClientRect; `r` is the list. */
    virtual void paintListFrame(UIPaintContext &ctx, const UIRect &r,
                                const UIControlState &state) const = 0;
    virtual void paintProgressBar(UIPaintContext &ctx, const UIRect &r,
                                  const UIProgressView &view) const = 0;
    virtual void paintSlider(UIPaintContext &ctx, const UIRect &r,
                             const UISliderView &view) const = 0;
    /* The field of a non-editable combo box (arrow excluded). */
    virtual void paintComboField(UIPaintContext &ctx, const UIRect &r,
                                 const UIComboView &view) const = 0;
    virtual void paintComboArrow(UIPaintContext &ctx, const UIRect &r,
                                 const UIComboView &view) const = 0;
    virtual void paintTreeRow(UIPaintContext &ctx, const UIRect &r,
                              const UITreeRowView &view) const = 0;
    virtual void paintCompletionRow(UIPaintContext &ctx, const UIRect &r,
                                    const UICompletionRowView &view) const = 0;
    /* One line of a text area; also its empty lines (len 0, no cursor). */
    virtual void paintTextLine(UIPaintContext &ctx, const UIRect &r,
                               const UITextLineView &view) const = 0;
    /* The code editor's gutter: a column of marks (breakpoints, the
     * debugger's stop) and line numbers of `digits` digits (0: none), a
     * character's column of fold markers last (a gap after it, the look's).
     * Its width, the marks' column's at its left, the fold markers' column's
     * at its right (with the gap), and one line's row in it (`r` is the
     * gutter's row). */
    virtual int  gutterWidth(int digits, int noteChars) const = 0;
    virtual int  gutterMarkWidth() const = 0;
    virtual int  gutterFoldWidth() const = 0;
    virtual void paintGutterRow(UIPaintContext &ctx, const UIRect &r,
                                const UIGutterRowView &view) const = 0;
    /* The corner where a vertical and a horizontal scroll bar meet. */
    virtual void paintScrollCorner(UIPaintContext &ctx, const UIRect &r) const = 0;
    /* The tabs and the frame around the page; `r` is the whole control. */
    virtual void paintTabControl(UIPaintContext &ctx, const UIRect &r,
                                 const UITabStripView &view) const = 0;
    /* The tooltip's box at `r` (its shadow beyond it). */
    virtual void paintTooltip(UIPaintContext &ctx, const UIRect &r,
                              const UITooltipView &view) const = 0;
    /* A picture in a dialog, over the dialog's background. */
    virtual void paintImage(UIPaintContext &ctx, const UIRect &r,
                            const UITooltipImage &image) const = 0;
    virtual void paintSplitter(UIPaintContext &ctx, const UIRect &r,
                               const UISplitterView &view) const = 0;
    virtual void paintSectionHeader(UIPaintContext &ctx, const UIRect &r,
                                    const UISectionHeaderView &view) const = 0;
    /* `count` items shown from the bar's start; `pressed` is the item held
     * down (-1 = none, `count` = the more mark); `more` shows the mark. */
    virtual void paintPathBar(UIPaintContext &ctx, const UIRect &r,
                              const UIPathBarView &view) const = 0;
    virtual void paintToolBar(UIPaintContext &ctx, const UIRect &bar,
                              const UIToolItemView *items, int count, int pressed,
                              bool more) const = 0;
    /* A dock group (frame, tabs and buttons); `r` is the whole group. */
    virtual void paintDockGroup(UIPaintContext &ctx, const UIRect &r,
                                const UIDockGroupView &view) const = 0;
    /* Where a dragged panel would go, over what is already painted. */
    virtual void paintDockDrop(UIPaintContext &ctx, const UIRect &r) const = 0;
    /* The tab of a panel or document being dragged, following the pointer:
     * its size (as its tab in a row) and its painting in `r`, see-through
     * (what lies under it shows). */
    virtual UISize dockDragTabSize(const UIString &title) const = 0;
    virtual void   paintDockDragTab(UIPaintContext &ctx, const UIRect &r,
                                    const UIString &title) const = 0;
    /* The strip of document tabs (`r` is the whole document area). */
    virtual void paintDocumentTabs(UIPaintContext &ctx, const UIRect &r,
                                   const UIDocumentTabsView &view) const = 0;
    /* The document area with no document: the background of the panels,
     * without a row of tabs (as IntelliJ shows it). */
    void paintNoDocuments(UIPaintContext &ctx, const UIRect &r) const;

    /* `theme` as a dock panel's content is painted with: every panel, and
     * the document area without documents, has the editor's background,
     * so lists and trees get it and the editor's text color; every panel
     * looks alike whatever it holds, and text is in the colors made for
     * that background. */
    void panelTheme(const UITheme &theme, UITheme *out) const;
};

#endif /* UI_LOOK_H */
