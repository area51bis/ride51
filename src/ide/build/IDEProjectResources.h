/*
 * ide/build/IDEProjectResources.h - A project's resources for one of its
 * targets (D-143): each file of its resources' folders, with its kind, its
 * name in the program, its action and its properties, and what a build
 * makes of them.
 *
 * The files are IDEResources' of the project's `resources` with the
 * target's variants: its platform's folder (`res-snes/` in the place of
 * `res/`), then its own (`res-pal/` in the place of both). Each is a
 * resource of its own (a variant's properties are its own), of a kind by
 * its extension (an image: .png; a palette: .gpl or .pal; any other, a
 * file's bytes), named in the program by its kind's prefix and its path
 * below its folder in capitals, its other characters '_' (`ship.png`:
 * IMG_SHIP, `enemy1/icon.png`: IMG_ENEMY1_ICON, `game.gpl`: PAL_GAME,
 * `level 1.bin`: BIN_LEVEL_1), or by its Name property.
 * Its properties are its kind's (D-156: the defaults of every image,
 * palette or file's bytes) with its own over them, each of every target, a
 * platform or a target (IDEProject::resolveResource). Its action (its Action property;
 * by default converted when Z51 builds it, copied on MS-DOS, nothing
 * otherwise):
 *   - convert: Z51's only; in the module the build writes, `res.z51` in
 *     the build's directory (the program's `import "res"`): the images
 *     all through one run of imgconv (D-144: one `#include output`, each
 *     image's properties its options; their patterns and tiles one after
 *     another from the set's First tile, the C64's shared colors
 *     IMG_SPRITE_COLORS) with the palettes (each a Palette for
 *     set_palette), a file's bytes `embed`ded; the files named from
 *     the module's directory, which z51c's commands' cache and
 *     dependencies follow;
 *     A resource's Command line (D-144) is its own `#include output`
 *     instead ({file} its path, {name} its name);
 *   - copy: into the target's dist, at its place there;
 *   - none.
 * What cannot be done is told in problems(): two resources of one name, a
 * resource converted for another language, a file a command cannot name
 * (a ' or a { in its path).
 *
 * An image's Palette file is a palette resource whose colors' indexes
 * its pixels take (imgconv's --palette-file).
 *
 * Limits: images are PNG files; sound and music: not yet (D-143).
 * Ownership: owns what it found. Thread-safety: none.
 */
#ifndef IDE_BUILD_PROJECT_RESOURCES_H
#define IDE_BUILD_PROJECT_RESOURCES_H

#include "core/str.h"
#include "ui/UIStringList.h"

class IDEProject;
class IDEResolvedConfig;

enum IDEResourceKind {
    IDE_RESOURCE_IMAGE,
    IDE_RESOURCE_PALETTE,  /* a palette file's colors (.gpl, .pal; D-144) */
    IDE_RESOURCE_BINARY,   /* a file's bytes as they are */
    IDE_RESOURCE_KIND_COUNT
};

enum IDEResourceAction {
    IDE_RESOURCE_CONVERT,
    IDE_RESOURCE_COPY,
    IDE_RESOURCE_NONE
};

struct IDEResource {
    UIString          file;     /* as the project names it: "res/ship.png" */
    UIString          from;     /* absolute: the target's own (a variant) or the project's */
    UIString          to;       /* its place in dist ('/' between folders) */
    IDEResourceKind   kind;
    UIString          name;     /* "IMG_SHIP" */
    IDEResourceAction action;
    UIString          line;     /* convert: its line of the module (an image: its part of
                                 * imgconv's command, unless its own) */
    bool              own;      /* its line its own command (Command line) */
    UIStringList      words;    /* an image's: its words of imgconv's command, its files by
                                 * their whole paths, a define as in the line ({CPC_MODE}):
                                 * its preview's (IDEResourcePreviewer) */

    IDEResource() : kind(IDE_RESOURCE_IMAGE), action(IDE_RESOURCE_NONE), own(false) {}
};

class IDEProjectResources {
public:
    static const char MODULE[];   /* "res.z51" */

    IDEProjectResources();
    ~IDEProjectResources();

    /* `project`'s resources for target `target`, built with the toolchain `toolchain` (its
     * id, "z51"). */
    void find(const IDEProject &project, int target, const char *toolchain);

    int                 count() const;
    const IDEResource  &at(int index) const;
    const UIStringList &problems() const { return _problems; }
    /* Whether the toolchain makes the module (Z51's), and its text. */
    bool                hasModule() const { return _module; }
    void                module(CoreStrBuf *out) const;

    /* The name in the program of the resource `file` (as the project names it) of
     * `project`'s target `target`, `below` its path under its folder. */
    static void nameOf(const IDEProject &project, int target, const char *file,
                       const char *below, UIString *out);
    /* `path` (absolute) as the project of directory `dir` names it: relative to it, or
     * whole outside it. */
    static void projectName(const char *dir, const char *path, UIString *out);
    /* The variants' suffixes of target `target`: its platform's short name, then its name
     * (once when they are the same): res-snes, res-pal. */
    static void variants(const IDEProject &project, int target, UIStringList *out);
    /* The kind of the file `path` by its extension, and the kind's prefix ("IMG_"). */
    static IDEResourceKind kindOf(const char *path);
    static const char     *prefix(IDEResourceKind kind);
    /* A kind's id in the project ("image"), its name ("Images"); the kind of an id (-1:
     * none). */
    static const char     *kindId(IDEResourceKind kind);
    static const char     *kindLabel(IDEResourceKind kind);
    static int             kindOfId(const char *id);
    /* Whether a resource of kind `kind` has the property `key` (D-156: an image's image.*,
     * every kind's resource.*). */
    static bool            kindHas(IDEResourceKind kind, const char *key);
    /* Whether the property `key` is the set's, of the Images kind only (D-144: image.first). */
    static bool            isSetKey(const char *key);

private:
    CoreArray    _resources;   /* IDEResource* */
    UIStringList _problems;
    bool         _module;
    bool         _sprites;     /* an image of the sprites' module (Image) */
    bool         _palette;     /* a palette (the screen's Palette) */
    UIString     _set;         /* imgconv's options of all the images (" --first 8") */

    void clear();
    void convert(IDEResource *r, const char *platform, const char *dir,
                 const IDEResolvedConfig &props);
    bool command(const IDEResource *r, const char *text, const char *path, CoreStrBuf *line);
    bool fromModule(const char *dir, const char *path, const char *what, CoreStrBuf *out);

    IDEProjectResources(const IDEProjectResources &);
    IDEProjectResources &operator=(const IDEProjectResources &);
};

#endif /* IDE_BUILD_PROJECT_RESOURCES_H */
