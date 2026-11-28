/*
 * ui/text/UITextBuffer.h - The text of a document as an array of lines
 * (04 §1, D-040): the model of the code editor.
 *
 * Sized for source code: thousands to tens of thousands of lines (not
 * millions), lines of any length. Reading a line is O(1); an edit costs
 * the length of the lines it touches, plus moving the line array when it
 * adds or removes lines (a memmove of a few bytes per line).
 *
 * Positions are (line, column), both from 0; the column is a byte offset
 * in the line's UTF-8 text (the editing layer moves by characters and the
 * view converts to display columns). A position is valid when its line
 * exists and its column is at most the line's length; the end of the text
 * is end(). There is always at least one line. Line breaks are not stored:
 * text given with '\n' becomes several lines, and text read back joins
 * them with '\n' (the file layer converts CR LF and CR). The buffer does
 * not check the UTF-8 itself.
 *
 * Listeners hear every change once, after it is made, as the range that
 * was replaced and where the new text ends, so views and language
 * services can keep per-line data (lexer states, folds, marks) in step.
 * They must not add or remove listeners while they are told.
 *
 * Ownership: the buffer owns its lines; it does not own its listeners,
 * which must remove themselves before they die. Pointers into the text
 * (line()) stay valid until the next change. Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_BUFFER_H
#define UI_TEXT_TEXT_BUFFER_H

#include "core/array.h"
#include "core/str.h"

struct UITextPos {
    int line;
    int column;   /* bytes */
};

inline UITextPos uiTextPos(int line, int column)
{
    UITextPos p;
    p.line = line;
    p.column = column;
    return p;
}

inline bool operator==(const UITextPos &a, const UITextPos &b)
{
    return a.line == b.line && a.column == b.column;
}

inline bool operator!=(const UITextPos &a, const UITextPos &b)
{
    return !(a == b);
}

inline bool operator<(const UITextPos &a, const UITextPos &b)
{
    return a.line < b.line || (a.line == b.line && a.column < b.column);
}

inline bool operator<=(const UITextPos &a, const UITextPos &b)
{
    return !(b < a);
}

/* One change: the text from `start` to `oldEnd` was replaced, and the new
 * text runs from `start` to `newEnd`. */
struct UITextChange {
    UITextPos start;
    UITextPos oldEnd;
    UITextPos newEnd;
};

struct UITextLine;   /* a line's storage (private to the buffer) */

class UITextBufferListener {
public:
    virtual ~UITextBufferListener();
    virtual void textChanged(const UITextChange &change) = 0;
};

class UITextBuffer {
public:
    UITextBuffer();
    ~UITextBuffer();

    /* Replaces the whole text (listeners hear one change). */
    void setText(const char *text, size_t length);

    int       lineCount() const { return (int)_lines.count; }
    CoreStr   line(int index) const;
    int       lineLength(int index) const;
    UITextPos end() const;
    bool      isValid(UITextPos pos) const;
    /* The nearest valid position. */
    UITextPos clamp(UITextPos pos) const;

    /* Appends the text from `from` to `to` (lines joined with '\n'). */
    void   appendText(CoreStrBuf *out, UITextPos from, UITextPos to) const;
    void   appendAll(CoreStrBuf *out) const { appendText(out, uiTextPos(0, 0), end()); }
    /* Bytes from `from` to `to`, each line break counting one. */
    size_t distance(UITextPos from, UITextPos to) const;

    /* Replaces the text from `from` to `to` (valid, from <= to) with `text`
     * and returns where the new text ends. */
    UITextPos replace(UITextPos from, UITextPos to, const char *text, size_t length);
    UITextPos insert(UITextPos at, const char *text, size_t length)
    {
        return replace(at, at, text, length);
    }
    void remove(UITextPos from, UITextPos to) { replace(from, to, 0, 0); }

    void addListener(UITextBufferListener *listener);
    void removeListener(UITextBufferListener *listener);

private:
    typedef UITextLine Line;

    CoreArray _lines;       /* Line */
    CoreArray _listeners;   /* UITextBufferListener * */

    UITextBuffer(const UITextBuffer &);
    UITextBuffer &operator=(const UITextBuffer &);

    Line &at(int index) const;
    void  openLines(int index, int count);
    void  closeLines(int index, int count);
    void  notify(const UITextChange &change);
};

#endif /* UI_TEXT_TEXT_BUFFER_H */
