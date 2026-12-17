#include "ide/debug/IDEDebugSession.h"

#include "ide/debug/IDEEmulators.h"

#include "core/path.h"
#include "core/template.h"
#include "plat/fs.h"
#include "plat/time.h"
#include "rdp/rdp_wire.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

IDEDebugListener::~IDEDebugListener() {}

void IDEDebugListener::debugScreen(IDEDebugSession &session)
{
    CORE_UNUSED(session);
}

void IDEDebugListener::debugTrace(IDEDebugSession &session, const uint8_t *records, size_t size)
{
    CORE_UNUSED(session);
    CORE_UNUSED(records);
    CORE_UNUSED(size);
}

/* ---- Running -------------------------------------------------------------------- */

struct Variables {
    CoreStr dir, file, token;
};

static bool lookup(CoreStr name, CoreStrBuf *out, void *user)
{
    const Variables *v = (const Variables *)user;
    const struct {
        const char *name;
        CoreStr     value;
    } VALUES[] = { { "dir", v->dir }, { "file", v->file }, { "token", v->token } };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(VALUES); i++) {
        if (core_str_eq_cstr(name, VALUES[i].name)) {
            core_strbuf_append_str(out, VALUES[i].value);
            return true;
        }
    }
    return false;
}

/* ---- Session -------------------------------------------------------------------- */

IDEDebugSession::IDEDebugSession(AppLoop *loop)
    : _loop(loop), _run(loop), _listener(NULL), _client(NULL), _description(NULL),
      _state(IDE_DEBUG_IDLE), _stop(RDP_STOP_NONE), _breakpoint(0), _stopHits(0),
      _conditionError(false), _cpu(0), _exitCode(0), _stops(0), _timer(0),
      _headless(false), _relocating(true), _integrated(true), _muted(false), _debug(false),
      _screen(NULL), _screenShown(false)
{
    memset(&_position, 0, sizeof(_position));
    memset(&_reader, 0, sizeof(_reader));
    core_strbuf_init(&_line);
}

IDEDebugSession::~IDEDebugSession()
{
    _listener = NULL;
    stop();
    core_strbuf_fini(&_line);
    plat_shared_destroy(_screen);
}

void IDEDebugSession::setProgramArguments(const char *text)
{
    IDEProcessRun::splitArguments(text, &_programArguments);
}

void IDEDebugSession::setSettings(const IDEResolvedConfig &config)
{
    _settingArguments.clear();
    _integrated = strcmp(config.string("run.screen"), "window") != 0;
    IDEEmulators::instance().arguments(config, &_settingArguments);
}

void IDEDebugSession::setState(IDEDebugState state)
{
    _state = state;
    if (_listener != NULL) {
        _listener->debugStateChanged(*this);
    }
}

bool IDEDebugSession::start(const char *platform, const char *program, bool debug,
                            const IDESymbolSource *sources, unsigned count,
                            IDEDebugListener *listener, UIString *why)
{
    const IDEEmulator *emulator = IDEEmulators::of(platform);
    UIStringList arguments, environment;
    CoreStrBuf exe, buf, token;
    Variables v;
    const char *const *a;
    bool ok = true;
    if (active()) {
        why->set("a program is running");
        return false;
    }
    if (emulator == NULL) {
        why->set("no emulator for this platform yet");
        return false;
    }
    core_strbuf_init(&exe);
    core_strbuf_init(&buf);
    core_strbuf_init(&token);
    plat_program_path(&exe, NULL);
    core_strbuf_truncate(&exe, core_path_parent(core_strbuf_view(&exe)).len);
    core_path_append(&exe, core_str_from_cstr(emulator->program));
    core_strbuf_append_cstr(&exe, CORE_HOST_EXE_SUFFIX);
    arguments.add(exe.data);
    _screenShown = _integrated && !_headless && openScreen();
    _debug = debug;
    if (_headless) {
        arguments.add("--headless");   /* every emulator's (emu_front.h) */
    }
    if (_muted) {
        arguments.add("--mute");   /* every emulator's (emu_front.h) */
    }
    if (_screenShown) {
        char handle[32];
        plat_shared_handle(_screen, handle);
        arguments.add("--screen");
        arguments.add(handle);
    }
    for (int i = 0; i < _settingArguments.count(); i++) {
        arguments.add(_settingArguments.at(i).cStr());
    }
    for (a = IDEEmulators::loads(*emulator, program) ? emulator->load : NULL;
         a != NULL && *a != NULL; a++) {
        arguments.add(*a);
    }
    /* a token nobody else knows: what the connection must say */
    {
        uint64_t seed = plat_time_ns() * 2654435761u;
        core_strbuf_append_fmt(&token, "%08lx%08lx", (unsigned long)(seed >> 32),
                               (unsigned long)(seed & 0xFFFFFFFFu));
    }
    v.dir = core_path_parent(core_str_from_cstr(program));
    v.file = core_path_filename(core_str_from_cstr(program));
    v.token = core_strbuf_view(&token);
    /* in the IDE's screen the emulator is connected to also when it only runs (its keys) */
    for (a = debug || _screenShown ? emulator->debug : emulator->run; *a != NULL && ok; a++) {
        core_strbuf_clear(&buf);
        ok = core_template_expand(core_str_from_cstr(*a), lookup, &v, &buf, NULL) ==
             CORE_STATUS_OK;
        arguments.add(buf.data != NULL ? buf.data : "");
    }
    for (int i = 0; i < _programArguments.count(); i++) {   /* after the program */
        arguments.add(_programArguments.at(i).cStr());
    }
    _token.set(token.data);
    _symbolPaths.clear();
    _symbolFormats.clear();
    _symbolDirs.clear();
    _symbolSources.clear();
    for (unsigned i = 0; i < count; i++) {
        if (sources[i].path != NULL && sources[i].path[0] != '\0' && sources[i].format != NULL) {
            _symbolPaths.add(sources[i].path);
            _symbolFormats.add(sources[i].format);
            _symbolDirs.add(sources[i].dir != NULL ? sources[i].dir : "");
            _symbolSources.add(sources[i].source != NULL ? sources[i].source : "");
        }
    }
    _symbols.clear();
    core_strbuf_clear(&_line);
    _listener = listener;
    _stop = RDP_STOP_NONE;
    _exitCode = 0;
    {
        UIString dir(v.dir.ptr, v.dir.len);
        ok = ok && _run.start(arguments, environment, dir.cStr(), this,
                              _screenShown ? _screen : NULL);
    }
    core_strbuf_fini(&exe);
    core_strbuf_fini(&buf);
    core_strbuf_fini(&token);
    if (!ok) {
        why->set("the emulator could not start");
        return false;
    }
    setState(debug ? IDE_DEBUG_STARTING : IDE_DEBUG_RUNNING);
    return true;
}

void IDEDebugSession::disconnect()
{
    if (_timer != 0) {
        app_loop_cancel_timer(_loop, _timer);
        _timer = 0;
    }
    rdp_client_destroy(_client);
    _client = NULL;
    _description = NULL;
    _symbols.setTarget(NULL, NULL);
}

void IDEDebugSession::stop()
{
    if (_client != NULL) {
        rdp_client_quit(_client, NULL);
    }
    disconnect();
    if (_run.running()) {
        _run.cancel();
    }
}

/* ---- The emulator's output ------------------------------------------------------- */

void IDEDebugSession::processOutput(IDEProcessRun &run, const char *data, size_t length)
{
    size_t i;
    CORE_UNUSED(run);
    for (i = 0; i < length; i++) {
        if (data[i] == '\n') {
            emulatorLine(core_strbuf_cstr(&_line));
            core_strbuf_clear(&_line);
        } else if (data[i] != '\r') {
            core_strbuf_append_char(&_line, data[i]);
        }
    }
}

void IDEDebugSession::emulatorLine(const char *line)
{
    const char *port = strstr(line, ": debug port ");
    if (port != NULL && _client == NULL &&
        (_state == IDE_DEBUG_STARTING || (_state == IDE_DEBUG_RUNNING && !_debug))) {
        connect((uint16_t)atoi(port + strlen(": debug port ")));
        return;
    }
    if (strncmp(line, "[I] ", 4) != 0 && _listener != NULL) {   /* not plat's notes */
        _listener->debugMessage(*this, line);
    }
}

void IDEDebugSession::connect(uint16_t port)
{
    CoreError err;
    if (rdp_client_connect(port, _token.cStr(), &_client, &err) != CORE_STATUS_OK ||
        rdp_client_describe(_client, &_description, &err) != CORE_STATUS_OK) {
        if (_listener != NULL) {
            _listener->debugMessage(*this, err.message);
        }
        disconnect();
        stop();
        return;
    }
    /* The loop's thread alone uses the connection: on Windows another thread waiting on the
     * socket holds up this one's requests (seconds each, the connection lost). */
    _timer = app_loop_add_timer(_loop, (uint64_t)POLL_MS * 1000000u, true, poll, this);
    poll(this);   /* MODULE and STOPPED (attached), sent after the hello */
}

void IDEDebugSession::processFinished(IDEProcessRun &run, int exitCode, bool cancelled,
                                      const CoreError &error)
{
    CORE_UNUSED(run);
    CORE_UNUSED(cancelled);
    if (core_strbuf_view(&_line).len > 0) {
        emulatorLine(core_strbuf_cstr(&_line));
        core_strbuf_clear(&_line);
    }
    if (error.code != CORE_STATUS_OK && _listener != NULL) {
        _listener->debugMessage(*this, error.message);
    }
    disconnect();
    if (_state != IDE_DEBUG_ENDED) {
        _exitCode = exitCode;
        _stop = RDP_STOP_ENDED;
        setState(IDE_DEBUG_ENDED);
    }
}

/* ---- Events ----------------------------------------------------------------------- */

void IDEDebugSession::event(const RdpEvent &e)
{
    switch (e.type) {
    case RDP_MODULE: {
        int i;
        _symbols.clear();
        _symbols.setTarget(_description, this);
        for (i = 0; i < _symbolPaths.count() && _debug; i++) {   /* running: none needed */
            UIString why;
            _symbols.setRelativeTo(_symbolDirs.at(i).cStr());
            if (!_symbolSources.at(i).empty()) {
                _symbols.setMainSource(_symbolSources.at(i).cStr());
            }
            if (!_symbols.load(_symbolPaths.at(i).cStr(), _symbolFormats.at(i).cStr(), &why) &&
                _listener != NULL) {
                _listener->debugMessage(*this, why.cStr());
            }
        }
        _symbols.setRelativeTo(NULL);
        _symbols.nameSources(_objects, _sources);
        _symbols.mapSources(_sourcePrefixes, _sourceRoots);
        if (_relocating) {
            _symbols.relocate(e.at);
        }
        _position.space = e.at.space;
        _cpu = 0;
        break;
    }
    case RDP_STOPPED:
        if (!_debug) {   /* only running: on from its first instruction */
            RdpGoal goal;
            goal.kind = RDP_GO_RUN;
            goal.ranges = NULL;
            goal.range_count = 0;
            goal.cpu = 0;
            rdp_client_go(_client, &goal, NULL);
            break;
        }
        _stop = e.why;
        _breakpoint = e.breakpoint;
        _stopHits = e.hits;
        _conditionError = e.condition_error;
        _position = e.at;
        _cpu = _description != NULL ? rdp_cpu_of_space(_description, e.at.space) : 0;
        _stops++;
        setState(IDE_DEBUG_STOPPED);
        break;
    case RDP_ENDED:
        _stop = RDP_STOP_ENDED;
        _exitCode = e.exit_code;
        rdp_client_quit(_client, NULL);   /* the emulator ends too */
        disconnect();
        setState(IDE_DEBUG_ENDED);
        break;
    case RDP_TRACE:
        if (_listener != NULL && _debug) {
            _listener->debugTrace(*this, e.bytes, e.size);
        }
        break;
    default:
        break;   /* OUTPUT: the program's screen shows it */
    }
}

bool IDEDebugSession::setRegister(unsigned index, const RdpValue &value, UIString *why)
{
    CoreError err;
    core_error_clear(&err);
    if (_state != IDE_DEBUG_STOPPED || _client == NULL ||
        rdp_client_set_register(_client, index, &value, &_position, &err) != CORE_STATUS_OK) {
        why->set(_client == NULL || _state != IDE_DEBUG_STOPPED ? "the program is not stopped"
                                                                : err.message);
        return false;
    }
    return true;
}

/* The bank the target shows at `cpu` (asked each time: the program pages banks in and out,
 * and so may the user, writing a port). */
bool IDEDebugSession::bankOf(const RdpAddress &cpu, unsigned space, RdpAddress *out) const
{
    bool ok = false;
    return _client != NULL && _state == IDE_DEBUG_STOPPED &&
           rdp_client_translate(_client, &cpu, space, out, &ok, NULL) == CORE_STATUS_OK && ok;
}

/* The screen's memory (made once, formatted for each session): false if there is none. */
bool IDEDebugSession::openScreen()
{
    if (_screen == NULL &&
        plat_shared_create(rdp_screen_bytes(RDP_SCREEN_MAX_WIDTH, RDP_SCREEN_MAX_HEIGHT),
                           &_screen, NULL) != CORE_STATUS_OK) {
        return false;
    }
    rdp_screen_format(plat_shared_data(_screen), RDP_SCREEN_MAX_WIDTH, RDP_SCREEN_MAX_HEIGHT);
    rdp_screen_reader_init(&_reader, plat_shared_data(_screen));
    return true;
}

const uint32_t *IDEDebugSession::currentFrame(RdpScreenFrame *frame) const
{
    return _screenShown ? rdp_screen_current(&_reader, frame) : NULL;
}

bool IDEDebugSession::input(const RdpInput *list, unsigned count)
{
    return _client != NULL && rdp_client_input(_client, list, count, NULL) == CORE_STATUS_OK;
}

void IDEDebugSession::poll(void *user)
{
    IDEDebugSession *s = (IDEDebugSession *)user;
    RdpEvent e;
    CoreStatus status;
    status = CORE_STATUS_TIMEOUT;
    while (s->_client != NULL &&
           (status = rdp_client_event(s->_client, 0, &e, NULL)) == CORE_STATUS_OK) {
        s->event(e);
    }
    if (s->_screenShown && s->_listener != NULL) {   /* a picture: a look at a word */
        RdpScreenFrame frame;
        if (rdp_screen_take(&s->_reader, &frame) != NULL) {
            s->_listener->debugScreen(*s);
        }
    }
    if (s->_client != NULL && status != CORE_STATUS_TIMEOUT) {
        s->disconnect();   /* the emulator went away: its process tells the end */
    }
}

/* ---- Control ------------------------------------------------------------------------ */

bool IDEDebugSession::go(RdpGoalKind kind, const RdpRange *ranges, unsigned count)
{
    RdpGoal goal;
    if (_client == NULL || _state != IDE_DEBUG_STOPPED) {
        return false;
    }
    goal.kind = kind;
    goal.ranges = ranges;
    goal.range_count = count;
    goal.cpu = _cpu;
    if (rdp_client_go(_client, &goal, NULL) != CORE_STATUS_OK) {
        return false;
    }
    setState(IDE_DEBUG_RUNNING);
    return true;
}

bool IDEDebugSession::selectCpu(unsigned cpu)
{
    enum { MAX_REGISTERS = 256 };
    RdpValue values[MAX_REGISTERS];
    RdpAddress at;
    unsigned n = 0;
    int code;
    if (_client == NULL || _state != IDE_DEBUG_STOPPED || _description == NULL ||
        cpu >= rdp_cpu_count(_description)) {
        return false;
    }
    if (cpu == _cpu) {
        return true;
    }
    if (rdp_client_registers(_client, values, MAX_REGISTERS, &n, NULL) != CORE_STATUS_OK) {
        return false;
    }
    code = rdp_pointer_of(_description, RDP_POINT_CODE,
                          rdp_default_view(_description, values, n, cpu));
    if (code < 0 || !rdp_pointer_address(_description, (unsigned)code, values, n, &at)) {
        return false;
    }
    _cpu = cpu;
    _position = at;
    setState(IDE_DEBUG_STOPPED);
    return true;
}

bool IDEDebugSession::pause()
{
    return _client != NULL && _state == IDE_DEBUG_RUNNING &&
           rdp_client_pause(_client, NULL) == CORE_STATUS_OK;
}

bool IDEDebugSession::setBreakpoints(const RdpBreakpoint *list, unsigned count)
{
    return _client != NULL &&
           rdp_client_set_breakpoints(_client, list, count, NULL) == CORE_STATUS_OK;
}

bool IDEDebugSession::ownGlobal(const IDEVariable &v) const
{
    if (v.source == NULL || _sources.count() == 0) {
        return true;
    }
    CoreStrBuf path;
    bool       own = false;
    core_strbuf_init(&path);
    for (int i = 0; i < _sources.count() && !own; i++) {
        core_strbuf_clear(&path);
        core_strbuf_append_cstr(&path, _sources.at(i).cStr());
        core_path_normalize(&path);
        own = strcmp(path.data, v.source) == 0;
    }
    core_strbuf_fini(&path);
    return own;
}
