/*
 * z51/z51.c - The compiler's API.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <stdio.h>
#include <string.h>

Z51 *z51_create(Z51AsmReader reader, void *user)
{
    Z51 *r = (Z51 *)core_alloc_zero(sizeof *r);
    r->reader = reader;
    r->reader_user = user;
    core_arena_init(&r->arena, CORE_ARENA_DEFAULT_BLOCK_SIZE);
    r->unit = -1;
    z51_set_machine(r, Z51_ZX48);
    r->ctx_bank = -1;
    r->told_line = -1;
    z51_init_types(r);
    return r;
}

void z51_destroy(Z51 *r)
{
    if (!r) {
        return;
    }
    for (int i = 0; i < r->nfiles; i++) {
        core_free(r->files[i].path);
        core_free(r->files[i].text);
        core_free(r->files[i].line_at);
        core_free(r->files[i].inactive);
        core_free(r->files[i].input);
    }
    for (int i = 0; i < r->nunits; i++) {
        core_free(r->units[i].pp);
        core_free(r->units[i].map);
        core_free(r->units[i].imports);
    }
    for (int i = 0; i < r->nfns; i++) {
        core_free(r->fns[i]->calls);
        core_free(r->fns[i]->locals);
        core_free(r->fns[i]->asm_refs);
        core_free(r->fns[i]->asm_calls);
        core_free(r->fns[i]->labels);
        core_free(r->fns[i]->inl_of);
        core_free(r->fns[i]->inl_as);
        core_free(r->fns[i]->inl_calls);
    }
    for (int i = 0; i < r->npaths; i++) {
        core_free(r->paths[i]);
    }
    core_free(r->paths);
    core_free(r->files);
    core_free(r->inserts);
    core_free(r->units);
    core_free(r->msgs);
    core_free(r->allows);
    core_free(r->optimizes);
    core_free(r->asserts);
    core_free(r->defs);
    core_free(r->types);
    core_free(r->tnames);
    core_free(r->syms);
    core_free(r->ram_jumps);
    core_free(r->fns);
    core_free(r->datas);
    core_free(r->out);
    core_free(r->map);
    core_free(r->pieces);
    core_free(r->holes);
    core_free(r->lines);
    core_free(r->dtypes);
    core_free(r->dmap);
    core_free(r->dglobals);
    core_free(r->asm_files);
    core_free(r->live_lo);
    core_free(r->live_hi);
    core_free(r->dsyms);
    core_free(r->bds);
    core_free(r->costs);
    core_free(r->imm_slots);
    z51_asm_destroy(r->as);
    core_arena_fini(&r->arena);
    core_free(r);
}

void z51_set_org(Z51 *r, uint16_t org)
{
    r->org = org;
    r->org_set = true;
}

void z51_set_name(Z51 *r, const char *name)
{
    snprintf(r->name, sizeof r->name, "%s", name);
}

void z51_allow_module(Z51 *r)
{
    r->module_allowed = true;
}

void z51_set_optimize(Z51 *r, Z51Optimize mode)
{
    r->optimize = mode;
}

/* The default org: the profile's, its ROM's with the code in the ROM. */
static void default_org(Z51 *r)
{
    if (!r->org_set) {
        r->org = r->in_rom && r->profile->rom_org >= 0 ? (uint16_t)r->profile->rom_org
                                                       : r->profile->org;
    }
}

void z51_set_machine(Z51 *r, Z51Machine machine)
{
    r->profile = z51_profile(machine);
    if (!r->code_set) {
        r->in_rom = r->profile->in_rom;
    }
    default_org(r);
}

void z51_set_mapper(Z51 *r, Z51Mapper mapper)
{
    r->mapper_elsewhere = r->profile->family != Z51_NES_FAMILY;
    if (!r->mapper_elsewhere) {
        r->profile = z51_nes_profile(mapper);
        default_org(r);
    }
}

void z51_set_far_pointers(Z51 *r, bool far)
{
    r->far_elsewhere = far && r->profile->family != Z51_SNES_FAMILY;
    r->far_ptrs = far && !r->far_elsewhere;
}

void z51_set_code(Z51 *r, bool rom)
{
    r->in_rom = rom;
    r->code_set = true;
    default_org(r);
}

const Z51Profile *z51_machine_profile(const Z51 *r)
{
    return r->profile;
}

void z51_add_path(Z51 *r, const char *dir)
{
    r->paths = (char **)z51_grow(r->paths, &r->cappaths, r->npaths + 1, sizeof *r->paths);
    r->paths[r->npaths++] = core_str_dup(dir);
}

void z51_add_library(Z51 *r, const char *dir)
{
    z51_add_path(r, dir);
    r->nlibrary++;
}

int z51_path_count(const Z51 *r)
{
    return r->npaths;
}

const char *z51_path_at(const Z51 *r, int i)
{
    return r->paths[i];
}

void z51_define(Z51 *r, const char *name, bool has_value, int32_t value)
{
    z51_add_define(r, name, strlen(name), has_value, value, -1, 0);
}

/* The code in the ROM only where the profile has a ROM for it, above its vectors. */
static bool check_code(Z51 *r)
{
    if (r->in_rom && r->profile->rom_org < 0) {
        z51_err_file(r, -1, 0, 0, "--code rom: %s's programs run in RAM", r->profile->name);
    } else if (r->in_rom && r->org < r->profile->rom_org) {
        z51_err_file(r, -1, 0, 0, "--org %04Xh: with the code in the ROM it starts at %04Xh or "
                     "above (the vectors are under it)", (unsigned)r->org,
                     (unsigned)r->profile->rom_org);
    }
    return r->nerrors == 0;
}

bool z51_compile_unit(Z51 *r, int file)
{
    if (!check_code(r)) {
        return false;
    }
    z51_predefine(r);
    z51_load_unit(r, file, -1, 0);
    for (int u = 0; u < r->nunits; u++) {
        z51_prescan(r, u);
    }
    for (int u = 0; u < r->nunits; u++) {
        z51_parse_unit(r, u);
    }
    if (!r->nerrors) {
        z51_check_program(r);
    }
    if (!r->nerrors) {
        z51_gen_program(r);
        z51_assemble(r);
    }
    if (!r->nerrors) {
        z51_build_debug(r);
        z51_imm_weigh(r, file);
    }
    if (!r->nerrors) {
        z51_allows_unused(r); /* (with errors, what an #allow would have met may not be reached) */
    }
    return r->nerrors == 0;
}

bool z51_compile_text(Z51 *r, const char *name, const char *text)
{
    size_t n = strlen(text);
    char *copy = core_alloc(n + 1);
    memcpy(copy, text, n + 1);
    return z51_compile_unit(r, z51_add_file(r, name, copy, n));
}

bool z51_compile_file(Z51 *r, const char *path)
{
    int f = z51_load_file(r, path);
    if (f < 0) {
        z51_err_file(r, -1, 0, 0, "cannot read %s", path);
        return false;
    }
    return z51_compile_unit(r, f);
}

/* ---- Results ---- */

size_t z51_error_count(const Z51 *r)
{
    return (size_t)r->nerrors;
}

size_t z51_message_count(const Z51 *r)
{
    return (size_t)r->nmsgs;
}

const Z51Message *z51_message_at(const Z51 *r, size_t i)
{
    return i < (size_t)r->nmsgs ? &r->msgs[i] : NULL;
}

size_t z51_symbol_count(const Z51 *r)
{
    return (size_t)r->ndsyms;
}

const Z51Symbol *z51_symbol_at(const Z51 *r, size_t i)
{
    return i < (size_t)r->ndsyms ? &r->dsyms[i] : NULL;
}

const char *z51_listing(const Z51 *r)
{
    return r->out ? r->out : "";
}

size_t z51_listing_line_count(const Z51 *r)
{
    return (size_t)r->nmap;
}

bool z51_listing_line_source(const Z51 *r, size_t i, int *file, int *line)
{
    if (i >= (size_t)r->nmap || r->map[i].file < 0 || r->map[i].line <= 0) {
        return false;
    }
    *file = r->map[i].file;
    *line = r->map[i].line;
    return true;
}

int z51_listing_line_copy(const Z51 *r, size_t i)
{
    return i < (size_t)r->nmap ? r->map[i].copy : 0;
}

const Z51Asm *z51_assembler(const Z51 *r)
{
    return r->as;
}

bool z51_has_banks(const Z51 *r)
{
    return r->banks;
}

size_t z51_file_count(const Z51 *r)
{
    return (size_t)r->nfiles;
}

const char *z51_file_name(const Z51 *r, int i)
{
    return i >= 0 && i < r->nfiles ? r->files[i].path : "";
}

const char *z51_file_text(const Z51 *r, int i, size_t *length)
{
    bool ok = i >= 0 && i < r->nfiles;
    *length = ok ? r->files[i].len : 0;
    return ok ? r->files[i].text : "";
}

void z51_note_insert(Z51 *r, int file, int line, int col, int inserted, bool embed)
{
    for (int i = 0; i < r->ninserts; i++) {
        if (r->inserts[i].file == file && r->inserts[i].line == line) {
            return; /* a file #included twice: its lines read twice */
        }
    }
    r->inserts = z51_grow(r->inserts, &r->capinserts, r->ninserts + 1, sizeof *r->inserts);
    r->inserts[r->ninserts++] = (Z51Insert){ file, line, col, inserted, embed };
}

size_t z51_insert_count(const Z51 *r)
{
    return (size_t)r->ninserts;
}

const Z51Insert *z51_insert_at(const Z51 *r, size_t i)
{
    return i < (size_t)r->ninserts ? &r->inserts[i] : NULL;
}

const Z51Insert *z51_inserted_by(const Z51 *r, int i)
{
    for (int k = 0; k < r->ninserts; k++) {
        if (r->inserts[k].inserted == i) {
            return &r->inserts[k];
        }
    }
    return NULL;
}

bool z51_line_inactive(const Z51 *r, int file, int line)
{
    return file >= 0 && file < r->nfiles && r->files[file].inactive && line >= 1 &&
           line <= r->files[file].nlines && r->files[file].inactive[line - 1];
}

size_t z51_line_count(const Z51 *r)
{
    return (size_t)r->nlines;
}

const Z51Line *z51_line_at(const Z51 *r, size_t i)
{
    return i < (size_t)r->nlines ? &r->lines[i] : NULL;
}

size_t z51_line_costs(const Z51 *r, const Z51LineCost **out)
{
    *out = r->costs;
    return (size_t)r->ncosts;
}

size_t z51_debug_types(const Z51 *r, const Z51DebugType **out)
{
    *out = r->dtypes;
    return (size_t)r->ndtypes;
}

size_t z51_debug_globals(const Z51 *r, const Z51DebugVar **out)
{
    *out = r->dglobals;
    return (size_t)r->ndglobals;
}

size_t z51_debug_funcs(const Z51 *r, const Z51DebugFunc **out)
{
    *out = r->dfuncs;
    return (size_t)r->ndfuncs;
}
