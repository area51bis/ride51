#include "ide/config/IDECodeStylePage.h"

#include "ide/lang/IDELanguages.h"
#include "ui/widgets/UILabel.h"

static const char GLOBAL[] = "Global";

IDECodeStylePage::IDECodeStylePage(IDESettingsPageListener *listener)
    : UIBox(UI_VERTICAL), _languages(new UIComboBox()),
      _page(new IDESettingsPage(IDE_CATEGORY_CODE_STYLE, "")), _edited(NULL), _ide(NULL)
{
    UIBox *top = new UIBox(UI_HORIZONTAL);
    int    i;
    _languages->addItem(GLOBAL);
    for (i = 0; i < IDELanguages::count(); i++) {
        _languages->addItem(IDELanguages::at(i).name());
    }
    _languages->setSelected(0);
    top->add(new UILabel("&Language:", _languages));
    top->add(_languages, 1);
    add(top);
    add(_page, 1);
    _page->setListener(listener);
}

IDECodeStylePage::~IDECodeStylePage() {}

void IDECodeStylePage::setLayers(IDEEditorLayers *edited, const IDEEditorLayers *ide)
{
    _edited = edited;
    _ide = ide;
    show();
}

const char *IDECodeStylePage::language() const
{
    int index = _languages->selected();
    return index > 0 ? IDELanguages::at(index - 1).id() : NULL;
}

void IDECodeStylePage::selectLanguage(int index)
{
    _languages->setSelected(index);
    show();
}

/* The layer of the language chosen, over what it inherits. */
void IDECodeStylePage::show()
{
    const char *id = language();
    bool        project = _ide != NULL;
    int         origin;

    if (!_edited) {
        _page->setLayer(NULL, false, NULL, NULL);
        return;
    }
    origin = project ? (id ? IDE_EDITOR_PROJECT_LANGUAGE : IDE_EDITOR_PROJECT)
                     : (id ? IDE_EDITOR_IDE_LANGUAGE : IDE_EDITOR_IDE);
    IDEEditorLayers::resolve(project ? _ide : _edited, project ? _edited : NULL, id, origin,
                             &_inherited);
    _page->setLayer(id ? &_edited->language(id) : &_edited->settings(), true, &_inherited,
                    IDEEditorLayers::originNames());
}

bool IDECodeStylePage::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_CHANGED && n.source == _languages) {
        show();
        return true;
    }
    return UIBox::onNotify(n);
}
