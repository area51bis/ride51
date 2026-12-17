#include "ide/build/IDEBuild.h"


#include "core/alloc.h"
#include "core/path.h"
#include "core/textcodec.h"
#include "plat/fs.h"
#include "plat/time.h"

#include <string.h>

static const char RECORD_FILE[] = "build-state.json";

/* How a step ended (IDEBuild::_previous). */
enum { STEP_UP_TO_DATE, STEP_RAN, STEP_FAILED };

IDEBuildListener::~IDEBuildListener() {}

IDEBuild::IDEBuild(AppLoop *loop, const IDETools &tools)
    : _tools(tools), _run(loop), _listener(NULL), _state(IDE_BUILD_IDLE), _step(0),
      _errorsBefore(0), _errorsAtStart(0), _warningsAtStart(0), _failed(false),
      _planned(false), _built(0), _upToDate(0), _lines(0), _startNs(0), _durationNs(0)
{
    core_strbuf_init(&_partial);
}

IDEBuild::~IDEBuild()
{
    core_strbuf_fini(&_partial);
}

/* "1 error", "2 warnings". */
static void appendCount(CoreStrBuf *out, int n, const char *what)
{
    core_strbuf_append_fmt(out, "%d %s%s", n, what, n == 1 ? "" : "s");
}

/* The command line as a user would type it. */
static void appendCommandLine(CoreStrBuf *out, const UIStringList &arguments)
{
    int i;
    for (i = 0; i < arguments.count(); i++) {
        const char *a = arguments.at(i).cStr();
        bool        quote = a[0] == '\0' || strchr(a, ' ') != NULL;
        core_strbuf_append_cstr(out, i > 0 ? (quote ? " \"" : " ") : (quote ? "\"" : ""));
        core_strbuf_append_cstr(out, a);
        core_strbuf_append_cstr(out, quote ? "\"" : "");
    }
}

/* The directory of `path` made, with its parents. */
static bool makeParent(const char *path, CoreError *err)
{
    CoreStr    parent = core_path_parent(core_str_from_cstr(path));
    UIString   dir(parent.ptr, parent.len);
    return dir.empty() || plat_dir_create_all(dir.cStr(), err) == CORE_STATUS_OK;
}

/* `text` into the file `path` unless it has it already; false (with why) if it cannot. */
static bool writeChanged(const char *path, const char *text, CoreError *err)
{
    char  *had = NULL;
    size_t size = 0, n = strlen(text);
    bool   same = plat_file_read_all(path, &had, &size, NULL) == CORE_STATUS_OK && size == n &&
                memcmp(had, text, n) == 0;
    core_free(had);
    return same || (makeParent(path, err) &&
                    plat_file_write_atomic(path, text, n, err) == CORE_STATUS_OK);
}

bool IDEBuild::start(const IDEBuildRequest &request, IDEBuildListener *listener, bool after)
{
    CoreStrBuf line;
    UIString   recordFile;
    int        i;

    if (running()) {
        return false;
    }
    _listener = listener;
    _state = IDE_BUILD_RUNNING;
    if (!after) {
        _lines = 0;
        _parser.clear();
    }
    _errorsAtStart = _parser.errorCount();
    _warningsAtStart = _parser.warningCount();
    _step = 0;
    _failed = false;
    _failure.set("");
    _planned = false;
    _built = 0;
    _upToDate = 0;
    _written.clear();
    _previous = STEP_UP_TO_DATE;
    _startNs = plat_time_ns();
    _durationNs = 0;
    _source = request.main;   /* the plan's PROGRAM step says which, below */
    _dist = request.dist;
    _copyFrom.assign(request.copyFrom);
    _copyTo.assign(request.copyTo);
    core_strbuf_clear(&_partial);

    core_strbuf_init(&line);
    _program.set("");
    if (!_plan.make(request, _tools)) {
        const IDEToolchain *toolchain = _plan.toolchain();
        core_strbuf_append_fmt(&line, "Building %s%s%s", request.label.cStr(),
                               toolchain ? " with " : "", toolchain ? toolchain->name : "");
        tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
        for (i = 1; i < _plan.problems().count(); i++) {
            tell(_plan.problems().at(i).cStr(), IDE_SEVERITY_ERROR);
        }
        core_strbuf_fini(&line);
        end(IDE_BUILD_FAILED, _plan.problems().at(0).cStr());
        return true;
    }
    for (i = 0; i < _plan.count(); i++) {
        if (_plan.at(i).step->kind == IDE_STEP_PROGRAM) {
            _source = _plan.at(i).source;
        }
    }
    distProgram(_dist, _plan.program(), &_program);
    core_strbuf_append_fmt(&line, "Building %s with %s", request.label.cStr(),
                           _plan.toolchain()->name);
    tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
    core_strbuf_fini(&line);
    tellTools();
    if (!request.module.empty()) {   /* Z51's resources (D-143) */
        UIString  file;
        CoreError err;
        request.modulePath(&file);
        core_error_clear(&err);
        if (!writeChanged(file.cStr(), request.module.cStr(), &err)) {
            end(IDE_BUILD_FAILED, err.message);
            return true;
        }
    }
    /* where included files are: the settings' include directories, the request's */
    _includeDirs.clear();
    {
        UIStringList dirs;
        UIString     path;
        request.config.list("build.includeDirs", &dirs);
        for (i = 0; i < dirs.count(); i++) {
            CoreStrBuf full;
            core_strbuf_init(&full);
            if (!core_path_is_absolute(core_str_from_cstr(dirs.at(i).cStr()))) {
                core_strbuf_append_cstr(&full, request.dir.cStr());
            }
            core_path_append(&full, core_str_from_cstr(dirs.at(i).cStr()));
            core_path_normalize(&full);
            _includeDirs.add(core_strbuf_cstr(&full));
            core_strbuf_fini(&full);
        }
        for (i = 0; i < request.includes.count(); i++) {
            _includeDirs.add(request.includes.at(i).cStr());
        }
    }
    {
        CoreStrBuf file;
        core_strbuf_init(&file);
        core_strbuf_append_cstr(&file, request.objects.cStr());
        core_path_append(&file, CORE_STR_LIT(RECORD_FILE));
        _record.load(core_strbuf_cstr(&file));
        core_strbuf_fini(&file);
    }
    _planned = true;
    next();
    return true;
}

/* Where each tool of the plan was found, once. */
void IDEBuild::tellTools()
{
    UIStringList told;
    CoreStrBuf   line;
    int          i;

    core_strbuf_init(&line);
    for (i = 0; i < _plan.count(); i++) {
        const IDEPlannedStep &s = _plan.at(i);
        if (told.find(s.tool->id) >= 0) {
            continue;
        }
        told.add(s.tool->id);
        core_strbuf_clear(&line);
        core_strbuf_append_fmt(&line, "%s: %s (%s)", s.tool->name, s.location.root.cStr(),
                               IDETools::sourceName(s.location.source));
        tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
    }
    core_strbuf_fini(&line);
}

/* The command a step's output is recorded with: its arguments, and its list's lines. */
static void commandOf(const IDEPlannedStep &s, UIStringList *out)
{
    out->assign(s.arguments);
    for (int i = 0; i < s.listLines.count(); i++) {
        out->add(s.listLines.at(i).cStr());
    }
}

/* Runs the next step that is not up to date, or ends. */
void IDEBuild::next()
{
    UIString     why;
    UIStringList command;
    for (; _step < _plan.count(); _step++) {
        const IDEPlannedStep &s = _plan.at(_step);
        bool goesOn = s.step->kind == IDE_STEP_THEN;
        if (s.step->kind == IDE_STEP_LINK && _failed) {
            break;   /* no link of what did not compile */
        }
        if (goesOn && _previous == STEP_FAILED) {
            continue;   /* nothing to go on with */
        }
        commandOf(s, &command);
        if (_record.upToDate(s.output.cStr(), command, _written)) {
            _upToDate += goesOn ? 0 : 1;
            _previous = STEP_UP_TO_DATE;
            continue;
        }
        if (runStep(s)) {
            return;
        }
        _failed = true;
        _previous = STEP_FAILED;
    }
    if (_failed) {
        end(IDE_BUILD_FAILED, _parser.errorCount() == _errorsAtStart && !_failure.empty()
                                  ? _failure.cStr()
                                  : NULL);
    } else if (!made(&why) || !convert(&why) || !copyToDist(&why)) {
        end(IDE_BUILD_FAILED, why.cStr());
    } else {
        end(IDE_BUILD_SUCCEEDED, NULL);
    }
}

/* Starts `s`: false (told why) if it cannot. */
bool IDEBuild::runStep(const IDEPlannedStep &s)
{
    CoreStrBuf line;
    CoreError  err;
    CoreStr    what = core_path_filename(core_str_from_cstr(
        (s.step->kind == IDE_STEP_LINK   ? s.output
         : s.step->kind == IDE_STEP_THEN ? s.inputs.at(0)
                                         : s.source).cStr()));

    core_error_clear(&err);
    _record.forget(s.output.cStr());
    core_strbuf_init(&line);
    core_strbuf_append_fmt(&line, "%s %.*s", s.step->verb, (int)what.len, what.ptr);
    tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
    core_strbuf_clear(&line);
    core_strbuf_append_cstr(&line, "> ");
    appendCommandLine(&line, s.arguments);
    tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
    core_strbuf_fini(&line);
    if (!makeParent(s.output.cStr(), &err) ||
        (!s.depfile.empty() && !makeParent(s.depfile.cStr(), &err)) ||
        (!s.list.empty() && !writeList(s, &err)) ||
        !_parser.setFormat(s.step->tool, s.workingDir.cStr(), &err)) {
        tell(err.message, IDE_SEVERITY_ERROR);
        if (_failure.empty()) {
            _failure.set(err.message);
        }
        return false;
    }
    _errorsBefore = _parser.errorCount();
    _run.start(s.arguments, s.environment, s.workingDir.cStr(), this);
    return true;
}

/* Writes the file of `s`'s inputs (IDEPlannedStep::list), a line each. */
bool IDEBuild::writeList(const IDEPlannedStep &s, CoreError *err)
{
    CoreStrBuf text;
    bool       ok;
    core_strbuf_init(&text);
    for (int i = 0; i < s.listLines.count(); i++) {
        core_strbuf_append_fmt(&text, "%s\n", s.listLines.at(i).cStr());
    }
    ok = makeParent(s.list.cStr(), err) &&
         plat_file_write_atomic(s.list.cStr(), text.data, text.len, err) == CORE_STATUS_OK;
    core_strbuf_fini(&text);
    return ok;
}

/* Records what made `s`'s output: its command and the files it read. */
void IDEBuild::stepDone(const IDEPlannedStep &s)
{
    UIStringList inputs, command, dirs;
    inputs.assign(s.inputs);
    switch (s.step->dependencies) {
    case IDE_DEPENDENCIES_MAKE:
        IDEBuildRecord::readMakeDependencies(s.depfile.cStr(), s.workingDir.cStr(), &inputs);
        break;
    case IDE_DEPENDENCIES_SCAN:
        if (s.tool != NULL && s.tool->includes != NULL) {   /* what it read first */
            dirs.assign(_includeDirs);
            dirs.add(s.workingDir.cStr());   /* a name the tool opens from where it runs */
            IDEBuildRecord::scanIncludes(*s.tool->includes, s.inputs.at(0).cStr(), dirs,
                                         &inputs);
        }
        break;
    case IDE_DEPENDENCIES_NONE:
        break;
    }
    commandOf(s, &command);
    _record.record(s.output.cStr(), command, inputs);
    _built += s.step->kind == IDE_STEP_THEN ? 0 : 1;
    _written.add(s.output.cStr());
    _previous = STEP_RAN;
}

void IDEBuild::cancel()
{
    _run.cancel();
}

/* A line of the build's own. */
void IDEBuild::tell(const char *text, IDESeverity severity)
{
    _listener->buildLine(*this, _lines++, core_str_from_cstr(text), severity, -1);
}

/* A complete line of the tool's output (without its break). */
void IDEBuild::toolLine(const char *data, size_t length)
{
    CoreStrBuf     decoded;
    CoreTextFormat format;
    CoreStr        text = core_str_make(data, length);
    IDESeverity    severity;
    int            diagnostic;

    core_strbuf_init(&decoded);
    if (length > 0 && data[length - 1] == '\r') {
        text.len--;
    }
    if (!core_utf8_validate(text.ptr, text.len, NULL)) {
        core_text_decode(text.ptr, text.len, CORE_TEXT_CP437, &decoded, &format, NULL);
        text = core_strbuf_view(&decoded);
    }
    severity = _parser.parseLine(text, _lines, &diagnostic);
    _listener->buildLine(*this, _lines++, text, severity, diagnostic);
    core_strbuf_fini(&decoded);
}

void IDEBuild::processOutput(IDEProcessRun &run, const char *data, size_t length)
{
    size_t i = 0;
    CORE_UNUSED(run);
    while (i < length) {
        const char *nl = (const char *)memchr(data + i, '\n', length - i);
        size_t      n = nl ? (size_t)(nl - (data + i)) : length - i;
        if (!nl) {
            core_strbuf_append(&_partial, data + i, n);
            break;
        }
        if (_partial.len > 0) {
            core_strbuf_append(&_partial, data + i, n);
            toolLine(_partial.data, _partial.len);
            core_strbuf_clear(&_partial);
        } else {
            toolLine(data + i, n);
        }
        i += n + 1;
    }
}

void IDEBuild::processFinished(IDEProcessRun &run, int exitCode, bool cancelled,
                               const CoreError &error)
{
    const IDEPlannedStep &s = _plan.at(_step);
    CORE_UNUSED(run);
    if (_partial.len > 0) {
        toolLine(_partial.data, _partial.len);
        core_strbuf_clear(&_partial);
    }
    if (cancelled) {
        end(IDE_BUILD_CANCELLED, NULL);
        return;
    }
    if (error.code != CORE_STATUS_OK) {
        tell(error.message, IDE_SEVERITY_ERROR);
        if (_failure.empty()) {
            _failure.set(error.message);
        }
        _failed = true;
        _previous = STEP_FAILED;
    } else if (exitCode != 0 || _parser.errorCount() > _errorsBefore) {
        if (_parser.errorCount() == _errorsBefore && _failure.empty()) {
            CoreStrBuf why;
            core_strbuf_init(&why);
            core_strbuf_append_fmt(&why, "%s exited with code %d", s.arguments.at(0).cStr(),
                                   exitCode);
            _failure.set(core_strbuf_cstr(&why));
            core_strbuf_fini(&why);
        }
        _failed = true;
        _previous = STEP_FAILED;
    } else {
        stepDone(s);
    }
    _step++;
    next();
}

/* Whether the program is there after every step succeeded. */
bool IDEBuild::made(UIString *why) const
{
    PlatFileInfo info;
    CoreStrBuf   text;
    if (plat_file_info(output().cStr(), &info, NULL) == CORE_STATUS_OK && !info.is_dir) {
        return true;
    }
    core_strbuf_init(&text);
    core_strbuf_append_fmt(&text, "%s was not made", output().cStr());
    why->set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    return false;
}

/* The program made of the toolchain's (the plan's conversion), when it is not already
 * made of this one: it has its time, and this build did not write the toolchain's. */
bool IDEBuild::convert(UIString *why)
{
    const IDEProgramConversion *c = _plan.conversion();
    const char *from = output().cStr(), *to = _plan.program().cStr();
    PlatFileInfo built, made;
    CoreError    err;
    char        *data = NULL;
    uint8_t     *out = NULL;
    size_t       size = 0, outSize = 0;
    bool         ok;
    if (c == NULL) {
        return true;
    }
    core_error_clear(&err);
    if (plat_file_info(from, &built, &err) == CORE_STATUS_OK && _written.find(from) < 0 &&
        plat_file_info(to, &made, NULL) == CORE_STATUS_OK && made.mtime_ns == built.mtime_ns) {
        return true;
    }
    {
        CoreStr    name = core_path_filename(core_str_from_cstr(to));
        CoreStrBuf line;
        core_strbuf_init(&line);
        core_strbuf_append_fmt(&line, "%s %.*s", c->verb, (int)name.len, name.ptr);
        tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
        core_strbuf_fini(&line);
    }
    ok = plat_file_read_all(from, &data, &size, &err) == CORE_STATUS_OK;
    if (ok) {
        CoreStr    file = core_path_filename(core_str_from_cstr(to));
        CoreStrBuf name;
        IDEConversionInput in;
        core_strbuf_init(&name);
        core_strbuf_append_str(&name, file);
        if (core_path_extension(file).len > 0) {     /* the stem: without ".dsk" */
            core_strbuf_truncate(&name, file.len - core_path_extension(file).len - 1u);
        }
        in.data = (const uint8_t *)data;
        in.size = size;
        in.name = core_strbuf_cstr(&name);
        in.address = _plan.conversionAddress();
        ok = c->convert(in, &out, &outSize, &err) == CORE_STATUS_OK;
        core_strbuf_fini(&name);
    }
    ok = ok &&
         plat_file_write_atomic(to, out, outSize, &err) == CORE_STATUS_OK &&
         plat_file_set_mtime(to, built.mtime_ns, &err) == CORE_STATUS_OK;
    core_free(data);
    core_free(out);
    if (!ok) {
        why->set(err.message);
    } else {
        _built++;
        _written.add(to);
    }
    return ok;
}

/* ---- dist ------------------------------------------------------------------------- */

void IDEBuild::distProgram(const UIString &dist, const UIString &program, UIString *out)
{
    CoreStrBuf copy;
    if (dist.empty()) {
        *out = program;
        return;
    }
    core_strbuf_init(&copy);
    core_strbuf_append_cstr(&copy, dist.cStr());
    core_path_append(&copy, core_path_filename(core_str_from_cstr(program.cStr())));
    out->set(core_strbuf_cstr(&copy));
    core_strbuf_fini(&copy);
}

/* Copies `from` to `to` unless `to` is already its copy (same size and time) and `from`
 * is not of `written` (made by this build: a file system's time may count whole seconds);
 * counts it in `*copied`. */
static bool copyFile(const char *from, const char *to, const UIStringList &written,
                     int *copied, CoreError *err)
{
    PlatFileInfo src, dst;
    char        *data = NULL;
    size_t       size = 0;
    bool         ok;

    if (plat_file_info(from, &src, err) != CORE_STATUS_OK) {
        return false;
    }
    if (written.find(from) < 0 && plat_file_info(to, &dst, NULL) == CORE_STATUS_OK &&
        dst.size == src.size && dst.mtime_ns == src.mtime_ns) {
        return true;
    }
    ok = makeParent(to, err) && plat_file_read_all(from, &data, &size, err) == CORE_STATUS_OK &&
         plat_file_write_atomic(to, data, size, err) == CORE_STATUS_OK &&
         plat_file_set_mtime(to, src.mtime_ns, err) == CORE_STATUS_OK;
    core_free(data);
    *copied += ok ? 1 : 0;
    return ok;
}

/* The copy into dist. */
struct DistCopy {
    CoreStrBuf from, to;
    int        copied;
    CoreError *err;
    bool       ok;
};

/* Copies each of `files` into the directory `dir` (copyFile). */
static bool copyInto(const UIStringList &files, CoreStr dir, const UIStringList &written,
                     int *copied, CoreError *err)
{
    CoreStrBuf to;
    bool       ok = true;
    int        i;
    core_strbuf_init(&to);
    for (i = 0; i < files.count() && ok; i++) {
        core_strbuf_clear(&to);
        core_strbuf_append_str(&to, dir);
        core_path_append(&to, core_path_filename(core_str_from_cstr(files.at(i).cStr())));
        ok = copyFile(files.at(i).cStr(), core_strbuf_cstr(&to), written, copied, err);
    }
    core_strbuf_fini(&to);
    return ok;
}

bool IDEBuild::copyToDist(UIString *why)
{
    DistCopy   d;
    CoreError  err;
    CoreStrBuf line;
    CoreStr    program = core_path_filename(core_str_from_cstr(_plan.program().cStr()));
    int        i, beside = 0;

    core_error_clear(&err);
    /* the toolchain's runtime goes beside the program, to run it there */
    if (!copyInto(_plan.runtime(), core_path_parent(core_str_from_cstr(output().cStr())),
                  _written, &beside, &err)) {
        why->set(err.message);
        return false;
    }
    if (_dist.empty()) {
        return true;
    }
    core_strbuf_init(&d.from);
    core_strbuf_init(&d.to);
    d.copied = 0;
    d.err = &err;
    core_strbuf_append_cstr(&d.to, _dist.cStr());
    core_path_append(&d.to, program);
    d.ok = copyFile(_plan.program().cStr(), core_strbuf_cstr(&d.to), _written, &d.copied,
                    &err) &&
           copyInto(_plan.runtime(), core_str_from_cstr(_dist.cStr()), _written, &d.copied,
                    &err);
    for (i = 0; d.ok && i < _copyFrom.count(); i++) {   /* the resources (D-143) */
        core_strbuf_clear(&d.to);
        core_strbuf_append_cstr(&d.to, _dist.cStr());
        core_path_append(&d.to, core_str_from_cstr(_copyTo.at(i).cStr()));
        d.ok = copyFile(_copyFrom.at(i).cStr(), core_strbuf_cstr(&d.to), _written, &d.copied,
                        &err);
    }
    core_strbuf_fini(&d.from);
    core_strbuf_fini(&d.to);
    if (!d.ok) {
        why->set(err.message);
        return false;
    }
    if (d.copied > 0) {
        core_strbuf_init(&line);
        core_strbuf_append_fmt(&line, "Copied to %s: ", _dist.cStr());
        appendCount(&line, d.copied, "file");
        tell(core_strbuf_cstr(&line), IDE_SEVERITY_NONE);
        core_strbuf_fini(&line);
    }
    return true;
}

/* ---- the end ---------------------------------------------------------------------- */

/* Tells the result (`why` a build that failed without diagnostics),
 * keeps what was built and finishes. */
void IDEBuild::end(IDEBuildState state, const char *why)
{
    CoreStrBuf line;
    CoreError  err;
    int        errors = _parser.errorCount() - _errorsAtStart;
    int        warnings = _parser.warningCount() - _warningsAtStart;
    CoreStr    output = core_path_filename(core_str_from_cstr(_plan.program().cStr()));

    _state = state;
    _durationNs = plat_time_ns() - _startNs;
    if (_planned && !_record.save(&err)) {
        tell(err.message, IDE_SEVERITY_WARNING);
    }
    core_strbuf_init(&line);
    switch (state) {
    case IDE_BUILD_SUCCEEDED:
        if (_built == 0) {
            core_strbuf_append_fmt(&line, "Up to date: %.*s", (int)output.len, output.ptr);
            break;
        }
        core_strbuf_append_cstr(&line, "Build succeeded");
        if (warnings > 0) {
            core_strbuf_append_cstr(&line, " with ");
            appendCount(&line, warnings, "warning");
        }
        core_strbuf_append_fmt(&line, ": %.*s", (int)output.len, output.ptr);
        if (_upToDate > 0) {
            core_strbuf_append_fmt(&line, " (%d built, %d up to date)", _built, _upToDate);
        }
        break;
    case IDE_BUILD_CANCELLED:
        core_strbuf_append_cstr(&line, "Build cancelled");
        break;
    default:
        core_strbuf_append_cstr(&line, "Build failed: ");
        if (why) {
            core_strbuf_append_cstr(&line, why);
        } else {
            appendCount(&line, errors, "error");
            core_strbuf_append_cstr(&line, ", ");
            appendCount(&line, warnings, "warning");
        }
        break;
    }
    core_strbuf_append_fmt(&line, " (%.1f s)", (double)_durationNs / 1e9);
    tell(core_strbuf_cstr(&line),
         state == IDE_BUILD_FAILED ? IDE_SEVERITY_ERROR : IDE_SEVERITY_NONE);
    core_strbuf_fini(&line);
    _listener->buildFinished(*this);
}
