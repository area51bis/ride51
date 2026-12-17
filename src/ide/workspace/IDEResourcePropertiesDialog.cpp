#include "ide/workspace/IDEResourcePropertiesDialog.h"

#include "core/path.h"
#include "ide/build/IDEProjectResources.h"
#include "ide/lang/IDEDocImage.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"

enum { TOLD_CHARS = 32 };

IDEResourcePropertiesDialog::IDEResourcePropertiesDialog(const IDEProject &project,
                                                         const char *file, const char *path,
                                                         int active,
                                                         IDEResourcePreviewer *previewer)
    : UIDialog(""), _selector(new IDEResourceTargetList(project, active)), _pages(NULL),
      _picture(new UIImageBox()), _previewer(previewer), _image(false),
      _told(new UIStaticText(""))
{
    CoreStrBuf text;
    CoreStr    name = core_path_filename(core_str_from_cstr(file));
    UIGrid    *row = new UIGrid();
    UIBox     *body = new UIBox(UI_HORIZONTAL);   /* the properties, the picture right */
    UIBox     *side = new UIBox(UI_VERTICAL);     /* the picture, what it told under it */

    _project.assign(project);
    _file.set(file);
    _pages = new IDEResourcePages(&_project, IDEProjectResources::kindOf(file), file);
    _pages->setListener(this);
    core_strbuf_init(&text);
    core_strbuf_append_fmt(&text, "%.*s properties", (int)name.len, name.ptr);
    setTitle(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    row->add(new UILabel("&Target:", _selector), 0, 0);
    row->add(_selector, 0, 1, 1, 1, UI_ALIGN_FILL);
    row->setColumnStretch(1, 1);
    if (IDEProjectResources::kindOf(file) == IDE_RESOURCE_IMAGE) {
        ideLoadImage(path, &_original);
        _image = true;
    }
    _told->setTextSize(TOLD_CHARS, 1);
    side->add(_picture, 0, UI_ALIGN_START);
    side->add(_told, 0, UI_ALIGN_FILL);
    body->add(_pages, 1);
    body->add(side, 0, UI_ALIGN_START);
    add(row);
    add(body, 1);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    _selector->setSelected(0);
    show();
}

IDEResourcePropertiesDialog::~IDEResourcePropertiesDialog()
{
}

IDESettingsPage *IDEResourcePropertiesDialog::page() const
{
    return _pages->page();
}

void IDEResourcePropertiesDialog::select(int index)
{
    _selector->setSelected(index);
    show();
}

/* The page of the platform of what is chosen edits its layer over those below it. */
void IDEResourcePropertiesDialog::show()
{
    int              target;
    UIString         name;
    IDEResourceScope scope = _selector->chosen(&target, &name);
    _pages->show(scope, target, name.cStr());
    preview();
    fitToContent();   /* a platform's page may have more rows */
    layout();
}

/* The picture as the target chosen makes it, what it told under it; as it is where none
 * converts it. */
void IDEResourcePropertiesDialog::preview()
{
    UITooltipImage image;
    UIStringList   told;
    CoreStrBuf     text;
    int            target, i;
    UIString       name;
    _selector->chosen(&target, &name);
    if (!_image || !_previewer ||
        !_previewer->previewResource(_project, target, _file.cStr(), &image, &told)) {
        image = _original;
    }
    core_strbuf_init(&text);
    for (i = 0; i < told.count(); i++) {
        core_strbuf_append_fmt(&text, "%s%s", i ? "\n" : "", told.at(i).cStr());
    }
    _told->setText(core_strbuf_cstr(&text));
    _told->setVisible(text.len > 0);
    core_strbuf_fini(&text);
    _picture->setImage(image);
    _picture->setVisible(!image.empty());
}

void IDEResourcePropertiesDialog::settingChanged(IDESettingsPage &page)
{
    CORE_UNUSED(page);
    preview();
    layout();
}

bool IDEResourcePropertiesDialog::onNotify(const UINotification &n)
{
    if (n.source == _selector && n.kind == UI_NOTIFY_CHANGED) {
        show();
        return true;
    }
    return UIDialog::onNotify(n);
}
