/*
 * apps/ride-snes/app/run.c - The SNES emulator's machine and its running (see
 * ride_snes.h).
 */
#include "ride_snes.h"

#include "app/clock.h"
#include "app/dirs.h"
#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- Settings (D-135) ------------------------------------------------------------------ */

const char *const SNES_SETTING_IDS[SNES_SETTING_COUNT] = { "machine" };

static const char *model_id(int i)
{
    const SnesModel *model = snes_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

static const EmuValues SNES_VALUES[1] = { { "models", model_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-snes", SNES_VALUES, 1, error) &&
           emu_ui_require(ui, SNES_SETTING_IDS, SNES_SETTING_COUNT, error);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, SNES_SETTING_IDS[which]);
}

/* ---- The machine ------------------------------------------------------------------------ */

/* ---- The pads ------------------------------------------------------------------------- */

#define SNES_PAD(gamepad, b, y, select, start, up, down, left, right, a, x, l, r)               \
    { "b", "B", { b, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                                    \
    { "y", "Y", { y, EMU_PAD(gamepad, WEST), EMU_NONE } },                                     \
    { "select", "Select", { select, EMU_PAD(gamepad, BACK), EMU_NONE } },                      \
    { "start", "Start", { start, EMU_PAD(gamepad, START), EMU_NONE } },                        \
    { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },              \
    { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } },    \
    { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } },    \
    { "right", "Right",                                                                        \
      { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },                 \
    { "a", "A", { a, EMU_PAD(gamepad, EAST), EMU_NONE } },                                     \
    { "x", "X", { x, EMU_PAD(gamepad, NORTH), EMU_NONE } },                                    \
    { "l", "L", { l, EMU_PAD(gamepad, LEFT_SHOULDER), EMU_NONE } },                            \
    { "r", "R", { r, EMU_PAD(gamepad, RIGHT_SHOULDER), EMU_NONE } }

/* SNES_PAD_B... SNES_PAD_R in order. */
static const EmuInputButton PAD_1[] = {
    SNES_PAD(0, EMU_KEY(C), EMU_KEY(X), EMU_KEY(SPACE), EMU_KEY(RETURN), EMU_KEY(UP),
             EMU_KEY(DOWN), EMU_KEY(LEFT), EMU_KEY(RIGHT), EMU_KEY(V), EMU_KEY(D), EMU_KEY(A),
             EMU_KEY(S)),
};
static const EmuInputButton PAD_2[] = {
    SNES_PAD(1, EMU_KEY(KP_0), EMU_KEY(KP_1), EMU_KEY(KP_PLUS), EMU_KEY(KP_ENTER),
             EMU_KEY(KP_8), EMU_KEY(KP_2), EMU_KEY(KP_4), EMU_KEY(KP_6), EMU_KEY(KP_PERIOD),
             EMU_KEY(KP_5), EMU_KEY(KP_7), EMU_KEY(KP_9)),
};

const EmuController SNES_CONTROLLERS[SNES_CONTROLLER_COUNT] = {
    { "pad1", "Pad 1", PAD_1, (int)CORE_ARRAY_COUNT(PAD_1) },
    { "pad2", "Pad 2", PAD_2, (int)CORE_ARRAY_COUNT(PAD_2) },
};

/* What a pad holds (EmuInputSetFn), into its port. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (f->m != NULL) {   /* else applied when the machine is made */
        snes_machine_set_pad(f->m, (unsigned)controller, (uint16_t)held);
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    emu_input_key(f->controllers, scancode, down);
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->controllers = emu_input_create("ride-snes", SNES_CONTROLLERS, SNES_CONTROLLER_COUNT,
                                      controller_set, f);
}

/* The user's firmware of `size` bytes and one of `sha1s`, from --rom-dir or
 * config/ride-snes/roms. */
static bool find_rom(const Front *f, size_t size, const char *sha1s, char **data, CoreError *err)
{
    CoreStrBuf dir;
    bool ok;
    core_strbuf_init(&dir);
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(&dir, f->o->rom_dir);
        ok = true;
    } else {
        ok = app_dir(APP_DIR_CONFIG, "ride-snes", &dir, err) == CORE_STATUS_OK;
        core_path_append(&dir, CORE_STR_LIT("roms"));
    }
    ok = ok && app_rom_find(core_strbuf_cstr(&dir), size, sha1s, data, err) == CORE_STATUS_OK;
    core_strbuf_fini(&dir);
    return ok;
}

void front_load_ipl(Front *f)
{
    CoreError err;
    char *ipl = NULL;
    if (find_rom(f, SNES_APU_IPL_SIZE, snes_apu_ipl_sha1s, &ipl, &err)) {
        memcpy(f->ipl, ipl, SNES_APU_IPL_SIZE);
        f->has_ipl = true;
    }
    core_free(ipl);
}

/* The coprocessor's firmware, when the cartridge needs one not appended to its ROM. */
static bool load_firmware(const Front *f, SnesCart *cart, CoreError *err)
{
    const SnesFirmware *fw = cart->firmware;
    char *data = NULL;
    if (fw == NULL || cart->firmware_data != NULL) {
        return true;
    }
    if (!find_rom(f, fw->size, fw->sha1s, &data, err)) {
        core_error_set(err, err->code, "the game needs the %s's firmware (%s): %s", fw->name,
                       fw->file, err->message);
        return false;
    }
    snes_cart_set_firmware(cart, (const uint8_t *)data);
    core_free(data);
    return true;
}

/* The cartridge's ROM as it was loaded: the new machine takes it. */
void front_make_machine(Front *f, const SnesModel *model)
{
    SnesMachine *m = snes_machine_create(model);
    int c;
    if (f->has_ipl) {
        snes_machine_set_ipl(m, f->ipl);
    }
    if (f->m != NULL) {
        snes_machine_take_cart(m, f->m);
        snes_machine_destroy(f->m);
    }
    f->m = m;
    f->pictures = 0;
    for (c = 0; c < SNES_CONTROLLER_COUNT; c++) {   /* the pads as they are held */
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
}

/* ---- Files -------------------------------------------------------------------------- */

static const char *const PATTERNS[] = { "*.sfc", "*.smc" };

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

bool front_flush_save(Front *f, CoreError *err)
{
    const SnesCart *cart = &f->m->cart;
    uint8_t clock[SNES_MACHINE_CLOCK_MAX];
    if (cart->rom == NULL) {
        return true;
    }
    if (f->save_path != NULL && !emu_save_write(f->save_path, cart->sram, cart->sram_size, err)) {
        return false;
    }
    if (f->clock_path == NULL) {
        return true;
    }
    snes_machine_clock_save(f->m, clock, app_local_seconds(NULL));
    return emu_save_write(f->clock_path, clock, snes_machine_clock_size(f->m), err);
}

/* The saves' places forgotten (after they were flushed). */
static void forget_saves(Front *f)
{
    core_free(f->save_path);
    f->save_path = NULL;
    core_free(f->clock_path);
    f->clock_path = NULL;
}

/* The inserted cartridge's clock (config/ride-snes/saves/NAME.rtc), if it has one: run on
 * from when it was kept, or the host's time; where it is kept. */
static bool load_clock(Front *f, const char *base, CoreError *err)
{
    CoreStrBuf path;
    uint8_t clock[SNES_MACHINE_CLOCK_MAX];
    size_t size = snes_machine_clock_size(f->m);
    bool ok, found = false;
    if (size == 0) {
        return true;
    }
    core_strbuf_init(&path);
    ok = emu_save_path("ride-snes", base, ".rtc", &path, err) &&
         emu_save_read(core_strbuf_cstr(&path), clock, size, &found, err);
    if (ok && found) {
        snes_machine_clock_load(f->m, clock, app_local_seconds(NULL));
    }
    if (ok) {
        f->clock_path = core_str_dup(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
    return ok;
}

/* The cartridge's save (config/ride-snes/saves/NAME.srm), if there is one, into its SRAM;
 * where it is kept (none without a battery). */
static bool load_save(Front *f, SnesCart *cart, const char *base, CoreError *err)
{
    CoreStrBuf path;
    bool ok, found;
    core_free(f->save_path);
    f->save_path = NULL;
    if (!cart->battery) {
        return true;
    }
    core_strbuf_init(&path);
    ok = emu_save_path("ride-snes", base, ".srm", &path, err) &&
         emu_save_read(core_strbuf_cstr(&path), cart->sram, cart->sram_size, &found, err);
    if (ok) {
        f->save_path = core_str_dup(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    SnesCart cart;
    char *kept = f->save_path;
    char base[80];
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a ROM (.sfc, .smc) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        if (snes_cart_load(&cart, bytes, size, err) != CORE_STATUS_OK) {
            core_error_set(err, err->code, "%s: %s", base, err->message);
            ok = false;
        } else if (!load_firmware(f, &cart, err)) {
            core_error_set(err, err->code, "%s: %s", base, err->message);
            snes_cart_free(&cart);
            ok = false;
        }
    }
    if (ok && !front_flush_save(f, err)) {
        snes_cart_free(&cart);
        ok = false;
    }
    if (ok) {
        f->save_path = NULL;
        if (!load_save(f, &cart, base, err)) {
            f->save_path = kept;
            snes_cart_free(&cart);
            ok = false;
        } else {
            core_free(kept);
            core_free(f->clock_path);
            f->clock_path = NULL;
            snes_machine_set_clock(f->m, app_local_seconds(NULL));
            snes_machine_insert_cart(f->m, &cart);
            snprintf(f->name, sizeof f->name, "%s", base);
            ok = load_clock(f, base, err);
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
    forget_saves(f);
    snes_machine_eject(f->m);
    f->name[0] = '\0';
    return true;
}

void front_fini(Front *f)
{
    snes_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    forget_saves(f);
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    static const char *const MAPS[] = { "LoROM", "HiROM", "ExHiROM" };
    const SnesCart *cart = &f->m->cart;
    if (cart->rom == NULL) {
        core_strbuf_append_cstr(out, f->m->model->name);
        return;
    }
    core_strbuf_append_fmt(out, "%s (%s", f->name, MAPS[cart->map]);
    if (snes_cart_chip_name(cart) != NULL) {
        core_strbuf_append_fmt(out, ", %s", snes_cart_chip_name(cart));
    }
    if (cart->pal != f->m->model->pal) {
        core_strbuf_append_cstr(out, cart->pal ? ", for PAL" : ", for NTSC");
    }
    core_strbuf_append_cstr(out, ")");
}

/* ---- Headless --------------------------------------------------------------------- */

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    int height = front_picture_height(f);
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * SNES_PICTURE_WIDTH *
                                              (size_t)height);
    bool ok;
    front_render(f, pixels, SNES_PICTURE_WIDTH);
    ok = emu_write_png(path, pixels, SNES_PICTURE_WIDTH, SNES_PICTURE_WIDTH, height);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    CoreStrBuf text;
    SnesMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = snes_machine_now(m) + (EmuTime)(seconds * (double)m->model->master_hz);
    uint64_t start = plat_time_ns();
    while (snes_machine_now(m) < end) {
        snes_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-snes: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-snes: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = snes_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

int front_picture_height(const Front *f)
{
    return (int)snes_ppu_picture_height(&f->m->ppu);
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    snes_ppu_picture_rgb(&f->m->ppu, pixels, stride);
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    snes_machine_start(f->m);   /* at the reset vector */
    f->debug = snes_debug_create(f->m);
    f->server = emu_debug_start(snes_debug_target(f->debug), &f->o->common, "ride-snes",
                                f->o->entry, NULL, NULL, f->name[0] != '\0' ? f->name : "SNES",
                                SNES_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    snes_debug_destroy(f->debug);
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
    return snes_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return snes_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    uint32_t *pixels;
    int height = front_picture_height(f);
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, SNES_PICTURE_WIDTH, (unsigned)height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = SNES_PICTURE_WIDTH;
        frame.height = (unsigned)height;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-snes");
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
    emu_pace_init(&pace, f->m->model->master_hz, snes_machine_frame_ticks(f->m),
                  snes_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
