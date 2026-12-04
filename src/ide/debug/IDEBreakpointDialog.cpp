#include "ide/debug/IDEBreakpointDialog.h"

#include "ide/debug/IDEDebugPanels.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIStaticText.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FIELD_CHARS = 36, NUMBER_CHARS = 6, FIELD_MAX = 200 };

/* The choices of Access, by kind, as RDP_ACCESS_* in their order. */
static const unsigned ACCESSES[] = { RDP_ACCESS_WRITE, RDP_ACCESS_READ,
                                     RDP_ACCESS_READ | RDP_ACCESS_WRITE };
static const char *const DATA_ACCESS[] = { "Write", "Read", "Read or write" };
static const char *const PORT_ACCESS[] = { "Out", "In", "In or out" };
/* Visual Studio's words for the hit counts, in RdpHitMode's order. */
static const char *const HIT_MODES[] = { "Always", "Hit count is equal to",
                                         "Hit count is greater than or equal to",
                                         "Hit count is a multiple of" };

bool IDEBreakpointDialog::parseNumber(const char *text, unsigned *out)
{
    size_t   n = strlen(text);
    uint64_t v;
    char    *end;
    while (n > 0 && text[n - 1] == ' ') {
        n--;
    }
    if (n > 2 && text[0] == '0' && (text[1] | 0x20) == 'x') {
        if (!ideParseHex(text + 2, n - 2, &v)) {
            return false;
        }
    } else if (n > 1 && (text[n - 1] | 0x20) == 'h') {
        if (!ideParseHex(text, n, &v)) {
            return false;
        }
    } else {
        v = strtoul(text, &end, 10);
        if (n == 0 || (size_t)(end - text) != n) {
            return false;
        }
    }
    *out = (unsigned)v;
    return v <= 0xFFFFFFFFu;
}

static UITextInput *field(const char *text, int chars)
{
    UITextInput *f = new UITextInput(FIELD_MAX);
    f->setText(text);
    f->setTextSize(chars, 1);
    return f;
}

IDEBreakpointDialog::IDEBreakpointDialog(IDEBreakpoint &b, const char *title,
                                         const RdpDescription *d)
    : UIDialog(title), _b(b), _place(NULL), _count(NULL), _condition(NULL), _hitCount(NULL),
      _logMessage(NULL), _suspend(new UICheckBox("&Suspend")), _access(NULL),
      _hitMode(new UIComboBox())
{
    UIGrid *form = new UIGrid();
    char    number[32];
    if (b.kind == IDE_BREAK_LINE || b.kind == IDE_BREAK_ADDRESS) {
        UIString where;
        IDEBreakpoints::where(b, d, &where);
        form->addRow(new UILabel("Location:", NULL), new UIStaticText(where.cStr()));
    } else {
        static const char *const PLACES[] = { "", "", "&Expression:", "&Port:", "&Vector:" };
        static const char *const COUNTS[] = { "", "", "&Bytes (0: its size):", "Po&rts:",
                                              "Vec&tors:" };
        if (b.kind == IDE_BREAK_DATA) {
            _place = field(b.expression.cStr(), FIELD_CHARS);
        } else {
            snprintf(number, sizeof(number), "%Xh", b.number);
            _place = field(number, NUMBER_CHARS);
        }
        snprintf(number, sizeof(number), "%u", b.length);
        _count = field(number, NUMBER_CHARS);
        form->addRow(new UILabel(PLACES[b.kind], _place), _place);
        form->addRow(new UILabel(COUNTS[b.kind], _count), _count);
        if (b.kind != IDE_BREAK_INTERRUPT) {
            const char *const *names = b.kind == IDE_BREAK_DATA ? DATA_ACCESS : PORT_ACCESS;
            _access = new UIComboBox();
            for (size_t i = 0; i < CORE_ARRAY_COUNT(ACCESSES); i++) {
                _access->addItem(names[i]);
                if (ACCESSES[i] == b.access) {
                    _access->setSelected((int)i);
                }
            }
            form->addRow(new UILabel("&Access:", _access), _access);
        }
    }
    _suspend->setState(b.suspend ? UI_CHECK_ON : UI_CHECK_OFF);
    form->add(_suspend, form->rowCount(), 1);
    _condition = field(b.condition.cStr(), FIELD_CHARS);
    form->addRow(new UILabel("&Condition:", _condition), _condition);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(HIT_MODES); i++) {
        _hitMode->addItem(HIT_MODES[i]);
    }
    _hitMode->setSelected((int)b.hitMode);
    snprintf(number, sizeof(number), "%u", b.hitCount);
    _hitCount = field(b.hitMode != RDP_HITS_ALWAYS ? number : "", NUMBER_CHARS);
    form->addRow(new UILabel("&Hit count:", _hitMode), _hitMode, _hitCount);
    _logMessage = field(b.message.cStr(), FIELD_CHARS);
    form->addRow(new UILabel("&Log message:", _logMessage), _logMessage);
    add(form);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    setInitialFocus(_place != NULL ? _place : _condition);
}

bool IDEBreakpointDialog::refuse(UIWidget *field, const char *text)
{
    UIMessageBox::show(this, title().cStr(), text, UI_MESSAGE_OK);
    field->setFocus();
    return false;
}

/* OK: the settings into the breakpoint, if the numbers read. */
bool IDEBreakpointDialog::canEnd(UICommandId result)
{
    unsigned place = 0, count = 0, hits = 0;
    int      mode = _hitMode->selected() >= 0 ? _hitMode->selected() : 0;
    if (result != UI_COMMAND_OK) {
        return true;
    }
    if (_place != NULL && _b.kind != IDE_BREAK_DATA && !parseNumber(_place->text().cStr(),
                                                                     &place)) {
        return refuse(_place, _b.kind == IDE_BREAK_PORT ? "The port must be a number."
                                                        : "The vector must be a number.");
    }
    if (_place != NULL && _b.kind == IDE_BREAK_DATA && _place->text().empty()) {
        return refuse(_place, "Write what to watch: a variable or an address.");
    }
    if (_count != NULL && !parseNumber(_count->text().cStr(), &count)) {
        return refuse(_count, "How many must be a number.");
    }
    if (mode != RDP_HITS_ALWAYS && (!parseNumber(_hitCount->text().cStr(), &hits) || hits == 0)) {
        return refuse(_hitCount, "Write the hit count: a number from 1.");
    }
    if (_b.kind == IDE_BREAK_DATA) {
        _b.expression.set(_place->text().cStr());
    } else if (_place != NULL) {
        _b.number = place;
    }
    if (_count != NULL) {
        _b.length = count;
    }
    if (_access != NULL && _access->selected() >= 0) {
        _b.access = ACCESSES[_access->selected()];
    }
    _b.condition.set(_condition->text().cStr());
    _b.message.set(_logMessage->text().cStr());
    _b.suspend = _suspend->checked();
    _b.hitMode = (RdpHitMode)mode;
    _b.hitCount = hits;
    return true;
}
