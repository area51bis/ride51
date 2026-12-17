/*
 * apps/ride-gb/app/run.c - The Game Boy emulator's machine and its running (see
 * ride_gb.h).
 */
#include "ride_gb.h"

#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- Settings (D-135) ------------------------------------------------------------------ */

const char *const GB_SETTING_IDS[GB_SETTING_COUNT] = { "machine" };

static const char *model_id(int i)
{
    const GbModel *model = gb_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

static const EmuValues GB_VALUES[1] = { { "models", model_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-gb", GB_VALUES, 1, error) &&
           emu_ui_require(ui, GB_SETTING_IDS, GB_SETTING_COUNT, error);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, GB_SETTING_IDS[which]);
}

/* ---- The pad (D-112) ------------------------------------------------------------------ */

/* Its buttons, their bits GB_PAD_RIGHT... GB_PAD_START in order. */
static const EmuInputButton PAD[] = {
    { "right", "Right",
      { EMU_KEY(RIGHT), EMU_PAD(0, DPAD_RIGHT), EMU_PAD(0, LEFT_RIGHT) } },
    { "left", "Left", { EMU_KEY(LEFT), EMU_PAD(0, DPAD_LEFT), EMU_PAD(0, LEFT_LEFT) } },
    { "up", "Up", { EMU_KEY(UP), EMU_PAD(0, DPAD_UP), EMU_PAD(0, LEFT_UP) } },
    { "down", "Down", { EMU_KEY(DOWN), EMU_PAD(0, DPAD_DOWN), EMU_PAD(0, LEFT_DOWN) } },
    { "a", "A", { EMU_KEY(X), EMU_PAD(0, SOUTH), EMU_NONE } },
    { "b", "B", { EMU_KEY(Z), EMU_PAD(0, WEST), EMU_NONE } },
    { "select", "Select", { EMU_KEY(BACKSPACE), EMU_PAD(0, BACK), EMU_NONE } },
    { "start", "Start", { EMU_KEY(RETURN), EMU_PAD(0, START), EMU_NONE } },
};

const EmuController GB_CONTROLLERS[1] = {
    { "pad", "Pad", PAD, (int)CORE_ARRAY_COUNT(PAD) },
};

/* What the pad holds (EmuInputSetFn). */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    CORE_UNUSED(controller);
    f->pad = (uint8_t)held;
    if (f->m != NULL) {
        gb_machine_set_pad(f->m, f->pad);
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    emu_input_key(f->controllers, scancode, down);
}

/* ---- The machine ------------------------------------------------------------------------ */

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->controllers = emu_input_create("ride-gb", GB_CONTROLLERS, 1, controller_set, f);
}

/* The model's boot ROM from the ROMs' folder (NULL when it is not there: the machine starts
 * in the state it leaves). */
static char *boot_rom(const Front *f, const GbModel *model)
{
    CoreStrBuf dir;
    char *rom = NULL;
    core_strbuf_init(&dir);
    if (app_rom_dir(f->o->rom_dir, "ride-gb", &dir, NULL) == CORE_STATUS_OK &&
        app_rom_find(core_strbuf_cstr(&dir), model->boot_size, model->boot_sha1, &rom, NULL) !=
            CORE_STATUS_OK) {
        rom = NULL;
    }
    core_strbuf_fini(&dir);
    return rom;
}

void front_make_machine(Front *f, const GbModel *model)
{
    GbMachine *m = gb_machine_create(model);
    char *boot = boot_rom(f, model);
    gb_machine_set_boot(m, (const uint8_t *)boot);
    core_free(boot);
    if (f->m != NULL) {
        gb_cart_retime(&f->m->cart, gb_machine_now(f->m), gb_machine_now(m));
        gb_machine_insert(m, &f->m->cart);      /* taken: the old machine's emptied */
        gb_machine_destroy(f->m);
    }
    gb_machine_power_on(m);
    gb_machine_set_pad(m, f->pad);
    f->m = m;
    f->pictures = 0;
}

/* ---- Files -------------------------------------------------------------------------- */

static const char *const PATTERNS[] = { "*.gb", "*.gbc" };

bool front_openable(CoreStr name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PATTERNS); i++) {
        if (core_path_match(core_str_from_cstr(PATTERNS[i]), core_path_filename(name), true)) {
            return true;
        }
    }
    return false;
}

/* The host's time in seconds since 1970 (the MBC3's clock kept with it). */
static uint64_t unix_seconds(void)
{
    return (uint64_t)(plat_unix_time_ns() / 1000000000);
}

bool front_flush_save(Front *f, CoreError *err)
{
    GbCart *cart = &f->m->cart;
    size_t size = cart->rom != NULL ? gb_cart_kept_size(cart) : 0;
    uint8_t *bytes;
    bool ok;
    if (size == 0 || f->save_path == NULL) {
        return true;
    }
    bytes = (uint8_t *)core_alloc(size);
    gb_cart_kept(cart, bytes, gb_machine_now(f->m), unix_seconds());
    ok = emu_save_write(f->save_path, bytes, size, err);
    core_free(bytes);
    return ok;
}

static void forget_save(Front *f)
{
    core_free(f->save_path);
    f->save_path = NULL;
}

/* The cartridge's save (config/ride-gb/saves/NAME.sav), if there is one, into its RAM and
 * clock; where it is kept (none without a battery). */
static bool load_save(Front *f, GbCart *cart, const char *base, CoreError *err)
{
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    CoreStatus status;
    bool ok;
    if (gb_cart_kept_size(cart) == 0) {
        return true;
    }
    core_strbuf_init(&path);
    ok = emu_save_path("ride-gb", base, ".sav", &path, err);
    if (ok) {
        status = plat_file_read_all(core_strbuf_cstr(&path), &data, &size, err);
        if (status == CORE_STATUS_OK &&
            !gb_cart_take_kept(cart, (const uint8_t *)data, size, gb_machine_now(f->m),
                               unix_seconds())) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR,
                           "%s: %zu bytes, not the cartridge's %zu (or with its clock's)",
                           core_strbuf_cstr(&path), size, gb_cart_kept_size(cart));
            ok = false;
        } else if (status != CORE_STATUS_OK && status != CORE_STATUS_NOT_FOUND) {
            ok = false;
        }
    }
    if (ok) {
        f->save_path = core_str_dup(core_strbuf_cstr(&path));
    }
    core_free(data);
    core_strbuf_fini(&path);
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    GbCart cart;
    char *kept = f->save_path;
    char base[80];
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a cartridge (.gb, .gbc) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        if (gb_cart_open(&cart, bytes, size, err) != CORE_STATUS_OK) {
            core_error_set(err, err->code, "%s: %s", base, err->message);
            ok = false;
        }
    }
    if (ok && !front_flush_save(f, err)) {
        gb_cart_close(&cart);
        ok = false;
    }
    if (ok) {
        f->save_path = NULL;
        if (!load_save(f, &cart, base, err)) {
            f->save_path = kept;
            gb_cart_close(&cart);
            ok = false;
        } else {
            core_free(kept);
            gb_machine_insert(f->m, &cart);
            gb_machine_power_on(f->m);
            snprintf(f->name, sizeof f->name, "%s", base);
        }
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_eject(Front *f, CoreError *err)
{
    if (!front_flush_save(f, err)) {
        return false;
    }
    forget_save(f);
    gb_machine_eject(f->m);
    gb_machine_power_on(f->m);
    f->name[0] = '\0';
    return true;
}

void front_fini(Front *f)
{
    gb_machine_destroy(f->m);
    f->m = NULL;
    forget_save(f);
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    const GbCart *cart = gb_machine_cart(f->m);
    if (cart == NULL) {
        core_strbuf_append_cstr(out, f->m->model->name);
        return;
    }
    core_strbuf_append_fmt(out, "%s (%s, %s)", f->name, cart->title[0] != '\0' ? cart->title : "?",
                           cart->mbc->name);
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = gb_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    gb_machine_picture_rgb(f->m, pixels, stride);
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    static uint32_t pixels[GB_SCREEN_W * GB_SCREEN_H];
    front_render(f, pixels, GB_SCREEN_W);
    if (!emu_write_png(path, pixels, GB_SCREEN_W, GB_SCREEN_W, GB_SCREEN_H)) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
        return false;
    }
    return true;
}

/* ---- Headless --------------------------------------------------------------------- */

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    CoreStrBuf text;
    GbMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = gb_machine_now(m) + (EmuTime)(seconds * (double)GB_DOTS_HZ);
    uint64_t start = plat_time_ns();
    while (gb_machine_now(m) < end) {
        gb_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-gb: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-gb: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- Debugging ------------------------------------------------------------------- */

/* The entry reached is the cartridge's: the boot ROM is gone. */
static bool entry_check(void *user)
{
    return !((Front *)user)->m->boot_on;
}

bool debug_start(Front *f)
{
    f->debug = gb_debug_create(f->m);
    f->server = emu_debug_start(gb_debug_target(f->debug), &f->o->common, "ride-gb",
                                f->o->entry, entry_check, f,
                                f->name[0] != '\0' ? f->name : "Game Boy", GB_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    gb_debug_destroy(f->debug);
    f->debug = NULL;
}

void front_input(void *user, const RdpInput *in)
{
    if (in->kind == RDP_INPUT_KEY_DOWN || in->kind == RDP_INPUT_KEY_UP) {
        front_key((Front *)user, in->scancode, in->kind == RDP_INPUT_KEY_DOWN);
    }
}

/* ---- In the IDE's screen ------------------------------------------------------------ */

static EmuTime machine_now(void *user)
{
    return gb_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return gb_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, GB_SCREEN_W, GB_SCREEN_H);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = GB_SCREEN_W;
        frame.height = GB_SCREEN_H;              /* square pixels */
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-gb");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, GB_DOTS_HZ, GB_FRAME_DOTS, gb_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
