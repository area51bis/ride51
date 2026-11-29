#include "ide/editor/IDERecentFiles.h"

#include "core/path.h"

static const char KEY[] = "recentFiles";

IDERecentFiles::IDERecentFiles(IDEDocuments *documents) : _documents(documents), _workspace(NULL)
{
    _documents->addListener(this);
}

IDERecentFiles::~IDERecentFiles()
{
    setWorkspace(NULL);
    _documents->removeListener(this);
}

void IDERecentFiles::setWorkspace(IDEWorkspace *workspace)
{
    if (_workspace != NULL) {
        _workspace->removeStateClient(this);
    }
    _workspace = workspace;
    if (_workspace != NULL) {
        _workspace->addStateClient(this);
    }
}

void IDERecentFiles::add(const char *path)
{
    int at = _files.find(path);
    if (at == 0) {
        return;   /* already the most recent */
    }
    if (at > 0) {
        _files.removeAt(at);
    }
    _files.insert(0, path);
    while (_files.count() > MAX_FILES) {
        _files.removeAt(_files.count() - 1);
    }
    if (_workspace != NULL) {
        _workspace->saveState();
    }
}

void IDERecentFiles::documentShown(IDEEditorPage *page)
{
    if (page != NULL && page->hasPath()) {
        add(page->path().cStr());
    }
}

void IDERecentFiles::readWorkspaceState(const CoreJsonValue *root, const char *dir)
{
    const CoreJsonValue *list = root != NULL ? core_json_object_get(root, KEY) : NULL;
    CoreStrBuf           path;
    _files.clear();
    core_strbuf_init(&path);
    for (size_t i = 0; list != NULL && list->type == CORE_JSON_ARRAY && i < list->as.array.count &&
                       _files.count() < MAX_FILES;
         i++) {
        const CoreJsonValue *v = list->as.array.items[i];
        if (v->type == CORE_JSON_STRING) {
            core_path_resolve(&path, core_str_from_cstr(dir),
                              core_str_make(v->as.string.ptr, v->as.string.len));
            if (_files.find(core_strbuf_cstr(&path)) < 0) {
                _files.add(core_strbuf_cstr(&path));
            }
        }
    }
    core_strbuf_fini(&path);
}

void IDERecentFiles::writeWorkspaceState(CoreJsonWriter *w, const char *dir) const
{
    core_json_write_key(w, core_str_from_cstr(KEY));
    core_json_write_begin_array(w);
    for (int i = 0; i < _files.count(); i++) {   /* inside the project: relative to it */
        core_json_write_string(w, core_path_inside(core_str_make(_files.at(i).cStr(),
                                                                 _files.at(i).length()),
                                                   core_str_from_cstr(dir)));
    }
    core_json_write_end_array(w);
}
