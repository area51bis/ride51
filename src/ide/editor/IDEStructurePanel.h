/*
 * ide/editor/IDEStructurePanel.h - The Structure panel (D-081, Alt+7; IntelliJ's Structure tool
 * window): the declarations of the current document as a tree, in the order of the file.
 *
 *   T Sprite
 *   │ ├ v x : int
 *   │ └ v y : int
 *   f draw(Sprite *s) : void
 *   C MAX_SPRITES
 *
 * Each declaration its language's analysis indexes (IDEFileIndex; not parameters and locals)
 * with its kind's letter in its colour (completion's badges), its parameters and type dimmed;
 * the members of a type under it (those of a type without a name under the declaration that
 * names it: "typedef struct { ... } Point"); a method defined outside its class as
 * "Class::name". It follows the current document and is made again each time its text is
 * analysed (while the user types, once they stop), keeping the nodes closed and the one chosen;
 * while the panel is hidden it waits until it shows. Enter or a double click goes to the
 * declaration in the editor (Back returns). "Nothing to show" without a document or for a
 * language without an analysis.
 *
 * Limits: the tree does not follow the editor's cursor (IntelliJ's Autoscroll from Source);
 * no sorting or filtering by kind.
 * Ownership: the dock area owns the panel; the panel owns its tree, not the documents or the
 * navigator. Thread-safety: UI thread only.
 */
#ifndef IDE_EDITOR_STRUCTURE_PANEL_H
#define IDE_EDITOR_STRUCTURE_PANEL_H

#include "ide/editor/IDENavigator.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UITreeView.h"

class IDEStructurePanel : public UIDockPanel, private IDEDocumentsListener {
public:
    IDEStructurePanel(IDEDocuments *documents, IDENavigator *navigator);
    virtual ~IDEStructurePanel();

    UITreeView *tree() const { return _tree; }
    /* The document it shows (NULL: none). */
    IDEEditorPage *page() const { return _page; }
    /* Goes to the declaration of the node chosen; false when it is none. */
    bool           goToSelected();
    /* Leaves the documents and the navigator (they go before the dock area destroys it). */
    void           detach();

    virtual void layout();
    virtual bool onNotify(const UINotification &n);

private:
    class Node;

    IDEDocuments  *_documents;
    IDENavigator  *_navigator;
    UITreeView    *_tree;
    IDEEditorPage *_page;
    bool           _stale;       /* made again when it shows */
    UIString       _shownPath;   /* the file of the declarations the tree shows */
    UIStringList   _collapsed;   /* the keys of the nodes the user closed */

    /* IDEDocumentsListener */
    virtual void documentShown(IDEEditorPage *page);
    virtual void documentClosing(IDEEditorPage *page);
    virtual void documentAnalyzed(IDEEditorPage *page);

    /* Makes the tree again now, or when it shows. */
    void refresh();
    void rebuild();
    /* The nodes of `page`'s declarations under `holder`. */
    static void addDeclarations(IDEEditorPage *page, UITreeNode *holder);
};

#endif /* IDE_EDITOR_STRUCTURE_PANEL_H */
