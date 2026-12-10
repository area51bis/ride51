/*
 * apps/sms51/app/run.c - The Master System emulator's machine and its
 * running (see sms51.h).
 */
#include "sms51.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/common/emu_rom.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- The machine ------------------------------------------------------------- */

/* What a controller holds (EmuInputSetFn): a pad's bits, or Pause pressed. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (controller < (int)SMS_PADS) {
        f->pad[controller] = (uint8_t)held;
        if (f->m != NULL) {
            sms_machine_set_pad(f->m, (unsigned)controller, f->pad[controller]);
        }
    } else {
        if (held != 0 && !f->pause_held && f->m != NULL) {
            sms_machine_pause(f->m);   /* as the button goes down */
        }
        f->pause_held = held != 0;
    }
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->phaser = o->phaser;
    f->controllers = emu_input_create("sms51", SMS_CONTROLLERS, SMS_CONTROLLER_COUNT,
                                controller_set, f);
    if (f->phaser >= 0) {
        emu_input_enable(f->controllers, f->phaser, false);
    }
}

/* Switched on again (a medium in or out, another model): the pads as they are held. */
static void power_on(Front *f)
{
    unsigned port;
    sms_machine_power_on(f->m);
    for (port = 0; port < SMS_PADS; port++) {
        sms_machine_set_pad(f->m, port, f->pad[port]);
    }
}

/* ---- The BIOS ----------------------------------------------------------------------- */

/* Where the BIOSes are: --rom-dir or config/sms51/roms. */
static bool rom_dir(const Front *f, CoreStrBuf *dir, CoreError *err)
{
    if (f->o->rom_dir != NULL) {
        core_strbuf_append_cstr(dir, f->o->rom_dir);
        return true;
    }
    if (app_dir(APP_DIR_CONFIG, "sms51", dir, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(dir, CORE_STR_LIT("roms"));
    return true;
}

/* The search for a model's BIOS: the folder, the model, the first name found. */
typedef struct BiosSearch {
    const char     *dir;
    const SmsModel *model;
    CoreStrBuf      best;      /* the first file by name that is one of the model's */
} BiosSearch;

static bool bios_candidate(const char *name, bool is_dir, void *user)
{
    BiosSearch *search = (BiosSearch *)user;
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    char sha1[EMU_SHA1_HEX];
    if (is_dir || (search->best.len > 0 && strcmp(name, core_strbuf_cstr(&search->best)) >= 0)) {
        return true;
    }
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, search->dir);
    core_path_append(&path, core_str_from_cstr(name));
    if (plat_file_read_all(core_strbuf_cstr(&path), &data, &size, NULL) == CORE_STATUS_OK &&
        size <= SMS_BIOS_MAX && emu_rom_listed(search->model->bios, (const uint8_t *)data, size,
                                               sha1)) {
        core_strbuf_clear(&search->best);
        core_strbuf_append_cstr(&search->best, name);
    }
    core_free(data);
    core_strbuf_fini(&path);
    return true;
}

/* The model's BIOS opened into `cart`. */
static bool open_bios(Front *f, const SmsModel *model, SmsCart *cart, CoreError *err)
{
    BiosSearch search;
    CoreStrBuf dir, path;
    char *data = NULL;
    size_t size = 0;
    bool ok = false;
    core_strbuf_init(&dir);
    core_strbuf_init(&path);
    core_strbuf_init(&search.best);
    if (rom_dir(f, &dir, err)) {
        search.dir = core_strbuf_cstr(&dir);
        search.model = model;
        plat_dir_list(search.dir, bios_candidate, &search, NULL);
        if (search.best.len == 0) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "no BIOS of the %s in %s (MAME's dumps)",
                           model->name, search.dir);
        } else {
            core_strbuf_append_cstr(&path, search.dir);
            core_path_append(&path, core_strbuf_view(&search.best));
            ok = plat_file_read_all(core_strbuf_cstr(&path), &data, &size, err) ==
                     CORE_STATUS_OK &&
                 sms_cart_open(cart, (const uint8_t *)data, size,
                               size > SMS_PLAIN_MAX ? SMS_MAPPER_SEGA : SMS_MAPPER_NONE, false,
                               err) == CORE_STATUS_OK;
        }
    }
    core_free(data);
    core_strbuf_fini(&search.best);
    core_strbuf_fini(&path);
    core_strbuf_fini(&dir);
    return ok;
}

/* ---- The machine -------------------------------------------------------------------- */

bool front_make_machine(Front *f, const SmsModel *model, CoreError *err)
{
    SmsMachine *m;
    SmsCart bios;
    unsigned i;
    if (f->bios && !open_bios(f, model, &bios, err)) {
        return false;
    }
    m = sms_machine_create(model);
    if (f->bios) {
        sms_machine_insert(m, SMS_BIOS, &bios);
    }
    if (f->m != NULL) {
        for (i = 0; i < SMS_BIOS; i++) {
            if (f->m->media[i].rom != NULL && !sms_machine_insert(m, (SmsMedium)i,
                                                                  &f->m->media[i])) {
                f->name[i][0] = '\0';   /* a card: the model has no slot */
            }
        }
    }
    sms_machine_destroy(f->m);
    f->m = m;
    f->pictures = 0;
    sms_machine_set_phaser(m, f->phaser);
    power_on(f);
    return true;
}

/* ---- Files -------------------------------------------------------------------------- */

/* .bin is many machines' (the Mega Drive's above all): one is taken with a Master System's
 * header only (front_open) */
static const char *const PATTERNS[] = { "*.sms", "*.bin" };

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

/* ---- The cartridge's RAM ------------------------------------------------------------- */

/* config/sms51/saves/NAME.sav of the ROM's file name `base`. */
static bool save_path_of(const char *base, CoreStrBuf *out, CoreError *err)
{
    CoreStr name = core_str_from_cstr(base);
    CoreStr ext = core_path_extension(name);
    if (app_dir(APP_DIR_CONFIG, "sms51", out, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, CORE_STR_LIT("saves"));
    core_path_append(out, core_str_make(name.ptr, name.len - (ext.len > 0 ? ext.len + 1u : 0u)));
    core_strbuf_append_cstr(out, ".sav");
    return true;
}

bool front_flush_save(Front *f, CoreError *err)
{
    SmsCart *cart = &f->m->media[SMS_CARTRIDGE];
    CoreStrBuf folder;
    CoreStatus status;
    if (cart->rom == NULL || !cart->ram_used || f->save_path == NULL) {
        return true;
    }
    core_strbuf_init(&folder);
    core_strbuf_append_str(&folder, core_path_parent(core_str_from_cstr(f->save_path)));
    status = plat_dir_create_all(core_strbuf_cstr(&folder), err);
    core_strbuf_fini(&folder);
    return status == CORE_STATUS_OK &&
           plat_file_write_atomic(f->save_path, sms_cart_ram(cart),
                                  sms_mappers[cart->mapper].ram_size, err) == CORE_STATUS_OK;
}

/* The cartridge's save, if there is one, into its RAM; where it is kept (none without RAM). */
static bool load_save(Front *f, SmsCart *cart, const char *base, CoreError *err)
{
    size_t expected = sms_mappers[cart->mapper].ram_size;
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    CoreStatus status;
    bool ok = true;
    core_free(f->save_path);
    f->save_path = NULL;
    if (expected == 0) {
        return true;
    }
    core_strbuf_init(&path);
    if (!save_path_of(base, &path, err)) {
        core_strbuf_fini(&path);
        return false;
    }
    status = plat_file_read_all(core_strbuf_cstr(&path), &data, &size, err);
    if (status == CORE_STATUS_OK && size != expected) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not the %s mapper's %zu",
                       core_strbuf_cstr(&path), size, sms_mappers[cart->mapper].label, expected);
        ok = false;
    } else if (status == CORE_STATUS_OK) {
        memcpy(sms_cart_ram(cart), data, size);
        cart->ram_used = true;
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

/* ---- Media -------------------------------------------------------------------------- */

/* A ROM into `medium` (a cartridge's RAM from its save, the one there before kept): the
 * machine switched on again. */
static bool medium_bytes(Front *f, SmsMedium medium, const char *base, const uint8_t *bytes,
                         size_t size, SmsMapper mapper, CoreError *err)
{
    SmsCart cart;
    char *kept = f->save_path;
    if (medium == SMS_CARD && !f->m->model->card_slot) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s has no card slot",
                       f->m->model->name);
        return false;
    }
    if (sms_cart_open(&cart, bytes, size, mapper, medium == SMS_CARD, err) != CORE_STATUS_OK) {
        return false;
    }
    if (medium == SMS_CARTRIDGE) {
        if (!front_flush_save(f, err)) {
            sms_cart_close(&cart);
            return false;
        }
        f->save_path = NULL;
        if (!load_save(f, &cart, base, err)) {
            f->save_path = kept;
            sms_cart_close(&cart);
            return false;
        }
        core_free(kept);
    }
    sms_machine_insert(f->m, medium, &cart);
    snprintf(f->name[medium], sizeof f->name[medium], "%s", base);
    power_on(f);
    return true;
}

/* A Master System's header in `bytes` (a copier's 512 bytes skipped, as sms_cart_open does) */
static bool has_header(const uint8_t *bytes, size_t size)
{
    SmsCart cart;
    CoreError err;
    unsigned region;
    bool checksum, found;
    if (sms_cart_open(&cart, bytes, size, SMS_MAPPER_SEGA, false, &err) != CORE_STATUS_OK) {
        return true;   /* medium_bytes says why */
    }
    found = sms_cart_header(&cart, &region, &checksum);
    sms_cart_close(&cart);
    return found;
}

bool front_open(Front *f, SmsMedium medium, const char *path, const char *entry,
                SmsMapper mapper, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, ok;
    core_strbuf_init(&name);
    ok = emu_read_file(path, entry, front_openable, &bytes, &size, &name, &archived, err);
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a ROM (.sms, .bin) or a ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok && core_path_match(CORE_STR_LIT("*.bin"), core_path_filename(core_strbuf_view(&name)),
                              true) && !has_header(bytes, size)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a Master System ROM (no \"TMR SEGA\" header)",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        char base[80];
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        ok = medium_bytes(f, medium, base, bytes, size, mapper, err);
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_eject(Front *f, SmsMedium medium, CoreError *err)
{
    if (medium == SMS_CARTRIDGE) {
        if (!front_flush_save(f, err)) {
            return false;
        }
        core_free(f->save_path);
        f->save_path = NULL;
    }
    sms_machine_eject(f->m, medium);
    f->name[medium][0] = '\0';
    power_on(f);
    return true;
}

void front_fini(Front *f)
{
    emu_input_destroy(f->controllers);
    f->controllers = NULL;
    sms_machine_destroy(f->m);
    f->m = NULL;
    core_free(f->save_path);
    f->save_path = NULL;
}

bool front_set_mapper(Front *f, SmsMapper mapper, CoreError *err)
{
    const SmsCart *old = sms_machine_medium(f->m, SMS_CARTRIDGE);
    char base[80];
    if (old == NULL) {
        return true;
    }
    snprintf(base, sizeof base, "%s", f->name[SMS_CARTRIDGE]);   /* medium_bytes writes it */
    return medium_bytes(f, SMS_CARTRIDGE, base, old->rom, old->size, mapper, err);
}

void front_describe(const Front *f, CoreStrBuf *out)
{
    const SmsCart *cart = sms_machine_medium(f->m, SMS_CARTRIDGE);
    const SmsCart *card = sms_machine_medium(f->m, SMS_CARD);
    if (cart != NULL) {
        core_strbuf_append_fmt(out, "%s (%s%s)", f->name[SMS_CARTRIDGE],
                               sms_mappers[cart->mapper].label, cart->guessed ? ", guessed" : "");
    }
    if (card != NULL) {
        core_strbuf_append_fmt(out, "%s%s (card)", cart != NULL ? ", " : "", f->name[SMS_CARD]);
    }
    if (cart == NULL && card == NULL) {
        core_strbuf_append_cstr(out, f->m->model->name);
    }
}

/* ---- Headless ----------------------------------------------------------------- */

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    unsigned height = sms_machine_picture_height(f->m);
    uint32_t *pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * TMS_PICTURE_WIDTH * height);
    bool ok;
    front_render(f, pixels, TMS_PICTURE_WIDTH);
    ok = emu_write_png(path, pixels, TMS_PICTURE_WIDTH, TMS_PICTURE_WIDTH, (int)height);
    core_free(pixels);
    if (!ok) {
        core_error_set(err, CORE_STATUS_IO_ERROR, "%s: the picture could not be saved", path);
    }
    return ok;
}

/* What is in: the title's text and, for a cartridge, its header's region and checksum. */
static void print_media(const Front *f)
{
    const SmsCart *cart = sms_machine_medium(f->m, SMS_CARTRIDGE);
    CoreStrBuf text;
    unsigned region;
    bool checksum_ok;
    core_strbuf_init(&text);
    front_describe(f, &text);
    puts(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    if (cart != NULL && sms_cart_header(cart, &region, &checksum_ok)) {
        printf("header: region %u, checksum %s\n", region, checksum_ok ? "right" : "wrong");
    }
}

int run_headless(Front *f)
{
    const EmuOptions *c = &f->o->common;
    CoreError err;
    SmsMachine *m = f->m;
    double seconds = c->screenshot != NULL ? c->screenshot_at : f->o->seconds;
    EmuTime end = sms_machine_now(m) + (EmuTime)(seconds * (double)m->model->cpu_hz);
    uint64_t start = plat_time_ns();
    while (sms_machine_now(m) < end) {
        sms_machine_run_frame(m);
        if ((double)(plat_time_ns() - start) / 1e9 > c->timeout) {
            fprintf(stderr, "sms51: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_media(f);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "sms51: %s\n", err.message);
        return EMU_EXIT_FAILED;
    }
    return 0;
}

/* ---- The keys ---------------------------------------------------------------------- */

/* The pads' keys: pad 1 Gearsystem's, pad 2 the keypad's. */
#define SMS_PAD_BUTTONS(gamepad, up, down, left, right, b1, b2)                                \
    {                                                                                          \
        { "up", "Up", { EMU_KEY(up), EMU_PAD(gamepad, DPAD_UP), EMU_PAD(gamepad, LEFT_UP) } }, \
        { "down", "Down",                                                                      \
          { EMU_KEY(down), EMU_PAD(gamepad, DPAD_DOWN), EMU_PAD(gamepad, LEFT_DOWN) } },       \
        { "left", "Left",                                                                      \
          { EMU_KEY(left), EMU_PAD(gamepad, DPAD_LEFT), EMU_PAD(gamepad, LEFT_LEFT) } },       \
        { "right", "Right",                                                                    \
          { EMU_KEY(right), EMU_PAD(gamepad, DPAD_RIGHT), EMU_PAD(gamepad, LEFT_RIGHT) } },    \
        { "button1", "Button 1", { EMU_KEY(b1), EMU_PAD(gamepad, SOUTH), EMU_NONE } },        \
        { "button2", "Button 2", { EMU_KEY(b2), EMU_PAD(gamepad, EAST), EMU_NONE } },         \
    }

/* Their bits are SMS_PAD_UP... SMS_PAD_2, in order. */
static const EmuInputButton PAD1[] = SMS_PAD_BUTTONS(0, UP, DOWN, LEFT, RIGHT, Z, X);
static const EmuInputButton PAD2[] = SMS_PAD_BUTTONS(1, KP_8, KP_2, KP_4, KP_6, KP_0, KP_PERIOD);
static const EmuInputButton CONSOLE[] = {
    { "pause", "Pause", { EMU_KEY(RETURN), EMU_PAD(0, START), EMU_PAD(1, START) } },
};

const EmuController SMS_CONTROLLERS[SMS_CONTROLLER_COUNT] = {
    { "pad1", "Pad 1", PAD1, (int)CORE_ARRAY_COUNT(PAD1) },
    { "pad2", "Pad 2", PAD2, (int)CORE_ARRAY_COUNT(PAD2) },
    { "console", "Console", CONSOLE, (int)CORE_ARRAY_COUNT(CONSOLE) },
};

void front_key(Front *f, unsigned scancode, bool down)
{
    emu_input_key(f->controllers, scancode, down);
}

/* ---- The Light Phaser ---------------------------------------------------------------- */

void front_set_phaser(Front *f, int port)
{
    int pad;
    f->phaser = port;
    for (pad = 0; pad < (int)SMS_PADS; pad++) {
        emu_input_enable(f->controllers, pad, false);   /* nothing held */
        emu_input_enable(f->controllers, pad, pad != port);
    }
    sms_machine_set_phaser(f->m, port);
}

void front_point(Front *f, int x, int y)
{
    if (f->phaser >= 0) {
        sms_machine_aim_phaser(f->m, x, y);
    }
}

void front_buttons(Front *f, unsigned buttons)
{
    if (f->phaser >= 0) {
        f->pad[f->phaser] = (buttons & 1u) ? SMS_PAD_1 : 0u;
        sms_machine_set_pad(f->m, (unsigned)f->phaser, f->pad[f->phaser]);
    }
}

/* ---- The picture ---------------------------------------------------------------------- */

bool front_picture_due(Front *f)
{
    uint64_t pictures = sms_machine_pictures(f->m);
    bool due = pictures != f->pictures;
    f->pictures = pictures;
    return due;
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    tms_picture_rgb(&f->m->vdp, pixels, stride);
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    const char *module = f->name[SMS_CARTRIDGE][0] != '\0' ? f->name[SMS_CARTRIDGE]
                         : f->name[SMS_CARD][0] != '\0'    ? f->name[SMS_CARD]
                                                           : "BIOS";
    f->debug = sms_debug_create(f->m);
    f->server = emu_debug_start(sms_debug_target(f->debug), &f->o->common, "sms51",
                                f->o->entry, NULL, NULL, module, SMS_SPACE_MEMORY);
    return f->server != NULL;
}

void debug_end(Front *f)
{
    rdp_server_destroy(f->server);
    f->server = NULL;
    sms_debug_destroy(f->debug);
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
    return sms_machine_now(((Front *)user)->m);
}

static EmuTime machine_picture_at(void *user)
{
    return sms_machine_picture_at(((Front *)user)->m);
}

static bool machine_draw(void *user, RdpScreenWriter *screen, bool now)
{
    Front *f = (Front *)user;
    unsigned height = sms_machine_picture_height(f->m);
    RdpScreenFrame frame;
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, TMS_PICTURE_WIDTH, height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = TMS_PICTURE_WIDTH;
        frame.height = height;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "sms51");
    EmuScreenMachine machine;
    EmuPace pace;
    if (screen == NULL) {
        return false;
    }
    machine.user = f;
    machine.now = machine_now;
    machine.draw = machine_draw;
    machine.picture_at = machine_picture_at;   /* its pictures end at the VDP's frame */
    machine.input = f->controllers;
    rdp_server_set_input(f->server, front_input, f);
    emu_pace_init(&pace, f->m->model->cpu_hz, sms_machine_frame_tstates(f->m),
                  sms_machine_now(f->m));
    emu_screen_run(screen, f->server, &pace, &machine, f->o->common.unlimited);
    emu_screen_close(screen);
    return true;
}
