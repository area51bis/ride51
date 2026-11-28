/*
 * ui/dock/UIDockDocuments.h - The document area of the docking tree: the
 * part around which the panels dock (the desktop of the application's
 * windows; the editor area of the IDE). It is always in the docked tree,
 * exactly once, and absorbs the changes of size of the dock area (03 §6).
 *
 * Ownership: owns its content widget.
 */
#ifndef UI_DOCK_DOCK_DOCUMENTS_H
#define UI_DOCK_DOCK_DOCUMENTS_H

#include "ui/dock/UIDockNode.h"

class UIDockDocuments : public UIDockNode {
public:
    /* `content` (owned) fills the node. */
    explicit UIDockDocuments(UIWidget *content);

    UIWidget *content() const { return _content; }
    /* Replaces the content (owned), deleting the old one. */
    void      setContent(UIWidget *content);

    virtual bool hasVisibleContent() const { return true; }
    virtual void layout();

private:
    UIWidget *_content;
};

#endif /* UI_DOCK_DOCK_DOCUMENTS_H */
