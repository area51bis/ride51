/*
 * ui/UIThemeRegistry.h - The themes an application can switch between
 * (03 §4, D-026, D-078): the built-in ones plus those loaded from JSON files.
 *
 * A theme file "<id>.json" (configuration envelope, 13 §2) looks like:
 *   {
 *     "format": 1,
 *     "name": "Mi tema",              // shown in menus; default: the id
 *     "base": "dark",                 // a theme already known; default "borland"
 *     "colors": { "DESKTOP_BG": "#202020", "MENU_HOTKEY": "#FFB000" },
 *     "options": { "CORNER_RADIUS": 0, "TAB_STYLE": "filled", "SHADOW": false }
 *   }
 * A theme serves both styles (D-034): each uses the roles and options it
 * supports.
 * Roles and options not listed keep the base's values; options are
 * integers in their range, true/false, or a choice's name (UI_OPTION_LIST).
 * A file with an invalid colour or option value, an unknown base, or a
 * built-in theme's id is rejected as a whole;
 * unknown role and option names are ignored with a warning (a newer
 * program may know them). Corrupt files are set aside as the configuration
 * store does.
 *
 * The built-in themes are files of the programs' own too, data/themes
 * (D-078), with no base and every role (so a role added later cannot stay
 * black in one): read once, the first time they are needed, or by
 * loadBuiltins(); a program that cannot read them stops. DEFAULT_THEME
 * comes first, the others by id. The user's themes are in config/themes,
 * every program's (UIApplication loads them).
 *
 * Ownership: the registry owns copies of everything it holds.
 * Thread-safety: none (UI thread).
 */
#ifndef UI_THEME_REGISTRY_H
#define UI_THEME_REGISTRY_H

#include "core/arena.h"
#include "core/array.h"
#include "core/json.h"
#include "core/status.h"
#include "ui/UITheme.h"

class UIThemeRegistry {
public:
    /* The default theme's id. */
    static const char *const DEFAULT_THEME;

    /* Reads the built-in themes (once: later calls do nothing); false, and `err` says which
     * file and why, if one cannot be used. */
    static bool           loadBuiltins(CoreError *err);
    /* Built-in themes, 0..builtinCount()-1; the first is DEFAULT_THEME. */
    static int            builtinCount();
    static const char    *builtinId(int i);     /* "borland", "dark"… */
    static const char    *builtinName(int i);   /* "Borland", "Dark"… */
    static const UITheme &builtin(int i);
    static const UITheme &defaultTheme();

    /* Starts with the built-in themes. */
    UIThemeRegistry();
    ~UIThemeRegistry();

    int            count() const { return builtinCount() + (int)_entries.count; }
    const char    *id(int i) const;
    const char    *name(int i) const;
    const UITheme &theme(int i) const;
    bool           isBuiltin(int i) const;
    /* Index of the theme with this id, or -1. */
    int            find(const char *id) const;

    /* Adds a theme, or replaces a loaded one with the same id. Built-in
     * themes cannot be replaced (returns false). */
    bool add(const char *id, const char *name, const UITheme &theme);

    /* Loads one theme file; on failure nothing is added and `err` says why. */
    bool loadFile(const char *path, CoreError *err);
    /* Loads every "*.json" of `dir` in name order (later files may use
     * earlier ones as base); each failure is logged. A missing directory is
     * not an error. Returns how many themes were loaded. */
    int  loadDirectory(const char *dir);

private:
    struct Entry;
    CoreArray _entries;   /* Entry*: the loaded ones, after the built-in ones */

    Entry *at(int i) const;
    /* A theme file's theme into `theme` (which starts as its base); `whole`: every role must
     * be listed. */
    static bool parse(const char *path, const CoreJsonValue *root, UITheme *theme, bool whole,
                      CoreError *err);
    static bool readFile(const char *path, CoreArena *arena, const CoreJsonValue **root,
                         CoreError *err);

    UIThemeRegistry(const UIThemeRegistry &);
    UIThemeRegistry &operator=(const UIThemeRegistry &);
};

#endif /* UI_THEME_REGISTRY_H */
