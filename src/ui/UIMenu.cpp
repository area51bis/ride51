#include "ui/UIMenu.h"

UIMenu::UIMenu(const char *label) : _label(label)
{
    core_array_init(&_entries, sizeof(Entry));
}

UIMenu::~UIMenu()
{
    clear();
    core_array_fini(&_entries);
}

void UIMenu::clear()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        Entry *e = CORE_ARRAY_AT(&_entries, Entry, i);
        if (e->kind == ENTRY_SUBMENU) {
            delete e->submenu;
        }
    }
    core_array_clear(&_entries);
}

void UIMenu::addCommand(UICommandId id)
{
    Entry e;
    e.kind = ENTRY_COMMAND;
    e.command = id;
    e.submenu = NULL;
    core_array_append(&_entries, &e);
}

void UIMenu::addSeparator()
{
    Entry e;
    e.kind = ENTRY_SEPARATOR;
    e.command = UICommandId();
    e.submenu = NULL;
    core_array_append(&_entries, &e);
}

void UIMenu::addSubmenu(UIMenu *menu)
{
    Entry e;
    e.kind = ENTRY_SUBMENU;
    e.command = UICommandId();
    e.submenu = menu;
    core_array_append(&_entries, &e);
}
