/*
 * ui/UIFontCatalog.h - The monospaced fonts installed in the system, for
 * the modern style's text (D-077).
 *
 * scan() looks through the font directories of the system and the user
 * (plat_font_dirs) and their subdirectories, reading only each file's
 * tables (font_ttf_describe), and keeps every monospaced family with
 * TrueType outlines, by its name. Of a family's faces, the regular one is
 * used (the nearest to weight 400, upright). open() loads it.
 *
 * Ownership: the catalogue owns its lists; a UIFontFace owns the file's
 * bytes and the face. Thread-safety: none (UI thread).
 */
#ifndef UI_FONT_CATALOG_H
#define UI_FONT_CATALOG_H

#include "core/array.h"
#include "core/status.h"
#include "font/ttf.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

/* A face of a font file, loaded. */
class UIFontFace {
public:
    /* Loads face `index` of the file at `path`; NULL (and `err`) if it cannot. */
    static UIFontFace *load(const char *path, uint32_t index, CoreError *err);
    ~UIFontFace();

    FontTtf    *ttf() const { return _ttf; }
    const char *family() const { return _description.family; }
    /* Where it was loaded from. */
    const char *path() const { return _path.cStr(); }
    uint32_t    index() const { return _index; }

private:
    char              *_data;
    FontTtf           *_ttf;
    FontTtfDescription _description;
    UIString           _path;
    uint32_t           _index;

    UIFontFace() : _data(NULL), _ttf(NULL), _index(0) {}
    UIFontFace(const UIFontFace &);
    UIFontFace &operator=(const UIFontFace &);
};

class UIFontCatalog {
public:
    UIFontCatalog();
    ~UIFontCatalog();

    /* Looks for the fonts again. */
    void scan();
    /* As scan(), in the directories given instead of the system's (tests). */
    void scan(const UIStringList &dirs);

    /* The families found, sorted by name. */
    const UIStringList &families() const { return _families; }
    /* Loads `family`'s regular face; NULL (and `err`) if it is not here or
     * cannot be read. */
    UIFontFace *open(const char *family, CoreError *err) const;

private:
    struct Face;

    UIStringList _families;
    CoreArray    _faces;   /* Face, parallel to _families */

    void clear();
    void scanDir(const char *dir, int depth);
    void scanFile(const char *path);
    struct Listing;
    static bool onEntry(const char *name, bool isDir, void *user);

    UIFontCatalog(const UIFontCatalog &);
    UIFontCatalog &operator=(const UIFontCatalog &);
};

#endif /* UI_FONT_CATALOG_H */
