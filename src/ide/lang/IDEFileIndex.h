/*
 * ide/lang/IDEFileIndex.h - The declarations of one file (04 §3, D-047):
 * what completion, the documentation of a name and going to its
 * declaration need to know of each: its name and kind, where it is, how
 * it was declared ("int draw(Sprite *s, int count)"), its type, its
 * documentation comment, and for members, parameters and locals what
 * they belong to.
 *
 * An analysis (IDECAnalysis) fills it in the order of the file, then
 * seals it: names are then found by binary search. Types with a body
 * (struct, union, class, enum) are definitions too; their members point
 * to them (`parent`), so the members of a type are found by its index.
 *
 * Ownership: owns copies of every string (an arena). Thread-safety: none;
 * a sealed index may be read from any thread.
 */
#ifndef IDE_LANG_FILE_INDEX_H
#define IDE_LANG_FILE_INDEX_H

#include "core/arena.h"
#include "core/array.h"
#include "ui/UIString.h"
#include "ui/text/UITextLexer.h"

/* One declaration. Strings are never NULL ("" when there is nothing). */
struct IDEDefinition {
    const char *name;
    uint32_t    nameLength;
    UITokenKind kind;        /* TYPE, FUNCTION, MACRO, CONSTANT, GLOBAL, FIELD,
                              * PARAMETER, LOCAL */
    int         line;        /* of its name, from 0 */
    int         column;      /* of its name, in bytes */
    const char *signature;   /* as declared: "static int draw(Sprite *s, int count)" */
    const char *detail;      /* its type: "Sprite *"; a function's result; an
                              * enumerator's enum */
    const char *params;      /* functions, macros with parameters: "(Sprite *s)" */
    const char *typeName;    /* the named type it is of, whose members it has:
                              * "Sprite"; a typedef's target */
    const char *scope;       /* methods: their class */
    const char *bases;       /* classes: their bases, ','-separated */
    const char *doc;         /* its documentation comment, lines joined by '\n' */
    int         from, to;    /* parameters and locals: the lines where seen */
    int         parent;      /* members: their type's definition; -1 */
    int         function;    /* parameters and locals: their function's; -1 */
    bool        body;        /* a function or a type with its body here */
    int         inserted;    /* shown in the text its line puts in (D-121: a Z51 #include's
                              * file): its line there, from 1; 0: none */

    /* A parameter or a local variable (not seen outside its function). */
    bool isLocal() const { return kind == UI_TOKEN_LOCAL || kind == UI_TOKEN_PARAMETER; }
    /* A type without a name ("@1": "struct { ... }"). */
    bool unnamed() const { return name[0] == '@'; }
};

class IDEFileIndex {
public:
    IDEFileIndex();
    ~IDEFileIndex();

    void clear();
    /* The file it describes (absolute; empty for a new document). */
    void            setPath(const char *path) { _path.set(path ? path : ""); }
    const UIString &path() const { return _path; }

    /* A copy of `text` kept by the index ("" for an empty one). */
    const char    *keep(CoreStr text);
    /* Adds `d` (its strings must be kept by this index, or literals);
     * returns its index. */
    int            add(const IDEDefinition &d);
    IDEDefinition &at(int index) { return *CORE_ARRAY_AT(&_defs, IDEDefinition, (size_t)index); }
    const IDEDefinition &at(int index) const
    {
        return *CORE_ARRAY_AT(&_defs, IDEDefinition, (size_t)index);
    }
    int count() const { return (int)_defs.count; }

    /* Sorts the names; needed before named(). */
    void seal();
    /* The indexes of every definition (int) in the order of the file: by line and column. */
    void inFileOrder(CoreArray *out) const;
    /* The definitions named `name`, in the order of the file: their
     * indexes are byName(first) .. byName(first + count - 1). */
    int  named(CoreStr name, int *first) const;
    int  byName(int position) const { return CORE_ARRAY_AT(&_sorted, Key, (size_t)position)->def; }

    /* Swaps everything with `other` (an analysis hands its index over). */
    void swap(IDEFileIndex &other);

private:
    struct Key {
        const char *name;
        uint32_t    length;
        int         def;
    };

    UIString  _path;
    CoreArena _strings;
    CoreArray _defs;     /* IDEDefinition */
    CoreArray _sorted;   /* Key: definitions by name, then by index */

    static int compare(const void *a, const void *b);

    IDEFileIndex(const IDEFileIndex &);
    IDEFileIndex &operator=(const IDEFileIndex &);
};

/* A definition and the index it is in. */
struct IDESymbolRef {
    const IDEFileIndex *index;
    int                 def;

    const IDEDefinition &operator*() const { return index->at(def); }
    const IDEDefinition *operator->() const { return &index->at(def); }
};

#endif /* IDE_LANG_FILE_INDEX_H */
