#include "ide/debug/IDETraceMessage.h"

#include "core/str.h"
#include "rdp/rdp_cond.h"

#include <string.h>

IDETraceMessage::IDETraceMessage()
{
    core_array_init(&_captures, sizeof(IDECapture));
    core_array_init(&_trace, 1);
}

IDETraceMessage::~IDETraceMessage()
{
    core_array_fini(&_captures);
    core_array_fini(&_trace);
}

void IDETraceMessage::set(const char *text)
{
    const char *at = text, *open;
    _texts.clear();
    _expressions.clear();
    clearTrace();
    if (text[0] == '\0') {
        return;
    }
    while ((open = strchr(at, '{')) != NULL && _expressions.count() < MAX_EXPRESSIONS) {
        const char *close = strchr(open + 1, '}');
        if (close == NULL) {
            break;   /* the rest is text */
        }
        _texts.add(UIString(at, (size_t)(open - at)).cStr());
        _expressions.add(UIString(open + 1, (size_t)(close - open - 1)).cStr());
        at = close + 1;
    }
    _texts.add(at);
}

void IDETraceMessage::clearTrace()
{
    core_array_clear(&_captures);
    core_array_clear(&_trace);
}

static void putU16(CoreArray *out, size_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    core_array_append(out, &b[0]);
    core_array_append(out, &b[1]);
}

bool IDETraceMessage::compile(const IDEVariables &vars, const RdpDescription *d, int scope,
                              unsigned space, UIString *why)
{
    CoreArray code;
    bool      ok = true;
    uint8_t   count = (uint8_t)_expressions.count();
    clearTrace();
    core_array_init(&code, 1);
    core_array_append(&_trace, &count);
    for (int i = 0; i < _expressions.count() && ok; i++) {
        IDEExpression e;
        IDECapture    c;
        UIString      reason;
        ok = e.parse(_expressions.at(i).cStr(), &vars, &reason) &&
             e.compileCapture(vars, d, scope, space, &code, &c, &reason);
        if (!ok) {
            CoreStrBuf text;
            core_strbuf_init(&text);
            core_strbuf_append_fmt(&text, "{%s}: %s", _expressions.at(i).cStr(), reason.cStr());
            why->set(core_strbuf_cstr(&text));
            core_strbuf_fini(&text);
            break;
        }
        uint8_t kind = (uint8_t)(c.bytes ? RDP_CAPTURE_BYTES : RDP_CAPTURE_VALUE);
        core_array_append(&_trace, &kind);
        putU16(&_trace, code.count);
        memcpy(core_array_push_n(&_trace, code.count), code.data, code.count);
        if (c.bytes) {
            uint8_t s = (uint8_t)c.space;
            core_array_append(&_trace, &s);
            putU16(&_trace, c.length);
        }
        core_array_append(&_captures, &c);
    }
    core_array_fini(&code);
    if (ok && _trace.count > 0xFFFFu) {
        why->set("too much to log");
        ok = false;
    }
    if (!ok) {
        clearTrace();
    }
    return ok;
}

void IDETraceMessage::show(const IDEFrames &frames, const uint8_t *data, size_t size,
                           UIString *out) const
{
    size_t     at = 0;
    CoreStrBuf b;
    core_strbuf_init(&b);
    for (int i = 0; i < _texts.count(); i++) {
        core_strbuf_append_cstr(&b, _texts.at(i).cStr());
        if (i >= _expressions.count() || (size_t)i >= _captures.count) {
            continue;
        }
        const IDECapture &c = *CORE_ARRAY_AT(&_captures, IDECapture, (size_t)i);
        size_t            length = c.bytes ? c.length : 8;
        if (at + 1 + length > size) {
            break;
        }
        if (data[at] != 0) {
            UIString text;
            IDEExpression::showCapture(frames, c, data + at + 1, &text);
            core_strbuf_append_cstr(&b, text.cStr());
        } else {
            core_strbuf_append_cstr(&b, "<cannot be read>");
        }
        at += 1 + length;
    }
    out->set(core_strbuf_cstr(&b), b.len);
    core_strbuf_fini(&b);
}

void IDETraceMessage::evaluate(const IDEFrames &frames, int frame, UIString *out) const
{
    const IDEVariables *vars = &frames.session()->symbols().variables();
    CoreStrBuf          b;
    core_strbuf_init(&b);
    for (int i = 0; i < _texts.count(); i++) {
        core_strbuf_append_cstr(&b, _texts.at(i).cStr());
        if (i >= _expressions.count()) {
            continue;
        }
        IDEExpression e;
        IDEExprValue  v;
        UIString      type, text, why;
        if (e.parse(_expressions.at(i).cStr(), vars, &why) &&
            e.evaluate(frames, frame, &v, &why)) {
            IDEExpression::show(frames, v, &type, &text);
            core_strbuf_append_cstr(&b, text.cStr());
        } else {
            core_strbuf_append_fmt(&b, "<%s>", why.cStr());
        }
    }
    out->set(core_strbuf_cstr(&b), b.len);
    core_strbuf_fini(&b);
}
