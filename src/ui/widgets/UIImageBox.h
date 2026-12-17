/*
 * ui/widgets/UIImageBox.h - A picture in a dialog: its pixels at the
 * largest whole scale that fits a tooltip's picture (UITooltipImage), over
 * the dialog's background; nothing when it has none.
 *
 * Ownership: owns a copy of the pixels. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_IMAGE_BOX_H
#define UI_WIDGETS_IMAGE_BOX_H

#include "ui/UITooltipContent.h"
#include "ui/UIWidget.h"

class UIImageBox : public UIWidget {
public:
    UIImageBox() {}

    void                  setImage(const UITooltipImage &image);
    const UITooltipImage &image() const { return _image; }

    virtual void   paint(UIPaintContext &ctx);
    virtual UISize preferredSize() const;

private:
    UITooltipImage _image;
};

#endif /* UI_WIDGETS_IMAGE_BOX_H */
