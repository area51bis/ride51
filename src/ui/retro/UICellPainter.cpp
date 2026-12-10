#include "ui/retro/UICellPainter.h"

#include "core/str.h"

UICellPainter::UICellPainter(UICellBuffer *target) : UIPainter(UI_PAINTER_CELLS), _target(target)
{
}

void UICellPainter::fillChar(const UIRect &r, uint32_t ch, UIColor fg, UIColor bg)
{
    UIRect a = toAbsoluteClipped(r);
    int x, y;
    for (y = a.y; y < a.bottom(); y++) {
        UICell *row = &_target->at(0, y);
        for (x = a.x; x < a.right(); x++) {
            row[x].ch = ch;
            row[x].fg = fg;
            row[x].bg = bg;
            row[x].icon = NULL;
        }
    }
}

void UICellPainter::fillRect(const UIRect &r, UIColor color)
{
    fillChar(r, ' ', color, color);
}

UICell *UICellPainter::cell(int x, int y)
{
    const Frame &f = top();
    int ax = f.originX + x, ay = f.originY + y;
    return f.clip.contains(ax, ay) ? &_target->at(ax, ay) : NULL;
}

void UICellPainter::put(int x, int y, uint32_t ch, UIColor fg, UIColor bg)
{
    UICell *c = cell(x, y);
    if (c) {
        c->ch = ch;
        c->fg = fg;
        c->bg = bg;
        c->icon = NULL;
    }
}

void UICellPainter::putOver(int x, int y, uint32_t ch, UIColor fg)
{
    UICell *c = cell(x, y);
    if (c) {
        c->ch = ch;
        c->fg = fg;
        c->icon = NULL;
    }
}

void UICellPainter::putIcon(int x, int y, const UIMask &icon, UIColor fg, UIColor bg)
{
    put(x, y, ' ', fg, bg);
    putIconOver(x, y, icon, fg);
}

void UICellPainter::putIconOver(int x, int y, const UIMask &icon, UIColor fg)
{
    UICell *c = cell(x, y);
    if (c) {
        c->ch = ' ';
        c->fg = fg;
        c->icon = &icon;
    }
}

void UICellPainter::invert(int x, int y)
{
    UICell *c = cell(x, y);
    if (c) {
        UIColor fg = c->fg;
        c->fg = c->bg;
        c->bg = fg;
    }
}

int UICellPainter::drawText(int x, int y, const char *utf8, size_t len, UIColor fg, UIColor bg)
{
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        i += core_utf8_decode(utf8 + i, len - i, &cp);
        put(x++, y, cp, fg, bg);
    }
    return x;
}

void UICellPainter::shade(const UIRect &r, UIColor fg, UIColor bg)
{
    UIRect a = toAbsoluteClipped(r);
    int x, y;
    for (y = a.y; y < a.bottom(); y++) {
        UICell *row = &_target->at(0, y);
        for (x = a.x; x < a.right(); x++) {
            row[x].fg = fg;
            row[x].bg = bg;
        }
    }
}

void UICellPainter::drawImage(const UIRect &area, const UIImage &image)
{
    UIRect clipped = toAbsoluteClipped(area);
    int x, y;
    if (clipped.empty()) {
        return;
    }
    for (y = clipped.y; y < clipped.bottom(); y++) {
        for (x = clipped.x; x < clipped.right(); x++) {
            UICell &c = _target->at(x, y);
            c.ch = UICellBuffer::IMAGE_CHAR;
            c.fg = 0;
            c.bg = 0;
            c.icon = NULL;
        }
    }
    _target->addImage(toAbsolute(area), clipped, image);
}
