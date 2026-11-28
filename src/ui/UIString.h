/*
 * ui/UIString.h - Owned UTF-8 string for UI objects (no STL, D-017).
 *
 * Small and explicit: widgets keep their texts in a UIString, which copies
 * on assignment and frees on destruction.
 */
#ifndef UI_STRING_H
#define UI_STRING_H

#include "core/defs.h"

class UIString {
public:
    UIString();
    explicit UIString(const char *utf8);
    UIString(const char *utf8, size_t len);
    UIString(const UIString &other);
    ~UIString();

    UIString &operator=(const UIString &other);

    void set(const char *utf8);
    void set(const char *utf8, size_t len);

    const char *cStr() const { return _data ? _data : ""; }
    size_t      length() const { return _len; }   /* bytes */
    bool        empty() const { return _len == 0; }

    /* Number of code points (one cell each in retro). */
    size_t charCount() const;

    bool equals(const char *utf8) const;

private:
    char  *_data;
    size_t _len;
};

#endif /* UI_STRING_H */
