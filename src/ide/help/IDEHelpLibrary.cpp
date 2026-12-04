#include "ide/help/IDEHelpLibrary.h"

#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"
#include "ui/UIStringList.h"

#include <string.h>

IDEHelpLibrary::IDEHelpLibrary()
{
    core_array_init(&_books, sizeof(IDEHelpBook *));
}

IDEHelpLibrary::~IDEHelpLibrary()
{
    for (size_t i = 0; i < _books.count; i++) {
        delete *CORE_ARRAY_AT(&_books, IDEHelpBook *, i);
    }
    core_array_fini(&_books);
}

void IDEHelpLibrary::addBook(IDEHelpBook *book)
{
    core_array_append(&_books, &book);
}

static bool addBookFile(const char *name, bool isDir, void *user)
{
    UIStringList *names = (UIStringList *)user;
    CoreStr       n = core_str_from_cstr(name);
    if (!isDir && core_str_ends_with(n, CORE_STR_LIT(".help"))) {
        int at = 0;   /* in the order of their names */
        while (at < names->count() && strcmp(names->at(at).cStr(), name) < 0) {
            at++;
        }
        names->insert(at, name);
    }
    return true;
}

bool IDEHelpLibrary::load(const char *dir, CoreError *err)
{
    UIStringList names;
    if (plat_dir_list(dir, addBookFile, &names, err) != CORE_STATUS_OK) {
        return false;
    }
    for (int i = 0; i < names.count(); i++) {
        CoreStrBuf   path;
        char        *text = NULL;
        size_t       length = 0;
        IDEHelpBook *book = new IDEHelpBook;
        bool         ok;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, dir);
        core_path_append(&path, core_str_from_cstr(names.at(i).cStr()));
        ok = plat_file_read_all(core_strbuf_cstr(&path), &text, &length, err) == CORE_STATUS_OK &&
             book->parse(text, length, core_strbuf_cstr(&path), err);
        core_free(text);
        core_strbuf_fini(&path);
        if (!ok) {
            delete book;
            return false;
        }
        addBook(book);
    }
    return true;
}

void IDEHelpLibrary::named(CoreStr name, const char *language, CoreArray *out) const
{
    CoreArray topics;
    core_array_init(&topics, sizeof(int));
    for (int b = 0; b < bookCount(); b++) {
        if (language != NULL && !book(b).forLanguage(language)) {
            continue;
        }
        core_array_clear(&topics);
        book(b).named(name, &topics);
        for (size_t k = 0; k < topics.count; k++) {
            IDEHelpRef ref = { b, *CORE_ARRAY_AT(&topics, int, k) };
            core_array_append(out, &ref);
        }
    }
    core_array_fini(&topics);
}

bool IDEHelpLibrary::declared(const char *file, CoreStr name, IDEHelpRef *out) const
{
    CoreStrBuf path;   /* as the books keep it */
    bool       found = false;
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, file);
    core_path_normalize(&path);
    for (int b = 0; b < bookCount() && !found; b++) {
        int t = book(b).declared(core_strbuf_cstr(&path), name);
        if (t >= 0) {
            out->book = b;
            out->topic = t;
            found = true;
        }
    }
    core_strbuf_fini(&path);
    return found;
}

bool IDEHelpLibrary::link(int from, CoreStr name, IDEHelpRef *out) const
{
    CoreArray found;
    bool      any;
    core_array_init(&found, sizeof(IDEHelpRef));
    named(name, NULL, &found);
    any = found.count > 0;
    if (any) {
        *out = *CORE_ARRAY_AT(&found, IDEHelpRef, 0);
        for (size_t k = 0; k < found.count; k++) {
            if (CORE_ARRAY_AT(&found, IDEHelpRef, k)->book == from) {
                *out = *CORE_ARRAY_AT(&found, IDEHelpRef, k);
                break;
            }
        }
    }
    core_array_fini(&found);
    return any;
}
