/*
 * ui/widgets/UIFileDialog.h - The file chooser: opens or saves a file, or
 * chooses a folder (spec §4.3 FileSelector and DirectorySelector).
 *
 *     Look in:  [ / › home › user › projects › game                 ]
 *     [Home     ]  [../                                          ]
 *     [Desktop  ]  [src/                                         ]
 *     [Documents]  [main.asm                                     ]
 *     [Downloads]  [notes.txt                                    ]
 *     [Program  ]  [                                             ]
 *     [Root     ]  [                                             ]
 *     File name:      [main.asm                     ]   [  Open  ]
 *     Files of type:  [Assembler (*.asm)           v]   [ Cancel ]
 *
 * Laid out as Windows' and KDE's choosers are (D-038): where to look at
 * the top, the places and the folder's contents in the middle, the name
 * and the type at the bottom with the buttons beside them. What depends
 * on the system is what the places offer (plat_user_dir: the known folders
 * on Windows; plat_roots: "/", or the drives on Windows) and the paths.
 *
 * Every view shows the current folder and changes it:
 *   - the path bar (UIPathBar): a click on a part goes to it;
 *   - places: the user's home, desktop, documents and downloads (those
 *     that exist, plat_user_dir), the program directory, the roots ("Root",
 *     or each drive: "C:", plat_roots), plus any added with addPlace (the
 *     IDE adds the project);
 *   - the list: "../", the subfolders, then the files of the chosen type
 *     (UIDirectoryListing order). Selecting a file puts its name in the
 *     name field; Enter or a double click on a folder opens it, on a file
 *     accepts it.
 *
 * The name field (or OK) takes what it holds:
 *   - wildcards ("*.asm"): the list is filtered with them;
 *   - a folder (relative to the current one, or absolute): it opens;
 *   - a file: MODE_OPEN needs it to exist; MODE_SAVE needs its folder to
 *     exist and asks before replacing an existing file.
 * MODE_FOLDER lists only folders and has no type: OK chooses the folder
 * named in the field, or the current folder when the field is empty.
 * Marked folders (markFolders: those holding a project's file, Android
 * Studio's Open): shown with their icon, and chosen as they are, not
 * opened: selecting one puts its name in the field, and Enter, a double
 * click or OK end the dialog with it (path() the folder).
 * Rows carry the icons of a folder and a file (the modern look draws them).
 * exec() then returns UI_COMMAND_OK and path() is the result, absolute and
 * normalized. Esc or Cancel return UI_COMMAND_CANCEL.
 *
 * A folder that cannot be read leaves the views as they were; the reason
 * is error(), and while the dialog runs a message box tells it.
 *
 * Limits: one file at a time; no history of earlier names; the list shows
 * names only (no sizes or dates).
 * Ownership: as every UIDialog (the caller owns it).
 */
#ifndef UI_WIDGETS_FILE_DIALOG_H
#define UI_WIDGETS_FILE_DIALOG_H

#include "ui/UIDirectoryListing.h"
#include "ui/UIIcon.h"
#include "ui/widgets/UIDialog.h"

class UIComboBox;
class UIListBox;
class UIPathBar;
class UITextInput;

class UIFileDialog : public UIDialog {
public:
    enum Mode { MODE_OPEN, MODE_SAVE, MODE_FOLDER };

    UIFileDialog(Mode mode, const char *title);
    virtual ~UIFileDialog();

    /* A file type: its name and its ';'-separated patterns ("*.c;*.h"), shown after the name
     * unless `showPatterns` is false (too many: "Supported files").
     * The first one added is chosen; with none, every file is listed. */
    void addFilter(const char *name, const char *patterns, bool showPatterns = true);
    /* A place offered in the places list (added after the standard ones). */
    void addPlace(const char *label, const char *path);
    /* Goes to `dir` (absolute). Without it the dialog starts where the
     * last chooser of the screen chose (UIScreen::chooserFolder), else in
     * the directory the program started from. */
    void setDirectory(const char *dir);
    void setFileName(const char *name);
    /* Lists names that start with '.' too (default: not). */
    void setShowHidden(bool show);
    /* Folders holding a file named `fileName` are marked with `icon` and chosen whole (see
     * above). */
    void markFolders(const char *fileName, UIIcon icon);

    const UIString &directory() const { return _dir; }
    /* The chosen file or folder, after exec returned UI_COMMAND_OK. */
    const UIString &path() const { return _path; }
    /* Why the last folder could not be read; empty when it could. */
    const UIString &error() const { return _error; }

    UITextInput *nameField() const { return _name; }
    UIListBox   *fileList() const { return _files; }
    UIListBox   *placeList() const { return _places; }
    UIPathBar   *pathBar() const { return _pathBar; }
    UIComboBox  *typeBox() const { return _types; }

    virtual bool onNotify(const UINotification &n);

protected:
    virtual void onExec();
    /* OK also keeps the folder chosen in as the screen's chooser folder. */
    virtual bool canEnd(UICommandId result);

private:
    Mode               _mode;
    UIPathBar         *_pathBar;
    UIListBox         *_places;
    UIListBox         *_files;
    UITextInput       *_name;
    UIComboBox        *_types;
    UIStringList       _placePaths;  /* per place */
    UIStringList       _patterns;    /* per filter */
    UIString           _custom;      /* wildcards typed in the name field */
    UIString           _dir;
    UIString           _path;
    UIString           _error;
    UIDirectoryListing _listing;
    int                _dirRows;     /* rows 0.._dirRows-1 are folders */
    bool               _parentRow;   /* row 0 is "../" */
    bool               _showHidden;
    bool               _dirChosen;   /* setDirectory was called */
    UIString           _markFile;    /* markFolders' */
    UIIcon             _markIcon;

    void        build();
    void        addStandardPlaces();
    static void addRootPlace(const char *path, void *user);
    const char *patterns() const;
    /* Goes to `dir`: reads it and updates every view; false (nothing
     * changed, error() says why) when it cannot be read. */
    bool        go(const char *dir);
    /* go(), telling the user when it fails (while running). */
    void        navigate(const char *dir);
    void        refresh() { go(_dir.cStr()); }
    void        enterRow(int row);
    void        rowChanged();
    bool        accept();
    /* Whether folder `path` is marked (holds _markFile). */
    bool        marked(const char *path) const;
    bool        markedRow(int row) const;
};

#endif /* UI_WIDGETS_FILE_DIALOG_H */
