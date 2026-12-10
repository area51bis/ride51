#include "ide/debug/IDEDebugSession.h"

#include "ide/build/IDEToolchains.h"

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

/* ---- The emulators ------------------------------------------------------------- */

/* Variables: ${dir} and ${file} of the program, ${token} of the session. */
static const char *const DOS51_RUN[] = { "--mount", "C=${dir}", "--drive", "C", "${file}", NULL };
static const char *const DOS51_DEBUG[] = { "--mount", "C=${dir}", "--drive", "C",
                                           "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };

/* zx51: a snapshot starts at once (in the model it is of); a tape is in the player and
 * loads as the model's ROM loads one (zx51 --auto-load: LOAD "" on the 48K); a disk is in
 * drive A and boots (--auto-load: TR-DOS starts and runs its "boot", the +3's Loader loads
 * its DISK) */
static const char *const ZX51_RUN[] = { "${file}", NULL };
static const char *const ZX51_DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                          "${file}", NULL };
static const char *const ZX51_LOAD[] = { "--auto-load", NULL };
/* the settings an emulator follows: the model the program is built for */
static const IDEToolchainOption DOS51_SETTINGS[] = {
    /* the program's processor: a 486 DX for a 486's, older ones run on its 386 DX; or the
     * one the run chose */
    { "cpu", "486", "--cpu 486", "dos.cpu=program" },
    { "dos.cpu", "386", "--cpu 386", NULL },    { "dos.cpu", "486", "--cpu 486", NULL },
    { "dos.ram", "1", "--ram 1024", NULL },     { "dos.ram", "2", "--ram 2048", NULL },
    { "dos.ram", "4", "--ram 4096", NULL },     { "dos.ram", "8", "--ram 8192", NULL },
    { "dos.ram", "16", "--ram 16384", NULL },   { "dos.ram", "32", "--ram 32768", NULL },
    { "dos.ram", "64", "--ram 65536", NULL },
    { "dos.mhz", "8", "--mhz 8", NULL },        { "dos.mhz", "12", "--mhz 12", NULL },
    { "dos.mhz", "16", "--mhz 16", NULL },      { "dos.mhz", "25", "--mhz 25", NULL },
    { "dos.mhz", "33", "--mhz 33", NULL },      { "dos.mhz", "40", "--mhz 40", NULL },
    { "dos.mhz", "50", "--mhz 50", NULL },      { "dos.mhz", "66", "--mhz 66", NULL },
    { "dos.mhz", "100", "--mhz 100", NULL },
    { "dos.video", "svga", "--video svga", NULL }, { "dos.video", "vga", "--video vga", NULL },
    { "dos.video", "ega", "--video ega", NULL },   { "dos.video", "cga", "--video cga", NULL },
    { "dos.sound", "sb16", "--sound sb16", NULL },
    { "dos.sound", "sbpro2", "--sound sbpro2", NULL },
    { "dos.sound", "sbpro", "--sound sbpro", NULL },
    { "dos.sound", "sb2", "--sound sb2", NULL },
    { "dos.sound", "adlib", "--sound adlib", NULL },
    { "dos.sound", "none", "--sound none", NULL },
    { NULL, NULL, NULL, NULL },
};
/* cpc51: a tape's or a disk's program starts at once (--auto-load: binary code put in memory
 * as RUN" leaves it, another loaded by RUN"), a snapshot starts at once */
static const char *const CPC51_RUN[] = { "${file}", NULL };
static const char *const CPC51_DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };
static const char *const CPC51_LOAD[] = { "--auto-load", NULL };
static const IDEToolchainOption CPC51_SETTINGS[] = {
    { "run.fastLoad", "true", "--fast-load", NULL }, { "run.fastLoad", "false", "", NULL },
    { "cpc.machine", "464", "--machine 464", NULL },
    { "cpc.machine", "6128", "--machine 6128", NULL },
    { "cpc.crtc", "model", "", NULL },
    { "cpc.crtc", "0", "--crtc 0", NULL },      { "cpc.crtc", "1", "--crtc 1", NULL },
    { "cpc.crtc", "2", "--crtc 2", NULL },      { "cpc.crtc", "3", "--crtc 3", NULL },
    { "cpc.crtc", "4", "--crtc 4", NULL },
    { NULL, NULL, NULL, NULL },
};
/* msx51: a cartridge is in slot 1 as the machine starts, debugged from its INIT (the BIOS
 * started); a tape's binary program starts at once (--auto-load) */
static const char *const MSX51_RUN[] = { "${file}", NULL };
static const char *const MSX51_DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };
static const char *const MSX51_LOAD[] = { "--auto-load", NULL };
static const IDEToolchainOption MSX51_SETTINGS[] = {
    { "run.fastLoad", "true", "--fast-load", NULL }, { "run.fastLoad", "false", "", NULL },
    { "msx.machine", "cbios", "--machine cbios", NULL },
    { "msx.machine", "cbios-eu", "--machine cbios-eu", NULL },
    { "msx.machine", "cbios-br", "--machine cbios-br", NULL },
    { "msx.machine", "cbios-jp", "--machine cbios-jp", NULL },
    { "msx.machine", "cbios-msx2", "--machine cbios-msx2", NULL },
    { "msx.machine", "cbios-msx2-eu", "--machine cbios-msx2-eu", NULL },
    { "msx.machine", "cbios-msx2-br", "--machine cbios-msx2-br", NULL },
    { "msx.machine", "cbios-msx2-jp", "--machine cbios-msx2-jp", NULL },
    { "msx.machine", "vg8020", "--machine vg8020", NULL },
    { "msx.machine", "nms8245", "--machine nms8245", NULL },
    { "msx.machine", "svi728-es", "--machine svi728-es", NULL },
    { "msx.machine", "v20-fr", "--machine v20-fr", NULL },
    { "msx.machine", "cf2700-de", "--machine cf2700-de", NULL },
    { "msx.machine", "cf2700-gb", "--machine cf2700-gb", NULL },
    { NULL, NULL, NULL, NULL },
};
/* sms51: the cartridge in its slot as the machine starts, without a BIOS */
static const char *const SMS51_RUN[] = { "${file}", NULL };
static const char *const SMS51_DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };
static const IDEToolchainOption SMS51_SETTINGS[] = {
    { "sms.machine", "sms", "--machine sms", NULL },
    { "sms.machine", "sms-pal", "--machine sms-pal", NULL },
    { "sms.machine", "sms2", "--machine sms2", NULL },
    { "sms.machine", "sms2-pal", "--machine sms2-pal", NULL },
    { "sms.machine", "sms-jp", "--machine sms-jp", NULL },
    { NULL, NULL, NULL, NULL },
};
/* nes51: the cartridge in its slot as the machine starts */
static const char *const NES51_RUN[] = { "${file}", NULL };
static const char *const NES51_DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };
static const IDEToolchainOption NES51_SETTINGS[] = {
    { "nes.machine", "ntsc", "--machine ntsc", NULL },
    { "nes.machine", "pal", "--machine pal", NULL },
    { "nes.machine", "famicom", "--machine famicom", NULL },
    { "nes.machine", "dendy", "--machine dendy", NULL },
    { NULL, NULL, NULL, NULL },
};
static const IDEToolchainOption ZX51_SETTINGS[] = {
    { "run.fastLoad", "true", "--fast-load", NULL }, { "run.fastLoad", "false", "", NULL },
    { "zx.machine", "48k", "--machine 48k", NULL },
    { "zx.machine", "128k", "--machine 128k", NULL },
    { "zx.machine", "plus2a", "--machine plus2a", NULL },
    { "zx.machine", "plus3", "--machine plus3", NULL },
    { "zx.machine", "pentagon", "--machine pentagon", NULL },
    { "zx.machine", "inves", "--machine inves", NULL },
    { "zx.roms", "default", "", NULL },
    { "zx.roms", "sinclair", "--roms sinclair", NULL },
    { "zx.roms", "spanish", "--roms spanish", NULL },
    { "zx.roms", "plus2", "--roms plus2", NULL },
    { "zx.roms", "plus2-spanish", "--roms plus2-spanish", NULL },
    { "zx.roms", "plus2-french", "--roms plus2-french", NULL },
    { "zx.roms", "plus3", "--roms plus3", NULL },
    { "zx.roms", "plus3-41", "--roms plus3-41", NULL },
    { "zx.roms", "plus3-spanish", "--roms plus3-spanish", NULL },
    { "zx.roms", "pentagon", "--roms pentagon", NULL },
    { "zx.roms", "inves", "--roms inves", NULL },
    { NULL, NULL, NULL, NULL },
};

static const struct Emulator {
    const char        *platform;
    const char        *program;
    const char *const *run;
    const char *const *debug;
    const char        *headless;   /* the argument for no window */
    const char        *loaded;     /* the program's extensions that are loaded (tapes, disks):
                                      ';' between */
    const char *const *load;       /* their arguments before the others: what loads them */
    const IDEToolchainOption *settings;   /* settings and the arguments they give */
} EMULATORS[] = {
    { "msdos", "dos51", DOS51_RUN, DOS51_DEBUG, "--headless", NULL, NULL, DOS51_SETTINGS },
    { "zxspectrum", "zx51", ZX51_RUN, ZX51_DEBUG, "--headless", "tap;tzx;trd;scl;dsk", ZX51_LOAD,
      ZX51_SETTINGS },
    { "amstradcpc", "cpc51", CPC51_RUN, CPC51_DEBUG, "--headless", "cdt;tzx;dsk", CPC51_LOAD,
      CPC51_SETTINGS },
    { "msx", "msx51", MSX51_RUN, MSX51_DEBUG, "--headless", "cas;tsx;dsk", MSX51_LOAD,
      MSX51_SETTINGS },
    { "sms", "sms51", SMS51_RUN, SMS51_DEBUG, "--headless", NULL, NULL, SMS51_SETTINGS },
    { "nes", "nes51", NES51_RUN, NES51_DEBUG, "--headless", NULL, NULL, NES51_SETTINGS },
};

/* Whether `program` is one of what `emulator` loads (a tape, a disk). */
static bool isLoaded(const Emulator *emulator, const char *program)
{
    CoreStr ext = core_path_extension(core_str_from_cstr(program));
    const char *p = emulator->loaded;
    while (p != NULL && *p) {
        size_t n = strcspn(p, ";");
        if (ext.len == n && core_str_eq_nocase(ext, core_str_make(p, n))) {
            return true;
        }
        p += n + (p[n] == ';');
    }
    return false;
}

static const Emulator *emulatorOf(const char *platform)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(EMULATORS); i++) {
        if (strcmp(EMULATORS[i].platform, platform) == 0) {
            return &EMULATORS[i];
        }
    }
    return NULL;
}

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
      _conditionError(false), _exitCode(0), _stops(0), _timer(0),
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
    const Emulator *emulator = emulatorOf(config.platform());
    const IDEToolchainOption *row;
    _settingArguments.clear();
    _integrated = strcmp(config.string("run.screen"), "window") != 0;
    for (row = emulator != NULL ? emulator->settings : NULL; row != NULL && row->setting; row++) {
        if (IDEToolchains::applies(*row, config)) {
            UIStringList words;
            IDEProcessRun::splitArguments(row->arguments, &words);
            for (int i = 0; i < words.count(); i++) {
                _settingArguments.add(words.at(i).cStr());
            }
        }
    }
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
    const Emulator *emulator = emulatorOf(platform);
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
    if (_emulatorDir.length() > 0) {
        core_strbuf_append_cstr(&exe, _emulatorDir.cStr());
    } else {
        plat_program_path(&exe, NULL);
        core_strbuf_truncate(&exe, core_path_parent(core_strbuf_view(&exe)).len);
    }
    core_path_append(&exe, core_str_from_cstr(emulator->program));
    core_strbuf_append_cstr(&exe, CORE_HOST_EXE_SUFFIX);
    arguments.add(exe.data);
    _screenShown = _integrated && !_headless && openScreen();
    _debug = debug;
    if (_headless) {
        arguments.add(emulator->headless);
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
    for (a = isLoaded(emulator, program) ? emulator->load : NULL; a != NULL && *a != NULL;
         a++) {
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
        break;
    }
    case RDP_STOPPED:
        if (!_debug) {   /* only running: on from its first instruction */
            RdpGoal goal;
            goal.kind = RDP_GO_RUN;
            goal.ranges = NULL;
            goal.range_count = 0;
            rdp_client_go(_client, &goal, NULL);
            break;
        }
        _stop = e.why;
        _breakpoint = e.breakpoint;
        _stopHits = e.hits;
        _conditionError = e.condition_error;
        _position = e.at;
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
    if (rdp_client_go(_client, &goal, NULL) != CORE_STATUS_OK) {
        return false;
    }
    setState(IDE_DEBUG_RUNNING);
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
