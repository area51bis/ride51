/*
 * apps/ride-md/app/run.c - The Mega Drive emulator's machine and its running (see
 * ride_md.h).
 */
#include "ride_md.h"

#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- Settings (D-135) ------------------------------------------------------------------ */

const char *const MD_SETTING_IDS[MD_SETTING_COUNT] = { "machine", "tmss", "pad1", "pad2" };

static const char *model_id(int i)
{
    const MdModel *model = md_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

static const EmuValues MD_VALUES[1] = { { "models", model_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-md", MD_VALUES, 1, error) &&
           emu_ui_require(ui, MD_SETTING_IDS, MD_SETTING_COUNT, error);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, MD_SETTING_IDS[which]);
}

/* ---- The controllers (D-112) -------------------------------------------------------- */

/* A pad's buttons, their bits MD_PAD_UP... MD_PAD_MODE in order; by default pad 1 on the
 * arrows and BlastEm's keys, each pad on its gamepad (BlastEm's buttons). */
#define MD_PAD_BUTTONS(gamepad, up, down, left, right, a, b, c, start, x, y, z, mode)          \
    {                                                                                          \
        { "up", "Up", { up, EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } },          \
        { "down", "Down", { down, EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } },\
        { "left", "Left", { left, EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } },\
        { "right", "Right",                                                                    \
          { right, EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },             \
        { "a", "A", { a, EMU_PAD(gamepad, SOUTH), EMU_NONE } },                                \
        { "b", "B", { b, EMU_PAD(gamepad, EAST), EMU_NONE } },                                 \
        { "c", "C", { c, EMU_PAD(gamepad, RIGHT_SHOULDER), EMU_NONE } },                       \
        { "start", "Start", { start, EMU_PAD(gamepad, START), EMU_NONE } },                    \
        { "x", "X", { x, EMU_PAD(gamepad, WEST), EMU_NONE } },                                 \
        { "y", "Y", { y, EMU_PAD(gamepad, NORTH), EMU_NONE } },                                \
        { "z", "Z", { z, EMU_PAD(gamepad, LEFT_SHOULDER), EMU_NONE } },                        \
        { "mode", "Mode", { mode, EMU_PAD(gamepad, BACK), EMU_NONE } },                        \
    }

static const EmuInputButton PAD1[] = MD_PAD_BUTTONS(0, EMU_KEY(UP), EMU_KEY(DOWN),
                                                    EMU_KEY(LEFT), EMU_KEY(RIGHT), EMU_KEY(A),
                                                    EMU_KEY(S), EMU_KEY(D), EMU_KEY(RETURN),
                                                    EMU_KEY(Q), EMU_KEY(W), EMU_KEY(E),
                                                    EMU_KEY(F));
static const EmuInputButton PAD2[] = MD_PAD_BUTTONS(1, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);
static const EmuInputButton PAD3[] = MD_PAD_BUTTONS(2, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);
static const EmuInputButton PAD4[] = MD_PAD_BUTTONS(3, EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE,
                                                    EMU_NONE, EMU_NONE, EMU_NONE, EMU_NONE);

const EmuController MD_CONTROLLERS[MD_PADS] = {
    { "pad1", "Pad 1", PAD1, (int)CORE_ARRAY_COUNT(PAD1) },
    { "pad2", "Pad 2", PAD2, (int)CORE_ARRAY_COUNT(PAD2) },
    { "pad3", "Pad 3", PAD3, (int)CORE_ARRAY_COUNT(PAD3) },   /* the J-Cart's */
    { "pad4", "Pad 4", PAD4, (int)CORE_ARRAY_COUNT(PAD4) },
};

/* What a pad holds (EmuInputSetFn). */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    f->pad[controller] = (uint16_t)held;
    if (f->m != NULL) {
        md_machine_set_pad(f->m, (unsigned)controller, held);
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    emu_input_key(f->controllers, scancode, down);
}

/* The J-Cart's pads taken while its cartridge is in. */
static void enable_jcart(Front *f)
{
    bool on = f->m != NULL && f->m->cart.jcart;
    emu_input_enable(f->controllers, 2, on);
    emu_input_enable(f->controllers, 3, on);
}

void front_set_pad_type(Front *f, unsigned port, MdPadType type)
{
    f->pad_type[port] = type;
    emu_input_enable(f->controllers, (int)port, type != MD_PAD_NONE);
    md_machine_set_pad_type(f->m, port, type);
}

/* ---- The machine ------------------------------------------------------------------------ */

void front_init(Front *f, const Options *o)
{
    unsigned port;
    memset(f, 0, sizeof *f);
    f->o = o;
    f->tmss = emu_ui_value(&o->ui, MD_SETTING_IDS[MD_SET_TMSS]) != 0;
    f->controllers = emu_input_create("ride-md", MD_CONTROLLERS, (int)MD_PADS, controller_set,
                                      f);
    for (port = 0; port < MD_PORT_PADS; port++) {
        f->pad_type[port] = (MdPadType)emu_ui_value(&o->ui, MD_SETTING_IDS[MD_SET_PAD1 + port]);
        emu_input_enable(f->controllers, (int)port, f->pad_type[port] != MD_PAD_NONE);
    }
    enable_jcart(f);
}

/* The TMSS's ROM from the ROMs' folder (NULL when it is not there: the cartridge starts at
 * once). */
static char *tmss_rom(const Front *f)
{
    CoreStrBuf dir;
    char *rom = NULL;
    core_strbuf_init(&dir);
    if (app_rom_dir(f->o->rom_dir, "ride-md", &dir, NULL) == CORE_STATUS_OK &&
        app_rom_find(core_strbuf_cstr(&dir), MD_TMSS_SIZE, md_tmss_roms, &rom, NULL) !=
            CORE_STATUS_OK) {
        rom = NULL;
    }
    core_strbuf_fini(&dir);
    return rom;
}

void front_make_machine(Front *f, const MdModel *model)
{
    MdMachine *m = md_machine_create(model);
    unsigned port;
    if (f->tmss) {
        char *rom = tmss_rom(f);
        md_machine_set_tmss(m, true, (const uint8_t *)rom, rom != NULL ? MD_TMSS_SIZE : 0);
        core_free(rom);
    }
    for (port = 0; port < MD_PADS; port++) {
        if (port < MD_PORT_PADS) {
            md_machine_set_pad_type(m, port, f->pad_type[port]);
        }
        md_machine_set_pad(m, port, f->pad[port]);
    }
    if (f->m != NULL) {
        md_machine_take_cart(m, f->m);
        md_machine_destroy(f->m);
    }
    f->m = m;
    f->pictures = 0;
    enable_jcart(f);
}

/* ---- Files -------------------------------------------------------------------------- */

static const char *const PATTERNS[] = { "*.md", "*.bin", "*.gen", "*.smd" };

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
    const MdCart *cart = &f->m->cart;
    if (cart->rom == NULL || f->save_path == NULL) {
        return true;
    }
    return emu_save_write(f->save_path, cart->sram, cart->sram_size, err);
}

static void forget_save(Front *f)
{
    core_free(f->save_path);
    f->save_path = NULL;
}

/* The cartridge's save (config/ride-md/saves/NAME.srm), if there is one, into its SRAM;
 * where it is kept (none without a battery). */
static bool load_save(Front *f, MdCart *cart, const char *base, CoreError *err)
{
    CoreStrBuf path;
    bool ok, found;
    if (!cart->battery) {
        return true;
    }
    core_strbuf_init(&path);
    ok = emu_save_path("ride-md", base, ".srm", &path, err) &&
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
    MdCart cart;
    char *kept = f->save_path;
    char base[80];
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a ROM (.md, .bin, .gen, .smd) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        if (md_cart_load(&cart, bytes, size, err) != CORE_STATUS_OK) {
            core_error_set(err, err->code, "%s: %s", base, err->message);
            ok = false;
        }
    }
    if (ok && !front_flush_save(f, err)) {
        md_cart_free(&cart);
        ok = false;
    }
    if (ok) {
        f->save_path = NULL;
        if (!load_save(f, &cart, base, err)) {
            f->save_path = kept;
            md_cart_free(&cart);
            ok = false;
        } else {
            core_free(kept);
            md_machine_insert_cart(f->m, &cart);
            enable_jcart(f);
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
    md_machine_eject(f->m);
    enable_jcart(f);
    f->name[0] = '\0';
    return true;
}

void front_fini(Front *f)
{
    md_machine_destroy(f->m);
    f->m = NULL;
    forget_save(f);
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    static const struct { unsigned region; const char *name; } REGIONS[] = {
        { MD_REGION_JAPAN, "Japan" }, { MD_REGION_AMERICAS, "Americas" },
        { MD_REGION_EUROPE, "Europe" },
    };
    const MdCart *cart = &f->m->cart;
    const char *sep = ", for ";
    unsigned i;
    if (cart->rom == NULL) {
        core_strbuf_append_cstr(out, f->m->model->name);
        return;
    }
    core_strbuf_append_fmt(out, "%s (%s", f->name, cart->title[0] != '\0' ? cart->title : "?");
    if (cart->regions != 0 && !(cart->regions & f->m->model->region)) {
        for (i = 0; i < CORE_ARRAY_COUNT(REGIONS); i++) {
            if (cart->regions & REGIONS[i].region) {
                core_strbuf_append_fmt(out, "%s%s", sep, REGIONS[i].name);
                sep = ", ";
            }
        }
    }
    core_strbuf_append_cstr(out, ")");
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = md_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

int front_picture_height(const Front *f)
{
    return (int)f->m->vdp.picture_height;
}

int front_picture_width(const Front *f)
{
    const MdVdp *v = &f->m->vdp;
    unsigned row;
    for (row = 0; row < v->picture_height; row++) {
        if (v->row_width[row] == MD_PICTURE_WIDTH) {
            return MD_PICTURE_WIDTH;
        }
    }
    return 256;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    const MdVdp *v = &f->m->vdp;
    unsigned width = (unsigned)front_picture_width(f), row, x;
    for (row = 0; row < v->picture_height; row++) {
        const uint32_t *in = v->picture + row * MD_PICTURE_WIDTH;
        uint32_t *out = pixels + (size_t)row * (size_t)stride;
        unsigned from = v->row_width[row] != 0 ? v->row_width[row] : width;
        for (x = 0; x < width; x++) {
            out[x] = in[x * from / width];
        }
    }
}

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    int width = front_picture_width(f), height = front_picture_height(f);
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * (size_t)width *
                                              (size_t)height);
    bool ok;
    front_render(f, pixels, width);
    ok = emu_write_png(path, pixels, width, width, height);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

/* ---- Headless --------------------------------------------------------------------- */

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    CoreStrBuf text;
    MdMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = md_machine_now(m) + (EmuTime)(seconds * (double)m->model->master_hz);
    uint64_t start = plat_time_ns();
    while (md_machine_now(m) < end) {
        md_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "ride-md: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-md: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    md_machine_start(f->m);   /* at the reset vector */
    f->debug = md_debug_create(f->m);
    f->server = emu_debug_start(md_debug_target(f->debug), &f->o->common, "ride-md",
                                f->o->entry, NULL, NULL,
                                f->name[0] != '\0' ? f->name : "Mega Drive", MD_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    md_debug_destroy(f->debug);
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
    return md_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return md_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    RdpScreenFrame frame;
    uint32_t *pixels;
    int width = front_picture_width(f), height = front_picture_height(f);
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, (unsigned)width, (unsigned)height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = (unsigned)width;
        frame.height = (unsigned)height;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-md");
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
    emu_pace_init(&pace, f->m->model->master_hz, md_machine_frame_ticks(f->m),
                  md_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
