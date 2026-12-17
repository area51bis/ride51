/*
 * ide/lang/IDEDocImage.h - A documentation comment's image (D-123), as
 * Doxygen's `\image` command, a line of its own: `\image ship.png`, a
 * path in quotes when it has spaces, then optionally `x,y,w,h`, a part of
 * it (a sprite of an atlas). The path is looked for as a command's input
 * is: beside the comment's file, in the include folders, then in the
 * project's folder (for a command's output, in its input; `\image` alone
 * is the input itself).
 * PNG only. The tooltip shows a comment's first image under its text.
 *
 * Ownership: none kept. Thread-safety: none.
 */
#ifndef IDE_DOC_IMAGE_H
#define IDE_DOC_IMAGE_H

#include "core/str.h"
#include "ui/UITooltipContent.h"

/* `doc` into `out` with its images' paths made whole: each looked for in `dirs` (`count`
 * folders, in order), the first's when it is in none; `\image` alone `self` (NULL: none). */
void ideDocResolveImages(CoreStr doc, const char *self, const char *const *dirs, int count,
                         CoreStrBuf *out);

/* `doc`'s text into `text`, its first image's line left out, and that image into `image` (its
 * part); `image` empty when there is none or it cannot be read. */
void ideDocSplitImage(const char *doc, CoreStrBuf *text, UITooltipImage *image);

/* The PNG file `path` into `image`; empty when it cannot be read (a resource's picture). */
void ideLoadImage(const char *path, UITooltipImage *image);

#endif /* IDE_DOC_IMAGE_H */
