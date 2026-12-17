#include "ide/workspace/IDEResourceTargetList.h"

#include "ide/build/IDEToolchains.h"

#include <string.h>

IDEResourceTargetList::IDEResourceTargetList(const IDEProject &project, int active)
    : _active(0)
{
    fill(project, active);
    setSelected(0);
}

void IDEResourceTargetList::fill(const IDEProject &project, int active)
{
    CoreStrBuf text;
    int        i, was = selected();
    _active = active >= 0 ? active : 0;
    clearItems();
    _platforms.clear();
    _shortNames.clear();
    _targets.clear();
    _targetPlatforms.clear();
    addItem("All targets");
    project.targetPlatforms(&_platforms);
    for (i = 0; i < _platforms.count(); i++) {
        _shortNames.add(IDEToolchains::platformShortName(_platforms.at(i).cStr()));
        addItem(IDEToolchains::platformName(_platforms.at(i).cStr()));
    }
    core_strbuf_init(&text);
    for (i = 0; i < project.count(IDE_LIST_TARGET); i++) {
        _targets.add(project.name(IDE_LIST_TARGET, i));
        _targetPlatforms.add(project.targetPlatform(i));
        core_strbuf_clear(&text);
        project.targetText(i, &text);
        if (i == _active) {
            core_strbuf_append_cstr(&text, " (active)");
        }
        addItem(core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
    setSelected(CORE_CLAMP(was, 0, 1 + _platforms.count() + _targets.count() - 1));
}

IDEResourceScope IDEResourceTargetList::chosen(int *target, UIString *name) const
{
    int item = selected(), t;
    *target = _active;
    name->set("");
    if (item <= 0) {
        return IDE_SCOPE_ALL;
    }
    if (item <= _platforms.count()) {   /* a platform: the active target, else its first */
        const char *platform = _platforms.at(item - 1).cStr();
        if (!_targetPlatforms.at(_active).equals(platform)) {
            for (t = _targets.count() - 1; t >= 0; t--) {
                if (_targetPlatforms.at(t).equals(platform)) {
                    *target = t;
                }
            }
        }
        *name = _shortNames.at(item - 1);
        return IDE_SCOPE_PLATFORM;
    }
    *target = item - 1 - _platforms.count();
    *name = _targets.at(*target);
    return IDE_SCOPE_TARGET;
}

bool IDEResourceTargetList::chooseSuffix(const char *suffix)
{
    int i;
    if (!suffix[0]) {
        setSelected(0);
        return true;
    }
    for (i = _targets.count() - 1; i >= 0; i--) {   /* a target's over its platform's */
        if (_targets.at(i).equals(suffix)) {
            setSelected(1 + _platforms.count() + i);
            return true;
        }
    }
    i = _shortNames.find(suffix);
    if (i >= 0) {
        setSelected(1 + i);
    }
    return i >= 0;
}
