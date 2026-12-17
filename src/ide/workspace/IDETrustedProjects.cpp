#include "ide/workspace/IDETrustedProjects.h"

#include "core/path.h"

/* Whether `dir` is `base` or inside it. */
static bool within(const char *dir, const UIString &base)
{
    CoreStr d = core_str_from_cstr(dir);
    return !base.empty() &&
           (base.equals(dir) || core_path_inside(d, core_str_from_cstr(base.cStr())).ptr != d.ptr);
}

bool IDETrustedProjects::trusts(const char *dir) const
{
    if (within(dir, _examples)) {
        return true;
    }
    for (int i = 0; i < _dirs.items().count(); i++) {
        if (within(dir, _dirs.items().at(i))) {
            return true;
        }
    }
    return false;
}

void IDETrustedProjects::add(const char *dir)
{
    if (!trusts(dir)) {
        _dirs.items().add(dir);
        _dirs.save();
    }
}
