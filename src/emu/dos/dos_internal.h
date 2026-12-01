/*
 * emu/dos/dos_internal.h - Internals shared by the files of the DOS.
 */
#ifndef EMU_DOS_DOS_INTERNAL_H
#define EMU_DOS_DOS_INTERNAL_H

#include "emu/dos/dos.h"

#include "core/str.h"
#include "plat/fs.h"

/* ---- Guest memory layout -------------------------------------------------
 * The DOS's data segment, from 0070:0000 (where IO.SYS lives on a real
 * DOS), holds every structure programs may look at; the first MCB follows
 * it. The stubs are in the BIOS ROM's free part. */

#define DOS_SEG 0x0070u

enum {
    DG_RETF        = 0x0000,   /* RETF: the device drivers' entry points */
    DG_CRIT_ERROR  = 0x0001,   /* critical error flag, just before InDOS */
    DG_INDOS       = 0x0002,
    DG_DBCS        = 0x0004,   /* empty table of DBCS lead bytes */
    DG_MOUSE_EVENT = 0x0008,   /* far pointer: the program's mouse event handler */
    DG_COUNTRY     = 0x0010,   /* INT 21h/38h's 34 bytes */
    DG_UPCASE      = 0x0040,   /* size word + 128 bytes (chars 80h-FFh) */
    DG_FUPCASE     = 0x00C4,   /* the same for file names */
    DG_TERMINATORS = 0x0148,   /* characters that end file names */
    DG_COLLATE     = 0x0170,   /* size word + 256 bytes */
    DG_FIRST_MCB   = 0x027E,   /* the word before the List of Lists */
    DG_LOL         = 0x0280,   /* List of Lists, NUL device at +22h */
    DG_DEVICES     = 0x0300,   /* the other character devices' headers */
    DG_DPB         = 0x0380,   /* a Drive Parameter Block per drive */
    DG_CDS         = 0x0700,   /* a Current Directory Structure per drive */
    DG_SFT         = 0x1000,   /* System File Table: header + entries */
    DG_STACKS      = 0x1C00,   /* the DOS's stacks for calls it makes */
    DG_EMM         = 0x2C00,   /* EMMXXXX0's header and INT 67h's entry (its own paragraph) */
    DG_END         = 0x2C20
};

#define DOS_EMM_SEG  (DOS_SEG + DG_EMM / 16u)   /* INT 67h points into it, at DG_EMM_ENTRY */
#define DG_EMM_ENTRY 0x12u                    /* jmp far F000:DR_EMS */

#define DOS_FILES       50       /* System File Table entries */
#define DOS_DEPTH       4        /* nested DOS calls (a hook calling the DOS) */
#define DOS_STACK_SIZE  0x400u
#define DOS_CDS_SIZE    0x58u
#define DOS_DPB_SIZE    0x21u
#define DOS_SFT_SIZE    0x3Bu
#define DOS_FIRST_MCB   (DOS_SEG + DG_END / 16u)
#define DOS_PSP_JFT     20       /* handles in the PSP's own table */

/* The interrupts the DPMI host gives the client's protected-mode handlers
 * when they come in real mode (DPMI 0.9: the hardware's, 1Ch, 23h, 24h). */
#define DPMI_RM_INTS    19

/* Offsets in the ROM segment (F000h). */
enum {
    DR_INT        = BIOS_ROM_FREE_FIRST,   /* stubs of INT 20h-2Fh, 6 bytes each */
    DR_RESUME     = DR_INT + 16 * 6,       /* return of the DOS's calls */
    DR_BREAK_BACK = DR_RESUME + 6,         /* return of INT 23h */
    DR_HALT       = DR_BREAK_BACK + 6,     /* the machine stops here */
    DR_CASE_MAP   = DR_HALT + 6,           /* country case-map routine */
    DR_INT23      = DR_CASE_MAP + 2,       /* default Ctrl-C handler: STC, RETF */
    DR_INT24      = DR_INT23 + 2,          /* default critical error handler: fail */
    DR_IRET       = DR_INT24 + 4,
    DR_MOUSE_INT  = DR_IRET + 1,           /* INT 33h: trap, IRET */
    DR_MOUSE_PACKET = DR_MOUSE_INT + 6,    /* the BIOS's call for a mouse packet */
    DR_SHELL      = DR_MOUSE_PACKET + 16,  /* COMMAND.COM's calls: trap, RETF */
    DR_SHELL_START = DR_SHELL + 6,
    DR_XMS        = DR_SHELL_START + 6,    /* the XMS driver's entry: jmp short, trap, RETF */
    /* The DPMI host (dos_dpmi.c): real-mode stubs, then protected-mode
     * ones reached through its code selectors (base F0000h). */
    DR_DPMI_SWITCH  = DR_XMS + 10,         /* the mode switch: trap, RETF (failure) */
    DR_DPMI_RM_BACK = DR_DPMI_SWITCH + 6,  /* reflections and calls come back: trap */
    DR_DPMI_RAW_RM  = DR_DPMI_RM_BACK + 6, /* raw switch to protected mode: trap */
    DR_DPMI_SAVE_RM = DR_DPMI_RAW_RM + 6,  /* state save and restore: RETF */
    DR_DPMI_CALLBACKS = DR_DPMI_SAVE_RM + 2,   /* real-mode callbacks: trap, 6 each */
    DR_DPMI_GATE    = DR_DPMI_CALLBACKS + 16 * 6,   /* every IDT gate: trap, IRET */
    DR_DPMI_EXC_BACK = DR_DPMI_GATE + 6,   /* level 3: exception handlers return here */
    DR_DPMI_CB_BACK = DR_DPMI_EXC_BACK + 6,   /* level 3: callbacks' procedures return here */
    DR_DPMI_RAW_PM  = DR_DPMI_CB_BACK + 6, /* level 3: raw switch to real mode: trap */
    DR_DPMI_SAVE_PM = DR_DPMI_RAW_PM + 6,  /* level 3: state save and restore: RETF */
    DR_DPMI_DEFAULT = DR_DPMI_SAVE_PM + 2, /* level 3: default handlers, 7 bytes per vector */
    /* real mode: an interrupt for the client's protected-mode handler, as the IVT leads to
     * it: push imm8 (its index), trap; 6 bytes each */
    DR_DPMI_RM_INT  = DR_DPMI_DEFAULT + 256 * 7,
    DR_DPMI_RMINT_BACK = DR_DPMI_RM_INT + DPMI_RM_INTS * 6,   /* level 3: its handler returns */
    /* The EMM386 equivalent (dos_emm.c, dos_ems.c, dos_vcpi.c). */
    DR_EMS        = DR_DPMI_RMINT_BACK + 6,   /* INT 67h: trap, IRET */
    DR_EMS_BACK   = DR_EMS + 6,            /* 5600h's call returns: trap, IRET */
    DR_EMM_GATE   = DR_EMS_BACK + 6,       /* level 0: every gate of the monitor's IDT */
    DR_VCPI_PM    = DR_EMM_GATE + 6,       /* level 0, 32-bit: VCPI's entry: trap, RETFD */
    DR_END        = DR_VCPI_PM + 6
};

/* Trap numbers. */
enum {
    DOS_TRAP_INT    = 0x300,   /* + vector 20h-2Fh */
    DOS_TRAP_RESUME = 0x340,
    DOS_TRAP_BREAK  = 0x341,
    DOS_TRAP_HALT   = 0x342,
    DOS_TRAP_MOUSE  = 0x343,   /* INT 33h */
    DOS_TRAP_MOUSE_PACKET = 0x344,
    DOS_TRAP_SHELL  = 0x345,
    DOS_TRAP_SHELL_START = 0x346,
    DOS_TRAP_XMS    = 0x347,
    DOS_TRAP_EMS    = 0x348,
    DOS_TRAP_EMS_BACK = 0x349,
    DOS_TRAP_EMM_GATE = 0x34A,
    DOS_TRAP_VCPI_PM = 0x34B,
    DOS_TRAP_DPMI_SWITCH = 0x350,
    DOS_TRAP_DPMI_RM_BACK = 0x351,
    DOS_TRAP_DPMI_GATE = 0x352,
    DOS_TRAP_DPMI_EXC_BACK = 0x353,
    DOS_TRAP_DPMI_CB_BACK = 0x354,
    DOS_TRAP_DPMI_DEFAULT = 0x355,
    DOS_TRAP_DPMI_RAW_RM = 0x356,
    DOS_TRAP_DPMI_RAW_PM = 0x357,
    DOS_TRAP_DPMI_RM_INT = 0x358,
    DOS_TRAP_DPMI_RMINT_BACK = 0x359,
    DOS_TRAP_DPMI_CALLBACK = 0x360   /* + callback 0-15 */
};

/* ---- Errors (INT 21h's AX with CF set) ----------------------------------- */

enum {
    DE_FUNCTION = 0x01, DE_FILE_NOT_FOUND = 0x02, DE_PATH_NOT_FOUND = 0x03,
    DE_TOO_MANY_FILES = 0x04, DE_ACCESS = 0x05, DE_HANDLE = 0x06, DE_MCB = 0x07,
    DE_MEMORY = 0x08, DE_BLOCK = 0x09, DE_ENVIRONMENT = 0x0A, DE_FORMAT = 0x0B,
    DE_ACCESS_CODE = 0x0C, DE_DATA = 0x0D, DE_DRIVE = 0x0F, DE_CURRENT_DIR = 0x10,
    DE_DEVICE = 0x11, DE_NO_MORE_FILES = 0x12, DE_WRITE_PROTECT = 0x13,
    DE_NOT_READY = 0x15, DE_SEEK = 0x19, DE_SHARING = 0x20, DE_EXISTS = 0x50
};

/* ---- Devices --------------------------------------------------------------- */

typedef enum DosDevice {
    DOS_DEV_NONE,    /* a file */
    DOS_DEV_CON,
    DOS_DEV_NUL,
    DOS_DEV_AUX,     /* no serial port: reads end at once, writes go nowhere */
    DOS_DEV_PRN,     /* no printer: writes go nowhere */
    DOS_DEV_CLOCK,
    DOS_DEV_EMM,     /* EMMXXXX0 (EMMQXXX0 without EMS): opened to find the EMM */
    DOS_DEV_COUNT
} DosDevice;

/* ---- Paths ------------------------------------------------------------------ */

#define DOS_PATH_MAX 67   /* "C:\" and 64 more, as DOS allows */

typedef struct DosPath {
    unsigned  drive;                    /* 0 = A: */
    char      path[DOS_PATH_MAX + 1];   /* "\DIR\NAME.EXT" in capitals; "\" for the root */
    DosDevice device;                   /* the last name is a device's */
    bool      wild;                     /* the last name has '?' or '*' */
} DosPath;

/* What a directory entry looks like to DOS. */
typedef struct DosEntry {
    char     name[13];     /* "NAME.EXT" */
    uint8_t  attr;
    uint16_t time, date;
    uint32_t size;
    bool     fixed;        /* cannot be changed: in a read-only mount, a
                            * mount point, a directory only mounts make, or
                            * one of the DOS's own files */
    const uint8_t *image;  /* one of the DOS's own files: its bytes (size) */
} DosEntry;

enum {
    DA_READ_ONLY = 0x01, DA_HIDDEN = 0x02, DA_SYSTEM = 0x04, DA_LABEL = 0x08,
    DA_DIRECTORY = 0x10, DA_ARCHIVE = 0x20
};

/* ---- Open files ------------------------------------------------------------- */

typedef struct DosFile {
    unsigned  refs;          /* handles that point at it (0: free) */
    DosDevice device;
    PlatFile *host;
    const uint8_t *image;    /* one of the DOS's own files (no host file) */
    uint8_t   mode;          /* access, sharing and inheritance as opened */
    uint8_t   drive;
    uint16_t  info;          /* device information word (IOCTL 4400h) */
    uint8_t   attr;
    uint32_t  position;
    uint32_t  size;
    uint64_t  host_position; /* where the host file's own position is */
    uint16_t  date, time;    /* set by INT 21h/5701h, written at close */
    bool      time_set;
    char      name[11];      /* FCB form */
    uint16_t  owner;         /* PSP that opened it */
} DosFile;

/* ---- Calls ------------------------------------------------------------------
 * A service runs on a frame that keeps the caller's registers. Services
 * that call other interrupts (the console through INT 16h and INT 29h,
 * Ctrl-C through INT 23h) are coroutines: they set the registers of the
 * call, return DOS_CALL, and the DOS runs the call on its own stack and
 * goes on where the service was when the call returns. Their state lives
 * in the frame; DOS_CO_* below keep where each level of them is. */

typedef enum DosStatus {
    DOS_DONE,     /* return to the caller with the frame's registers */
    DOS_AGAIN,    /* run the service again at once (a coroutine started) */
    DOS_CALL,     /* an interrupt call is set up; go on when it returns */
    DOS_JUMP,     /* the CPU is set to go elsewhere (a program starts or ends) */
    DOS_STOP,     /* stop the machine */
    DOS_BREAK     /* Ctrl-C: echo it and call INT 23h */
} DosStatus;

typedef struct DosRegs {
    uint32_t r[8];   /* EAX ... EDI (ESP is the frame's) */
    uint16_t ds, es;
} DosRegs;

typedef struct DosFrame DosFrame;
typedef DosStatus (*DosService)(Dos *d, DosFrame *f);

#define DOS_LEVELS 4

struct DosFrame {
    DosService fn;
    DosRegs    in;              /* the caller's registers on entry */
    DosRegs    r;               /* the registers it gets back */
    uint16_t   ss;              /* the caller's stack, at its interrupt frame */
    uint16_t   sp;
    uint16_t   flags_mask;      /* flags of the caller changed on return */
    uint16_t   flags_value;
    unsigned   pc[DOS_LEVELS];  /* where each coroutine level goes on */
    /* the next call and what it returned */
    uint16_t   call_ax, call_bx, call_cx, call_dx;
    uint16_t   ret_ax;
    uint32_t   ret_flags;
    /* the console's coroutines */
    uint32_t   out_linear;      /* bytes to write: guest memory, or out_bytes */
    const uint8_t *out_host;
    uint32_t   out_count, out_done;
    uint8_t    out_bytes[8];
    bool       out_raw;         /* no tab expansion */
    uint8_t    out_char;        /* being written */
    uint8_t    out_spaces;      /* times to write it (a tab's spaces) */
    uint8_t    out_vector;      /* through INT 29h or INT 10h */
    uint8_t    key;             /* the key read */
    bool       key_ready;
    bool       key_check_break;
    uint8_t    line_max, line_len;
    uint8_t    line[256];
    /* the service's own */
    uint32_t   linear;
    uint32_t   count, done;
};

/* Coroutine steps. Locals do not survive a call: keep them in the frame. */
#define DOS_CO_BEGIN(f, lv) switch ((f)->pc[lv]) { case 0:
#define DOS_CO_END          }

/* Calls interrupt `vector` with the frame's call_* registers. */
#define DOS_CO_INT(d, f, lv, vector)                                       \
    do {                                                                    \
        (f)->pc[lv] = __LINE__;                                             \
        dos_call_out((d), (f), (vector));                                   \
        return DOS_CALL;                                                    \
        case __LINE__:;                                                     \
    } while (0)

/* Runs the coroutine `expr` of level lv + 1 to its end (anything but
 * DOS_DONE goes up). */
#define DOS_CO_AWAIT(f, lv, status, expr)                                   \
    do {                                                                    \
        (f)->pc[(lv) + 1] = 0;                                              \
        (f)->pc[lv] = __LINE__;                                             \
        return DOS_AGAIN;                                                   \
        case __LINE__:                                                      \
        (status) = (expr);                                                  \
        if ((status) != DOS_DONE) {                                         \
            return (status);                                                \
        }                                                                   \
    } while (0)

/* ---- The DOS ------------------------------------------------------------------ */

typedef struct DosDrive {
    char  cwd[DOS_PATH_MAX + 1];   /* "\" or "\DIR\SUB" */
} DosDrive;

/* A host directory mounted at a DOS directory: a whole drive ("\") or a
 * directory of one ("\GAMES\MYGAME"). Mount points show as directories
 * over whatever is there; directories that lead to them show too. */
typedef struct DosMountPoint {
    uint8_t drive;
    char    dir[DOS_PATH_MAX + 1];
    char   *root;        /* real path of the host directory */
    bool    read_only;
} DosMountPoint;

typedef struct DosHost DosHost;   /* dos_host.c */

/* The mouse driver (dos_mouse.c). Positions are in the driver's virtual
 * screen (640 wide; text cells 8x8, or 16x8 in 40 columns). */
typedef struct DosMouseButton {
    uint16_t presses, releases;
    uint16_t press_x, press_y, release_x, release_y;
} DosMouseButton;

typedef struct DosMouse {
    bool     installed, enabled;
    int      x, y;                  /* the position */
    int      min_x, max_x, min_y, max_y;
    int      rem_x, rem_y;          /* mickeys short of a pixel, times 8 */
    int      mickey_x, mickey_y;    /* the motion counters (AX=0Bh) */
    int      ratio_x, ratio_y;      /* mickeys per 8 pixels */
    uint16_t threshold;             /* double speed (kept, not applied) */
    uint16_t sens_x, sens_y, sens_double;
    unsigned buttons;
    DosMouseButton button[3];
    int      shown;                 /* 0: visible; less: hidden that many times */
    uint16_t screen_mask[16], cursor_mask[16];   /* graphics cursor */
    int      hot_x, hot_y;
    uint16_t text_and, text_xor;    /* software text cursor */
    uint16_t event_mask;
    uint16_t event_seg, event_off;
    unsigned page;
    /* the cursor as drawn: where, in which mode, what was under it */
    bool     drawn;
    uint8_t  drawn_mode;
    int      drawn_x, drawn_y;      /* pixels (graphics) or cell (text) */
    uint32_t drawn_base;
    uint8_t  under[16 * 16];
    uint16_t under_cell;
} DosMouse;

/* Extended memory (dos_xmem.c): the HMA and the pool above it, in blocks
 * of whole 4 KB pages that the XMS driver (and the DPMI host) hand out. */
#define DOS_XMS_HANDLES 128

typedef struct DosXblock {
    uint32_t start;       /* physical address */
    uint32_t size;        /* bytes, whole pages */
    uint32_t kb;          /* as asked */
    uint8_t  locks;
    bool     used;
    bool     dpmi;        /* the DPMI client's (freed when it ends) */
    bool     system;      /* the EMM's own: not an XMS handle (dos_xmem_block refuses it) */
} DosXblock;

typedef struct DosXmem {
    uint32_t  base, end;              /* the pool: [base, end) */
    DosXblock blocks[DOS_XMS_HANDLES];   /* handle = index + 1 */
    bool      hma_exists, hma_used;
    bool      a20_global;             /* XMS 03h */
    unsigned  a20_local;              /* XMS 05h minus 06h */
} DosXmem;

/* The DPMI host (dos_dpmi.c, dos_dpmi31.c): one client at a time. */
#define DPMI_DEPTH      16        /* switches between modes in progress */
#define DPMI_CALLBACKS  16
#define DPMI_SEGMENTS   64        /* real-mode segments given selectors (0002h) */
#define DPMI_LDT_SIZE   8192      /* descriptors */

/* A mode switch in progress: the state to go back to, and what for. */
typedef struct DpmiContext {
    X86State state;
    uint8_t  kind;                /* DPMI_BACK_* (dos_dpmi.c) */
    uint32_t call_struct;         /* linear address of a real-mode call structure */
    uint16_t rm_sp;               /* the host's stack tops when it began */
    uint32_t locked_sp;
} DpmiContext;

typedef struct DpmiCallback {
    bool     used;
    uint16_t proc_sel;            /* the protected-mode procedure */
    uint32_t proc_off;
    uint16_t struct_sel;          /* its real-mode call structure */
    uint32_t struct_off;
} DpmiCallback;

typedef struct DosDpmi {
    bool        active;           /* a client runs */
    bool        big;              /* a 32-bit client */
    uint16_t    psp;              /* the client's */
    uint16_t    env_segment;      /* its environment's segment, while PSP:2Ch has a selector */
    uint16_t    data_seg;         /* the host's data in conventional memory: real-mode stacks */
    uint16_t    rm_sp;            /* the next real-mode stack's top in it */
    uint32_t    locked_sp;        /* the next stack's top on the locked stack */
    unsigned    host_handle;      /* the extended memory block of the tables */
    uint32_t    host;             /* its physical (and linear) address */
    uint16_t    pm_sel[256];      /* protected-mode interrupt vectors */
    uint32_t    pm_off[256];
    uint16_t    exc_sel[32];      /* exception handlers */
    uint32_t    exc_off[32];
    uint8_t     ldt_used[DPMI_LDT_SIZE / 8];
    uint16_t    seg_value[DPMI_SEGMENTS];   /* 0002h: real-mode segment and its selector */
    uint16_t    seg_selector[DPMI_SEGMENTS];
    unsigned    seg_count;
    DpmiCallback callbacks[DPMI_CALLBACKS];
    DpmiContext contexts[DPMI_DEPTH];
    unsigned    depth;
    /* The IVT's entries the host took for the client's protected-mode handlers of
     * interrupts that come in real mode (dos_dpmi.c), and what they were. */
    bool        rm_hooked[DPMI_RM_INTS];
    uint16_t    rm_saved_seg[DPMI_RM_INTS];
    uint16_t    rm_saved_off[DPMI_RM_INTS];
} DosDpmi;

/* The EMM386 equivalent (dos_emm.c, dos_ems.c, dos_vcpi.c): a V86
 * monitor whose page tables give EMS its page frame and DOS its upper
 * memory, over a pool of 4 KB pages taken from extended memory as needed. */
#define EMM_CHUNKS       32       /* blocks of extended memory in the pool */
#define EMM_UMBS         16
#define EMS_HANDLES      255
#define EMS_FRAME_PAGES  4        /* 16 KB pages of the page frame */
#define EMS_NAME_SIZE    8

typedef struct EmmChunk {
    unsigned  handle;             /* its block of extended memory */
    uint32_t  start;              /* physical */
    uint32_t  pages;
    uint32_t  used;
    uint8_t  *bits;               /* a bit per page in use */
} EmmChunk;

typedef struct EmsHandle {
    bool      used;
    char      name[EMS_NAME_SIZE];
    uint32_t  pages;              /* 16 KB pages */
    uint32_t *frames;             /* the physical 4 KB pages, 4 per page */
    bool      saved;              /* 4700h */
    uint16_t  saved_map[EMS_FRAME_PAGES][2];   /* handle, logical page */
} EmsHandle;

typedef struct EmmUmb {
    uint16_t  seg, paras;
    bool      used;
} EmmUmb;

typedef struct DosEmm {
    bool      active;             /* the monitor runs: the DOS is in V86 mode */
    bool      ems;                /* with EMS (not NOEMS) */
    unsigned  tables_handle;
    uint32_t  tables;             /* physical: GDT, IDT, TSS, stack, page directory, tables */
    uint32_t  table_pages;        /* linear pages the page tables cover */
    bool      a20;                /* the gate as programs set it */
    EmmChunk  chunks[EMM_CHUNKS];
    EmsHandle *handles;           /* EMS_HANDLES */
    uint16_t  map[EMS_FRAME_PAGES][2];   /* handle, logical page (FFFFh: unmapped) */
    uint32_t  alt_map;            /* 5B01h's save area (far pointer), 0 for none */
    uint32_t  os_key;             /* 5Dh's access key, 0 until given */
    bool      os_disabled;
    EmmUmb    umbs[EMM_UMBS];
    unsigned  umb_count;
    uint16_t  vcpi_master, vcpi_slave;   /* DE0Bh's vector bases */
} DosEmm;

/* What CONFIG.SYS set at the last boot (dos_config.c). */
typedef struct DosSysConfig {
    bool       found;             /* there was a CONFIG.SYS */
    bool       xms;               /* HIMEM.SYS */
    DosEmmMode emm;
    bool       without_dpmi;
    bool       dos_high;          /* DOS=HIGH: the HMA is the DOS's */
    bool       umb;               /* upper memory for LH and 5803h */
    bool       break_on;
    unsigned   files;             /* the SFT's entries in use */
    int        numlock;           /* 1 on, 0 off, -1 as the BIOS left it */
    char       shell[DOS_PATH_MAX + 16];
    char       shell_args[128];
    char       keyboard[8];       /* INSTALL=KEYB.COM's layout */
    char       environment[256];  /* SET lines: "NAME=value\n" */
} DosSysConfig;

struct Dos {
    PcMachine *m;
    X86Cpu    *cpu;
    Bios      *bios;
    DosConfig  config;
    char      *config_sys, *autoexec_bat;   /* host paths (DosConfig's), or NULL */
    DosSysConfig sys;
    bool       boot_command;      /* the shell runs `program` after AUTOEXEC.BAT */
    bool       boot_exec;         /* the next EXEC is `program`'s: `started` */
    bool       boot_failed;       /* the shell could not run it */
    char      *program, *arguments, *environment;
    DosDrive   drives[DOS_DRIVES];
    DosMountPoint *mounts;
    size_t     mount_count;
    DosHost   *host;
    struct DosShell *shell;       /* dos_shell.c: the states of the shells running */
    char       shell_queue[256];  /* dos_shell_queue's lines not run yet */
    /* processes */
    uint16_t   psp;               /* current */
    uint16_t   root_psp;
    uint16_t   dta_seg, dta_off;
    uint16_t   return_code;       /* INT 21h/4Dh: type << 8 | code */
    uint8_t    strategy;          /* INT 21h/58h */
    uint8_t    drive;             /* current drive */
    bool       break_on;          /* BREAK: check Ctrl-C on every call */
    bool       verify;
    /* INT 21h/59h */
    uint16_t   error;
    uint8_t    error_class, error_action, error_locus;
    /* files */
    DosFile    files[DOS_FILES];
    uint8_t   *io;                /* 64 KB for reads and writes */
    uint32_t   temp_counter;      /* names of INT 21h/5Ah */
    /* console */
    uint8_t    con_scan;          /* second byte of an extended key */
    uint8_t    con_column;
    uint8_t    con_line[130];     /* a line read from CON by handle, not given yet */
    uint8_t    con_line_len, con_line_at;
    uint8_t    con_template[128];  /* the last line read: F1 and F3 copy from it */
    uint8_t    con_template_len;
    /* calls */
    DosFrame   frames[DOS_DEPTH];
    unsigned   depth;
    uint16_t   break_ss, break_sp;   /* the stack INT 23h was called with */
    /* date: days since 1980-01-01 */
    uint32_t   days;
    DosMouse   mouse;
    DosXmem    xmem;
    DosDpmi    dpmi;
    DosEmm     emm;
    uint16_t   umb_spacer;        /* the MCB between conventional and upper memory (0: none) */
    bool       umb_linked;        /* INT 21h/5803h */
    /* end */
    bool       finished;
    int        exit_code;
    char       failure[160];
};

/* ---- dos_mouse.c ------------------------------------------------------------- */

/* Installs the driver at boot when there is a pointing device: INT 33h,
 * the BIOS's handler. */
void dos_mouse_install(Dos *d);
/* INT 33h, and a packet from the BIOS (the traps). */
void dos_mouse_int33(Dos *d);
void dos_mouse_packet(Dos *d);

/* ---- dos_xmem.c, dos_xms.c --------------------------------------------------- */

/* XMS error codes, the language of extended memory's failures. */
enum {
    XE_NONE = 0x00, XE_FUNCTION = 0x80, XE_A20 = 0x82, XE_A20_STILL_ON = 0x94,
    XE_NO_HMA = 0x90, XE_HMA_USED = 0x91, XE_HMA_FREE = 0x93,
    XE_NO_MEMORY = 0xA0, XE_NO_HANDLES = 0xA1, XE_HANDLE = 0xA2,
    XE_SOURCE_HANDLE = 0xA3, XE_SOURCE_OFFSET = 0xA4, XE_DEST_HANDLE = 0xA5,
    XE_DEST_OFFSET = 0xA6, XE_LENGTH = 0xA7, XE_NOT_LOCKED = 0xAA, XE_LOCKED = 0xAB,
    XE_LOCK_OVERFLOW = 0xAC, XE_SMALLER_UMB = 0xB0, XE_NO_UMB = 0xB1, XE_UMB_SEGMENT = 0xB2
};

/* The pool from the machine's RAM (none below 1 MB + 64 KB + a page). */
void dos_xmem_init(Dos *d);

/* Free memory in KB: the largest block that can be had, and all of it. */
uint32_t dos_xmem_largest_kb(const Dos *d);
uint32_t dos_xmem_free_kb(const Dos *d);

/* A block of `kb` KB: its handle, or 0 with *error set. */
unsigned dos_xmem_alloc(Dos *d, uint32_t kb, unsigned *error);

/* The block of `handle`, NULL if it is not one. */
DosXblock *dos_xmem_block(Dos *d, unsigned handle);

/* Frees, resizes (moving it when it must and may), locks and unlocks a
 * block; XE_NONE or the error. */
unsigned dos_xmem_free(Dos *d, unsigned handle);
unsigned dos_xmem_resize(Dos *d, unsigned handle, uint32_t kb);
unsigned dos_xmem_lock(Dos *d, unsigned handle);
unsigned dos_xmem_unlock(Dos *d, unsigned handle);

/* Handles not in use. */
unsigned dos_xmem_free_handles(const Dos *d);

/* A system block for the EMM (never an XMS handle, never moved): its
 * handle and physical start, or 0; and its end. */
unsigned dos_xmem_alloc_system(Dos *d, uint32_t kb, uint32_t *start);
void     dos_xmem_free_system(Dos *d, unsigned handle);

/* The XMS driver: installed at boot when there is extended memory; its
 * entry point called (the trap); INT 2Fh/43h. */
void dos_xms_install(Dos *d);
void dos_xms_call(Dos *d);
DosStatus dos_int2f_xms(Dos *d, DosFrame *f);

/* ---- dos_dpmi.c, dos_dpmi31.c ------------------------------------------------- */

/* Writes the stubs into the ROM and forgets any client (at boot). */
void dos_dpmi_install(Dos *d);

/* A message on CON from the DOS itself (straight to the BIOS). */
void dos_console_message(Dos *d, const char *text);

/* Reads CONFIG.SYS into d->sys at boot (its errors said on CON), or the
 * configuration's defaults without one (dos_config.c). */
void dos_config_read(Dos *d);

/* INT 2Fh/16h: the host's presence (1687h) and the others of Windows'
 * function group it answers (1680h, 1686h). */
DosStatus dos_int2f_dpmi(Dos *d, DosFrame *f);

/* The host's traps (DOS_TRAP_DPMI_*). */
X86TrapResult dos_dpmi_trap(Dos *d, uint16_t number);

/* The process `psp` ended: if it is the client, the host forgets it. */
void dos_dpmi_process_ended(Dos *d, uint16_t psp);

/* 0205h set protected-mode `vector`: an interrupt that comes in real mode (the hardware's,
 * 1Ch, 23h, 24h) goes to the client's handler from now on, or no more (its default). */
void dos_dpmi_vector_changed(Dos *d, unsigned vector);
/* Real mode's handler of `vector` (0200h, 0201h, reflections): the IVT's, or what it was
 * when the host took it for the client's protected-mode handler. */
void dos_dpmi_real_vector(Dos *d, unsigned vector, uint16_t *segment, uint16_t *offset);
void dos_dpmi_set_real_vector(Dos *d, unsigned vector, uint16_t segment, uint16_t offset);

/* The services of INT 31h on the client's registers `s` (its state as the
 * host will resume it); DOS_DPMI_REFLECTED when one switched to real mode
 * (0300h-0302h: the CPU is already there). */
enum { DOS_DPMI_DONE, DOS_DPMI_REFLECTED };
unsigned dos_dpmi_int31(Dos *d, X86State *s);

/* Shared by the two files of the host. */
uint16_t dos_dpmi_alloc_descriptors(Dos *d, unsigned count);
bool     dos_dpmi_free_descriptor(Dos *d, uint16_t selector);
bool     dos_dpmi_descriptor_ok(const Dos *d, uint16_t selector);
uint32_t dos_dpmi_descriptor_at(const Dos *d, uint16_t selector);   /* linear */
void     dos_dpmi_set_segment(Dos *d, uint16_t selector, uint32_t base, uint32_t limit,
                              unsigned attr);
uint32_t dos_dpmi_selector_base(Dos *d, uint16_t selector);
uint16_t dos_dpmi_segment_selector(Dos *d, uint16_t segment);
void     dos_dpmi_call_real(Dos *d, X86State *client, unsigned kind, uint8_t vector,
                            uint32_t call_struct, unsigned stack_words);
uint16_t dos_dpmi_alloc_callback(Dos *d, uint16_t proc_sel, uint32_t proc_off,
                                 uint16_t struct_sel, uint32_t struct_off);
bool     dos_dpmi_free_callback(Dos *d, uint16_t segment, uint16_t offset);

/* ---- dos_emm.c, dos_ems.c, dos_vcpi.c ------------------------------------------ */

/* Installs the EMM386 equivalent at boot when the configuration asks for
 * it and there is extended memory: the pool, the monitor's tables, upper
 * memory and the page frame; the CPU goes on in V86 mode. */
void dos_emm_install(Dos *d);

/* The CPU to real mode at cs:eip with these segments, registers and flags,
 * or to V86 mode under the monitor when it runs (the DPMI host and VCPI go
 * back to "real mode" this way). */
void dos_emm_enter_real(Dos *d, const uint16_t segs[X86_SEG_COUNT], uint32_t eip,
                        const uint32_t regs[8], uint32_t eflags);

/* The monitor's control registers and tables into `s` (VM, IOPL, the
 * segments are the caller's). */
void dos_emm_load_tables(const Dos *d, X86State *s);

/* The monitor's traps. */
X86TrapResult dos_emm_gate(Dos *d);

/* The pool's 4 KB pages: one taken (its physical address), freed; how
 * many could still be had. */
bool     dos_emm_page_alloc(Dos *d, uint32_t *physical);
void     dos_emm_page_free(Dos *d, uint32_t physical);
bool     dos_emm_page_owned(const Dos *d, uint32_t physical);   /* taken from the pool */
uint32_t dos_emm_pages_free(const Dos *d);
uint32_t dos_emm_pages_total(const Dos *d);
/* Makes sure `count` pages are free in the pool; false if they cannot be. */
bool     dos_emm_reserve(Dos *d, uint32_t count);

/* Linear page `page` (below the end of the tables) maps `physical`. */
void     dos_emm_map(Dos *d, uint32_t page, uint32_t physical);
/* What linear page `page` maps now (physical). */
uint32_t dos_emm_mapped(const Dos *d, uint32_t page);

/* Upper memory blocks for XMS 10h-12h: segment and size in paragraphs. */
unsigned dos_emm_umb_alloc(Dos *d, uint16_t paras, uint16_t *seg, uint16_t *largest);
unsigned dos_emm_umb_free(Dos *d, uint16_t seg);
unsigned dos_emm_umb_resize(Dos *d, uint16_t seg, uint16_t paras, uint16_t *largest);

/* Frees what the EMM holds on the host (the DOS ends). */
void dos_emm_destroy(Dos *d);

/* INT 67h (the trap of its entry) and 5600h's return. */
void dos_ems_call(Dos *d);
X86TrapResult dos_ems_back(Dos *d);
void dos_ems_init(Dos *d);
/* EMMXXXX0's header and INT 67h's entry at DOS_EMM_SEG, `next` the
 * device after it (the List of Lists' chain). */
void dos_ems_put_device(Dos *d, uint32_t next);
void dos_ems_fini(Dos *d);
/* The page frame's segment (0 in NOEMS). */
uint16_t dos_ems_frame(const Dos *d);
/* Maps the frame as `map` says (after a change of the map). */
void dos_ems_apply(Dos *d, unsigned physical_page);

/* VCPI: INT 67h/DEh from V86 mode (`s` the caller's registers), and the
 * protected-mode entry's trap. */
void dos_vcpi_call(Dos *d, X86State *s);
X86TrapResult dos_vcpi_pm(Dos *d);

/* ---- dos.c ----------------------------------------------------------------- */

/* The DOS's own handler of `vector` (20h-2Fh) is still installed. */
bool dos_vector_is_own(const Dos *d, unsigned vector);

/* Sets the CPU to call interrupt `vector` (DOS_CO_INT does it). */
void dos_call_out(Dos *d, DosFrame *f, unsigned vector);

/* Runs INT 21h again with the registers the CPU has now (INT 23h asked
 * for it), the stack at the caller's interrupt frame. */
X86TrapResult dos_restart_int21(Dos *d);

/* Ends the boot: the machine stops with the failure message given. */
DosStatus dos_fail_boot(Dos *d, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);

/* Registers of the frame. */
CORE_INLINE unsigned dos_r8(const DosFrame *f, unsigned r)
{
    return x86_reg8(f->r.r, r);
}

CORE_INLINE void dos_set_r8(DosFrame *f, unsigned r, unsigned v)
{
    x86_set_reg8(f->r.r, r, v);
}

CORE_INLINE unsigned dos_r16(const DosFrame *f, unsigned r)
{
    return x86_reg16(f->r.r, r);
}

CORE_INLINE void dos_set_r16(DosFrame *f, unsigned r, unsigned v)
{
    x86_set_reg16(f->r.r, r, v);
}

/* Flags given back. */
CORE_INLINE void dos_set_flag(DosFrame *f, uint16_t flag, bool on)
{
    f->flags_mask |= flag;
    f->flags_value = (uint16_t)(on ? f->flags_value | flag : f->flags_value & ~flag);
}

/* Success (CF clear) or an error in AX with CF set (kept for INT 21h/59h). */
DosStatus dos_ok(DosFrame *f);
DosStatus dos_error(Dos *d, DosFrame *f, unsigned code);

/* ---- Guest memory (dos_mem.c) ------------------------------------------------ */

CORE_INLINE uint32_t dos_linear(unsigned seg, unsigned offset)
{
    return ((uint32_t)seg << 4) + (offset & 0xFFFF);
}

CORE_INLINE uint8_t dos_peek8(const Dos *d, uint32_t linear)
{
    return x86_cpu_peek8(d->cpu, linear);
}

CORE_INLINE uint16_t dos_peek16(const Dos *d, uint32_t linear)
{
    return x86_cpu_peek16(d->cpu, linear);
}

CORE_INLINE uint32_t dos_peek32(const Dos *d, uint32_t linear)
{
    return x86_cpu_peek32(d->cpu, linear);
}

CORE_INLINE void dos_poke8(Dos *d, uint32_t linear, unsigned value)
{
    x86_cpu_poke8(d->cpu, linear, (uint8_t)value);
}

CORE_INLINE void dos_poke16(Dos *d, uint32_t linear, unsigned value)
{
    x86_cpu_poke16(d->cpu, linear, (uint16_t)value);
}

CORE_INLINE void dos_poke32(Dos *d, uint32_t linear, uint32_t value)
{
    x86_cpu_poke32(d->cpu, linear, value);
}

/* Copies between the host and guest memory (whole pages of RAM at once). */
void dos_read_guest(Dos *d, uint32_t linear, void *out, uint32_t size);
void dos_write_guest(Dos *d, uint32_t linear, const void *data, uint32_t size);
void dos_fill_guest(Dos *d, uint32_t linear, uint8_t value, uint32_t size);

/* Copies `size` bytes between physical addresses (any RAM, devices byte by
 * byte), as XMS moves do; code written over is dropped by the CPU. */
void dos_copy_physical(Dos *d, uint32_t to, uint32_t from, uint32_t size);

/* The same where either side may be a linear address (through the page
 * tables, as the CPU sees it): `to_linear`, `from_linear`. */
void dos_copy_memory(Dos *d, uint32_t to, bool to_linear, uint32_t from, bool from_linear,
                     uint32_t size);

/* Reads an ASCIZ string of at most `max` - 1 bytes; false if it is longer. */
bool dos_read_string(Dos *d, uint32_t linear, char *out, size_t max);

/* Memory blocks. */
void     dos_mem_init(Dos *d, uint16_t first, uint16_t end);
/* Upper memory (DOS=UMB): the DOS takes every UMB from the XMS driver and
 * puts it in the chain behind a system block, unlinked (5803h links it). */
void     dos_mem_add_umbs(Dos *d);
unsigned dos_mem_alloc(Dos *d, uint16_t paras, uint16_t owner, uint16_t *seg, uint16_t *largest);
unsigned dos_mem_free(Dos *d, uint16_t seg);
unsigned dos_mem_resize(Dos *d, uint16_t seg, uint16_t paras, uint16_t *largest);
void     dos_mem_free_owned(Dos *d, uint16_t owner);
void     dos_mem_set_name(Dos *d, uint16_t seg, const char *name);
void     dos_mem_set_owner(Dos *d, uint16_t seg, uint16_t owner);
uint16_t dos_mem_size(const Dos *d, uint16_t seg);

DosStatus dos_int21_alloc(Dos *d, DosFrame *f);      /* 48h */
DosStatus dos_int21_free(Dos *d, DosFrame *f);       /* 49h */
DosStatus dos_int21_resize(Dos *d, DosFrame *f);     /* 4Ah */
DosStatus dos_int21_strategy(Dos *d, DosFrame *f);   /* 58h */

/* ---- Paths (dos_path.c) ---------------------------------------------------- */

/* The canonical form of the ASCIZ path at `linear`; 0 or a DOS error. */
unsigned dos_path_parse(Dos *d, uint32_t linear, DosPath *out);
unsigned dos_path_parse_text(Dos *d, const char *text, DosPath *out);

/* A character DOS allows in file names (no wildcards, no separators). */
bool dos_name_char(char c);

/* The canonical 8.3 form of the name of `n` chars at `name` (capitals);
 * false if it is not a valid name (wildcards are not). */
bool dos_name_canonical(const char *name, size_t n, char out[13]);

/* The device a name stands for (any directory, any extension). */
DosDevice dos_device_of(const Dos *d, const char *name83);

/* "NAME.EXT" <-> the 11 bytes of the FCB form. */
void dos_name_to_fcb(const char *name, char fcb[11]);
void dos_name_from_fcb(const char fcb[11], char *out);

/* A drive exists: the system drive, or one with something mounted. */
bool dos_drive_valid(const Dos *d, unsigned drive);

/* Writes the CDS entry of `drive` from the DOS's state. */
void dos_cds_update(Dos *d, unsigned drive);

DosStatus dos_int21_select_drive(Dos *d, DosFrame *f);   /* 0Eh */
DosStatus dos_int21_current_drive(Dos *d, DosFrame *f);  /* 19h */
DosStatus dos_int21_parse_name(Dos *d, DosFrame *f);     /* 29h */
DosStatus dos_int21_chdir(Dos *d, DosFrame *f);          /* 3Bh */
DosStatus dos_int21_getcwd(Dos *d, DosFrame *f);         /* 47h */
DosStatus dos_int21_truename(Dos *d, DosFrame *f);       /* 60h */

/* Parses a file name into an FCB as INT 21h/29h does; returns AL. */
unsigned dos_parse_fcb_name(Dos *d, uint32_t *linear, uint32_t fcb, unsigned flags);

/* ---- Host directories (dos_host.c) -------------------------------------------- */

CoreStatus dos_host_create(Dos *d, CoreError *err);
void       dos_host_destroy(Dos *d);
/* Frees the mounts (the DOS ends). */
void       dos_mounts_free(Dos *d);

/* The host path of an existing file or directory (empty for directories
 * only mounts make and the DOS's own files: entry->image); 0 or a DOS
 * error. */
unsigned dos_host_find(Dos *d, const DosPath *path, CoreStrBuf *host, DosEntry *entry);

/* The host path for a new entry named by the path's last name (or the
 * existing one's); 0 or a DOS error (path not found; DE_ACCESS where
 * nothing can be made: a read-only mount, a directory only mounts make). */
unsigned dos_host_target(Dos *d, const DosPath *path, CoreStrBuf *host, bool *exists,
                         DosEntry *entry);

/* The DOS added or removed the entry at `host` (named `name83` to DOS):
 * the cached listing of its directory follows. */
void dos_host_added(Dos *d, const char *host, const char *name83, bool is_dir);
void dos_host_removed(Dos *d, const char *host);

/* A device in a directory ("DIR\NUL") exists only when the directory does. */
unsigned dos_host_device_dir(Dos *d, const DosPath *path);

/* DOS date and time of a host time. */
void dos_host_time(const Dos *d, int64_t mtime_ns, uint16_t *date, uint16_t *time);
int64_t dos_host_mtime(const Dos *d, uint16_t date, uint16_t time);

DosStatus dos_int21_find_first(Dos *d, DosFrame *f);   /* 4Eh */
DosStatus dos_int21_find_next(Dos *d, DosFrame *f);    /* 4Fh */

/* ---- The shell (dos_shell.c) --------------------------------------------------- */

/* COMMAND.COM, one of the DOS's own files in the system drive's root. */
const uint8_t *dos_shell_image(size_t *size);
/* Its calls into the ROM (DR_SHELL_START once, then DR_SHELL). */
X86TrapResult dos_shell_trap(Dos *d, bool start);
void dos_shell_destroy(Dos *d);

/* ---- Files (dos_file.c) ------------------------------------------------------ */

void dos_files_init(Dos *d);
void dos_files_fini(Dos *d);

/* Opens a device as a new SFT entry; its index or -1. */
int dos_file_open_device(Dos *d, DosDevice device);

/* The SFT entry of a handle of the current process, or NULL. */
DosFile *dos_file_of_handle(Dos *d, unsigned handle);

/* JFT of a PSP: where it is and how big. */
uint32_t dos_jft(const Dos *d, uint16_t psp, unsigned *size);

/* Handles of a new process (EXEC): copies of the parent's inheritable ones. */
void dos_files_inherit(Dos *d, uint16_t parent, uint16_t child);

/* Closes every handle of a process (it ended). */
void dos_files_close_all(Dos *d, uint16_t psp);

/* Reads or writes bytes of a file or device other than CON at its
 * position; 0 or a DOS error. */
unsigned dos_file_read(Dos *d, DosFile *file, void *data, uint32_t count, uint32_t *got);
unsigned dos_file_write(Dos *d, DosFile *file, const void *data, uint32_t count);

/* Opens a program file to load it: its whole content (core_free). */
unsigned dos_file_load(Dos *d, const DosPath *path, uint8_t **data, size_t *size);

/* Closes a handle of the current process (nothing if it is not open). */
void dos_int21_close_handle(Dos *d, unsigned handle);

DosStatus dos_int21_create(Dos *d, DosFrame *f);         /* 3Ch */
DosStatus dos_int21_open(Dos *d, DosFrame *f);           /* 3Dh */
DosStatus dos_int21_close(Dos *d, DosFrame *f);          /* 3Eh */
DosStatus dos_int21_read(Dos *d, DosFrame *f);           /* 3Fh */
DosStatus dos_int21_write(Dos *d, DosFrame *f);          /* 40h */
DosStatus dos_int21_delete(Dos *d, DosFrame *f);         /* 41h */
DosStatus dos_int21_seek(Dos *d, DosFrame *f);           /* 42h */
DosStatus dos_int21_attributes(Dos *d, DosFrame *f);     /* 43h */
DosStatus dos_int21_ioctl(Dos *d, DosFrame *f);          /* 44h */
DosStatus dos_int21_dup(Dos *d, DosFrame *f);            /* 45h */
DosStatus dos_int21_dup2(Dos *d, DosFrame *f);           /* 46h */
DosStatus dos_int21_mkdir(Dos *d, DosFrame *f);          /* 39h */
DosStatus dos_int21_rmdir(Dos *d, DosFrame *f);          /* 3Ah */
DosStatus dos_int21_rename(Dos *d, DosFrame *f);         /* 56h */
DosStatus dos_int21_file_time(Dos *d, DosFrame *f);      /* 57h */
DosStatus dos_int21_create_temp(Dos *d, DosFrame *f);    /* 5Ah */
DosStatus dos_int21_create_new(Dos *d, DosFrame *f);     /* 5Bh */
DosStatus dos_int21_handle_count(Dos *d, DosFrame *f);   /* 67h */
DosStatus dos_int21_commit(Dos *d, DosFrame *f);         /* 68h, 6Ah */
DosStatus dos_int21_open_ext(Dos *d, DosFrame *f);       /* 6Ch */
DosStatus dos_int21_free_space(Dos *d, DosFrame *f);     /* 36h */

/* ---- Console (dos_console.c) ------------------------------------------------- */

/* Coroutines of level `lv`: write f->out_* to CON; read a key into f->key
 * (waiting, or not when it may stay unready). */
DosStatus dos_con_write(Dos *d, DosFrame *f, unsigned lv);
DosStatus dos_con_key(Dos *d, DosFrame *f, unsigned lv, bool wait);


/* Ctrl-C or Ctrl-Break waits in the keyboard buffer: takes it. */
bool dos_break_pending(Dos *d);

/* The Ctrl-C sequence: "^C", then INT 23h. */
DosStatus dos_break(Dos *d, DosFrame *f);

/* After INT 23h returns. */
X86TrapResult dos_break_return(Dos *d);

DosStatus dos_int21_read_echo(Dos *d, DosFrame *f);      /* 01h */
DosStatus dos_int21_write_char(Dos *d, DosFrame *f);     /* 02h */
DosStatus dos_int21_aux_in(Dos *d, DosFrame *f);         /* 03h */
DosStatus dos_int21_nothing(Dos *d, DosFrame *f);        /* 04h, 05h */
DosStatus dos_int21_direct_io(Dos *d, DosFrame *f);      /* 06h */
DosStatus dos_int21_read_raw(Dos *d, DosFrame *f);       /* 07h */
DosStatus dos_int21_read_key(Dos *d, DosFrame *f);       /* 08h */
DosStatus dos_int21_write_string(Dos *d, DosFrame *f);   /* 09h */
DosStatus dos_int21_read_line(Dos *d, DosFrame *f);      /* 0Ah */
DosStatus dos_int21_input_status(Dos *d, DosFrame *f);   /* 0Bh */
DosStatus dos_int21_flush_input(Dos *d, DosFrame *f);    /* 0Ch */
DosStatus dos_int29(Dos *d, DosFrame *f);
DosStatus dos_int21_read_con(Dos *d, DosFrame *f);       /* 3Fh on CON */
DosStatus dos_int21_write_con(Dos *d, DosFrame *f);      /* 40h on CON */

/* ---- Processes (dos_process.c) ----------------------------------------------- */

/* The root process, then the program of the configuration. */
DosStatus dos_process_boot(Dos *d);

/* Ends the current process: type 0 normal, 1 Ctrl-C, 2 critical error, 3 TSR
 * (keeping `keep` paragraphs). */
DosStatus dos_terminate(Dos *d, unsigned code, unsigned type, uint16_t keep);

DosStatus dos_int21_terminate_old(Dos *d, DosFrame *f);   /* 00h, INT 20h */
DosStatus dos_int21_create_psp(Dos *d, DosFrame *f);      /* 26h */
DosStatus dos_int21_keep(Dos *d, DosFrame *f);            /* 31h */
DosStatus dos_int21_exec(Dos *d, DosFrame *f);            /* 4Bh */
DosStatus dos_int21_exit(Dos *d, DosFrame *f);            /* 4Ch */
DosStatus dos_int21_return_code(Dos *d, DosFrame *f);     /* 4Dh */
DosStatus dos_int21_set_psp(Dos *d, DosFrame *f);         /* 50h */
DosStatus dos_int21_get_psp(Dos *d, DosFrame *f);         /* 51h, 62h */
DosStatus dos_int21_child_psp(Dos *d, DosFrame *f);       /* 55h */
DosStatus dos_int27(Dos *d, DosFrame *f);

/* ---- The rest (dos_info.c) --------------------------------------------------- */

void dos_info_init(Dos *d);   /* tables, LoL, devices, DPBs; the date */

DosStatus dos_int21_set_dta(Dos *d, DosFrame *f);         /* 1Ah */
DosStatus dos_int21_get_dta(Dos *d, DosFrame *f);         /* 2Fh */
DosStatus dos_int21_drive_info(Dos *d, DosFrame *f);      /* 1Bh, 1Ch */
DosStatus dos_int21_dpb(Dos *d, DosFrame *f);             /* 1Fh, 32h */
DosStatus dos_int21_set_vector(Dos *d, DosFrame *f);      /* 25h */
DosStatus dos_int21_get_vector(Dos *d, DosFrame *f);      /* 35h */
DosStatus dos_int21_get_date(Dos *d, DosFrame *f);        /* 2Ah */
DosStatus dos_int21_set_date(Dos *d, DosFrame *f);        /* 2Bh */
DosStatus dos_int21_get_time(Dos *d, DosFrame *f);        /* 2Ch */
DosStatus dos_int21_set_time(Dos *d, DosFrame *f);        /* 2Dh */
DosStatus dos_int21_set_verify(Dos *d, DosFrame *f);      /* 2Eh */
DosStatus dos_int21_version(Dos *d, DosFrame *f);         /* 30h */
DosStatus dos_int21_break(Dos *d, DosFrame *f);           /* 33h */
DosStatus dos_int21_indos(Dos *d, DosFrame *f);           /* 34h */
DosStatus dos_int21_switch_char(Dos *d, DosFrame *f);     /* 37h */
DosStatus dos_int21_country(Dos *d, DosFrame *f);         /* 38h */
DosStatus dos_int21_lol(Dos *d, DosFrame *f);             /* 52h */
DosStatus dos_int21_get_verify(Dos *d, DosFrame *f);      /* 54h */
DosStatus dos_int21_ext_error(Dos *d, DosFrame *f);       /* 59h */
DosStatus dos_int21_network(Dos *d, DosFrame *f);         /* 5Dh-5Fh */
DosStatus dos_int21_dbcs(Dos *d, DosFrame *f);            /* 63h */
DosStatus dos_int21_country_ext(Dos *d, DosFrame *f);     /* 65h */
DosStatus dos_int21_code_page(Dos *d, DosFrame *f);       /* 66h */
DosStatus dos_int21_lfn(Dos *d, DosFrame *f);             /* 71h */
DosStatus dos_int21_disk_reset(Dos *d, DosFrame *f);      /* 0Dh */
DosStatus dos_int25(Dos *d, DosFrame *f);                 /* and 26h */

/* The BIOS tick count and the date it goes with (midnight passes). */
void dos_clock(Dos *d, uint32_t *ticks);

#endif /* EMU_DOS_DOS_INTERNAL_H */
