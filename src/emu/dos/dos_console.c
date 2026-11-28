/*
 * emu/dos/dos_console.c - The console: CON, the character functions of
 * INT 21h, INT 29h and Ctrl-C.
 *
 * As DOS's CON driver: keys come from INT 16h (AH=00h, which halts the CPU
 * until a key arrives; while INT 28h is hooked, the DOS polls with AH=01h
 * and calls INT 28h between polls, as DOS does for TSRs), characters go out
 * through INT 29h, whose handler writes through INT 10h AH=0Eh. When those
 * vectors are still the DOS's and the BIOS's own, the DOS calls the BIOS
 * in C, which gives the same result without the calls. Cooked output
 * expands tabs to the next multiple of 8 columns.
 *
 * The character functions read handle 0 and write handle 1, so they follow
 * redirection. Line input (INT 21h/0Ah and reads of CON in cooked mode)
 * edits with Backspace, Escape (start again), F1 and F3 (copy from the
 * last line).
 *
 * Ctrl-C (or Ctrl-Break) next in the keyboard buffer stops the functions
 * that check it, and with BREAK on, any call: the DOS writes "^C", calls
 * INT 23h with the caller's registers and stack, and then restarts the
 * call (IRET, or RETF with CF clear) or ends the program (RETF with CF set,
 * what the default handler does).
 *
 * Limits: AUX reads nothing (no serial port); template keys other than F1
 * and F3 (F2, F4, F5, Insert) are ignored.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

#define BDA_KBD_HEAD  0x41Au
#define BDA_KBD_TAIL  0x41Cu
#define BDA_KBD_START 0x480u
#define BDA_KBD_END   0x482u

/* ---- Ctrl-C ---------------------------------------------------------------- */

bool dos_break_pending(Dos *d)
{
    uint16_t head = dos_peek16(d, BDA_KBD_HEAD);
    uint16_t key;
    if (head == dos_peek16(d, BDA_KBD_TAIL)) {
        return false;
    }
    key = dos_peek16(d, 0x400u + head);
    if ((key & 0xFF) != 0x03 && key != 0x0000) {
        return false;
    }
    head = (uint16_t)(head + 2);
    if (head >= dos_peek16(d, BDA_KBD_END)) {
        head = dos_peek16(d, BDA_KBD_START);
    }
    dos_poke16(d, BDA_KBD_HEAD, head);
    return true;
}

/* A key waits (keys INT 16h would give, when it is the BIOS's own). */
static bool key_waiting(Dos *d)
{
    return d->con_scan != 0 || dos_peek16(d, BDA_KBD_HEAD) != dos_peek16(d, BDA_KBD_TAIL);
}

/* ---- Output ------------------------------------------------------------------ */

static void capture(Dos *d, const uint8_t *bytes, size_t count)
{
    if (d->config.console != NULL && count > 0) {
        d->config.console(d->config.console_user, bytes, count);
    }
}

static uint8_t out_byte(Dos *d, const DosFrame *f, uint32_t i)
{
    return f->out_host != NULL ? f->out_host[i] : dos_peek8(d, f->out_linear + i);
}

/* The column after writing `ch`; how many times to write it (a tab). */
static unsigned advance(Dos *d, uint8_t *ch, bool raw)
{
    unsigned times = 1;
    switch (*ch) {
    case '\r': d->con_column = 0; break;
    case '\b': if (d->con_column > 0) { d->con_column--; } break;
    case '\n': case 0x07: break;
    case '\t':
        if (!raw) {
            times = 8u - (d->con_column & 7u);
            *ch = ' ';
            d->con_column = (uint8_t)(d->con_column + times);
            break;
        }
        /* fall through */
    default: d->con_column++; break;
    }
    return times;
}

/* Writes the rest of f->out_* straight to the BIOS (nobody hooked INT 29h
 * or INT 10h). */
static void write_direct(Dos *d, DosFrame *f)
{
    while (f->out_done < f->out_count) {
        uint32_t n = f->out_count - f->out_done;
        uint32_t i;
        uint8_t *chunk = d->io;
        if (n > 0x10000u) {
            n = 0x10000u;
        }
        if (f->out_host != NULL) {
            chunk = (uint8_t *)f->out_host + f->out_done;
        } else {
            dos_read_guest(d, f->out_linear + f->out_done, chunk, n);
        }
        capture(d, chunk, n);
        for (i = 0; i < n; i++) {
            uint8_t ch = chunk[i];
            unsigned times = advance(d, &ch, f->out_raw);
            while (times-- > 0) {
                bios_teletype(d->bios, ch);
            }
        }
        f->out_done += n;
    }
}

void dos_console_message(Dos *d, const char *text)
{
    size_t i, n = strlen(text);
    capture(d, (const uint8_t *)text, n);
    for (i = 0; i < n; i++) {
        uint8_t ch = (uint8_t)text[i];
        unsigned times = advance(d, &ch, true);
        while (times-- > 0) {
            bios_teletype(d->bios, ch);
        }
    }
}

DosStatus dos_con_write(Dos *d, DosFrame *f, unsigned lv)
{
    DOS_CO_BEGIN(f, lv);
    while (f->out_done < f->out_count) {
        if (dos_vector_is_own(d, 0x29) && bios_vector_is_own(d->bios, 0x10)) {
            write_direct(d, f);
            break;
        }
        f->out_char = out_byte(d, f, f->out_done++);
        capture(d, &f->out_char, 1);
        f->out_spaces = (uint8_t)advance(d, &f->out_char, f->out_raw);
        f->out_vector = dos_vector_is_own(d, 0x29) ? 0x10 : 0x29;
        while (f->out_spaces > 0) {
            f->out_spaces--;
            f->call_ax = (uint16_t)((f->out_vector == 0x10 ? 0x0E00 : 0) | f->out_char);
            f->call_bx = 0x0007;
            DOS_CO_INT(d, f, lv, f->out_vector);
        }
    }
    DOS_CO_END;
    return DOS_DONE;
}

/* Sets f->out_* to host bytes. */
static void out_host(DosFrame *f, const uint8_t *bytes, uint32_t count, bool raw)
{
    f->out_host = bytes;
    f->out_linear = 0;
    f->out_count = count;
    f->out_done = 0;
    f->out_raw = raw;
}

static void out_guest(DosFrame *f, uint32_t linear, uint32_t count, bool raw)
{
    out_host(f, NULL, count, raw);
    f->out_linear = linear;
}

/* INT 29h: AL to the screen through INT 10h. */
DosStatus dos_int29(Dos *d, DosFrame *f)
{
    DOS_CO_BEGIN(f, 0);
    if (bios_vector_is_own(d->bios, 0x10)) {
        bios_teletype(d->bios, (uint8_t)dos_r8(f, X86_AL));
        return DOS_DONE;
    }
    f->call_ax = (uint16_t)(0x0E00 | dos_r8(f, X86_AL));
    f->call_bx = 0x0007;
    DOS_CO_INT(d, f, 0, 0x10);
    DOS_CO_END;
    return DOS_DONE;
}

/* ---- Keys -------------------------------------------------------------------- */

DosStatus dos_con_key(Dos *d, DosFrame *f, unsigned lv, bool wait)
{
    DOS_CO_BEGIN(f, lv);
    f->key_ready = false;
    if (d->con_scan != 0) {
        f->key = d->con_scan;
        d->con_scan = 0;
        f->key_ready = true;
        return DOS_DONE;
    }
    if (!wait || !dos_vector_is_own(d, 0x28)) {
        for (;;) {
            f->call_ax = 0x0100;
            DOS_CO_INT(d, f, lv, 0x16);
            if (!(f->ret_flags & X86_FLAG_ZF)) {
                break;
            }
            if (!wait) {
                return DOS_DONE;
            }
            f->call_ax = 0;
            DOS_CO_INT(d, f, lv, 0x28);   /* idle: TSRs may work now */
        }
    }
    f->call_ax = 0x0000;
    DOS_CO_INT(d, f, lv, 0x16);
    f->key = (uint8_t)(f->ret_ax & 0xFF);
    if (f->ret_ax == 0x0000) {
        f->key = 0x03;   /* Ctrl-Break */
    } else if (f->key == 0x00) {
        d->con_scan = (uint8_t)(f->ret_ax >> 8);   /* extended: 0, then the scan code */
    }
    f->key_ready = true;
    DOS_CO_END;
    return DOS_DONE;
}

/* ---- Standard handles --------------------------------------------------------- */

/* The file of handle 0 or 1 when it is not CON (redirected), else NULL. */
static DosFile *redirected(Dos *d, unsigned handle)
{
    DosFile *file = dos_file_of_handle(d, handle);
    return file != NULL && file->device != DOS_DEV_CON ? file : NULL;
}

/* Reads one byte of a redirected stdin into f->key (Ctrl-Z at its end). */
static void read_redirected(Dos *d, DosFrame *f, DosFile *file)
{
    uint32_t got = 0;
    uint8_t ch = 0x1A;
    dos_file_read(d, file, &ch, 1, &got);
    f->key = got == 1 ? ch : 0x1A;
    f->key_ready = true;
}

/* Starts writing to stdout: false when it went to a redirected file. */
static bool start_stdout(Dos *d, DosFrame *f)
{
    DosFile *file = redirected(d, 1);
    if (file != NULL) {
        uint32_t i;
        for (i = 0; i < f->out_count; i++) {
            uint8_t ch = out_byte(d, f, i);
            dos_file_write(d, file, &ch, 1);
        }
        return false;
    }
    return true;
}

/* ---- Line input -------------------------------------------------------------- */

/* Echo of one typed character: itself, or ^X for control characters. */
static uint32_t echo_of(uint8_t ch, uint8_t out[2])
{
    if (ch < 0x20) {
        out[0] = '^';
        out[1] = (uint8_t)(ch + '@');
        return 2;
    }
    out[0] = ch;
    return 1;
}

/* Reads a line into f->line (f->line_len characters and the CR), at most
 * f->line_max - 1 characters. */
static DosStatus read_line(Dos *d, DosFrame *f, unsigned lv)
{
    DosStatus st;
    DOS_CO_BEGIN(f, lv);
    f->line_len = 0;
    for (;;) {
        DOS_CO_AWAIT(f, lv, st, dos_con_key(d, f, lv + 1, true));
        if (f->key == 0x03) {
            return DOS_BREAK;
        }
        if (f->key == 0x00) {
            /* F1 copies one character of the last line, F3 the rest. */
            DOS_CO_AWAIT(f, lv, st, dos_con_key(d, f, lv + 1, true));
            f->count = f->line_len;
            if (f->key == 0x3B || f->key == 0x3D) {
                while (f->line_len < d->con_template_len && f->line_len + 1 < f->line_max) {
                    f->line[f->line_len] = d->con_template[f->line_len];
                    f->line_len++;
                    if (f->key == 0x3B) {
                        break;
                    }
                }
            }
            out_host(f, f->line + f->count, f->line_len - f->count, false);
            DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
            continue;
        }
        if (f->key == '\r') {
            f->line[f->line_len] = '\r';
            f->out_bytes[0] = '\r';
            out_host(f, f->out_bytes, 1, false);
            DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
            break;
        }
        if (f->key == 0x08 || f->key == 0x7F) {
            if (f->line_len > 0) {
                static const uint8_t ERASE[] = { '\b', ' ', '\b', '\b', ' ', '\b' };
                f->line_len--;
                out_host(f, ERASE, f->line[f->line_len] < 0x20 ? 6 : 3, false);
                DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
            }
            continue;
        }
        if (f->key == 0x1B) {
            static const uint8_t CANCEL[] = { '\\', '\r', '\n' };
            f->line_len = 0;
            out_host(f, CANCEL, 3, false);
            DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
            continue;
        }
        if (f->key == '\n') {
            continue;
        }
        if (f->line_len + 1 < f->line_max) {
            f->line[f->line_len++] = f->key;
            out_host(f, f->out_bytes, echo_of(f->key, f->out_bytes), false);
        } else {
            f->out_bytes[0] = 0x07;   /* full: the bell */
            out_host(f, f->out_bytes, 1, false);
        }
        DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
    }
    memcpy(d->con_template, f->line, f->line_len);
    d->con_template_len = f->line_len;
    DOS_CO_END;
    return DOS_DONE;
}

/* ---- INT 21h ------------------------------------------------------------------ */

/* Reads a key of stdin, waiting; with `check`, Ctrl-C breaks. */
static DosStatus stdin_key(Dos *d, DosFrame *f, unsigned lv, bool check)
{
    DosStatus st;
    DosFile *file;
    DOS_CO_BEGIN(f, lv);
    file = redirected(d, 0);
    if (file != NULL) {
        read_redirected(d, f, file);
        return DOS_DONE;
    }
    DOS_CO_AWAIT(f, lv, st, dos_con_key(d, f, lv + 1, true));
    if (check && f->key == 0x03) {
        return DOS_BREAK;
    }
    DOS_CO_END;
    return DOS_DONE;
}

/* Writes f->out_* to stdout. */
static DosStatus stdout_write(Dos *d, DosFrame *f, unsigned lv)
{
    DosStatus st;
    DOS_CO_BEGIN(f, lv);
    if (!start_stdout(d, f)) {
        return DOS_DONE;
    }
    DOS_CO_AWAIT(f, lv, st, dos_con_write(d, f, lv + 1));
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_read_echo(Dos *d, DosFrame *f)
{
    DosStatus st;
    DOS_CO_BEGIN(f, 0);
    DOS_CO_AWAIT(f, 0, st, stdin_key(d, f, 1, true));
    dos_set_r8(f, X86_AL, f->key);
    f->out_bytes[0] = f->key;
    out_host(f, f->out_bytes, 1, false);
    DOS_CO_AWAIT(f, 0, st, stdout_write(d, f, 1));
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_write_char(Dos *d, DosFrame *f)
{
    DosStatus st;
    DOS_CO_BEGIN(f, 0);
    if (dos_break_pending(d)) {
        return DOS_BREAK;
    }
    f->out_bytes[0] = (uint8_t)dos_r8(f, X86_DL);
    out_host(f, f->out_bytes, 1, false);
    DOS_CO_AWAIT(f, 0, st, stdout_write(d, f, 1));
    dos_set_r8(f, X86_AL, f->out_bytes[0]);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_aux_in(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    dos_set_r8(f, X86_AL, 0x1A);   /* no serial port: the end of the input */
    return DOS_DONE;
}

DosStatus dos_int21_nothing(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    CORE_UNUSED(f);
    return DOS_DONE;
}

DosStatus dos_int21_direct_io(Dos *d, DosFrame *f)
{
    DosStatus st;
    DOS_CO_BEGIN(f, 0);
    if (dos_r8(f, X86_DL) != 0xFF) {
        f->out_bytes[0] = (uint8_t)dos_r8(f, X86_DL);
        out_host(f, f->out_bytes, 1, true);
        DOS_CO_AWAIT(f, 0, st, stdout_write(d, f, 1));
        dos_set_r8(f, X86_AL, f->out_bytes[0]);
        return DOS_DONE;
    }
    if (redirected(d, 0) != NULL) {
        read_redirected(d, f, redirected(d, 0));
    } else if (!key_waiting(d) && bios_vector_is_own(d->bios, 0x16)) {
        f->key_ready = false;   /* nothing: no need to ask INT 16h */
    } else {
        DOS_CO_AWAIT(f, 0, st, dos_con_key(d, f, 1, false));
    }
    dos_set_flag(f, X86_FLAG_ZF, !f->key_ready);
    dos_set_r8(f, X86_AL, f->key_ready ? f->key : 0);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_read_raw(Dos *d, DosFrame *f)
{
    DosStatus st;
    DOS_CO_BEGIN(f, 0);
    DOS_CO_AWAIT(f, 0, st, stdin_key(d, f, 1, false));
    dos_set_r8(f, X86_AL, f->key);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_read_key(Dos *d, DosFrame *f)
{
    DosStatus st;
    DOS_CO_BEGIN(f, 0);
    DOS_CO_AWAIT(f, 0, st, stdin_key(d, f, 1, true));
    dos_set_r8(f, X86_AL, f->key);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_write_string(Dos *d, DosFrame *f)
{
    DosStatus st;
    uint32_t start, n;
    DOS_CO_BEGIN(f, 0);
    if (dos_break_pending(d)) {
        return DOS_BREAK;
    }
    start = dos_linear(f->r.ds, dos_r16(f, X86_EDX));
    for (n = 0; n < 0xFFFF && dos_peek8(d, start + n) != '$'; n++) {
    }
    out_guest(f, start, n, false);
    DOS_CO_AWAIT(f, 0, st, stdout_write(d, f, 1));
    dos_set_r8(f, X86_AL, '$');
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_read_line(Dos *d, DosFrame *f)
{
    DosStatus st;
    DosFile *file;
    uint32_t buffer = dos_linear(f->r.ds, dos_r16(f, X86_EDX));
    DOS_CO_BEGIN(f, 0);
    f->line_max = dos_peek8(d, buffer);
    if (f->line_max == 0) {
        return DOS_DONE;
    }
    file = redirected(d, 0);
    if (file != NULL) {
        f->line_len = 0;
        for (;;) {
            read_redirected(d, f, file);
            if (f->key == '\r' || f->key == 0x1A) {
                break;
            }
            if (f->key != '\n' && f->line_len + 1 < f->line_max) {
                f->line[f->line_len++] = f->key;
            }
        }
        f->line[f->line_len] = '\r';
    } else {
        DOS_CO_AWAIT(f, 0, st, read_line(d, f, 1));
    }
    dos_poke8(d, buffer + 1, f->line_len);
    dos_write_guest(d, buffer + 2, f->line, f->line_len + 1u);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_input_status(Dos *d, DosFrame *f)
{
    DOS_CO_BEGIN(f, 0);
    if (dos_break_pending(d)) {
        return DOS_BREAK;
    }
    if (redirected(d, 0) != NULL) {
        DosFile *file = redirected(d, 0);
        dos_set_r8(f, X86_AL, file->device == DOS_DEV_NONE && file->position < file->size
                                  ? 0xFF : 0x00);
        return DOS_DONE;
    }
    if (d->con_scan != 0 || bios_vector_is_own(d->bios, 0x16)) {
        dos_set_r8(f, X86_AL, key_waiting(d) ? 0xFF : 0x00);
        return DOS_DONE;
    }
    f->call_ax = 0x0100;
    DOS_CO_INT(d, f, 0, 0x16);
    dos_set_r8(f, X86_AL, (f->ret_flags & X86_FLAG_ZF) ? 0x00 : 0xFF);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_flush_input(Dos *d, DosFrame *f)
{
    static const DosService THEN[] = {
        [0x01] = dos_int21_read_echo, [0x06] = dos_int21_direct_io,
        [0x07] = dos_int21_read_raw,  [0x08] = dos_int21_read_key,
        [0x0A] = dos_int21_read_line,
    };
    unsigned next = dos_r8(f, X86_AL);
    if (redirected(d, 0) == NULL) {
        dos_poke16(d, BDA_KBD_HEAD, dos_peek16(d, BDA_KBD_TAIL));
        d->con_scan = 0;
    }
    if (next < CORE_ARRAY_COUNT(THEN) && THEN[next] != NULL) {
        f->fn = THEN[next];
        return DOS_AGAIN;
    }
    dos_set_r8(f, X86_AL, 0);
    return DOS_DONE;
}

/* ---- CON by handle ------------------------------------------------------------- */

DosStatus dos_int21_read_con(Dos *d, DosFrame *f)
{
    DosStatus st;
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    uint32_t n;
    DOS_CO_BEGIN(f, 0);
    f->done = 0;
    f->count = dos_r16(f, X86_ECX);
    f->linear = dos_linear(f->r.ds, dos_r16(f, X86_EDX));
    if (file != NULL && (file->info & 0x20)) {
        /* raw: keys as they come, no echo */
        while (f->done < f->count) {
            DOS_CO_AWAIT(f, 0, st, dos_con_key(d, f, 1, true));
            dos_poke8(d, f->linear + f->done++, f->key);
        }
    } else {
        if (d->con_line_at >= d->con_line_len) {
            static const uint8_t LF = '\n';
            f->line_max = 128;
            DOS_CO_AWAIT(f, 0, st, read_line(d, f, 1));
            memcpy(d->con_line, f->line, f->line_len);
            d->con_line[f->line_len] = '\r';
            d->con_line[f->line_len + 1] = '\n';
            d->con_line_len = (uint8_t)(f->line_len + 2);
            d->con_line_at = 0;
            if (f->line_len > 0 && f->line[0] == 0x1A) {
                d->con_line_len = 0;   /* Ctrl-Z: the end of the input */
            }
            out_host(f, &LF, 1, false);
            DOS_CO_AWAIT(f, 0, st, dos_con_write(d, f, 1));
        }
        n = (uint32_t)(d->con_line_len - d->con_line_at);
        if (n > f->count) {
            n = f->count;
        }
        dos_write_guest(d, f->linear, d->con_line + d->con_line_at, n);
        d->con_line_at = (uint8_t)(d->con_line_at + n);
        f->done = n;
    }
    dos_set_r16(f, X86_EAX, f->done);
    DOS_CO_END;
    return dos_ok(f);
}

DosStatus dos_int21_write_con(Dos *d, DosFrame *f)
{
    DosStatus st;
    DosFile *file = dos_file_of_handle(d, dos_r16(f, X86_EBX));
    DOS_CO_BEGIN(f, 0);
    {
        bool raw = file != NULL && (file->info & 0x20) != 0;
        if (!raw && dos_break_pending(d)) {
            return DOS_BREAK;
        }
        out_guest(f, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), dos_r16(f, X86_ECX), raw);
    }
    DOS_CO_AWAIT(f, 0, st, dos_con_write(d, f, 1));
    dos_set_r16(f, X86_EAX, f->out_count);
    DOS_CO_END;
    return dos_ok(f);
}

/* ---- INT 23h ------------------------------------------------------------------- */

DosStatus dos_break(Dos *d, DosFrame *f)
{
    static const uint8_t ECHO[] = { '^', 'C', '\r', '\n' };
    DosStatus st;
    X86State *s;
    unsigned i;
    uint16_t sp;
    DOS_CO_BEGIN(f, 0);
    out_host(f, ECHO, sizeof(ECHO), false);
    DOS_CO_AWAIT(f, 0, st, dos_con_write(d, f, 1));
    DOS_CO_END;
    /* INT 23h with the caller's registers, on its stack as at its call. */
    s = x86_cpu_state(d->cpu);
    for (i = 0; i < 8; i++) {
        if (i != X86_ESP) {
            s->regs[i] = f->in.r[i];
        }
    }
    x86_cpu_load_segment(d->cpu, X86_DS, f->in.ds);
    x86_cpu_load_segment(d->cpu, X86_ES, f->in.es);
    x86_cpu_load_segment(d->cpu, X86_SS, f->ss);
    sp = (uint16_t)(f->sp - 6);
    dos_poke16(d, dos_linear(f->ss, sp + 4u), dos_peek16(d, dos_linear(f->ss, f->sp + 4u)));
    dos_poke16(d, dos_linear(f->ss, sp + 2u), BIOS_SEG);
    dos_poke16(d, dos_linear(f->ss, sp), DR_BREAK_BACK);
    x86_set_reg16(s->regs, X86_ESP, sp);
    s->eflags &= ~(X86_FLAG_IF | X86_FLAG_TF);
    d->break_ss = f->ss;
    d->break_sp = f->sp;
    x86_cpu_load_segment(d->cpu, X86_CS, dos_peek16(d, 0x23 * 4 + 2));
    s->eip = dos_peek16(d, 0x23 * 4);
    return DOS_JUMP;
}

X86TrapResult dos_break_return(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint16_t sp = (uint16_t)x86_reg16(s->regs, X86_ESP);
    if (s->seg[X86_SS].selector == d->break_ss && sp == (uint16_t)(d->break_sp - 2)) {
        /* RETF: the carry it returned with says whether to go on; the
         * flags of the call stay on the stack and are dropped */
        x86_set_reg16(s->regs, X86_ESP, sp + 2u);
        if (s->eflags & X86_FLAG_CF) {
            return dos_terminate(d, 0, 1, 0) == DOS_STOP ? X86_TRAP_STOP : X86_TRAP_CONTINUE;
        }
    }
    return dos_restart_int21(d);
}
