/*
 * apps/nes51/app/run.c - The NES emulator's machine and its running (see
 * nes51.h).
 */
#include "nes51.h"

#include "app/dirs.h"
#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/nes/nes_fds.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- The machine ------------------------------------------------------------------- */

static void controller_set(void *user, int controller, uint32_t held);

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->controllers = emu_input_create("nes51", NES_CONTROLLERS, NES_CONTROLLER_COUNT,
                                      controller_set, f);
}

/* Switched on again (a cartridge in or out, another model): the pads as they are held. */
static void power_on(Front *f)
{
    int c;
    nes_machine_power_on(f->m);
    for (c = 0; c < NES_CONTROLLER_COUNT; c++) {
        controller_set(f, c, emu_input_held(f->controllers, c));
    }
}

void front_make_machine(Front *f, const NesModel *model)
{
    NesMachine *m = nes_machine_create(model);
    if (f->m != NULL) {
        if (f->m->cart.prg != NULL) {
            nes_machine_insert(m, &f->m->cart);
        }
        nes_machine_destroy(f->m);
    }
    f->m = m;
    f->pictures = 0;
    power_on(f);
}

/* ---- Files -------------------------------------------------------------------------- */

static const char *const PATTERNS[] = { "*.nes", "*.fds" };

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

/* Where the FDS's BIOS is: --rom-dir or config/nes51/roms. */
static bool rom_dir(const Front *f, CoreStrBuf *dir, CoreError *err)
{
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(dir, f->o->rom_dir);
        return true;
    }
    if (app_dir(APP_DIR_CONFIG, "nes51", dir, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(dir, CORE_STR_LIT("roms"));
    return true;
}

/* ---- The battery RAM and the disk ---------------------------------------------------- */

/* What is kept of the medium: a disk's sides, or a cartridge's battery RAM. */
static bool is_disk(const NesCart *cart)
{
    return cart->disk.raw != NULL;
}

/* config/nes51/saves/NAME.sav (a disk's: NAME.fds) of the file name `base`. */
static bool save_path_of(const NesCart *cart, const char *base, CoreStrBuf *out,
                         CoreError *err)
{
    CoreStr name = core_str_from_cstr(base);
    CoreStr ext = core_path_extension(name);
    if (app_dir(APP_DIR_CONFIG, "nes51", out, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, CORE_STR_LIT("saves"));
    core_path_append(out, core_str_make(name.ptr, name.len - (ext.len > 0 ? ext.len + 1u : 0u)));
    core_strbuf_append_cstr(out, is_disk(cart) ? ".fds" : ".sav");
    return true;
}

bool front_flush_save(Front *f, CoreError *err)
{
    const NesCart *cart = nes_machine_cart(f->m);
    CoreStrBuf folder;
    CoreStatus status;
    uint8_t *image = NULL;
    size_t size;
    if (cart == NULL || f->save_path == NULL || (is_disk(cart) && !cart->disk.written)) {
        return true;
    }
    core_strbuf_init(&folder);
    core_strbuf_append_str(&folder, core_path_parent(core_str_from_cstr(f->save_path)));
    status = plat_dir_create_all(core_strbuf_cstr(&folder), err);
    core_strbuf_fini(&folder);
    if (is_disk(cart)) {
        image = nes_fds_image(cart, &size);
    } else {
        size = nes_cart_kept_size(cart);
        image = (uint8_t *)core_alloc(size);
        nes_cart_kept(cart, image);
    }
    if (status == CORE_STATUS_OK) {
        status = plat_file_write_atomic(f->save_path, image, size, err);
    }
    core_free(image);
    return status == CORE_STATUS_OK;
}

/* A disk's save (`size` bytes) in place of its sides: false with why if it is not as many. */
static bool take_disk(NesCart *cart, const char *path, const uint8_t *data, size_t size,
                      CoreError *err)
{
    NesCart saved;
    if (size != (size_t)nes_fds_sides(cart) * NES_FDS_SIDE) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not the disk's %u sides",
                       path, size, nes_fds_sides(cart));
        return false;
    }
    if (nes_fds_open(&saved, cart->prg, cart->prg_size, data, size, err) != CORE_STATUS_OK) {
        return false;
    }
    nes_cart_close(cart);
    *cart = saved;
    return true;
}

/* The medium's save, if there is one, into its battery RAM or in place of its disk; where it
 * is kept (none for a cartridge without a battery). */
static bool load_save(Front *f, NesCart *cart, const char *base, CoreError *err)
{
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    CoreStatus status;
    bool ok = true;
    core_free(f->save_path);
    f->save_path = NULL;
    if (!is_disk(cart) && (!cart->battery || nes_cart_kept_size(cart) == 0)) {
        return true;
    }
    core_strbuf_init(&path);
    if (!save_path_of(cart, base, &path, err)) {
        core_strbuf_fini(&path);
        return false;
    }
    status = plat_file_read_all(core_strbuf_cstr(&path), &data, &size, err);
    if (status == CORE_STATUS_OK && is_disk(cart)) {
        ok = take_disk(cart, core_strbuf_cstr(&path), (const uint8_t *)data, size, err);
    } else if (status == CORE_STATUS_OK) {
        ok = nes_cart_take_kept(cart, (const uint8_t *)data, size);
        if (!ok) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR,
                           "%s: %zu bytes, not the cartridge's %zu", core_strbuf_cstr(&path),
                           size, nes_cart_kept_size(cart));
        }
    } else if (status != CORE_STATUS_NOT_FOUND) {
        ok = false;
    }
    if (ok) {
        f->save_path = core_str_dup(core_strbuf_cstr(&path));
    }
    core_free(data);
    core_strbuf_fini(&path);
    return ok;
}

/* ---- The cartridge ------------------------------------------------------------------ */

/* A disk in the RAM adapter, with the BIOS found in the ROMs' folder. */
static bool open_disk(const Front *f, NesCart *cart, const uint8_t *bytes, size_t size,
                      CoreError *err)
{
    CoreStrBuf dir;
    char *bios = NULL;
    bool ok;
    core_strbuf_init(&dir);
    ok = rom_dir(f, &dir, err) &&
         app_rom_find(core_strbuf_cstr(&dir), NES_FDS_BIOS_SIZE, nes_fds_bios, &bios, err) ==
             CORE_STATUS_OK &&
         nes_fds_open(cart, (const uint8_t *)bios, NES_FDS_BIOS_SIZE, bytes, size, err) ==
             CORE_STATUS_OK;
    core_free(bios);
    core_strbuf_fini(&dir);
    return ok;
}

bool front_open(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    NesCart cart;
    char *kept = f->save_path;
    char base[80];
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a ROM (.nes), a disk (.fds) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        if (nes_fds_is_disk(bytes, size) ? !open_disk(f, &cart, bytes, size, err)
                                         : nes_cart_open(&cart, bytes, size, err) !=
                                               CORE_STATUS_OK) {
            core_error_set(err, err->code, "%s: %s", base, err->message);
            ok = false;
        }
    }
    if (ok && !front_flush_save(f, err)) {
        nes_cart_close(&cart);
        ok = false;
    }
    if (ok) {
        f->save_path = NULL;
        if (!load_save(f, &cart, base, err)) {
            f->save_path = kept;
            nes_cart_close(&cart);
            ok = false;
        } else {
            core_free(kept);
            nes_machine_insert(f->m, &cart);
            snprintf(f->name, sizeof f->name, "%s", base);
            power_on(f);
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
    core_free(f->save_path);
    f->save_path = NULL;
    nes_machine_eject(f->m);
    f->name[0] = '\0';
    power_on(f);
    return true;
}

void front_fini(Front *f)
{
    nes_machine_destroy(f->m);
    f->m = NULL;
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    core_free(f->save_path);
    f->save_path = NULL;
}

/* The model a region's games are for, or NULL (any). */
static const NesModel *region_model(NesRegion region)
{
    static const NesModel *const MODELS[] = { &nes_model_ntsc, &nes_model_pal, NULL,
                                              &nes_model_dendy };
    return MODELS[region & 3u];
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    const NesCart *cart = nes_machine_cart(f->m);
    const NesModel *wants;
    if (cart == NULL) {
        core_strbuf_append_cstr(out, f->m->model->name);
        return;
    }
    core_strbuf_append_fmt(out, "%s (%s", f->name, cart->mapper->name);
    wants = region_model(cart->region);
    if (wants != NULL && wants->ppu != f->m->model->ppu) {
        core_strbuf_append_fmt(out, ", for %s", nes_region_name(cart->region));
    }
    core_strbuf_append_cstr(out, ")");
}

/* ---- Headless --------------------------------------------------------------------- */

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    uint32_t *pixels =
        (uint32_t *)core_alloc(sizeof(uint32_t) * NES_PICTURE_WIDTH * NES_PICTURE_HEIGHT);
    bool ok;
    front_render(f, pixels, NES_PICTURE_WIDTH);
    ok = emu_write_png(path, pixels, NES_PICTURE_WIDTH, NES_PICTURE_WIDTH, NES_PICTURE_HEIGHT);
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
    NesMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = nes_machine_now(m) + (EmuTime)(seconds * (double)m->model->master_hz);
    uint64_t start = plat_time_ns();
    while (nes_machine_now(m) < end) {
        nes_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "nes51: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "nes51: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keys ---------------------------------------------------------------------- */

#define NES_PAD_BUTTONS(gamepad, a, b, select, start, up, down, left, right)                   \
    { "a", "A", { a, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                                    \
    { "b", "B", { b, EMU_PAD(gamepad, WEST), EMU_NONE } },                                     \
    { "select", "Select", { select, EMU_PAD(gamepad, BACK), EMU_NONE } },                      \
    { "start", "Start", { start, EMU_PAD(gamepad, START), EMU_NONE } },                        \
    { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },              \
    { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } },    \
    { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } },    \
    { "right", "Right",                                                                        \
      { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } }

/* NES_PAD_A... NES_PAD_RIGHT in order; pad 2's microphone the bit after them. */
static const EmuInputButton PAD_1[] = {
    NES_PAD_BUTTONS(0, EMU_KEY(X), EMU_KEY(Z), EMU_KEY(RSHIFT), EMU_KEY(RETURN), EMU_KEY(UP),
                    EMU_KEY(DOWN), EMU_KEY(LEFT), EMU_KEY(RIGHT)),
};
static const EmuInputButton PAD_2[] = {
    NES_PAD_BUTTONS(1, EMU_KEY(KP_PERIOD), EMU_KEY(KP_0), EMU_KEY(KP_PLUS), EMU_KEY(KP_ENTER),
                    EMU_KEY(KP_8), EMU_KEY(KP_2), EMU_KEY(KP_4), EMU_KEY(KP_6)),
    { "microphone", "Microphone", { EMU_KEY(M), EMU_NONE, EMU_NONE } },
};

#define MICROPHONE (1u << 8)

const EmuController NES_CONTROLLERS[NES_CONTROLLER_COUNT] = {
    { "pad1", "Pad 1", PAD_1, (int)CORE_ARRAY_COUNT(PAD_1) },
    { "pad2", "Pad 2", PAD_2, (int)CORE_ARRAY_COUNT(PAD_2) },
};

/* What a pad holds (EmuInputSetFn), into its port. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (f->m == NULL) {
        return;   /* applied when the machine is switched on */
    }
    nes_machine_set_pad(f->m, (unsigned)controller, (uint8_t)held);
    if (controller == NES_PAD_2) {
        nes_machine_set_microphone(f->m, (held & MICROPHONE) != 0);
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    emu_input_key(f->controllers, scancode, down);
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = nes_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    nes_ppu_picture_rgb(&f->m->ppu, pixels, stride);
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    nes_machine_start(f->m);   /* at the reset vector */
    f->debug = nes_debug_create(f->m);
    f->server = emu_debug_start(nes_debug_target(f->debug), &f->o->common, "nes51",
                                f->o->entry, NULL, NULL, f->name[0] != '\0' ? f->name : "NES",
                                NES_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    nes_debug_destroy(f->debug);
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
    return nes_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return nes_machine_picture_at(((Front *)user)->m);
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
    pixels = rdp_screen_back(screen, NES_PICTURE_WIDTH, NES_PICTURE_HEIGHT);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = NES_PICTURE_WIDTH;
        frame.height = NES_PICTURE_HEIGHT;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "nes51");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the PPU's line 240 */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->model->master_hz, nes_machine_frame_ticks(f->m),
                  nes_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
