#include "ui/UITooltipContent.h"

#include <string.h>

UITooltipContent::UITooltipContent() : emBegin(-1), emEnd(-1)
{
    core_array_init(&_roles, sizeof(UIRole));
}

UITooltipContent::UITooltipContent(const UIString &plain) : text(plain), emBegin(-1), emEnd(-1)
{
    core_array_init(&_roles, sizeof(UIRole));
}

UITooltipContent::UITooltipContent(const UITooltipContent &other)
    : code(other.code), text(other.text), footer(other.footer), emBegin(other.emBegin),
      emEnd(other.emEnd), image(other.image)
{
    core_array_init(&_roles, sizeof(UIRole));
    setRoles(CORE_ARRAY_DATA(&other._roles, UIRole), other._roles.count);
}

UITooltipContent &UITooltipContent::operator=(const UITooltipContent &other)
{
    if (this != &other) {
        code = other.code;
        text = other.text;
        footer = other.footer;
        emBegin = other.emBegin;
        emEnd = other.emEnd;
        image = other.image;
        setRoles(CORE_ARRAY_DATA(&other._roles, UIRole), other._roles.count);
    }
    return *this;
}

UITooltipContent::~UITooltipContent()
{
    core_array_fini(&_roles);
}

void UITooltipContent::clear()
{
    code.set("");
    text.set("");
    footer.set("");
    emBegin = emEnd = -1;
    image.clear();
    core_array_clear(&_roles);
}

bool UITooltipContent::equals(const UITooltipContent &other) const
{
    return code.equals(other.code.cStr()) && text.equals(other.text.cStr()) &&
           footer.equals(other.footer.cStr()) && emBegin == other.emBegin &&
           emEnd == other.emEnd && image.equals(other.image);
}

void UITooltipContent::setRoles(const UIRole *roles, size_t count)
{
    core_array_resize(&_roles, count);
    if (count > 0) {
        memcpy(_roles.data, roles, count * sizeof(UIRole));
    }
}

UITooltipView UITooltipContent::view() const
{
    UITooltipView v;
    v.code = code.cStr();
    v.codeLen = code.length();
    v.roles = _roles.count >= code.length() && code.length() > 0
                  ? CORE_ARRAY_DATA(&_roles, UIRole)
                  : NULL;
    v.emBegin = emBegin;
    v.emEnd = emEnd;
    v.text = text.cStr();
    v.textLen = text.length();
    v.footer = footer.cStr();
    v.footerLen = footer.length();
    v.image = image.empty() ? NULL : &image;
    return v;
}

UITooltipImage::UITooltipImage() : _w(0), _h(0), _bg(0), _ready(false)
{
    core_array_init(&_pixels, sizeof(uint32_t));
    core_array_init(&_shown, sizeof(uint32_t));
}

UITooltipImage::UITooltipImage(const UITooltipImage &other) : _w(0), _h(0), _bg(0), _ready(false)
{
    core_array_init(&_pixels, sizeof(uint32_t));
    core_array_init(&_shown, sizeof(uint32_t));
    set(CORE_ARRAY_DATA(&other._pixels, uint32_t), other._w, other._h, other._w);
}

UITooltipImage &UITooltipImage::operator=(const UITooltipImage &other)
{
    if (this != &other) {
        set(CORE_ARRAY_DATA(&other._pixels, uint32_t), other._w, other._h, other._w);
    }
    return *this;
}

UITooltipImage::~UITooltipImage()
{
    core_array_fini(&_pixels);
    core_array_fini(&_shown);
}

void UITooltipImage::set(const uint32_t *pixels, int w, int h, int stride)
{
    _w = pixels && w > 0 && h > 0 ? w : 0;
    _h = _w ? h : 0;
    core_array_resize(&_pixels, (size_t)_w * (size_t)_h);
    for (int y = 0; pixels != NULL && y < _h; y++) {   /* (_h is 0 without them) */
        memcpy(CORE_ARRAY_AT(&_pixels, uint32_t, (size_t)y * (size_t)_w),
               pixels + (size_t)y * (size_t)stride, (size_t)_w * sizeof(uint32_t));
    }
    _ready = false;
}

bool UITooltipImage::equals(const UITooltipImage &other) const
{
    return _w == other._w && _h == other._h &&
           (_w == 0 || !memcmp(_pixels.data, other._pixels.data,
                               (size_t)_w * (size_t)_h * sizeof(uint32_t)));
}

const UIImage &UITooltipImage::on(UIColor bg) const
{
    if (!_ready || bg != _bg) {
        size_t n = (size_t)_w * (size_t)_h;
        core_array_resize(&_shown, n);
        for (size_t i = 0; i < n; i++) {
            uint32_t p = *CORE_ARRAY_AT(&_pixels, uint32_t, i);
            *CORE_ARRAY_AT(&_shown, uint32_t, i) = p >> 24 >= 128 ? p & 0xFFFFFFu : bg;
        }
        _bg = bg;
        _ready = true;
    }
    _image = UIImage();
    _image.pixels = _w ? CORE_ARRAY_DATA(&_shown, uint32_t) : NULL;
    _image.width = _image.stride = _w;
    _image.height = _h;
    _image.backdrop = bg;
    return _image;
}

UISize UITooltipImage::size(int unitW, int unitH) const
{
    int s = 1, w, h;
    if (empty()) {
        return UISize(0, 0);
    }
    while (_w * (s + 1) <= SIDE && _h * (s + 1) <= SIDE) {
        s++;
    }
    w = _w * s, h = _h * s;
    if (w > SIDE || h > SIDE) {   /* larger: down to SIDE, its shape kept */
        int64_t big = CORE_MAX(_w, _h);
        w = (int)CORE_MAX((int64_t)_w * SIDE / big, 1);
        h = (int)CORE_MAX((int64_t)_h * SIDE / big, 1);
    }
    return UISize((w + unitW - 1) / unitW, (h + unitH - 1) / unitH);
}

UITooltipLines::UITooltipLines(const UITooltipView &view, int chars)
{
    code.wrap(view.code, view.codeLen, chars);
    text.wrap(view.text, view.textLen, chars);
    footer.wrap(view.footer, view.footerLen, chars);
}

int UITooltipLines::widest() const
{
    return CORE_MAX(code.widest(), CORE_MAX(text.widest(), footer.widest()));
}
