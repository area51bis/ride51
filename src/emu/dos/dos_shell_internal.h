/*
 * emu/dos/dos_shell_internal.h - Internals shared by the files of
 * COMMAND.COM (dos_shell*.c): its state, its coroutines and the helpers
 * its commands use.
 *
 * The shell is host code that runs as coroutines of levels (the loop at
 * 0, a command at 1, what a command waits for below): DOS_SH_INT makes
 * an interrupt through the shell's stub and goes on when it returns;
 * DOS_SH_AWAIT runs a coroutine of the next level to its end. Locals do
 * not survive either: what must live goes in the DosShell.
 */
#ifndef EMU_DOS_DOS_SHELL_INTERNAL_H
#define EMU_DOS_DOS_SHELL_INTERNAL_H

#include "emu/dos/dos_internal.h"

/* The shell's segment (its PSP): where its buffers are. */
enum {
    DOS_SB_INPUT   = 0x0200,   /* INT 21h/0Ah: max, length, 128 bytes */
    DOS_SB_OUTPUT  = 0x0300,   /* text written to standard output */
    DOS_SB_DTA     = 0x0700,   /* searches */
    DOS_SB_PARAMS  = 0x0780,   /* EXEC's parameter block */
    DOS_SB_FCB1    = 0x07A0,
    DOS_SB_FCB2    = 0x07C8,
    DOS_SB_TAIL    = 0x0800,   /* the command tail */
    DOS_SB_PATH    = 0x0880,   /* ASCIZ paths */
    DOS_SB_PATH2   = 0x0900,
    DOS_SB_DATA    = 0x0A00,   /* files copied and typed */
    DOS_SB_STACK   = 0x2000,
    DOS_SB_PARAS   = DOS_SB_STACK / 16,
    DOS_SH_OUTPUT_MAX = 0x0400,
    DOS_SH_DATA_MAX   = 0x1000,
    DOS_SH_ENV_PARAS  = 64        /* its own environment: 1 KB, room for SET */
};

/* ---- State ------------------------------------------------------------------- */

#define DOS_SH_LEVELS 6
#define DOS_SH_NAMES  256   /* files a DEL or COPY handles at once */
#define DOS_SH_NAME   14    /* "NAME.EXT", '\\' after a directory's (completion), NUL */
#define DOS_SH_LINE   130   /* a command line: 127 characters typed, CR, NUL */
#define DOS_SH_HISTORY 32   /* lines the editor keeps */
#define DOS_SH_PATH   (2 * DOS_PATH_MAX + 32)   /* a path typed, and a name added */

#define DOS_SH_BATCHES 8    /* batch files CALLed inside batch files */

/* A batch file running. */
typedef struct DosShBatch {
    char     path[DOS_SH_PATH];   /* canonical: a CD does not lose it */
    char     args[DOS_SH_LINE];   /* %0 and its parameters */
    uint32_t pos;                 /* the next line's offset in the file */
    unsigned shift;               /* SHIFTs done */
} DosShBatch;

typedef enum DosShStatus {
    DOS_SH_DONE,
    DOS_SH_AGAIN,  /* run again at once (a coroutine of the next level starts) */
    DOS_SH_CALL    /* the registers of an interrupt are set: the stub makes it */
} DosShStatus;

typedef struct DosShell DosShell;
typedef DosShStatus (*DosShCommand)(Dos *d, DosShell *sh);

typedef struct DosShRegs {
    uint16_t ax, bx, cx, dx, si, di, ds, es;
} DosShRegs;

struct DosShell {
    uint16_t seg;              /* 0: a free slot */
    unsigned pc[DOS_SH_LEVELS];
    DosShStatus status;
    /* the interrupt to make, and what the last one gave back */
    DosShRegs   call;
    uint8_t  vector;
    DosShRegs   got;
    bool     cf;
    /* the command */
    char     line[DOS_SH_LINE];
    char     name[DOS_PATH_MAX + 16];   /* the command's name in capitals */
    DosShCommand command;
    char     args[130];        /* what follows it, trimmed */
    bool     exit;
    uint8_t  errorlevel;
    /* output */
    char     out[DOS_SH_OUTPUT_MAX];
    size_t   out_len, out_done;
    /* the commands' own */
    char     path[DOS_SH_PATH];
    char     path2[DOS_SH_PATH];
    char     dir[DOS_SH_PATH];     /* a directory part, with its '\' */
    char   (*names)[DOS_SH_NAME];
    unsigned count, index, done;
    uint32_t total, size;
    uint16_t in, outh;
    bool     wide, flag;
    char     ext[5];
    size_t   path_at;          /* where in PATH a program is looked for */
    uint16_t strategy;         /* LH: the allocation strategy and UMB link to restore */
    uint16_t linked;
    /* the line editor (dos_shell_edit.c) */
    char   (*history)[DOS_SH_LINE];   /* oldest first */
    unsigned history_count;
    unsigned browse;           /* the entry shown; history_count: the line typed */
    char     draft[DOS_SH_LINE];   /* the line typed, while an entry is shown */
    unsigned len, cursor;      /* the line's length; where its cursor is */
    unsigned from;             /* the first character to write again (DOS_SH_NONE: none) */
    unsigned shown;            /* characters on the screen */
    unsigned on;               /* where the screen's cursor is, as an index of the line */
    int      start;            /* the screen cell of character 0 (row * columns + column) */
    uint16_t key;
    uint16_t shape;            /* the cursor's shape before the line (BDA 60h) */
    bool     overwrite, shape_overwrite, accept, cancel;
    int      tab;              /* +1 or -1: complete forwards or backwards */
    unsigned comp_start, comp_end, comp_count, comp_index;
    char     comp_dir[DOS_SH_PATH];
    /* batch files (dos_shell_batch.c) */
    DosShBatch *batches;       /* the one running last */
    unsigned batch_depth;
    bool     echo_off;         /* ECHO OFF: no prompt, no echo of a batch file's lines */
    bool     rerun;            /* sh->line holds a command to run now (IF, CALL, FOR) */
    bool     calling;          /* the command runs through CALL */
    char     raw[DOS_SH_LINE]; /* a line read from the batch file */
    uint32_t raw_next;         /* where the line after it starts */
    bool     raw_end;          /* the file ended before it */
    char     label[DOS_SH_NAME];
    bool     for_active;       /* FOR: its command for each item */
    char     for_var;
    unsigned for_depth;        /* the batch depth it runs at */
    char     for_command[DOS_SH_LINE];
    char     for_items[DOS_SH_LINE];
    unsigned for_at;           /* the next item in for_items */
    char   (*for_names)[DOS_SH_NAME];   /* the names an item with wildcards matched */
    unsigned for_count, for_index;
    char     for_dir[DOS_SH_PATH];
    /* the boot's shell (D-059) */
    unsigned boot_stage;       /* 0: at its prompt; 1: the program after AUTOEXEC.BAT;
                                * 2: it ran, the shell ends when no batch line is left */
    /* COMMAND /C or /K and a command, from the command line (DJGPP's and
     * Watcom's system() run COMMAND.COM /C) */
    char     given;            /* 'C', 'K', or 0: none */
    bool     given_pending;    /* sh->line holds it, not run yet */
    bool     queued;           /* sh->line is dos_shell_queue's: neither it nor a prompt shown */
};

#define DOS_SH_NONE 0xFFFFu

/* The entry a search left in the DTA. */
typedef struct DosShFound {
    char     name[13];
    uint8_t  attr;
    uint16_t time, date;
    uint32_t size;
} DosShFound;

/* ---- Coroutines ---------------------------------------------------------------- */

/* Coroutine steps (level lv): locals do not survive a call. */
#define DOS_SH_BEGIN(sh, lv) switch ((sh)->pc[lv]) { case 0:
#define DOS_SH_END(sh, lv)   } (sh)->pc[lv] = 0; return DOS_SH_DONE

/* Makes interrupt `vec` with sh->call; goes on when it returns. */
#define DOS_SH_INT(sh, lv, vec)                                             \
    do {                                                                    \
        (sh)->vector = (vec);                                               \
        (sh)->pc[lv] = __LINE__;                                            \
        return DOS_SH_CALL;                                                 \
        case __LINE__:;                                                     \
    } while (0)

/* Ends level lv early. */
#define DOS_SH_RETURN(sh, lv)                                               \
    do {                                                                    \
        (sh)->pc[lv] = 0;                                                   \
        return DOS_SH_DONE;                                                 \
    } while (0)

/* Runs the coroutine `expr` of level lv + 1 to its end. */
#define DOS_SH_AWAIT(sh, lv, expr)                                          \
    do {                                                                    \
        (sh)->pc[(lv) + 1] = 0;                                             \
        (sh)->pc[lv] = __LINE__;                                            \
        return DOS_SH_AGAIN;                                                \
        case __LINE__:                                                      \
        (sh)->status = (expr);                                              \
        if ((sh)->status != DOS_SH_DONE) {                                  \
            return (sh)->status;                                            \
        }                                                                   \
    } while (0)

/* ---- Helpers (dos_shell.c) -------------------------------------------------------- */

/* The registers of the next call (DS and ES: the shell's segment). */
void     dos_shell_call(DosShell *sh, uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx);
uint32_t dos_shell_at(const DosShell *sh, unsigned offset);   /* linear, in its segment */
void     dos_shell_put_string(Dos *d, const DosShell *sh, unsigned offset, const char *text);

/* Output, kept until a flush writes it to standard output. */
void        dos_shell_say(DosShell *sh, const char *text);
void        dos_shell_sayf(DosShell *sh, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);
bool        dos_shell_output_full(const DosShell *sh);
DosShStatus dos_shell_flush(Dos *d, DosShell *sh, unsigned lv);

/* Words. */
char        dos_shell_upper(char c);
bool        dos_shell_blank(char c);
void        dos_shell_upper_copy(char *out, const char *in, size_t max);
const char *dos_shell_word(const char *text, char *out, size_t max);
void        dos_shell_join(char *out, size_t max, const char *a, const char *b, const char *c);
bool        dos_shell_has_wildcards(const char *path);
bool        dos_shell_same(const char *a, const char *b);   /* equal, case aside */
void        dos_shell_dir_part(const char *path, char *out);
const char *dos_shell_error_text(unsigned code);

/* The environment. */
uint16_t dos_shell_env_seg(Dos *d, const DosShell *sh);
size_t   dos_shell_env_read(Dos *d, const DosShell *sh, char *out, size_t max);
void     dos_shell_env_get(Dos *d, const DosShell *sh, const char *name, char *out, size_t max);
bool     dos_shell_env_set(Dos *d, const DosShell *sh, const char *name, const char *value);

void        dos_shell_current_dir(Dos *d, DosShell *sh);
void        dos_shell_prompt(Dos *d, DosShell *sh);   /* PROMPT's text, said */
void        dos_shell_found(Dos *d, const DosShell *sh, DosShFound *out);
DosShStatus dos_shell_collect(Dos *d, DosShell *sh, unsigned lv, uint16_t attr);

/* ---- The line editor (dos_shell_edit.c) ------------------------------------------- */

/* Reads a line from the keyboard into sh->line, edited in place on the
 * screen, with the history and completion; ends the line on the screen. */
DosShStatus dos_shell_edit_line(Dos *d, DosShell *sh, unsigned lv);
/* Frees the history. */
void        dos_shell_edit_free(DosShell *sh);

/* ---- Batch files (dos_shell_batch.c) ---------------------------------------------- */

/* Starts the batch file sh->path (sh->name typed, with the parameters
 * sh->args): CALLed, it runs inside the one running; else instead of it. */
DosShStatus dos_shell_batch_start(Dos *d, DosShell *sh, unsigned lv);
/* The next line to run: of a FOR, or of the batch file running (expanded,
 * echoed); "" when there is none (sh->line). */
bool        dos_shell_batch_has_line(const DosShell *sh);
DosShStatus dos_shell_batch_line(Dos *d, DosShell *sh, unsigned lv);
void        dos_shell_batch_free(DosShell *sh);

DosShStatus dos_shell_cmd_call(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_for(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_goto(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_if(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_pause(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_rem(Dos *d, DosShell *sh);
DosShStatus dos_shell_cmd_shift(Dos *d, DosShell *sh);

/* ---- Commands (dos_shell_commands.c) --------------------------------------------- */

/* Runs the program of the configuration (the boot's): sh->boot_stage 2;
 * the DOS knows when it could not. */
/* The next of dos_shell_queue's lines into sh->line (sh->queued); false if none. */
bool dos_shell_take_queued(Dos *d, DosShell *sh);

DosShStatus dos_shell_run_boot(Dos *d, DosShell *sh, unsigned lv);

/* Splits sh->line into the command's name and its arguments; the command. */
DosShCommand dos_shell_parse(DosShell *sh);

#endif /* EMU_DOS_DOS_SHELL_INTERNAL_H */
