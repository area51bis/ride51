/*
 * ui/UITheme.h - Color roles, options and themes (03 §4, D-016, D-026,
 * D-034).
 *
 * Widgets never use literal colors: they ask the theme for a role. A
 * theme applies to both styles (retro and modern, chosen apart): besides
 * colors it holds options (corners, tab style, shadow…), and each style
 * uses the roles and options it supports and ignores the others. Themes
 * are JSON files (UIThemeRegistry): the built-in ones, which list every
 * role, and the user's, which start from another and change some roles
 * and options.
 */
#ifndef UI_THEME_H
#define UI_THEME_H

#include "ui/UIGeometry.h"

/* ENTRY(name) - one place lists the roles (enum and names for theme
 * files). Every built-in theme defines every role; the comments say which
 * style paints the roles only one style uses. */
#define UI_ROLE_LIST(ENTRY)                                                    \
    ENTRY(DESKTOP_FG) ENTRY(DESKTOP_BG)             \
    ENTRY(WINDOW_FG) ENTRY(WINDOW_BG)                \
    ENTRY(FRAME_ACTIVE) ENTRY(FRAME_INACTIVE)        \
    ENTRY(FRAME_DRAGGING)                                         \
    ENTRY(TITLE_ACTIVE) ENTRY(TITLE_INACTIVE)        \
    ENTRY(FRAME_ICON)                                             \
    ENTRY(DIALOG_FG) ENTRY(DIALOG_BG)                \
    ENTRY(DIALOG_FRAME)                                           \
    ENTRY(MENU_FG) ENTRY(MENU_BG)                    \
    ENTRY(MENU_HOTKEY)                                            \
    ENTRY(MENU_SELECTED_FG) ENTRY(MENU_SELECTED_BG)  \
    ENTRY(MENU_DISABLED)                                          \
    ENTRY(STATUS_FG) ENTRY(STATUS_BG)                \
    ENTRY(STATUS_HOTKEY)                                          \
    ENTRY(BUTTON_FG) ENTRY(BUTTON_BG)                \
    ENTRY(BUTTON_HOTKEY)                                          \
    ENTRY(BUTTON_FOCUSED_FG) ENTRY(BUTTON_DEFAULT_FG) \
    ENTRY(BUTTON_DISABLED) ENTRY(BUTTON_SHADOW)     \
    ENTRY(LABEL_FG) ENTRY(LABEL_HOTKEY)              \
    ENTRY(LABEL_DISABLED)                                         \
    ENTRY(CLUSTER_FG) ENTRY(CLUSTER_BG)             \
    ENTRY(CLUSTER_FOCUSED_FG) ENTRY(CLUSTER_HOTKEY)  \
    ENTRY(CLUSTER_DISABLED)                                       \
    ENTRY(INPUT_FG) ENTRY(INPUT_BG)                  \
    ENTRY(INPUT_SELECTED_FG) ENTRY(INPUT_SELECTED_BG) \
    ENTRY(INPUT_ARROW) ENTRY(INPUT_DISABLED)         \
    ENTRY(LIST_FG) ENTRY(LIST_BG)                    \
    ENTRY(LIST_SELECTED_FG) ENTRY(LIST_SELECTED_BG)  \
    ENTRY(LIST_FOCUSED_FG) ENTRY(LIST_FOCUSED_BG)    \
    ENTRY(LIST_DISABLED)                                          \
    ENTRY(SCROLLBAR_FG) ENTRY(SCROLLBAR_BG)          \
    ENTRY(SCROLLBAR_THUMB)                                        \
    ENTRY(PROGRESS_FG) ENTRY(PROGRESS_BG)            \
    ENTRY(PANEL_FRAME) ENTRY(PANEL_TITLE)            \
    ENTRY(TAB_SELECTED_FG) ENTRY(TAB_FOCUSED_FG)     \
    ENTRY(TAB_FOCUSED_BG)                                         \
    ENTRY(TOOLTIP_FG) ENTRY(TOOLTIP_BG)              \
    ENTRY(SPLITTER_FG) ENTRY(SPLITTER_BG)           \
    ENTRY(SPLITTER_ACTIVE)                                        \
    ENTRY(SHADOW_FG) ENTRY(SHADOW_BG)               \
    /* The code editor: text, selection, the line with the cursor, the \
     * matches found, the shown whitespaces, the indent guides, the     \
     * right margin, the matched braces' background, the "..." of      \
     * folded code, and the gutter of                                  \
     * line numbers (the current line's number apart) with its marks:   \
     * breakpoints (one that does not suspend in a color of its own)   \
     * and the debugger's stop, and its notes' column (a line's         \
     * T-states) in colors of its own. */                              \
    ENTRY(EDITOR_FG) ENTRY(EDITOR_BG)                \
    ENTRY(EDITOR_SELECTED_FG) ENTRY(EDITOR_SELECTED_BG) \
    ENTRY(EDITOR_CURRENT_LINE) ENTRY(EDITOR_MATCH_BG)             \
    ENTRY(EDITOR_WHITESPACE) ENTRY(EDITOR_INDENT_GUIDE)           \
    ENTRY(EDITOR_MARGIN) ENTRY(EDITOR_BRACE_BG)                   \
    ENTRY(EDITOR_FOLDED) ENTRY(EDITOR_INSERTED)                   \
    ENTRY(GUTTER_FG) ENTRY(GUTTER_BG) ENTRY(GUTTER_CURRENT)       \
    ENTRY(GUTTER_BREAKPOINT) ENTRY(GUTTER_NO_SUSPEND)             \
    ENTRY(GUTTER_EXECUTION)                                       \
    ENTRY(GUTTER_NOTE_FG) ENTRY(GUTTER_NOTE_BG)                   \
    /* Syntax colors of the code editor, one per UITokenKind, and    \
     * that of the code the preprocessor leaves out (#if). */         \
    ENTRY(SYNTAX_KEYWORD) ENTRY(SYNTAX_TYPE) ENTRY(SYNTAX_COMMENT)    \
    ENTRY(SYNTAX_STRING) ENTRY(SYNTAX_NUMBER)                         \
    ENTRY(SYNTAX_PREPROCESSOR) ENTRY(SYNTAX_DIRECTIVE)               \
    ENTRY(SYNTAX_REGISTER) ENTRY(SYNTAX_LABEL) ENTRY(SYNTAX_OPERATOR) \
    ENTRY(SYNTAX_FUNCTION) ENTRY(SYNTAX_CONSTANT) ENTRY(SYNTAX_FIELD) \
    ENTRY(SYNTAX_ESCAPE) ENTRY(SYNTAX_MACRO) ENTRY(SYNTAX_PARAMETER)  \
    ENTRY(SYNTAX_LOCAL) ENTRY(SYNTAX_GLOBAL) ENTRY(SYNTAX_INACTIVE)   \
    /* Text of diagnostics (compiler errors, warnings and their notes) \
     * where they are listed: the build output, the problems; and the  \
     * code editor's marks of them (UIProblemSpan). */                 \
    ENTRY(DIAG_ERROR) ENTRY(DIAG_WARNING) ENTRY(DIAG_NOTE)            \
    /* Debugging: the line where the program stopped, lines with a    \
     * breakpoint, values that changed with the last step, the line of \
     * a caller's frame chosen in the call stack. */                    \
    ENTRY(DEBUG_EXEC_FG) ENTRY(DEBUG_EXEC_BG)                         \
    ENTRY(DEBUG_BREAK_FG) ENTRY(DEBUG_BREAK_BG) ENTRY(DEBUG_CHANGED)   \
    ENTRY(DEBUG_FRAME_FG) ENTRY(DEBUG_FRAME_BG)                       \
    /* Help (D-090), on the editor's background: a topic's headings,   \
     * its links (the one chosen in the editor's selection colors),   \
     * the background of its code (Markdown's code blocks). */          \
    ENTRY(HELP_HEADING) ENTRY(HELP_LINK) ENTRY(HELP_CODE_BG)          \
    /* Retro only: DESKTOP_FG, BUTTON_SHADOW, BUTTON_DEFAULT_FG, CLUSTER_BG, \
     * SPLITTER_BG, SHADOW_FG. Modern only: outlines of fields, buttons    \
     * and popups; the focus ring; the accent of checked marks, default   \
     * buttons and current tabs, and the text on it; the background of     \
     * hovered or pressed flat items; separators; icons (UIIcon). */        \
    ENTRY(BORDER) ENTRY(FOCUS_RING)              \
    ENTRY(ACCENT) ENTRY(ACCENT_FG)               \
    ENTRY(HOVER_BG) ENTRY(SEPARATOR)                                           \
    ENTRY(ICON) ENTRY(ICON_BLUE) ENTRY(ICON_GREEN) ENTRY(ICON_RED)             \
    ENTRY(ICON_YELLOW)

enum UIRole {
#define UI_ROLE_ENUM(name) UI_ROLE_##name,
    UI_ROLE_LIST(UI_ROLE_ENUM)
#undef UI_ROLE_ENUM
    UI_ROLE_COUNT
};

/* Options of the looks (D-034); SHADOW is the only one the retro look
 * uses. ENTRY(name, kind, min, max, choices):
 * an integer within [min, max], a boolean, or one of the comma-separated
 * choices (stored as its index). In theme files they are written under
 * "options" by name: numbers, true/false, or the choice's name. */
enum UIOptionKind {
    UI_OPTION_INT,
    UI_OPTION_BOOL,
    UI_OPTION_CHOICE
};

#define UI_OPTION_LIST(ENTRY)                                                  \
    /* Radius of windows, dialogs, menus and tooltips (logical pixels). */   \
    ENTRY(CORNER_RADIUS, UI_OPTION_INT, 0, 16, "")                             \
    /* Radius of buttons, fields, check boxes and selections. */             \
    ENTRY(CONTROL_RADIUS, UI_OPTION_INT, 0, 12, "")                            \
    /* Windows, dialogs and menus cast a shadow (a fixed size per look). */ \
    ENTRY(SHADOW, UI_OPTION_BOOL, 0, 1, "")                                    \
    /* Current tab of every row of tabs (tab controls and panels alike): a  \
     * line under its title, or a filled background. */                     \
    ENTRY(TAB_STYLE, UI_OPTION_CHOICE, 0, 1, "underline,filled")              \
    /* Width of the ring around the focused control; 0 = no ring. */         \
    ENTRY(FOCUS_RING, UI_OPTION_INT, 0, 4, "")                                 \
    /* Thickness of scroll bars, and whether they have arrows. */            \
    ENTRY(SCROLLBAR_SIZE, UI_OPTION_INT, 6, 20, "")                            \
    ENTRY(SCROLLBAR_ARROWS, UI_OPTION_BOOL, 0, 1, "")                          \
    /* Pixels added to the font's height for a line, the same everywhere: \
     * list, tree and menu rows, lines of text; controls that need more    \
     * (fields, buttons, tabs) add it. 0: lines as tall as the font. */    \
    ENTRY(LINE_SPACING, UI_OPTION_INT, 0, 16, "")

enum UIOption {
#define UI_OPTION_ENUM(name, kind, lo, hi, choices) UI_OPTION_##name,
    UI_OPTION_LIST(UI_OPTION_ENUM)
#undef UI_OPTION_ENUM
    UI_OPTION_COUNT
};

enum UITabStyle {
    UI_TAB_UNDERLINE,
    UI_TAB_FILLED
};

class UITheme {
public:
    UITheme();

    UIColor color(UIRole role) const { return _colors[role]; }
    void    setColor(UIRole role, UIColor color) { _colors[role] = color; }

    int  option(UIOption option) const { return _options[option]; }
    /* Clamped to the option's range. */
    void setOption(UIOption option, int value);

    /* Names as used in theme files ("MENU_HOTKEY"…); NULL if invalid. */
    static const char *roleName(UIRole role);
    static bool        roleFromName(const char *name, UIRole *role);
    static const char *optionName(UIOption option);
    static bool        optionFromName(const char *name, UIOption *option);
    static UIOptionKind optionKind(UIOption option);
    static int         optionMin(UIOption option);
    static int         optionMax(UIOption option);
    /* Index of a choice of a UI_OPTION_CHOICE option, or -1. */
    static int         optionChoice(UIOption option, const char *name);
    /* "#RRGGBB" (hex digits in either case). */
    static bool        parseColor(const char *text, UIColor *color);

private:
    UIColor _colors[UI_ROLE_COUNT];
    int     _options[UI_OPTION_COUNT];
};

#endif /* UI_THEME_H */
