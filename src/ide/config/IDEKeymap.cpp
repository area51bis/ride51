#include "ide/config/IDEKeymap.h"

#include "core/log.h"

#include <string.h>

struct Binding {
    const char *command;
    const char *keys;
};

/* Borland C++ 3.1's IDE, where RIDE51 has the command. */
static const Binding BORLAND[] = {
    { "file.save", "F2" },
    { "file.open", "F3" },
    { "ui.document.close", "Alt+F3" },
    { "app.exit", "Alt+X" },
    { "ui.undo", "Alt+Backspace" },
    { "ui.redo", "Alt+Shift+Backspace" },
    { "ui.cut", "Shift+Del" },
    { "ui.copy", "Ctrl+Ins" },
    { "ui.paste", "Shift+Ins" },
    { "ui.deleteLine", "Ctrl+Y" },
    { "search.findNext", "Ctrl+L" },
    { "build.build", "F9" },
    { "build.nextProblem", "Alt+F8" },
    { "build.previousProblem", "Alt+F7" },
    { "run.run", "Ctrl+F9" },
    { "run.stop", "Ctrl+F2" },
    { "run.stepInto", "F7" },
    { "run.stepOver", "F8" },
    { "run.runToCursor", "F4" },
    { "run.toggleBreakpoint", "Ctrl+F8" },
    { "run.addWatch", "Ctrl+F7" },
    { "run.evaluate", "Ctrl+F4" },
    { "ui.document.next", "F6" },
    { "ui.document.previous", "Shift+F6" },
    { "menu.activate", "F10" },
    { "help.contents", "F1" },
    { "help.topicSearch", "Ctrl+F1" },
    { "help.previousTopic", "Alt+F1" },
    { NULL, NULL },
};

/* IntelliJ IDEA's default keymap, where RIDE51 has the command. */
static const Binding INTELLIJ[] = {
    { "file.save", "" },
    { "file.saveAll", "Ctrl+S" },
    { "ui.redo", "Ctrl+Shift+Z" },
    { "file.reloadAll", "Ctrl+Alt+Y" },
    { "ui.extendSelection", "Ctrl+W" },
    { "ui.shrinkSelection", "Ctrl+Shift+W" },
    { "ui.deleteLine", "Ctrl+Y" },
    { "ui.duplicate", "Ctrl+D" },
    { "ui.moveLineUp", "Alt+Shift+Up" },
    { "ui.moveLineDown", "Alt+Shift+Down" },
    { "ui.nextOccurrence", "Alt+J" },
    { "ui.allOccurrences", "Ctrl+Alt+Shift+J" },
    { "search.find", "Ctrl+F" },
    { "search.replace", "Ctrl+R" },
    { "search.findNext", "F3" },
    { "search.findPrevious", "Shift+F3" },
    { "search.goToLine", "Ctrl+G" },
    { "search.declaration", "Ctrl+B" },
    { "search.fileStructure", "Ctrl+F12" },
    { "search.file", "Ctrl+Shift+N" },
    { "search.recentFiles", "Ctrl+E" },
    { "search.symbol", "Ctrl+Alt+Shift+N" },
    { "project.selectIn", "Alt+F1" },
    { "search.back", "Ctrl+Alt+Left" },
    { "search.forward", "Ctrl+Alt+Right" },
    { "build.build", "Ctrl+F9" },
    { "build.nextProblem", "F2" },
    { "build.previousProblem", "Shift+F2" },
    { "run.run", "Shift+F10" },
    { "run.debug", "Shift+F9" },
    { "run.resume", "F9" },
    { "run.stop", "Ctrl+F2" },
    { "run.stepInto", "F7" },
    { "run.stepOver", "F8" },
    { "run.stepOut", "Shift+F8" },
    { "run.runToCursor", "Alt+F9" },
    { "run.toggleBreakpoint", "Ctrl+F8" },
    { "run.editBreakpoint", "Ctrl+Shift+F8" },
    { "run.evaluate", "Alt+F8" },
    { "ui.panel.project", "Alt+1" },
    { "ui.panel.run", "Alt+4" },
    { "ui.panel.debug", "Alt+5" },
    { "ui.panel.problems", "Alt+6" },
    { "ui.panel.structure", "Alt+7" },
    { "ui.document.close", "Ctrl+F4" },
    { "app.settings", "Ctrl+Alt+S" },
    { NULL, NULL },
};

static const Binding NONE[] = { { NULL, NULL } };

static const struct {
    const char    *id;
    const char    *name;
    const Binding *bindings;
} PRESETS[] = {
    { "ride51", "RIDE51", NONE },
    { "borland", "Borland C++", BORLAND },
    { "intellij", "IntelliJ IDEA", INTELLIJ },
};

IDEKeymap::IDEKeymap() : _preset(0) {}

void IDEKeymap::assign(const IDEKeymap &other)
{
    if (this != &other) {
        _preset = other._preset;
        _commands.assign(other._commands);
        _keys.assign(other._keys);
    }
}

int IDEKeymap::presetCount()
{
    return (int)CORE_ARRAY_COUNT(PRESETS);
}

const char *IDEKeymap::presetId(int index)
{
    return PRESETS[index].id;
}

const char *IDEKeymap::presetName(int index)
{
    return PRESETS[index].name;
}

int IDEKeymap::findPreset(const char *id)
{
    int i;
    for (i = 0; id && i < presetCount(); i++) {
        if (strcmp(PRESETS[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

void IDEKeymap::setPreset(int index)
{
    _preset = index >= 0 && index < presetCount() ? index : 0;
}

void IDEKeymap::setKeys(const char *command, const char *keys)
{
    int i = _commands.find(command);
    if (i < 0) {
        _commands.add(command);
        _keys.add(keys);
    } else {
        _keys.set(i, keys);
    }
}

void IDEKeymap::clearChanges()
{
    _commands.clear();
    _keys.clear();
}

void IDEKeymap::bind(UICommandTable &table, UICommandId command, UIShortcut shortcut)
{
    if (!shortcut.empty()) {
        UICommandId other;
        while (!(other = table.findShortcut(shortcut.key, shortcut.modifiers)).empty() &&
               strcmp(other.text(), command.text()) != 0) {
            table.setShortcut(other, UIShortcut());   /* the key is this one's now */
        }
    }
    table.setShortcut(command, shortcut);
}

/* `command` gets `keys` if the table has it and the keys name a key. */
static void bindText(UICommandTable &table, const char *command, const char *keys)
{
    UIShortcut shortcut;
    if (!table.exists(command)) {
        return;   /* a command this program does not have */
    }
    if (!UICommandTable::parseShortcut(keys, &shortcut)) {
        core_log_warn("ide", "keymap: '%s' is no key (for %s)", keys, command);
        return;
    }
    IDEKeymap::bind(table, command, shortcut);
}

void IDEKeymap::apply(UICommandTable &table) const
{
    const Binding *b;
    int            i;
    table.resetShortcuts();
    for (b = PRESETS[_preset].bindings; b->command; b++) {
        bindText(table, b->command, b->keys);
    }
    for (i = 0; i < _commands.count(); i++) {
        bindText(table, _commands.at(i).cStr(), _keys.at(i).cStr());
    }
}

void IDEKeymap::read(const CoreJsonValue *v)
{
    const CoreJsonValue *preset = core_json_object_get(v, "preset");
    const CoreJsonValue *keys = core_json_object_get(v, "keys");
    size_t               i;
    clearChanges();
    _preset = 0;
    if (preset && preset->type == CORE_JSON_STRING) {
        setPreset(findPreset(preset->as.string.ptr));
    }
    for (i = 0; keys && keys->type == CORE_JSON_OBJECT && i < keys->as.object.count; i++) {
        const CoreJsonMember &m = keys->as.object.members[i];
        if (m.value->type == CORE_JSON_STRING) {
            setKeys(m.key.ptr, m.value->as.string.ptr);
        }
    }
}

void IDEKeymap::write(CoreJsonWriter *w) const
{
    int i;
    core_json_write_begin_object(w);
    core_json_write_key(w, CORE_STR_LIT("preset"));
    core_json_write_string(w, core_str_from_cstr(presetId(_preset)));
    core_json_write_key(w, CORE_STR_LIT("keys"));
    core_json_write_begin_object(w);
    for (i = 0; i < _commands.count(); i++) {
        core_json_write_key(w, core_str_from_cstr(_commands.at(i).cStr()));
        core_json_write_string(w, core_str_from_cstr(_keys.at(i).cStr()));
    }
    core_json_write_end_object(w);
    core_json_write_end_object(w);
}
