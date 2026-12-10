/*
 * ide/help/IDEHelp.h - The help (D-090), as Borland C++'s: the Help menu's commands, the Help
 * panel and the books it reads (IDEHelpLibrary), made the first time they are asked for: the
 * files of data/help/ and the Z51 library's (IDEHelpZ51, the library of each machine a z51
 * toolchain profile builds for, as its default configuration reads it).
 *
 * Commands (ui-map, Help menu):
 *   help.contents       Contents: the books.
 *   help.index          Index (Shift+F1): every topic, by name, filtered by typing (the book
 *                       or what tells apart topics of one name beside each).
 *   help.topicSearch    Topic search (F1): the topic of the word at the editor's cursor (or
 *                       just before it; the word of the tooltip F1 hid, when it hid one): the
 *                       topic of the declaration the editor finds for it when a library's
 *                       file declares it (the Z51 library, by machine); else that of the word
 *                       with the one before it ("int 21h": INT 21h, not port 21h); else that
 *                       of the word in a book for the document's language ("#if" with its
 *                       '#', "$2002" with its '$', else the word alone; when several have
 *                       it, the one of the book about the tool that builds the file
 *                       (SjASMPlus's `db`, not z80asm's), else of the book written first
 *                       for that language (Z51's `in`, not the Z80's)); else
 *                       the Index, its filter the word (several topics alike: the Index shows
 *                       them). An operator: the longest of its characters there with a topic
 *                       ("<<=", "->"). Without either: the contents.
 *   help.previousTopic  Previous topic: the place shown before (the panel's Back).
 * Each shows the Help panel and gives it the focus.
 *
 * The editor's tooltip (Ctrl+Q, the pointer resting) of a word its analysis knows nothing of
 * (a keyword, an instruction, a directive) is its topic's: the syntax's first line, the text's
 * first paragraph, the book (D-090's one source).
 *
 * A book that cannot be read is told once (a message), and the help goes on with the others.
 *
 * Ownership: the dock area owns the panel; this object owns the library, not the documents or
 * the tools. Thread-safety: UI thread only.
 */
#ifndef IDE_HELP_HELP_H
#define IDE_HELP_HELP_H

#include "ide/editor/IDEDocuments.h"
#include "ide/help/IDEHelpPanel.h"
#include "ide/help/IDEHelpZ51.h"
#include "ide/tools/IDETools.h"
#include "ui/dock/UIDockArea.h"

class IDEHelp : public UICommandHandler, public IDEWordDocumentation,
                private IDEDocumentsListener, private IDEHelpPanelOwner {
public:
    IDEHelp(IDEDocuments *documents, const IDETools &tools, UICommandTable &commands,
            UIDockArea *dock);
    virtual ~IDEHelp();

    IDEHelpPanel         *panel() const { return _panel; }
    /* The books, read now if they were not (IDEHelpPanelOwner). */
    virtual const IDEHelpLibrary &library();
    /* Shows `place` in the panel, which gets the focus. */
    void                  show(const IDEHelpPlace &place);
    /* The topic named `word` in the books for language `language` (NULL: any): the only one,
     * else the one of the book about `platform` (what the file is built for: "msx"; "" none),
     * else about `tool` (what builds it: "sjasmplus"; "" none), else of the book written for
     * that language first (IDEHelpBook::firstLanguage); never one of a book about other tools
     * or platforms (IDEHelpBook::fits); false: none, or several alike (the Index chooses).
     * *score gets how close its book is (platform 4, tool 2, language 1). */
    bool                  topicFor(CoreStr word, const char *language, const char *tool,
                                   const char *platform, IDEHelpRef *out, int *score = NULL);
    /* The Index, its filter `word` ("" none). */
    void                  openIndex(const char *word);

    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);
    /* IDEWordDocumentation: the tooltip of a word the analysis knows nothing of (its topic's
     * syntax, its first paragraph, the book's title). */
    virtual bool describeWord(IDEEditorPage *page, CoreStr word, char before,
                              UITooltipContent *out);
    /* IDEWordDocumentation: Parameter info of a call the analysis does not know (Z51's built-in
     * functions): the line of its topic's syntax with the call, the parameter emphasized. */
    virtual bool signatureOf(IDEEditorPage *page, CoreStr name, int commas,
                             UITooltipContent *out);

private:
    struct Command;
    static const Command COMMANDS[];

    IDEDocuments   *_documents;
    const IDETools &_tools;
    UIDockArea     *_dock;
    IDEHelpLibrary  _library;
    IDEHelpPanel   *_panel;
    bool            _loaded;

    static const Command *find(UICommandId id);
    void load();
    int  z51Machines(IDEHelpZ51Machine *out, int max) const;
    void runContents();
    void runIndex() { openIndex(""); }
    void runTopicSearch();
    void runPreviousTopic();
    /* The topic of `word` (`before`: the character before it, 0 none) in `page`: the word's,
     * or with a prefix before it ("#if"), the closer's. */
    bool wordTopic(IDEEditorPage *page, CoreStr word, char before, IDEHelpRef *out);
    bool operatorTopic(IDEEditorPage *page, CoreStr line, int column, int begin, int end,
                       IDEHelpRef *out);
    UITextPos searchedAt(IDEEditorPage *page) const;
    /* IDEDocumentsListener: every page's words documented */
    virtual void documentOpened(IDEEditorPage *page);
    bool always() const { return true; }
    bool canGoBack() const { return _panel->canGoBack(); }
    /* IDEHelpPanelOwner */
    virtual void openIndex() { openIndex(""); }

    IDEHelp(const IDEHelp &);
    IDEHelp &operator=(const IDEHelp &);
};

#endif /* IDE_HELP_HELP_H */
