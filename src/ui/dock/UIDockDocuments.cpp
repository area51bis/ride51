#include "ui/dock/UIDockDocuments.h"

UIDockDocuments::UIDockDocuments(UIWidget *content)
    : UIDockNode(UI_DOCK_DOCUMENTS), _content(content)
{
    addChild(content);
}

void UIDockDocuments::setContent(UIWidget *content)
{
    UIWidget *old = _content;
    removeChild(old);
    delete old;
    _content = content;
    addChild(content);
    layout();
}

void UIDockDocuments::layout()
{
    _content->setRect(localRect());
}
