/*
 * apps/ride-sms/app/run.c - The Master System emulator's machine and its
 * running (see ride_sms.h).
 */
#include "ride_sms.h"

#include "app/dirs.h"
#include "app/roms.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/common/emu_rom.h"
#include "font/faces.h"
#include "plat/fs.h"
#include "plat/keys.h"
#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* ---- The machine ------------------------------------------------------------- */

/* What a controller holds (EmuInputSetFn): a pad's bits, or Pause (Start) pressed. */
static void controller_set(void *user, int controller, uint32_t held)
{
    Front *f = (Front *)user;
    if (controller < (int)SMS_PADS) {
        f->pad[controller] = (uint8_t)held;
        if (f->m != NULL) {
            sms_machine_set_pad(f->m, (unsigned)controller, f->pad[controller]);
        }
    } else if (controller >= SMS_CONTROLLER_KEYPAD1) {
        unsigned n = (unsigned)(controller - SMS_CONTROLLER_KEYPAD1);
        f->keypad[n] = (uint16_t)held;
        if (f->m != NULL) {
            sms_machine_set_keypad(f->m, n, f->keypad[n]);
        }
    } else if (f->m != NULL) {
        sms_machine_set_pause(f->m, held != 0);
    }
}

/* ---- Settings (D-135) ---- */

const char *const SMS_SETTING_IDS[SMS_SETTING_COUNT] = {
    "machine", "bios", "phaser", "joystick", "sgm", "mapper",
};

static const char *model_id(int i)
{
    const SmsModel *model = sms_model_at((unsigned)i);
    return model != NULL ? model->id : NULL;
}

/* auto (guessed), then the mappers */
static const char *mapper_id(int i)
{
    return i == 0 ? "auto" : i <= SMS_MAPPER_COUNT ? sms_mappers[i - 1].id : NULL;
}

const EmuValues SMS_VALUES[2] = { { "models", model_id }, { "mappers", mapper_id } };

bool front_load_ui(EmuUi *ui, CoreError *error)
{
    return emu_ui_load(ui, "ride-sms", SMS_VALUES, 2, error) &&
           emu_ui_require(ui, SMS_SETTING_IDS, SMS_SETTING_COUNT, error);
}

int front_setting(const Options *o, int which)
{
    return emu_ui_value(&o->ui, SMS_SETTING_IDS[which]);
}

const char *front_setting_id(const Options *o, int which)
{
    return emu_ui_value_id(&o->ui, SMS_SETTING_IDS[which]);
}

SmsMapper front_mapper_of(const char *value)
{
    int i = 0;
    while (mapper_id(i) != NULL && strcmp(mapper_id(i), value) != 0) {
        i++;
    }
    return i == 0 || mapper_id(i) == NULL ? SMS_MAPPER_GUESS : (SmsMapper)(i - 1);
}

const char *front_mapper_id(SmsMapper mapper)
{
    return mapper_id(mapper == SMS_MAPPER_GUESS ? 0 : (int)mapper + 1);
}

void front_init(Front *f, const Options *o)
{
    memset(f, 0, sizeof *f);
    f->o = o;
    f->phaser = front_setting(o, SMS_SET_PHASER) - 1;
    f->joystick = front_setting(o, SMS_SET_JOYSTICK) != 0;
    f->sgm = front_setting(o, SMS_SET_SGM) != 0;
    f->bios = front_setting(o, SMS_SET_BIOS) != 0;
    f->controllers = emu_input_create("ride-sms", SMS_CONTROLLERS, SMS_CONTROLLER_COUNT,
                                controller_set, f);
    if (f->phaser >= 0) {
        emu_input_enable(f->controllers, f->phaser, false);
    }
}

/* Switched on again (a medium in or out, another model): the pads and keypads as they are
 * held. */
static void power_on(Front *f)
{
    unsigned port;
    sms_machine_power_on(f->m);
    for (port = 0; port < SMS_PADS; port++) {
        sms_machine_set_pad(f->m, port, f->pad[port]);
        sms_machine_set_keypad(f->m, port, f->keypad[port]);
    }
}

/* ---- The BIOS ----------------------------------------------------------------------- */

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
    if (app_rom_dir(f->o->rom_dir, "ride-sms", &dir, err) == CORE_STATUS_OK) {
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

/* Our ColecoVision boot's characters (sms_machine_set_boot_font): the project's 8x8 font's
 * 32-126, 127 blank. */
static bool boot_font(uint8_t *rows, CoreError *err)
{
    unsigned c;
    if (app_fonts_load(err) != CORE_STATUS_OK) {
        return false;
    }
    memset(rows, 0, SMS_BOOT_FONT);
    for (c = 32; c < 127; c++) {
        font_face_glyph(FONT_8X8, c, rows + (c - 32u) * FONT_8X8_HEIGHT);
    }
    return true;
}

bool front_make_machine(Front *f, const SmsModel *model, CoreError *err)
{
    SmsMachine *m;
    SmsCart bios;
    bool coleco = sms_model_is_coleco(model);   /* its BIOS always looked for */
    bool booted = (f->bios || coleco) && model->bios[0] != '\0';   /* a model without one starts
                                                                     * as ever */
    uint8_t font[SMS_BOOT_FONT];
    unsigned i;
    if (booted && !open_bios(f, model, &bios, err)) {
        if (!coleco) {
            return false;
        }
        booted = false;   /* our boot, without it */
    }
    if (coleco && !booted && !boot_font(font, err)) {
        return false;
    }
    m = sms_machine_create(model);
    if (booted) {
        sms_machine_insert(m, SMS_BIOS, &bios);
    } else if (coleco) {
        sms_machine_set_boot_font(m, font);
    }
    if (f->m != NULL) {
        for (i = 0; i < SMS_BIOS; i++) {
            if (f->m->media[i].rom != NULL && !sms_machine_insert(m, (SmsMedium)i,
                                                                  &f->m->media[i])) {
                f->name[i][0] = '\0';   /* a card: the model has no slot */
            }
        }
    }
    if (f->m != NULL) {
        sms_machine_move_tape(m, f->m);
    }
    sms_machine_destroy(f->m);
    f->m = m;
    f->pictures = 0;
    sms_machine_set_phaser(m, f->phaser);
    sms_machine_set_sgm(m, f->sgm);
    front_set_joystick(f, f->joystick);
    power_on(f);
    return true;
}

void front_set_sgm(Front *f, bool on)
{
    f->sgm = on;
    sms_machine_set_sgm(f->m, on);
    power_on(f);
}

/* ---- Files -------------------------------------------------------------------------- */

/* The files' names: the ROMs and the machines they are for (.bin is many machines', the Mega
 * Drive's above all: one is taken with a Master System's or a Game Gear's header only,
 * front_open, its family by the header's region), and the SC-3000's tapes. */
#define BIN_PATTERN "*.bin"
#define BIT_PATTERN "*.bit"
static const struct {
    const char *pattern;
    SmsFamily   family;
    bool        tape;
} PATTERNS[] = {
    { "*.sms", SMS_FAMILY_SMS, false }, { "*.gg", SMS_FAMILY_GG, false },
    { "*.sg", SMS_FAMILY_SG, false },   { "*.sc", SMS_FAMILY_SC, false },
    { "*.col", SMS_FAMILY_COLECO, false }, { BIN_PATTERN, SMS_FAMILY_SMS, false },
    { BIT_PATTERN, SMS_FAMILY_SC, true },  { "*.tzx", SMS_FAMILY_SC, true },
};

/* The pattern a name matches, or -1. */
static int pattern_of(CoreStr name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PATTERNS); i++) {
        if (core_path_match(core_str_from_cstr(PATTERNS[i].pattern), core_path_filename(name),
                            true)) {
            return (int)i;
        }
    }
    return -1;
}

bool front_openable(CoreStr name)
{
    return pattern_of(name) >= 0;
}

/* Whether a name is a tape's. */
static bool tape_name(CoreStr name)
{
    int i = pattern_of(name);
    return i >= 0 && PATTERNS[i].tape;
}

static bool openable_tape(CoreStr name)
{
    return tape_name(name);
}

/* ---- The cartridge's RAM ------------------------------------------------------------- */

bool front_flush_save(Front *f, CoreError *err)
{
    SmsCart *cart = &f->m->media[SMS_CARTRIDGE];
    if (cart->rom == NULL || !cart->ram_used || f->save_path == NULL) {
        return true;
    }
    return emu_save_write(f->save_path, sms_cart_ram(cart), sms_mappers[cart->mapper].ram_size,
                          err);
}

/* The cartridge's save (config/ride-sms/saves/NAME.sav), if there is one, into its RAM;
 * where it is kept (none without RAM). */
static bool load_save(Front *f, SmsCart *cart, const char *base, CoreError *err)
{
    size_t expected = sms_mappers[cart->mapper].ram_size;
    CoreStrBuf path;
    bool ok, found;
    core_free(f->save_path);
    f->save_path = NULL;
    if (expected == 0) {
        return true;
    }
    core_strbuf_init(&path);
    ok = emu_save_path("ride-sms", base, ".sav", &path, err) &&
         emu_save_read(core_strbuf_cstr(&path), sms_cart_ram(cart), expected, &found, err);
    if (ok) {
        cart->ram_used = cart->ram_used || found;
        f->save_path = core_str_dup(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
    return ok;
}

/* ---- Media -------------------------------------------------------------------------- */

/* The machines a cartridge is for: by its name (PATTERNS); a .bin by its header's region. */
static SmsFamily cartridge_family(const char *base, const SmsCart *cart)
{
    CoreStr name = core_str_from_cstr(base);
    int i = pattern_of(name);
    unsigned region;
    bool checksum;
    if (i >= 0 && strcmp(PATTERNS[i].pattern, BIN_PATTERN) != 0) {
        return PATTERNS[i].family;
    }
    return sms_cart_header(cart, &region, &checksum) && region >= SMS_REGION_GG ? SMS_FAMILY_GG
                                                                                : SMS_FAMILY_SMS;
}

/* A ROM into `medium` (a cartridge's RAM from its save, the one there before kept): the
 * machine switched on again; a cartridge for other machines makes the machine one of them
 * first (sms_model_for: a Game Gear's a Game Gear of the region), a Master System's runs a
 * Game Gear in its Master System mode. */
static bool medium_bytes(Front *f, SmsMedium medium, const char *base, const uint8_t *bytes,
                         size_t size, SmsMapper mapper, CoreError *err)
{
    SmsCart cart;
    char *kept = f->save_path;
    bool coleco = medium == SMS_CARTRIDGE && mapper == SMS_MAPPER_GUESS &&
                  pattern_of(core_str_from_cstr(base)) >= 0 &&
                  PATTERNS[pattern_of(core_str_from_cstr(base))].family == SMS_FAMILY_COLECO;
    if (coleco) {
        mapper = sms_cart_guess_coleco(size);   /* a ColecoVision's: by its size */
    }
    if (medium == SMS_CARD && !f->m->model->card_slot) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "the %s has no card slot",
                       f->m->model->name);
        return false;
    }
    if (sms_cart_open(&cart, bytes, size, mapper, medium == SMS_CARD, err) != CORE_STATUS_OK) {
        return false;
    }
    cart.guessed |= coleco;
    if (medium == SMS_CARTRIDGE) {
        const SmsModel *model = sms_model_for(f->m->model, cartridge_family(base, &cart));
        if (model != f->m->model && !front_make_machine(f, model, err)) {
            sms_cart_close(&cart);
            return false;
        }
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
    if (medium == SMS_CARTRIDGE) {
        sms_machine_set_sms_mode(f->m, cartridge_family(base, &cart) == SMS_FAMILY_SMS);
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
    if (ok && tape_name(core_strbuf_view(&name))) {
        core_strbuf_fini(&name);
        core_free(bytes);
        if (medium != SMS_CARTRIDGE) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: a tape, not a card", path);
            return false;
        }
        return front_open_tape(f, path, entry, err);
    }
    if (ok && !front_openable(core_strbuf_view(&name))) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a ROM (.sms, .gg, .sg, .sc, .col, .bin), a tape (.bit, .tzx) or a "
                       "ZIP archive of one",
                       core_strbuf_cstr(&name));
        ok = false;
    }
    if (ok && core_path_match(CORE_STR_LIT(BIN_PATTERN),
                              core_path_filename(core_strbuf_view(&name)), true) &&
        !has_header(bytes, size)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "%s: not a Master System or Game Gear ROM (no \"TMR SEGA\" header)",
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

/* ---- The SC-3000's tape ---------------------------------------------------------------- */

/* The machine an SC-3000 (a tape's deck is its) if it is not one. */
static bool tape_machine(Front *f, CoreError *err)
{
    const SmsModel *model = sms_model_for(f->m->model, SMS_FAMILY_SC);
    return model == f->m->model || front_make_machine(f, model, err);
}

bool front_flush_tape(Front *f, CoreError *err)
{
    size_t size;
    const uint8_t *bits = sms_machine_tape_bit(f->m, &size);
    return emu_tape_file_flush(&f->tape_file, bits, size,
                               f->tape_file.path != NULL && sms_machine_tape_saved(f->m), err);
}

bool front_open_tape(Front *f, const char *path, const char *entry, CoreError *err)
{
    CoreStrBuf name;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool archived = false, bit = false;
    bool ok = front_flush_tape(f, err) && tape_machine(f, err);
    core_strbuf_init(&name);
    ok = ok && emu_read_file(path, entry, openable_tape, &bytes, &size, &name, &archived, err);
    if (ok) {
        CoreStr file = core_path_filename(core_strbuf_view(&name));
        char base[80];
        snprintf(base, sizeof base, "%.*s", (int)file.len, file.ptr);
        bit = core_path_match(CORE_STR_LIT(BIT_PATTERN), file, true);
        ok = sms_machine_insert_tape(f->m, bytes, size, bit, err) == CORE_STATUS_OK;
        if (ok) {
            emu_tape_file_set(&f->tape_file, path, base, bit && !archived);
        }
    }
    core_strbuf_fini(&name);
    core_free(bytes);
    return ok;
}

bool front_new_tape(Front *f, const char *path, CoreError *err)
{
    return front_flush_tape(f, err) && tape_machine(f, err) &&
           emu_tape_file_save_as(&f->tape_file, path, NULL, 0, err) &&
           sms_machine_insert_tape(f->m, NULL, 0, true, err) == CORE_STATUS_OK;
}

bool front_save_tape(Front *f, const char *path, CoreError *err)
{
    size_t size;
    const uint8_t *bits = sms_machine_tape_bit(f->m, &size);
    if (!f->m->tape_recording) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "only a BIT tape or a blank one is saved (this one is a TZX)");
        return false;
    }
    if (!emu_tape_file_save_as(&f->tape_file, path, bits, size, err)) {
        return false;
    }
    sms_machine_tape_saved(f->m);                   /* written: nothing left to write back */
    return true;
}

bool front_eject_tape(Front *f, CoreError *err)
{
    if (!front_flush_tape(f, err)) {
        return false;
    }
    emu_tape_file_close(&f->tape_file);
    sms_machine_eject_tape(f->m);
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
    emu_tape_file_close(&f->tape_file);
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
    if (f->tape_file.name[0] != '\0') {
        core_strbuf_append_fmt(out, "%s%s", cart != NULL || card != NULL ? ", " : "",
                               f->tape_file.name);
    }
    if (cart == NULL && card == NULL && f->tape_file.name[0] == '\0') {
        core_strbuf_append_cstr(out, f->m->model->name);
    }
}

/* ---- Headless ----------------------------------------------------------------- */

bool front_save_picture(const Front *f, const char *path, CoreError *err)
{
    unsigned width, height;
    uint32_t *pixels;
    bool ok;
    front_picture_size(f, &width, &height);
    pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * width * height);
    front_render(f, pixels, (int)width);
    ok = emu_write_png(path, pixels, (int)width, (int)width, (int)height);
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
            fprintf(stderr, "ride-sms: time limit reached\n");
            return EMU_EXIT_LIMIT;
        }
    }
    print_media(f);
    fflush(stdout);
    if (c->screenshot != NULL && !front_save_picture(f, c->screenshot, &err)) {
        fprintf(stderr, "ride-sms: %s\n", err.message);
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
    { "pause", "Pause / Start", { EMU_KEY(RETURN), EMU_PAD(0, START), EMU_PAD(1, START) } },
};

/* A ColecoVision keypad's keys, their bits SMS_KEYPAD_0 << n in order: keypad 1 on the keys
 * 0-9, - and = (ColEm's), keypad 2 the user's. */
#define KEYPAD_KEY(id, key) { id, id, { key, EMU_NONE, EMU_NONE } }
static const EmuInputButton KEYPAD1[SMS_KEYPAD_KEYS] = {
    KEYPAD_KEY("0", EMU_KEY(0)), KEYPAD_KEY("1", EMU_KEY(1)), KEYPAD_KEY("2", EMU_KEY(2)),
    KEYPAD_KEY("3", EMU_KEY(3)), KEYPAD_KEY("4", EMU_KEY(4)), KEYPAD_KEY("5", EMU_KEY(5)),
    KEYPAD_KEY("6", EMU_KEY(6)), KEYPAD_KEY("7", EMU_KEY(7)), KEYPAD_KEY("8", EMU_KEY(8)),
    KEYPAD_KEY("9", EMU_KEY(9)), KEYPAD_KEY("*", EMU_KEY(MINUS)), KEYPAD_KEY("#", EMU_KEY(EQUALS)),
};
static const EmuInputButton KEYPAD2[SMS_KEYPAD_KEYS] = {
    KEYPAD_KEY("0", EMU_NONE), KEYPAD_KEY("1", EMU_NONE), KEYPAD_KEY("2", EMU_NONE),
    KEYPAD_KEY("3", EMU_NONE), KEYPAD_KEY("4", EMU_NONE), KEYPAD_KEY("5", EMU_NONE),
    KEYPAD_KEY("6", EMU_NONE), KEYPAD_KEY("7", EMU_NONE), KEYPAD_KEY("8", EMU_NONE),
    KEYPAD_KEY("9", EMU_NONE), KEYPAD_KEY("*", EMU_NONE), KEYPAD_KEY("#", EMU_NONE),
};
#undef KEYPAD_KEY

const EmuController SMS_CONTROLLERS[SMS_CONTROLLER_COUNT] = {
    { "pad1", "Pad 1", PAD1, (int)CORE_ARRAY_COUNT(PAD1) },
    { "pad2", "Pad 2", PAD2, (int)CORE_ARRAY_COUNT(PAD2) },
    { "console", "Console", CONSOLE, (int)CORE_ARRAY_COUNT(CONSOLE) },
    { "keypad1", "Keypad 1", KEYPAD1, SMS_KEYPAD_KEYS },
    { "keypad2", "Keypad 2", KEYPAD2, SMS_KEYPAD_KEYS },
};

/* The SC-3000's keys by the host's (by position; MAME's where the keyboards differ). */
typedef struct HostKey {
    PlatScancode scancode;
    SmsKey       key;
} HostKey;

#define K(host, sc) { PLAT_SCANCODE_##host, SMS_KEY_##sc }

static const HostKey HOST_KEYS[] = {
    K(A, A), K(B, B), K(C, C), K(D, D), K(E, E), K(F, F), K(G, G), K(H, H), K(I, I),
    K(J, J), K(K, K), K(L, L), K(M, M), K(N, N), K(O, O), K(P, P), K(Q, Q), K(R, R),
    K(S, S), K(T, T), K(U, U), K(V, V), K(W, W), K(X, X), K(Y, Y), K(Z, Z),
    K(1, 1), K(2, 2), K(3, 3), K(4, 4), K(5, 5), K(6, 6), K(7, 7), K(8, 8), K(9, 9),
    K(0, 0), K(MINUS, MINUS), K(EQUALS, CARET), K(LEFTBRACKET, AT),
    K(RIGHTBRACKET, LEFT_BRACKET), K(BACKSLASH, RIGHT_BRACKET), K(NONUSHASH, RIGHT_BRACKET),
    K(SEMICOLON, SEMICOLON), K(APOSTROPHE, COLON), K(GRAVE, YEN), K(NONUSBACKSLASH, PI),
    K(COMMA, COMMA), K(PERIOD, PERIOD), K(SLASH, SLASH), K(SPACE, SPACE), K(RETURN, CR),
    K(KP_ENTER, CR), K(LSHIFT, SHIFT), K(RSHIFT, SHIFT), K(LCTRL, CTRL), K(LALT, GRAPH),
    K(RALT, ENG_KANA), K(TAB, FUNC), K(ESCAPE, BREAK), K(BACKSPACE, INS_DEL),
    K(DELETE, INS_DEL), K(INSERT, INS_DEL), K(HOME, HOME_CLR), K(END, PI), K(UP, UP),
    K(DOWN, DOWN), K(LEFT, LEFT), K(RIGHT, RIGHT), K(F10, RESET),
};

#undef K

void front_set_joystick(Front *f, bool on)
{
    bool keyboard = f->m != NULL && sms_model_has_keyboard(f->m->model);
    int c;
    f->joystick = on;
    for (c = 0; c < SMS_CONTROLLER_COUNT; c++) {
        emu_input_enable_keys(f->controllers, c, !keyboard || (on && c < (int)SMS_PADS));
    }
}

void front_key(Front *f, unsigned scancode, bool down)
{
    size_t i;
    if (emu_input_key(f->controllers, scancode, down) ||
        !sms_model_has_keyboard(f->m->model)) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(HOST_KEYS); i++) {
        if ((unsigned)HOST_KEYS[i].scancode == scancode) {
            SmsKey key = HOST_KEYS[i].key;
            if (down) {
                f->held[key]++;
            } else if (f->held[key] > 0) {
                f->held[key]--;
            }
            sms_machine_set_key(f->m, key, f->held[key] > 0);
        }
    }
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

void front_picture_size(const Front *f, unsigned *width, unsigned *height)
{
    sms_machine_screen_size(f->m, width, height);
}

void front_render(const Front *f, uint32_t *pixels, int stride)
{
    sms_machine_render(f->m, pixels, stride);
}

/* ---- Debugging ------------------------------------------------------------------- */

bool debug_start(Front *f)
{
    const char *module = f->name[SMS_CARTRIDGE][0] != '\0' ? f->name[SMS_CARTRIDGE]
                         : f->name[SMS_CARD][0] != '\0'    ? f->name[SMS_CARD]
                                                           : "BIOS";
    f->debug = sms_debug_create(f->m);
    f->server = emu_debug_start(sms_debug_target(f->debug), &f->o->common, "ride-sms",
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
    unsigned width, height;
    RdpScreenFrame frame;
    uint32_t *pixels;
    if (!front_picture_due(f) && !now) {
        return false;
    }
    front_picture_size(f, &width, &height);
    memset(&frame, 0, sizeof(frame));
    pixels = rdp_screen_back(screen, width, height);
    if (pixels != NULL) {
        front_render(f, pixels, (int)rdp_screen_stride(screen));
        frame.width = width;
        frame.height = height;
    }
    rdp_screen_publish(screen, &frame);
    return true;
}

bool run_integrated(Front *f)
{
    EmuScreen *screen = emu_screen_open(f->o->common.screen, "ride-sms");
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
