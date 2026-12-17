#include "ui/widgets/UIImageBox.h"

#include "ui/UILook.h"

void UIImageBox::setImage(const UITooltipImage &image)
{
    _image = image;
    invalidate();
}

void UIImageBox::paint(UIPaintContext &ctx)
{
    ctx.look->paintImage(ctx, localRect(), _image);
}

UISize UIImageBox::preferredSize() const
{
    const UILook *l = look();
    return l ? l->imageSize(_image) : size();
}
