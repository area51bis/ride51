#include "ide/workspace/IDEResourcePages.h"

#include "ide/build/IDEProjectResources.h"
#include "ide/build/IDEToolchains.h"

#include <string.h>

IDEResourcePages::IDEResourcePages(IDEProject *project, IDEResourceKind kind, const char *file)
    : UIGrid(UI_SPACING_NONE), _project(project), _kind(kind),
      _pages(new IDESettingsPage *[IDEToolchains::platformCount()]),
      _platforms(IDEToolchains::platformCount()), _shown(-1)
{
    int i;
    _file.set(file);
    for (i = 0; i < _platforms; i++) {
        _pages[i] = new IDESettingsPage(IDE_CATEGORY_RESOURCE, IDEToolchains::platformId(i));
        _pages[i]->setVisible(false);
        add(_pages[i], i, 0);
    }
    for (i = 0; i < IDE_RESOURCE_ORIGIN_COUNT; i++) {
        _origins[i] = "";
    }
    setColumnStretch(0, 1);
}

IDEResourcePages::~IDEResourcePages()
{
    delete[] _pages;   /* the pages are the grid's */
}

IDESettingsPage *IDEResourcePages::page() const
{
    return _shown >= 0 ? _pages[_shown] : NULL;
}

void IDEResourcePages::setListener(IDESettingsPageListener *listener)
{
    int i;
    for (i = 0; i < _platforms; i++) {
        _pages[i]->setListener(listener);
    }
}

void IDEResourcePages::show(IDEResourceScope scope, int target, const char *name)
{
    const char       *platform = _project->targetPlatform(target);
    const char       *whose[IDE_SCOPE_COUNT];
    const char       *label = IDEProjectResources::kindLabel(_kind);
    bool              file = !_file.empty();
    IDESettingsLayer *edited = file ? &_project->resourceLayer(_file.cStr(), scope, name)
                                    : &_project->kindLayer(_kind, scope, name);
    CoreStrBuf        text;
    int               p, s, l;

    for (p = 0; p < _platforms && strcmp(IDEToolchains::platformId(p), platform) != 0; p++) {
    }
    p = p < _platforms ? p : 0;
    /* where each value may come from: the kind's under a file's ("Images (gb)"), else whose
     * of its own ("all", "gb", "pal") */
    whose[IDE_SCOPE_ALL] = "all";
    whose[IDE_SCOPE_PLATFORM] = IDEToolchains::platformShortName(platform);
    whose[IDE_SCOPE_TARGET] = _project->name(IDE_LIST_TARGET, target);
    _originNames.clear();
    _originNames.add("default");
    core_strbuf_init(&text);
    for (s = 0; s < IDE_SCOPE_COUNT; s++) {   /* the kind's */
        core_strbuf_clear(&text);
        if (!file) {
            core_strbuf_append_cstr(&text, whose[s]);
        } else if (s == IDE_SCOPE_ALL) {
            core_strbuf_append_cstr(&text, label);
        } else {
            core_strbuf_append_fmt(&text, "%s (%s)", label, whose[s]);
        }
        _originNames.add(core_strbuf_cstr(&text));
    }
    for (s = 0; s < IDE_SCOPE_COUNT; s++) {   /* a file's own */
        _originNames.add(whose[s]);
    }
    core_strbuf_fini(&text);
    for (l = 0; l < IDE_RESOURCE_ORIGIN_COUNT; l++) {
        _origins[l] = _originNames.at(l).cStr();
    }
    _project->resolveResource(_kind, file ? _file.cStr() : NULL, target, &_inherited,
                              (file ? IDE_RESOURCE_ORIGIN_FILE : IDE_RESOURCE_ORIGIN_KIND) +
                                  scope);
    if (_shown != p) {
        if (_shown >= 0) {
            _pages[_shown]->setVisible(false);
        }
        _pages[p]->setVisible(true);
        _shown = p;
    }
    _pages[p]->setLayer(edited, true, &_inherited, _origins);
    for (l = 0; l < _pages[p]->count(); l++) {   /* the kind's; the set's on Images' only */
        const char *key = _pages[p]->setting(l).key;
        _pages[p]->showRow(l, IDEProjectResources::kindHas(_kind, key) &&
                                  (!IDEProjectResources::isSetKey(key) ||
                                   (!file && _kind == IDE_RESOURCE_IMAGE)));
    }
    /* laid out with what it shows now, each level: a page shown the first time (another
     * platform's) is not laid out by its holder when the holder keeps its size */
    if (parent()) {
        parent()->layout();
    }
    layout();
    _pages[p]->layout();
}
