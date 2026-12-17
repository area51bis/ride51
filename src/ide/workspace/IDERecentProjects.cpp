#include "ide/workspace/IDERecentProjects.h"

#include "plat/fs.h"

void IDERecentProjects::add(const char *file)
{
    if (_files.items().putFirst(file, MAX_PROJECTS)) {
        _files.save();
    }
}

bool IDERecentProjects::exists(int index) const
{
    PlatFileInfo info;
    return plat_file_info(at(index).cStr(), &info, NULL) == CORE_STATUS_OK && !info.is_dir;
}
