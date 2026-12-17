/*
 * ide/build/IDEResourcePreview.h - A project's image as a target shows it
 * (D-144): the picture of a resource's Properties.
 *
 * The image is converted as the target's build converts it (its words of
 * imgconv's command, IDEResource::words) by imgconv --preview, which
 * writes it as the machine shows it (its colors, as wide as its pixel) and
 * tells on its standard error where it breaks the machine's rules.
 *
 * Limits: only an image Z51 converts (not one copied, nor one of its own
 * Command line).
 * Ownership: none kept. Thread-safety: UI thread only; imgconv runs while
 * the caller waits (milliseconds), killed past PREVIEW_SECONDS.
 */
#ifndef IDE_BUILD_RESOURCE_PREVIEW_H
#define IDE_BUILD_RESOURCE_PREVIEW_H

#include "ui/UIStringList.h"
#include "ui/UITooltipContent.h"

class IDEProject;

class IDEResourcePreviewer {
public:
    virtual ~IDEResourcePreviewer();
    /* `file`'s picture (as the project names it: "res/ship.png") as target `target` of
     * `project` makes it, into `image`, and what imgconv told of it into `told` (its
     * warnings, or why it could not); false, nothing done, when the target does not convert
     * it with imgconv. */
    virtual bool previewResource(const IDEProject &project, int target, const char *file,
                                 UITooltipImage *image, UIStringList *told) = 0;
};

enum { PREVIEW_SECONDS = 5 };

/* imgconv (`program`) --preview for `machine` of an image's `words`, each "{NAME}" in them its
 * value in `defines` ("NAME=value"; NAME alone: 1): the picture into `image` (empty when it
 * failed), its warnings and errors into `told`, "imgconv: " left out. */
void ideResourcePreview(const char *program, const char *machine, const UIStringList &defines,
                        const UIStringList &words, UITooltipImage *image, UIStringList *told);

#endif /* IDE_BUILD_RESOURCE_PREVIEW_H */
