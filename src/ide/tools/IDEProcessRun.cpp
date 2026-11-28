#include "ide/tools/IDEProcessRun.h"

#include "core/alloc.h"
#include "core/atomic.h"
#include "plat/process.h"
#include "plat/thread.h"

#include <string.h>

enum { PUMP_NS = 50 * 1000 * 1000 };   /* the worker looks at cancel() this often */

/* What the UI thread and the worker share. The worker writes `output`,
 * `done`, `exitCode` and `error` under the mutex; the rest is set before
 * it starts and only read. */
struct IDEProcessRun::Shared {
    PlatMutex    *mutex;
    PlatThread   *thread;
    CoreAtomicI32 cancel;
    char        **argv;   /* NULL-terminated copies */
    char        **env;
    char         *workingDir;
    PlatShared   *shared[2];   /* given to the program, NULL-terminated */
    CoreStrBuf    output;
    bool          done;
    bool          cancelled;
    int           exitCode;
    CoreError     error;

    /* Adds what the program wrote (worker thread). */
    static void collect(PlatProcessStream stream, const char *data, size_t len, void *user);
};

IDEProcessRunListener::~IDEProcessRunListener() {}

static char *copyString(const char *text)
{
    size_t len = strlen(text) + 1;
    return (char *)memcpy(core_alloc(len), text, len);
}

static char **copyList(const UIStringList &list)
{
    char **out = (char **)core_alloc(sizeof(char *) * (size_t)(list.count() + 1));
    int    i;
    for (i = 0; i < list.count(); i++) {
        out[i] = copyString(list.at(i).cStr());
    }
    out[list.count()] = NULL;
    return out;
}

static void freeList(char **list)
{
    char **p;
    for (p = list; *p; p++) {
        core_free(*p);
    }
    core_free(list);
}

IDEProcessRun::IDEProcessRun(AppLoop *loop)
    : _loop(loop), _shared(NULL), _listener(NULL), _timer(0)
{
}

IDEProcessRun::~IDEProcessRun()
{
    if (_shared) {
        cancel();
        finish();
    }
}

/* ---- Worker thread ------------------------------------------------------- */

void IDEProcessRun::Shared::collect(PlatProcessStream stream, const char *data, size_t len,
                                    void *user)
{
    Shared *s = (Shared *)user;
    CORE_UNUSED(stream);
    plat_mutex_lock(s->mutex);
    core_strbuf_append(&s->output, data, len);
    plat_mutex_unlock(s->mutex);
}

int IDEProcessRun::work(void *user)
{
    Shared         *s = (Shared *)user;
    PlatProcessDesc desc;
    PlatProcess    *p;
    CoreError       err;
    bool            killed = false;

    memset(&desc, 0, sizeof desc);
    desc.argv = (const char *const *)s->argv;
    desc.env = (const char *const *)s->env;
    desc.working_dir = s->workingDir;
    desc.merge_stderr = true;
    desc.shared = s->shared;
    core_error_clear(&err);
    p = plat_process_spawn(&desc, &err);
    while (p && !plat_process_pump(p, PUMP_NS, Shared::collect, s)) {
        if (!killed && core_atomic_load_i32(&s->cancel)) {
            plat_process_kill(p);
            killed = true;
        }
    }
    plat_mutex_lock(s->mutex);
    s->exitCode = p ? plat_process_exit_code(p) : -1;
    s->cancelled = killed;
    s->error = err;
    s->done = true;
    plat_mutex_unlock(s->mutex);
    if (p) {
        plat_process_destroy(p);
    }
    return 0;
}

/* ---- UI thread ------------------------------------------------------------ */

bool IDEProcessRun::start(const UIStringList &arguments, const UIStringList &environment,
                          const char *workingDir, IDEProcessRunListener *listener,
                          PlatShared *shared)
{
    Shared   *s;
    CoreError err;

    if (_shared || arguments.count() == 0) {
        return false;
    }
    s = (Shared *)core_alloc(sizeof *s);
    memset(s, 0, sizeof *s);
    s->mutex = plat_mutex_create();
    s->argv = copyList(arguments);
    s->env = copyList(environment);
    s->workingDir = copyString(workingDir);
    s->shared[0] = shared;
    s->shared[1] = NULL;
    core_strbuf_init(&s->output);
    _shared = s;
    _listener = listener;
    s->thread = plat_thread_create("tool", work, s, &err);
    if (!s->thread) {
        s->done = true;   /* told as a run that did not start */
        s->exitCode = -1;
        s->error = err;
    }
    _timer = app_loop_add_timer(_loop, (uint64_t)POLL_MS * 1000000u, true, onTimer, this);
    return true;
}

void IDEProcessRun::cancel()
{
    if (_shared) {
        core_atomic_store_i32(&_shared->cancel, 1);
    }
}

void IDEProcessRun::onTimer(void *run)
{
    ((IDEProcessRun *)run)->poll();
}

void IDEProcessRun::poll()
{
    Shared    *s = _shared;
    CoreStrBuf output;
    bool       done;
    int        exitCode;
    bool       cancelled;
    CoreError  error;
    IDEProcessRunListener *listener = _listener;

    core_strbuf_init(&output);
    plat_mutex_lock(s->mutex);
    core_strbuf_append(&output, s->output.data ? s->output.data : "", s->output.len);
    core_strbuf_clear(&s->output);
    done = s->done;
    exitCode = s->exitCode;
    cancelled = s->cancelled;
    error = s->error;
    plat_mutex_unlock(s->mutex);
    if (output.len > 0) {
        listener->processOutput(*this, output.data, output.len);
    }
    core_strbuf_fini(&output);
    if (done) {
        finish();
        listener->processFinished(*this, exitCode, cancelled, error);
    }
}

void IDEProcessRun::finish()
{
    Shared *s = _shared;
    app_loop_cancel_timer(_loop, _timer);
    _timer = 0;
    if (s->thread) {
        plat_thread_join(s->thread);
    }
    plat_mutex_destroy(s->mutex);
    freeList(s->argv);
    freeList(s->env);
    core_free(s->workingDir);
    core_strbuf_fini(&s->output);
    core_free(s);
    _shared = NULL;
    _listener = NULL;
}

void IDEProcessRun::splitArguments(const char *text, UIStringList *out)
{
    CoreStrBuf word;
    core_strbuf_init(&word);
    out->clear();
    while (*text != '\0') {
        bool quoted = false, any = false;
        while (*text == ' ' || *text == '\t') {
            text++;
        }
        core_strbuf_clear(&word);
        for (; *text != '\0' && (quoted || (*text != ' ' && *text != '\t')); text++) {
            if (*text == '"') {
                quoted = !quoted;
            } else {
                core_strbuf_append_char(&word, *text);
            }
            any = true;
        }
        if (any) {
            out->add(core_strbuf_cstr(&word));
        }
    }
    core_strbuf_fini(&word);
}
