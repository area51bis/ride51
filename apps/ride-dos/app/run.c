/*
 * apps/ride-dos/app/run.c - Running the machine: the pieces the headless run and
 * the window share, and the headless run itself.
 *
 * In the window, emulated time follows real time (07 §3, emu_pace).
 * Headless, it runs as fast as it can within its limits.
 */
#include "ride_dos.h"

#include "core/alloc.h"
#include "core/path.h"
#include "emu/pc/pc_debug.h"
#include "plat/fs.h"
#include "plat/time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Settings (D-135) ---- */

const char *const DOS_SETTING_IDS[DOS_SETTING_COUNT] = {
    "cpu", "video", "monitor", "sound", "ram", "mhz", "memory", "dpmi",
};

static const char *const MEMORY_IDS[] = { "ram", "noems", "none" };
static const DosEmmMode MEMORY_MODES[] = { DOS_EMM_EMS, DOS_EMM_NOEMS, DOS_EMM_NONE };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-dos", NULL, 0, error) &&
           emu_ui_require(ui, DOS_SETTING_IDS, DOS_SETTING_COUNT, error);
}

void front_apply_settings(Options *o)
{
    const char *cpu = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_CPU]);
    const char *video = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_VIDEO]);
    const char *monitor = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_MONITOR]);
    const char *sound = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_SOUND]);
    const char *ram = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_RAM]);
    const char *mhz = emu_ui_value_id(&o->ui, DOS_SETTING_IDS[DOS_SET_MHZ]);
    if (cpu == NULL || !x86_model_parse(cpu, &o->cpu)) {
        o->cpu = X86_MODEL_386DX;
    }
    if (video == NULL || !pc_video_adapter_parse(video, &o->video)) {
        o->video = PC_VIDEO_SVGA;
    }
    if (monitor == NULL || !pc_video_monitor_parse(monitor, &o->monitor)) {
        o->monitor = PC_VIDEO_MONITOR_RGB;
    }
    if (sound == NULL || !pc_sound_card_parse(sound, &o->sound)) {
        o->sound = PC_SOUND_SB16;
    }
    o->ram_kb = ram != NULL ? (unsigned)atoi(ram) : 16384u;
    o->mhz = mhz != NULL ? (unsigned)atoi(mhz) : 25u;
}

DosEmmMode front_memory_of(const char *value)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MEMORY_IDS); i++) {
        if (value != NULL && strcmp(MEMORY_IDS[i], value) == 0) {
            return MEMORY_MODES[i];
        }
    }
    return DOS_EMM_EMS;
}

const char *front_memory_id(DosEmmMode mode)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MEMORY_MODES); i++) {
        if (MEMORY_MODES[i] == mode) {
            return MEMORY_IDS[i];
        }
    }
    return MEMORY_IDS[0];
}

static const char *stop_reason(PcStop stop)
{
    switch (stop) {
    case PC_STOP_HALT:        return "halted with interrupts off";
    case PC_STOP_UNSUPPORTED: return "the program needs what is not emulated yet";
    default:                  return "a service stopped it";
    }
}

/* ---- The shell's helpers --------------------------------------------------------- */

void front_type(Front *f, const char *text)
{
    CoreStrBuf all;
    core_strbuf_init(&all);
    core_strbuf_append_cstr(&all, f->next);
    core_strbuf_append_cstr(&all, text);
    core_free(f->input);
    f->input = core_strbuf_detach(&all);
    f->next = f->input;
}

/* The mount at `where`, if any. */
static bool mounted_at(const Front *f, const char *where, DosMountInfo *out)
{
    size_t i, n = dos_mount_count(f->dos);
    for (i = 0; i < n; i++) {
        dos_mount_get(f->dos, i, out);
        if (strcmp(out->where, where) == 0) {
            return true;
        }
    }
    return false;
}

void front_mount_point(const Front *f, const char *host_dir, char out[DOS_WHERE_MAX])
{
    CoreStrBuf dir;
    char name[13];
    DosMountInfo info;
    unsigned n;
    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, host_dir);
    while (dir.len > 1 && core_path_is_separator(dir.data[dir.len - 1])) {
        core_strbuf_truncate(&dir, dir.len - 1);
    }
    {
        CoreStr base = core_path_filename(core_strbuf_view(&dir));
        char host_name[256];
        snprintf(host_name, sizeof host_name, "%.*s", (int)base.len, base.ptr);
        dos_name_from_host(host_name, name);
    }
    core_strbuf_fini(&dir);
    name[strcspn(name, ".")] = '\0';   /* a directory: no extension */
    snprintf(out, DOS_WHERE_MAX, "C:\\%s", name);
    for (n = 2; mounted_at(f, out, &info) && n < 1000; n++) {
        char number[8];
        int len = snprintf(number, sizeof number, "%u", n);
        snprintf(out, DOS_WHERE_MAX, "C:\\%.*s%s", 8 - len, name, number);
    }
}

bool front_open(Front *f, const char *host_path, CoreError *err)
{
    CoreStr path = core_str_from_cstr(host_path);
    CoreStr base = core_path_filename(path);
    CoreStrBuf dir, real;
    char name83[13], where[DOS_WHERE_MAX], text[DOS_WHERE_MAX + 32];
    size_t i, n = dos_mount_count(f->dos);
    bool ok, found = false;
    core_strbuf_init(&dir);
    core_strbuf_init(&real);
    core_strbuf_append_str(&dir, core_path_parent(path));
    ok = dos_short_name(core_strbuf_cstr(&dir), base.ptr, name83);
    if (!ok) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: not found", host_path);
    }
    /* Mounted already: there. */
    if (ok && plat_path_real(core_strbuf_cstr(&dir), &real, NULL) == CORE_STATUS_OK) {
        for (i = 0; i < n && !found; i++) {
            DosMountInfo info;
            dos_mount_get(f->dos, i, &info);
            if (strcmp(info.host_dir, real.data) == 0) {
                snprintf(where, sizeof where, "%s", info.where);
                found = true;
            }
        }
    }
    if (ok && !found) {
        front_mount_point(f, core_strbuf_cstr(&dir), where);
        ok = dos_mount(f->dos, where, core_strbuf_cstr(&dir), false, err) == CORE_STATUS_OK;
    }
    if (ok) {   /* run by the shell unseen; one at its prompt woken by an Enter */
        snprintf(text, sizeof text, "%c:\rCD %s\r%s\r", where[0], where + 2, name83);
        dos_shell_queue(f->dos, text);
        if (dos_shell_running(f->dos)) {
            front_type(f, "\r");
        }
    }
    core_strbuf_fini(&dir);
    core_strbuf_fini(&real);
    return ok;
}

/* ---- Running ------------------------------------------------------------------------ */

void front_reset(Front *f)
{
    f->next = "";
    f->wait_until = 0;
    f->started = false;
    f->picture_key = 0;   /* the picture again */
    pc_machine_power_on(f->m);
}

bool front_run(Front *f, EmuTime target, int *result)
{
    PcMachine *m = f->m;
    uint64_t slice = m->config.cpu_hz / 1000u;   /* a millisecond of emulated time */
    PcStop stop = PC_STOP_NONE;
    while (stop == PC_STOP_NONE && pc_machine_now(m) < target && !dos_finished(f->dos)) {
        if (f->next[0] == '\\' && f->next[1] == 'w') {   /* "\w": a second's wait */
            if (f->wait_until == 0) {
                f->wait_until = pc_machine_now(m) + m->config.cpu_hz;
            } else if (pc_machine_now(m) >= f->wait_until) {
                f->wait_until = 0;
                f->next += 2;
            }
        } else if (*f->next != '\0' && bios_type(f->bios, (uint8_t)*f->next)) {
            f->next++;
        }
        stop = pc_machine_run(m, target - pc_machine_now(m) < slice
                                     ? target - pc_machine_now(m) : slice);
    }
    if (dos_finished(f->dos)) {
        *result = dos_exit_code(f->dos);
        if (*result < 0) {
            fprintf(stderr, "ride-dos: %s\n", dos_failure(f->dos));
            *result = EMU_EXIT_FAILED;
        }
        return false;
    }
    if (stop != PC_STOP_NONE) {
        fprintf(stderr, "ride-dos: the machine stopped (%s)\n", stop_reason(stop));
        *result = EMU_EXIT_FAILED;
        return false;
    }
    return true;
}

int run_headless(Front *f)
{
    const Options *o = f->o;
    const EmuOptions *c = &o->common;
    PcMachine *m = f->m;
    uint64_t limit = (uint64_t)(o->max_seconds * (double)m->config.cpu_hz);
    uint64_t start = plat_time_ns();
    int result = EMU_EXIT_LIMIT;
    while (front_run(f, pc_machine_now(m) + m->config.cpu_hz / 1000u, &result)) {
        if (pc_machine_now(m) >= limit || (double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-dos: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
        if (c->screenshot != NULL &&
            pc_machine_now(m) >= (EmuTime)(c->screenshot_at * (double)m->config.cpu_hz)) {
            return save_picture(m, c->screenshot) ? 0 : EMU_EXIT_FAILED;
        }
    }
    return result;
}

/* ---- The screen's keyboard, mouse and picture ------------------------------------ */

#define DOS_JOYSTICK_BUTTONS(gamepad)                                                          \
    {                                                                                          \
        { "up", "Up", { EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP), EMU_NONE } },    \
        { "down", "Down",                                                                      \
          { EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN), EMU_NONE } },            \
        { "left", "Left",                                                                      \
          { EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT), EMU_NONE } },            \
        { "right", "Right",                                                                    \
          { EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT), EMU_NONE } },          \
        { "button1", "Button 1", { EMU_PAD(gamepad, SOUTH), EMU_NONE, EMU_NONE } },           \
        { "button2", "Button 2", { EMU_PAD(gamepad, EAST), EMU_NONE, EMU_NONE } },            \
    }

enum { BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_1 };

static const EmuInputButton JOYSTICK_A[] = DOS_JOYSTICK_BUTTONS(0);
static const EmuInputButton JOYSTICK_B[] = DOS_JOYSTICK_BUTTONS(1);

const EmuController DOS_CONTROLLERS[DOS_CONTROLLER_COUNT] = {
    { "joysticka", "Joystick A", JOYSTICK_A, (int)CORE_ARRAY_COUNT(JOYSTICK_A) },
    { "joystickb", "Joystick B", JOYSTICK_B, (int)CORE_ARRAY_COUNT(JOYSTICK_B) },
};

/* A joystick as it is (EmuInputSetFn), into the game port: where its stick is, its buttons. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    PcGameStick *stick;
    if (f->m == NULL || f->controllers == NULL) {
        return;   /* applied by front_joysticks_init */
    }
    stick = &f->m->gameport.stick[controller];
    stick->connected = emu_input_connected(f->controllers, controller);
    stick->x = (int16_t)emu_input_axis(f->controllers, controller, BUTTON_LEFT, BUTTON_RIGHT);
    stick->y = (int16_t)emu_input_axis(f->controllers, controller, BUTTON_UP, BUTTON_DOWN);
    stick->buttons = (uint8_t)((held >> BUTTON_1) & 3u);
}

void front_joysticks_init(Front *f)
{
    int c;
    f->controllers = emu_input_create("ride-dos", DOS_CONTROLLERS, DOS_CONTROLLER_COUNT,
                                      controller_set, f);
    for (c = 0; c < DOS_CONTROLLER_COUNT; c++) {
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
}

void front_joysticks_fini(Front *f)
{
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
}

void front_key(Front *f, unsigned scancode, bool down)
{
    if (!emu_input_key(f->controllers, scancode, down)) {
        pc_kbc_host_key(&f->m->kbc, scancode, down);
    }
}

void front_mouse_motion(Front *f, int dx, int dy, int width, int height)
{
    PcMachine *m = f->m;
    PcVideoText text;
    int pw, ph, virtual_h, cx, cy;
    pc_video_picture_size(m, &pw, &ph);
    if (ph <= 0 || width <= 0 || height <= 0) {
        return;
    }
    virtual_h = pc_video_text(m, &text) ? (int)text.rows * 8 : ph;
    f->rest_x += dx * 640;
    f->rest_y += dy * 2 * virtual_h;
    cx = f->rest_x / width;
    cy = f->rest_y / height;
    f->rest_x -= cx * width;
    f->rest_y -= cy * height;
    if (cx != 0 || cy != 0) {
        pc_kbc_mouse(&m->kbc, cx, cy, f->buttons);
    }
}

void front_mouse_buttons(Front *f, unsigned buttons)
{
    f->buttons = buttons;
    pc_kbc_mouse(&f->m->kbc, 0, 0, buttons);
}

void front_input(void *user, const RdpInput *in)
{
    Front *f = (Front *)user;
    switch ((RdpInputKind)in->kind) {
    case RDP_INPUT_KEY_DOWN:
    case RDP_INPUT_KEY_REPEAT: front_key(f, in->scancode, true); break;
    case RDP_INPUT_KEY_UP:     front_key(f, in->scancode, false); break;
    case RDP_INPUT_MOTION:     front_mouse_motion(f, in->dx, in->dy, in->width, in->height); break;
    case RDP_INPUT_BUTTONS:    front_mouse_buttons(f, in->buttons); break;
    }
}

bool front_picture_due(Front *f, int *width, int *height)
{
    uint64_t key = pc_video_picture_key(f->m);
    bool due;
    pc_video_picture_size(f->m, width, height);
    due = key != f->picture_key || *width != f->picture_w || *height != f->picture_h;
    f->picture_key = key;
    f->picture_w = *width;
    f->picture_h = *height;
    return due;
}

/* ---- Debugging ------------------------------------------------------------- */

static bool program_ended(void *user, int *exit_code)
{
    Dos *dos = ((Front *)user)->dos;
    *exit_code = dos_exit_code(dos);
    return dos_finished(dos);
}

/* Boots to the program's first instruction (main.c's `started` puts a
 * breakpoint there), where the debugger finds it. */
static bool boot_to_program(Front *f)
{
    PcMachine *m = f->m;
    while (!f->started && !dos_finished(f->dos) && pc_machine_now(m) < 10u * m->config.cpu_hz) {
        if (pc_machine_run(m, m->config.cpu_hz / 1000u) != PC_STOP_NONE && !f->started) {
            break;
        }
    }
    x86_cpu_set_breakpoints(m->cpu, NULL, 0);
    if (!f->started) {
        fprintf(stderr, "ride-dos: %s\n",
                dos_finished(f->dos) ? dos_failure(f->dos) : "the program did not start");
    }
    return f->started;
}

bool debug_start(Front *f)
{
    RdpAddress base;
    f->debug = pc_debug_create(f->m, program_ended, f);
    f->server = emu_debug_listen(pc_debug_target(f->debug), f->o->common.debug_port, "ride-dos",
                                 f->o->common.debug_token);
    if (f->server == NULL || !boot_to_program(f)) {
        return false;
    }
    base.space = PC_SPACE_MEMORY;
    base.segment = f->image;
    base.offset = 0;
    rdp_server_module(f->server, f->name, &base);
    return true;
}

int debug_end(Front *f)
{
    int exit_code = 0;
    rdp_server_destroy(f->server);
    f->server = NULL;
    pc_debug_destroy(f->debug);
    f->debug = NULL;
    if (!program_ended(f, &exit_code)) {
        exit_code = 0;
    }
    return exit_code < 0 ? EMU_EXIT_FAILED : exit_code;
}

/* ---- In the IDE's screen ------------------------------------------------------------ */

static EmuTime machine_now(void *user)
{
    return pc_machine_now(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    uint32_t *pixels;
    int width, height;
    if (!front_picture_due(f, &width, &height) && !now) {
        return false;
    }
    if (now) {   /* stopped mid-frame: all of it as it is (a monitor goes on showing it) */
        pc_video_redraw(f->m);
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, (unsigned)CORE_MAX(width, 0), (unsigned)CORE_MAX(height, 0));
    if (pixels != NULL && width > 0 && height > 0 &&
        pc_video_render(f->m, pixels, (int)rdp_screen_stride(screen), width, height)) {
        frame.width = (uint32_t)width;
        frame.height = (uint32_t)height;
        frame.aspect_w = 4;   /* a monitor's shape */
        frame.aspect_h = 3;
    }
    frame.flags = dos_mouse_shown(f->dos) ? RDP_SCREEN_POINTER_HIDDEN : 0;
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-dos");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = NULL;   /* its pictures end on its frames */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->config.cpu_hz, f->m->config.cpu_hz / 70u, pc_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}

/* ---- Pictures ---------------------------------------------------------------- */

bool save_picture(PcMachine *m, const char *path)
{
    int width, height;
    uint32_t *pixels;
    bool ok;
    pc_video_picture_size(m, &width, &height);
    if (width <= 0 || height <= 0) {
        return false;
    }
    pixels = (uint32_t *)core_alloc((size_t)width * (size_t)height * 4u);
    ok = pc_video_render(m, pixels, width, width, height) &&
         emu_write_png(path, pixels, width, width, height);
    core_free(pixels);
    return ok;
}
