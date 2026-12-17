/*
 * ide/workspace/IDEProjectPanel.h - The Project panel (D-055, Alt+1, on
 * the left): the open project's files, as IntelliJ's and Visual Studio's
 * project views show them.
 *
 *   [debug       ▾] [zx48        ▾]
 *   cosmic (MS-DOS)
 *   ├ Sources
 *   │ └ src
 *   │   ├ gfx
 *   │   └ main.c (main)
 *   ├ Resources
 *   │ └ Images
 *   │   ├ ball.png (IMG_BALL)
 *   │   └ ship.png (IMG_SHIP)
 *   │     ├ ship.png
 *   │     └ ship.png (gb)
 *   └ ride51.json
 *
 * Each source and resource directory of the project is a tree of its
 * folders and files (folders first, by name; hidden ones, and the
 * project's build and dist directories, left out), read when opened and
 * again on Refresh, when the panel takes the focus and when the project
 * changes. A directory that is missing says so.
 *
 * Above the tree, while a project is open, two drop-down lists in a row,
 * sharing the panel's width, choose its active build configuration and
 * target (IDEActiveList: as Visual Studio's toolbar, Configuration and
 * Platform; the run configuration is the toolbar's, IntelliJ's), the same
 * choice as Project ▸ Build configuration and Target. The project's node
 * says the active target's platform.
 *
 * Enter or a double-click on a file opens it in the editor. Its commands,
 * in its context menu (the right button, Shift+F10), act on the node
 * chosen while the panel has the focus:
 *   project.openFile     Open                 Enter
 *   project.newFile      New file...          Alt+Insert
 *   project.newFolder    New folder...
 *   project.rename       Rename...            Shift+F6
 *   project.delete       Delete...            Delete
 *   project.setMain      Set as main
 *   project.addResource  Add resource...
 *   project.properties   Properties...        Alt+Enter
 *   project.refresh      Refresh
 * New file and New folder make it in the folder chosen (a file's own
 * folder); the new file opens. Rename and Delete take files and folders
 * inside the project's directories, not the directories themselves (they
 * are the project's settings); the open documents follow a rename, and
 * those of what is deleted close (Delete says so first when they have
 * changes). Set as main makes the file the project's `main` and saves
 * the project; only the assemblers that make the program from one file
 * (NASM alone, SjASMPlus: IDEWorkspace::usesMain) use it, so only with
 * them the main file shows "(main)" and the context menu offers Set as
 * main (Z51 finds the source with `fn main()`; Open Watcom, DJGPP and
 * z88dk build every source).
 *
 * Resources (D-143, D-156), as Android Studio's "Android" view: by kind
 * (Images, Palettes, Binary files: those there are), each resource once
 * by its path below its folder with its name in the program for the
 * active target ("ship.png (IMG_SHIP)"); one with variants (the targets'
 * platforms' folders, res-snes, then the targets', res-pal) opens to its
 * files ("ship.png", "ship.png (snes)", "ship.png (pal)"). Add resource...
 * (IDEAddResourceDialog) copies a file chosen into the folder of whose it
 * is, in the folder of the resource chosen (else the first resources'
 * folder), made when it is not there; Properties... edits a resource's
 * properties (IDEResourcePropertiesDialog; its kind's are Project
 * settings ▸ Resources) and saves the project. A resource renamed or
 * deleted takes its properties along.
 *
 * Questions go through askName(), confirm(), tell(), askResource() and
 * editProperties(), virtual so tests answer them.
 *
 * Limits: no drag and drop, copy or paste of files; deletion is for good
 * (no recycle bin); the tree is not watched: what changes outside shows
 * on Refresh or the next time the panel takes the focus.
 * Ownership: the dock area owns the panel; the panel owns its tree, not
 * the workspace or the documents. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_PROJECT_PANEL_H
#define IDE_WORKSPACE_PROJECT_PANEL_H

#include "ide/editor/IDEDocuments.h"
#include "ide/workspace/IDEActiveList.h"
#include "ide/workspace/IDEWorkspace.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UITreeView.h"

class IDEProjectPanel : public UIDockPanel,
                        public UICommandHandler,
                        private IDEWorkspaceListener {
public:
    /* What a node of the tree is. */
    enum Kind {
        NODE_NONE,      /* "No project open" */
        NODE_PROJECT,
        NODE_GROUP,     /* Sources, Resources */
        NODE_ROOT,      /* a source or resource directory of the project */
        NODE_FOLDER,
        NODE_FILE,
        NODE_PROJECT_FILE,
        NODE_KIND,      /* Images, Palettes, Binary files (D-156) */
        NODE_RESOURCE   /* a resource with variants: its files under it */
    };

    /* Adds its commands to `commands`; its dialogs show centered over `dialogsOver`. */
    IDEProjectPanel(IDEWorkspace *workspace, IDEDocuments *documents, UICommandTable &commands,
                    UIWidget *dialogsOver);
    virtual ~IDEProjectPanel();
    /* Stops listening to the workspace: its owner (IDEProjectManager) goes
     * before the dock, which destroys the panel later (it owns it). */
    void detach();
    /* What shows a resource's picture as a target makes it (the builder; NULL: as it is). */
    void setResourcePreviewer(class IDEResourcePreviewer *previewer) { _previewer = previewer; }

    UITreeView *tree() const { return _tree; }
    /* The list of the active entry of `list` (IDE_LIST_CONFIG or IDE_LIST_TARGET). */
    IDEActiveList *list(IDEProjectList list) const { return _lists[list]; }
    /* Reads the tree again, keeping what was open and chosen. */
    void        refresh();
    /* Chooses the node of `path` (a file or folder in the tree), opening
     * the folders on the way; false if it is not there. */
    bool        reveal(const char *path);

    static Kind            kindOf(const UITreeNode *node);
    /* A node's file or directory ("" for the others). */
    static const UIString &pathOf(const UITreeNode *node);

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

    virtual bool onNotify(const UINotification &n);
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onContextMenu(int x, int y, bool keyboard);
    virtual void onFocusWithinChanged(bool inside);

protected:
    /* Asks for a name ("" not accepted); false if cancelled. */
    virtual bool askName(const char *title, const char *label, const char *text, UIString *out);
    /* A Yes/No question; true for Yes. */
    virtual bool confirm(const char *title, const char *text);
    virtual void tell(const char *title, const char *text);
    /* Runs Add resource; true for OK. */
    virtual bool askResource(class IDEAddResourceDialog &dialog);
    /* Runs the dialog; true for OK. */
    virtual bool editProperties(class IDEResourcePropertiesDialog &dialog);

private:
    class Node;
    struct Command;
    struct Resource;
    static const Command COMMANDS[];

    IDEWorkspace *_workspace;
    IDEDocuments *_documents;
    class IDEResourcePreviewer *_previewer;
    UIWidget                   *_dialogsOver;
    UITreeView   *_tree;
    UIWidget     *_configs;   /* the row of the lists */
    IDEActiveList *_lists[IDE_LIST_RUN];   /* the build configuration's and the target's */
    UIStringList  _skip;   /* absolute: the project's build and dist directories */
    UIString      _main;   /* absolute: its main file, "" if none */

    static const Command *find(UICommandId id);
    void         rebuild();
    void         showConfigs();
    Node        *selected() const;
    /* The folder New file and New folder make things in, or "". */
    void         targetFolder(UIString *out) const;
    bool         canChange() const;   /* a file or a folder inside a root */
    /* `name` as a new entry of `dir`: its path in `path`; false (told)
     * if it is not a plain name or something has it. */
    bool         newPath(const char *title, const char *name, const char *dir, UIString *path);
    static void  keyOf(const UITreeNode *node, UIString *out);
    static void  collectOpen(const UITreeNode *node, UIStringList *open);
    static void  reopen(UITreeNode *node, const UIStringList &open, const char *chosen,
                        UITreeNode **found);
    static bool  descend(UITreeNode *node, const char *path, UITreeNode **found);
    void         changedFiles();
    void         addResources(Node *group);
    bool resourceFolder(UIString *root, UIString *suffix, UIString *below) const;
    void         moveProperties(const Node *node, const char *to, const char *title);

    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what);

    /* Command actions and conditions. */
    void runOpen();
    void runNewFile();
    void runNewFolder();
    void runRename();
    void runDelete();
    void runSetMain();
    void runAddResource();
    void runProperties();
    void runRefresh() { refresh(); }
    void runOpenFolder();
    bool hasPlace() const;
    bool focused() const;
    bool canOpen() const;
    bool canCreate() const;
    bool canRename() const { return focused() && canChange(); }
    bool isFile() const;
    bool canSetMain() const;
    bool isResource() const;
    bool canAddResource() const;
    bool hasProject() const;

    IDEProjectPanel(const IDEProjectPanel &);
    IDEProjectPanel &operator=(const IDEProjectPanel &);
};

#endif /* IDE_WORKSPACE_PROJECT_PANEL_H */
