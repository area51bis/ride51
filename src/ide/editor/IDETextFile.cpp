#include "ide/editor/IDETextFile.h"

#include "core/alloc.h"
#include "plat/fs.h"

CoreStatus IDETextFile::read(const char *path, CoreTextEncoding encoding, CoreStrBuf *text,
                             CoreTextFormat *format, CoreError *err)
{
    char      *data = NULL;
    size_t     size = 0;
    CoreStatus status = plat_file_read_all(path, &data, &size, err);

    if (status != CORE_STATUS_OK) {
        return status;
    }
    status = core_text_decode(data, size, encoding, text, format, err);
    core_free(data);
    return status;
}

size_t IDETextFile::unmappable(CoreStr text, CoreTextEncoding encoding)
{
    CoreTextFormat format = { encoding, false, CORE_EOL_LF, false };
    CoreStrBuf     out;
    size_t         missing = 0;

    if (encoding == CORE_TEXT_UTF8) {
        return 0;
    }
    core_strbuf_init(&out);
    core_text_encode(text, &format, &out, &missing);
    core_strbuf_fini(&out);
    return missing;
}

CoreStatus IDETextFile::write(const char *path, CoreStr text, const CoreTextFormat &format,
                              CoreError *err)
{
    CoreStrBuf out;
    CoreStatus status;

    core_strbuf_init(&out);
    core_text_encode(text, &format, &out, NULL);
    status = plat_file_write_atomic(path, out.data ? out.data : "", out.len, err);
    core_strbuf_fini(&out);
    return status;
}
