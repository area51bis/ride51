#include "ide/config/IDESettingsPage.h"

#include "ide/build/IDEToolchains.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UICheckBox.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIStaticText.h"
#include "ui/widgets/UITextButton.h"
#include "ui/widgets/UITextInput.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The Reset buttons' command, handled here. */
#define CMD_RESET "settings.reset"

enum { FIELD_CHARS = 18, ORIGIN_CHARS = 10, TEXT_MAX = 4096 };

static const char SET_HERE[] = "set here";
static const char NOT_VALID[] = "not valid";
static const char LIST_SEPARATOR = ';';

IDESettingsPageListener::~IDESettingsPageListener() {}

void IDESettingsPageListener::settingChanged(IDESettingsPage &page)
{
    CORE_UNUSED(page);
}

/* A row's origin: as wide as the longest the column takes, whatever it says now, so the
 * column does not change when a value is set ("set here") or the layer is another. */
class IDESettingsPage::Origin : public UIStaticText {
public:
    Origin() : UIStaticText("") { setTextSize(ORIGIN_CHARS, 1); }
    virtual UISize preferredSize() const
    {
        UISize size = UIStaticText::preferredSize();
        if (look()) {
            size.w = CORE_MAX(size.w, ORIGIN_CHARS * look()->charWidth());
        }
        return size;
    }
};

struct IDESettingsPage::Row {
    const IDESettingInfo *info;
    UIWidget             *label;
    UIWidget             *cell;      /* the control's box */
    UIWidget             *control;   /* UIComboBox, UICheckBox or UITextInput */
    UIStaticText         *origin;
    UIButton             *reset;
    UIStringList          values;    /* a choice's */

    Row() : info(NULL), label(NULL), cell(NULL), control(NULL), origin(NULL), reset(NULL) {}
};

/* The strings of the list `value` that `items` does not have yet, appended. */
static void addItems(const CoreJsonValue &value, UIStringList *items)
{
    size_t i;
    for (i = 0; i < value.as.array.count; i++) {
        const CoreJsonValue *item = value.as.array.items[i];
        const char          *text = item->type == CORE_JSON_STRING ? item->as.string.ptr : "";
        if (items->find(text) < 0) {
            items->add(text);
        }
    }
}

/* ---- Making the page ------------------------------------------------------------ */

IDESettingsPage::IDESettingsPage(IDESettingCategory category, const char *platform)
    : _category(category), _platform(platform), _rows(NULL), _count(0), _layer(NULL),
      _inherited(NULL), _origins(NULL), _listener(NULL)
{
    int i, n = 0;
    for (i = 0; i < IDESettingsSchema::count(); i++) {
        const IDESettingInfo &info = IDESettingsSchema::at(i);
        n += info.category == category && IDESettingsSchema::appliesTo(info, platform);
    }
    _rows = new Row[n > 0 ? n : 1];
    for (i = 0; i < IDESettingsSchema::count(); i++) {
        const IDESettingInfo &info = IDESettingsSchema::at(i);
        if (info.category == category && IDESettingsSchema::appliesTo(info, platform)) {
            addSetting(info);
        }
    }
    setColumnStretch(1, 1);
}

IDESettingsPage::~IDESettingsPage()
{
    delete[] _rows;
}

/* The words a choice's value shows as. */
static const char *choiceLabel(const IDESettingInfo &info, const char *platform,
                               const char *value)
{
    const IDEToolchain    *toolchain;
    switch (info.choices) {
    case IDE_CHOICES_FIXED:
        return IDESettingsSchema::choiceLabel(info, platform, value);
    case IDE_CHOICES_TOOLCHAINS:
        toolchain = IDEToolchains::find(platform, value);
        return toolchain ? toolchain->name : value;
    default:
        break;
    }
    return value;
}

void IDESettingsPage::addSetting(const IDESettingInfo &info)
{
    Row   &r = _rows[_count];
    UIBox *cell = new UIBox(UI_HORIZONTAL);
    int    i;

    r.info = &info;
    if (info.type == IDE_SETTING_CHOICE) {
        UIComboBox *combo = new UIComboBox();
        IDESettingsSchema::choiceValues(info, _platform.cStr(), &r.values);
        for (i = 0; i < r.values.count(); i++) {
            combo->addItem(choiceLabel(info, _platform.cStr(), r.values.at(i).cStr()));
        }
        r.control = combo;
    } else if (info.type == IDE_SETTING_BOOL) {
        r.control = new UICheckBox("");
    } else {
        r.control = new UITextInput(TEXT_MAX);
        r.control->setTextSize(FIELD_CHARS, 1);
    }
    r.control->setTooltip(info.description);
    cell->add(r.control, 1);
    r.origin = new Origin();
    r.reset = new UITextButton("Reset", CMD_RESET);
    r.label = new UILabel(info.label, r.control);
    r.cell = cell;
    addRow(r.label, cell);
    add(r.origin, _count, 2);
    add(r.reset, _count, 3);
    _count++;
}

const IDESettingInfo &IDESettingsPage::setting(int row) const
{
    CORE_ASSERT(row >= 0 && row < _count);
    return *_rows[row].info;
}

int IDESettingsPage::find(const char *key) const
{
    int i;
    for (i = 0; i < _count; i++) {
        if (strcmp(_rows[i].info->key, key) == 0) {
            return i;
        }
    }
    return -1;
}

UIWidget *IDESettingsPage::control(int row) const
{
    return _rows[row].control;
}

const UIString &IDESettingsPage::originTooltip(int row) const
{
    return _rows[row].origin->tooltip();
}

const UIString &IDESettingsPage::originText(int row) const
{
    return _rows[row].origin->text();
}

UIWidget *IDESettingsPage::resetButton(int row) const
{
    return _rows[row].reset;
}

int IDESettingsPage::rowOf(const UIWidget *w) const
{
    int i;
    for (i = 0; i < _count; i++) {
        if (_rows[i].control == w || _rows[i].reset == w) {
            return i;
        }
    }
    return -1;
}

/* ---- Showing ------------------------------------------------------------------------ */

void IDESettingsPage::setLayer(IDESettingsLayer *layer, bool editable,
                               const IDEResolvedConfig *inherited,
                               const char *const *origins)
{
    int i;
    _layer = editable ? layer : NULL;
    _inherited = inherited;
    _origins = origins;
    for (i = 0; i < _count; i++) {
        show(i);
    }
}

/* The layer's value of the row's setting, if it has one; false with why
 * when it is not valid. */
bool IDESettingsPage::layerValue(int row, const CoreJsonValue **value, CoreError *why) const
{
    const IDESettingInfo &info = *_rows[row].info;
    *value = _layer ? _layer->find(info.key) : NULL;
    return !*value || IDESettingsSchema::check(info, _platform.cStr(), **value, why);
}

/* The row's origin; "not valid"'s tooltip says why ("Not valid here: ..."). */
void IDESettingsPage::setOrigin(int row, const char *origin)
{
    const CoreJsonValue *own;
    CoreError            why;
    char                 text[sizeof why.message + 32];
    text[0] = 0;
    if (origin == NOT_VALID) {
        core_error_clear(&why);
        layerValue(row, &own, &why);
        snprintf(text, sizeof text, "Not valid here: %s", why.message);
    }
    _rows[row].origin->setText(origin);
    _rows[row].origin->setTooltip(text);
}

void IDESettingsPage::show(int row)
{
    Row                 &r = _rows[row];
    const CoreJsonValue *own, *value;
    bool                 valid = layerValue(row, &own, NULL);
    const char          *origin;

    if (own && valid) {
        value = own;
        origin = SET_HERE;
    } else {
        value = _inherited ? _inherited->value(r.info->key) : NULL;
        origin = own ? NOT_VALID
                     : _inherited && _origins ? _origins[_inherited->origin(r.info->key)] : "";
    }
    switch (r.info->type) {
    case IDE_SETTING_CHOICE:
        static_cast<UIComboBox *>(r.control)
            ->setSelected(value && value->type == CORE_JSON_STRING
                              ? r.values.find(value->as.string.ptr)
                              : -1);
        break;
    case IDE_SETTING_BOOL:
        static_cast<UICheckBox *>(r.control)
            ->setState(value && value->type == CORE_JSON_BOOL && value->as.boolean ? UI_CHECK_ON
                                                                                  : UI_CHECK_OFF);
        break;
    default: {
        CoreStrBuf text;
        core_strbuf_init(&text);
        if (value && value->type == CORE_JSON_STRING) {
            core_strbuf_append_cstr(&text, value->as.string.ptr);
        } else if (value && value->type == CORE_JSON_NUMBER) {
            core_strbuf_append_fmt(&text, "%ld", (long)value->as.number.integer);
        } else if (value && value->type == CORE_JSON_ARRAY) {
            /* a list: what the layers below give, then what this one adds */
            UIStringList items;
            if (value == own && _inherited) {
                _inherited->list(r.info->key, &items);
            }
            addItems(*value, &items);
            joinList(items, &text);
        }
        static_cast<UITextInput *>(r.control)->setText(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        break;
    }
    }
    setOrigin(row, origin);
    r.control->setEnabled(_layer != NULL && (r.info->type != IDE_SETTING_CHOICE ||
                                             r.values.count() > 0));
    r.reset->setEnabled(own != NULL);
}

void IDESettingsPage::joinList(const UIStringList &items, CoreStrBuf *out)
{
    int i;
    for (i = 0; i < items.count(); i++) {
        core_strbuf_append_fmt(out, "%s%s", i > 0 ? "; " : "", items.at(i).cStr());
    }
}

void IDESettingsPage::splitList(const char *text, UIStringList *out)
{
    const char *start = text;
    for (;;) {
        const char *end = strchr(start, LIST_SEPARATOR);
        const char *stop = end ? end : start + strlen(start);
        const char *a = start, *b = stop;
        while (a < b && (*a == ' ' || *a == '\t')) {
            a++;
        }
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) {
            b--;
        }
        if (b > a) {
            UIString item(a, (size_t)(b - a));
            out->add(item.cStr());
        }
        if (!end) {
            break;
        }
        start = end + 1;
    }
}

void IDESettingsPage::shownValue(int row, CoreStrBuf *out) const
{
    const Row     &r = _rows[row];
    CoreJsonWriter w;
    core_json_writer_init(&w, out, 0);
    switch (r.info->type) {
    case IDE_SETTING_CHOICE: {
        int index = static_cast<UIComboBox *>(r.control)->selected();
        if (index >= 0) {
            core_json_write_string(&w, core_str_from_cstr(r.values.at(index).cStr()));
        } else {
            core_json_write_null(&w);
        }
        break;
    }
    case IDE_SETTING_BOOL:
        core_json_write_bool(&w, static_cast<UICheckBox *>(r.control)->checked());
        break;
    default: {
        const UIString &text = static_cast<UITextInput *>(r.control)->text();
        long            number;
        if (r.info->type == IDE_SETTING_INT && readNumber(text.cStr(), &number)) {
            core_json_write_integer(&w, number);
        } else if (IDESettingsSchema::isList(r.info->type)) {
            UIStringList items;
            int          i;
            splitList(text.cStr(), &items);
            core_json_write_begin_array(&w);
            for (i = 0; i < items.count(); i++) {
                core_json_write_string(&w, core_str_from_cstr(items.at(i).cStr()));
            }
            core_json_write_end_array(&w);
        } else {
            core_json_write_string(&w, core_str_make(text.cStr(), text.length()));
        }
        break;
    }
    }
}

/* ---- Changing --------------------------------------------------------------------- */

bool IDESettingsPage::readNumber(const char *text, long *out)
{
    char *end;
    while (*text == ' ') {
        text++;
    }
    *out = strtol(text, &end, 10);
    while (*end == ' ') {
        end++;
    }
    return end != text && *end == '\0';
}

/* The row's control changed: its value goes into the layer. */
void IDESettingsPage::changed(int row)
{
    Row                 &r = _rows[row];
    const CoreJsonValue *own;
    if (!_layer) {
        return;
    }
    switch (r.info->type) {
    case IDE_SETTING_CHOICE: {
        int index = static_cast<UIComboBox *>(r.control)->selected();
        if (index < 0) {
            return;
        }
        _layer->setString(r.info->key, r.values.at(index).cStr());
        break;
    }
    case IDE_SETTING_BOOL:
        _layer->setFlag(r.info->key, static_cast<UICheckBox *>(r.control)->checked());
        break;
    default: {
        const UIString &text = static_cast<UITextInput *>(r.control)->text();
        long            number;
        if (r.info->type == IDE_SETTING_INT) {
            /* a number, or the text as typed: not valid until it is one */
            if (readNumber(text.cStr(), &number)) {
                _layer->setNumber(r.info->key, number);
            } else {
                _layer->setString(r.info->key, text.cStr());
            }
        } else if (IDESettingsSchema::isList(r.info->type)) {
            /* only what the layers below do not give: a list adds to theirs */
            UIStringList items, below, added;
            int          i;
            splitList(text.cStr(), &items);
            if (_inherited) {
                _inherited->list(r.info->key, &below);
            }
            for (i = 0; i < items.count(); i++) {
                if (below.find(items.at(i).cStr()) < 0 && added.find(items.at(i).cStr()) < 0) {
                    added.add(items.at(i).cStr());
                }
            }
            if (added.count() == 0) {
                reset(row);
                return;
            }
            _layer->setList(r.info->key, added);
        } else {
            _layer->setString(r.info->key, text.cStr());
        }
        break;
    }
    }
    setOrigin(row, layerValue(row, &own, NULL) ? SET_HERE : NOT_VALID);
    r.reset->setEnabled(true);
    if (_listener) {
        _listener->settingChanged(*this);
    }
}

void IDESettingsPage::showRow(int row, bool shown)
{
    Row &r = _rows[row];
    r.label->setVisible(shown);
    r.cell->setVisible(shown);
    r.origin->setVisible(shown);
    r.reset->setVisible(shown);
}

bool IDESettingsPage::rowShown(int row) const
{
    return _rows[row].cell->visible();
}

void IDESettingsPage::choose(int row, int index)
{
    static_cast<UIComboBox *>(_rows[row].control)->setSelected(index);
    changed(row);
}

void IDESettingsPage::check(int row, bool flag)
{
    static_cast<UICheckBox *>(_rows[row].control)->setState(flag ? UI_CHECK_ON : UI_CHECK_OFF);
    changed(row);
}

void IDESettingsPage::type(int row, const char *text)
{
    static_cast<UITextInput *>(_rows[row].control)->setText(text);
    changed(row);
}

void IDESettingsPage::reset(int row)
{
    if (_layer) {
        _layer->remove(_rows[row].info->key);
        show(row);
        if (_listener) {
            _listener->settingChanged(*this);
        }
    }
}

bool IDESettingsPage::onNotify(const UINotification &n)
{
    int row = rowOf(n.source);
    if (row >= 0 && n.kind == UI_NOTIFY_CHANGED && n.source == _rows[row].control) {
        changed(row);
        return true;
    }
    if (row >= 0 && n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_RESET)) {
        reset(row);
        return true;
    }
    return UIGrid::onNotify(n);
}
