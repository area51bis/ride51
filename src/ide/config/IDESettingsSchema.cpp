#include "ide/config/IDESettingsSchema.h"

#include "ide/build/IDEToolchains.h"
#include "ide/tools/IDECatalog.h"

#include <string.h>

/* ---- The settings ----------------------------------------------------------- */

static const IDESettingValue OPTIMIZE[] = {
    { "none", "None (best for debugging)" },
    { "size", "Size" },
    { "speed", "Speed" },
    { NULL, NULL },
};

static const IDESettingValue DEBUG_INFO[] = {
    { "none", "None" },
    { "lines", "Source lines" },
    { "full", "Full (names and types)" },
    { NULL, NULL },
};

static const IDESettingValue WARNINGS[] = {
    { "none", "None" },
    { "default", "The tool's usual ones" },
    { "all", "All" },
    { NULL, NULL },
};

static const IDESettingValue DOS_CPU[] = {
    { "8086", "8086/8088" },
    { "186", "80186" },
    { "286", "80286" },
    { "386", "80386" },
    { "486", "80486" },
    { NULL, NULL },
};

static const IDESettingValue DOS_MODE[] = {
    { "real", "Real mode (16-bit)" },
    { "protected", "Protected mode (32-bit, with an extender)" },
    { NULL, NULL },
};

static const IDESettingValue DOS_FORMAT[] = {
    { "exe", ".EXE" },
    { "com", ".COM" },
    { NULL, NULL },
};

static const IDESettingValue DOS_MEMORY_MODEL[] = {
    { "small", "Small (one code and one data segment)" },
    { "medium", "Medium (far code, one data segment)" },
    { "compact", "Compact (one code segment, far data)" },
    { "large", "Large (far code and data)" },
    { "huge", "Huge (as large, arrays over 64 KB)" },
    { NULL, NULL },
};

static const IDESettingValue DOS_RAM[] = {
    { "1", "1 MB" },   { "2", "2 MB" },   { "4", "4 MB" },   { "8", "8 MB" },
    { "16", "16 MB" }, { "32", "32 MB" }, { "64", "64 MB" }, { NULL, NULL },
};

static const IDESettingValue DOS_PROCESSOR[] = {
    { "program", "Default" }, { "386", "386" }, { "486", "486" },
    { NULL, NULL },
};

static const IDESettingValue DOS_MHZ[] = {
    { "8", "8 MHz" },   { "12", "12 MHz" }, { "16", "16 MHz" }, { "25", "25 MHz" },
    { "33", "33 MHz" }, { "40", "40 MHz" }, { "50", "50 MHz" }, { "66", "66 MHz" },
    { "100", "100 MHz" }, { NULL, NULL },
};

static const IDESettingValue DOS_VIDEO[] = {
    { "svga", "SVGA (S3, VESA)" }, { "vga", "VGA" }, { "ega", "EGA" }, { "cga", "CGA" },
    { NULL, NULL },
};

static const IDESettingValue DOS_SOUND[] = {
    { "sb16", "Sound Blaster 16" }, { "sbpro2", "Sound Blaster Pro 2" },
    { "sbpro", "Sound Blaster Pro" }, { "sb2", "Sound Blaster 2.0" }, { "adlib", "AdLib" },
    { "none", "None" }, { NULL, NULL },
};

static const IDESettingValue RUN_SCREEN[] = {
    { "panel", "In the IDE (the Screen panel)" },
    { "window", "In the emulator's own window" },
    { NULL, NULL },
};

static const IDESettingValue ZX_MACHINE[] = {
    { "48k", "ZX Spectrum 48K" },
    { "128k", "ZX Spectrum 128K" },
    { "plus2a", "ZX Spectrum +2A" },
    { "plus3", "ZX Spectrum +3" },
    { "pentagon", "Pentagon 128" },
    { "inves", "Inves Spectrum+" },
    { NULL, NULL },
};

static const IDESettingValue ZX_ROMS[] = {
    { "default", "Default" },
    { "sinclair", "Sinclair (English)" },
    { "spanish", "Sinclair (Spanish)" },
    { "plus2", "+2 (English)" },
    { "plus2-spanish", "+2 (Spanish)" },
    { "plus2-french", "+2 (French)" },
    { "plus3", "+3 v4.0 (English)" },
    { "plus3-41", "+3 v4.1 (English)" },
    { "plus3-spanish", "+3 (Spanish)" },
    { "pentagon", "Pentagon" },
    { "inves", "Inves" },
    { NULL, NULL },
};

static const IDESettingValue ZX_OUTPUT[] = {
    { "sna", ".SNA (snapshot)" },
    { "tap", ".TAP (tape)" },
    { "trd", ".TRD (TR-DOS disk)" },
    { "dsk", ".DSK (+3 disk)" },
    { NULL, NULL },
};

/* The settings of every Z80 machine. */
#define Z80_PLATFORMS "zxspectrum;amstradcpc;msx;sms"

static const IDESettingValue CPC_MACHINE[] = {
    { "464", "Amstrad CPC 464" },
    { "6128", "Amstrad CPC 6128" },
    { NULL, NULL },
};

static const IDESettingValue CPC_CRTC[] = {
    { "model", "Default" },
    { "0", "Type 0 (HD6845S / UM6845)" },
    { "1", "Type 1 (UM6845R)" },
    { "2", "Type 2 (MC6845)" },
    { "3", "Type 3 (AMS40489)" },
    { "4", "Type 4 (AMS40226)" },
    { NULL, NULL },
};

static const IDESettingValue MSX_SCREEN[] = {
    { "0", "SCREEN 0 (40 x 24 text)" },
    { "1", "SCREEN 1 (32 x 24 text)" },
    { "2", "SCREEN 2 (256 x 192)" },
    { "3", "SCREEN 3 (64 x 48 blocks)" },
    { "5", "SCREEN 5 (256 x 212, MSX2)" },
    { NULL, NULL },
};

static const IDESettingValue CPC_MODE[] = {
    { "0", "Mode 0 (160 x 200, 16 pens)" },
    { "1", "Mode 1 (320 x 200, 4 pens)" },
    { "2", "Mode 2 (640 x 200, 2 pens)" },
    { NULL, NULL },
};

static const IDESettingValue CPC_OUTPUT[] = {
    { "cdt", ".CDT (tape)" },
    { "sna", ".SNA (snapshot)" },
    { "dsk", ".DSK (disk)" },
    { NULL, NULL },
};

static const IDESettingValue MSX_MACHINE[] = {
    { "cbios", "C-BIOS MSX1" },
    { "cbios-eu", "C-BIOS MSX1 (50 Hz)" },
    { "cbios-br", "C-BIOS MSX1 (Brazil)" },
    { "cbios-jp", "C-BIOS MSX1 (Japan)" },
    { "cbios-msx2", "C-BIOS MSX2" },
    { "cbios-msx2-eu", "C-BIOS MSX2 (50 Hz)" },
    { "cbios-msx2-br", "C-BIOS MSX2 (Brazil)" },
    { "cbios-msx2-jp", "C-BIOS MSX2 (Japan)" },
    { "vg8020", "Philips VG 8020" },
    { "nms8245", "Philips NMS 8245" },
    { "svi728-es", "Spectravideo SVI-728 (Spain)" },
    { "v20-fr", "Canon V-20 (France)" },
    { "cf2700-de", "Panasonic CF-2700 (Germany)" },
    { "cf2700-gb", "Panasonic CF-2700 (UK)" },
    { NULL, NULL },
};

static const IDESettingValue MSX_OUTPUT[] = {
    { "rom", ".ROM (cartridge)" },
    { "cas", ".CAS (tape)" },
    { NULL, NULL },
};

static const IDESettingValue SMS_MACHINE[] = {
    { "sms", "Master System" },
    { "sms-pal", "Master System (PAL)" },
    { "sms2", "Master System II" },
    { "sms2-pal", "Master System II (PAL)" },
    { "sms-jp", "Master System (Japan)" },
    { NULL, NULL },
};

static const IDESettingValue NES_MACHINE[] = {
    { "ntsc", "NES (NTSC)" },
    { "pal", "NES (PAL)" },
    { "famicom", "Famicom" },
    { "dendy", "Dendy" },
    { NULL, NULL },
};

static const IDESettingValue SMS_CODE[] = {
    { "rom", "ROM" },
    { "ram", "RAM" },
    { NULL, NULL },
};

static const IDESettingValue EDITOR_STRIP[] = {
    { "none", "None" },
    { "modified", "Modified lines" },
    { "all", "All" },
    { NULL, NULL },
};

#define FIXED(values)    IDE_CHOICES_FIXED, values, 0, 0
#define NO_CHOICES       IDE_CHOICES_NONE, NULL, 0, 0
#define RANGE(min, max)  IDE_CHOICES_NONE, NULL, min, max

static const IDESettingInfo SETTINGS[] = {
    /* Tools */
    { "toolchain", IDE_SETTING_CHOICE, NULL, IDE_CATEGORY_TOOLS, NULL, "Toolchain",
      "The compiler and its linker, or the assembler that makes the whole program, "
      "that builds the project",
      IDE_CHOICES_TOOLCHAINS, NULL, 0, 0 },
    { "assembler", IDE_SETTING_CHOICE, NULL, IDE_CATEGORY_TOOLS, NULL, "Assembler",
      "The assembler of the project's assembler files, whose objects the toolchain's linker "
      "takes", IDE_CHOICES_ASSEMBLERS, NULL, 0, 0 },
    /* Build */
    { "build.optimize", IDE_SETTING_CHOICE, "\"none\"", IDE_CATEGORY_BUILD, NULL, "Optimization",
      "What the compiler makes the code better at", FIXED(OPTIMIZE) },
    { "build.debugInfo", IDE_SETTING_CHOICE, "\"full\"", IDE_CATEGORY_BUILD, NULL,
      "Debugging information", "What the debugger is told about the program", FIXED(DEBUG_INFO) },
    { "build.defines", IDE_SETTING_STRING_LIST, "[]", IDE_CATEGORY_BUILD, NULL, "Defines",
      "Macros defined for every source: NAME or NAME=value", NO_CHOICES },
    { "build.includeDirs", IDE_SETTING_PATH_LIST, "[]", IDE_CATEGORY_BUILD, NULL,
      "Include directories", "Where headers and included files are looked for, after the "
      "source's own directory", NO_CHOICES },
    { "build.libraryDirs", IDE_SETTING_PATH_LIST, "[]", IDE_CATEGORY_BUILD, NULL,
      "Library directories", "Where the linker looks for libraries", NO_CHOICES },
    { "build.libraries", IDE_SETTING_STRING_LIST, "[]", IDE_CATEGORY_BUILD, NULL, "Libraries",
      "Libraries linked into the program, besides the toolchain's own: one of the catalog by "
      "its name (allegro; allegro:debug, its debugging build), with its headers and the "
      "libraries it needs (installed from Platforms and tools); any other by the name its "
      "linker takes", NO_CHOICES },
    { "build.warnings", IDE_SETTING_CHOICE, "\"default\"", IDE_CATEGORY_BUILD, NULL, "Warnings",
      "Which warnings the tools give", FIXED(WARNINGS) },
    { "build.warningsAsErrors", IDE_SETTING_BOOL, "false", IDE_CATEGORY_BUILD, NULL,
      "Warnings are errors", "A warning fails the build", NO_CHOICES },
    /* MS-DOS */
    { "cpu", IDE_SETTING_CHOICE, "\"8086\"", IDE_CATEGORY_PLATFORM, "msdos", "Processor",
      "The oldest processor the program runs on: the code may use its instructions; dos51 "
      "runs it on a 486 DX for the 486, on a 386 DX otherwise",
      FIXED(DOS_CPU) },
    { "dos.mode", IDE_SETTING_CHOICE, "\"real\"", IDE_CATEGORY_PLATFORM, "msdos", "Mode",
      "How the program runs: in real mode, or in protected mode through a DOS extender",
      FIXED(DOS_MODE) },
    { "dos.format", IDE_SETTING_CHOICE, "\"exe\"", IDE_CATEGORY_PLATFORM, "msdos",
      "Program file", "The kind of DOS program built", FIXED(DOS_FORMAT) },
    { "dos.memoryModel", IDE_SETTING_CHOICE, "\"small\"", IDE_CATEGORY_PLATFORM, "msdos",
      "Memory model", "How code and data are addressed in real mode", FIXED(DOS_MEMORY_MODEL) },
    /* ZX Spectrum */
    { "zx.machine", IDE_SETTING_CHOICE, "\"48k\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "Model", "The Spectrum the program is built for (its memory and banks) and runs on: "
      "the +2A and the +3 have the 128K's memory (and RAM everywhere through 1FFDh), the +3 "
      "+3DOS disks; the Pentagon 128 the 128K's memory, TR-DOS disks and Turbo Sound; the "
      "Inves Spectrum+ the 48K's memory", FIXED(ZX_MACHINE) },
    { "zx.roms", IDE_SETTING_CHOICE, "\"default\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "ROMs", "The ROMs the model runs in zx51 (D-070). Default: the model's own (Sinclair's "
      "for the 48K and the 128K, the +3's 4.1 for the +2A and 4.0 for the +3, the 128K's "
      "with TR-DOS for the Pentagon, Investronica's for the Inves); Sinclair's English ROMs "
      "run on the 48K, the 128K and the Pentagon, the Spanish ones on the 48K and the 128K, "
      "the +2's on the 128K, the +3's on the +2A and the +3, the Pentagon's (TR-DOS in the "
      "128K's menu) on the Pentagon; the emulator refuses ROMs the model does not run",
      FIXED(ZX_ROMS) },
    { "zx.output", IDE_SETTING_CHOICE, "\"sna\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "Program file", "The kind of Spectrum program built: a snapshot, a tape LOAD \"\" loads, a "
      "TR-DOS disk the Pentagon boots or a +3DOS disk the +3 boots", FIXED(ZX_OUTPUT) },
    { "zx.org", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "Start address", "Where the program's code starts (0x8000 when empty)", NO_CHOICES },
    /* Amstrad CPC */
    { "cpc.machine", IDE_SETTING_CHOICE, "\"6128\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Model", "The CPC the program is built for and runs on: the 6128 has 128 KB (the "
      "PAL's banks) and a disk drive, the 464 64 KB and a tape deck", FIXED(CPC_MACHINE) },
    { "cpc.crtc", IDE_SETTING_CHOICE, "\"model\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "CRTC", "The CRTC type cpc51 runs the program with (15 §4): CPCs were made with five; "
      "a program that changes the CRTC's registers as the picture is drawn may only work "
      "on some. Default: the model's (type 0 on the 464, 1 on the 6128)", FIXED(CPC_CRTC) },
    { "cpc.mode", IDE_SETTING_CHOICE, "\"1\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Screen mode", "The screen mode a Z51 program starts in and its library is compiled for "
      "(D-085): 0 160 x 200 with 16 pens, 1 320 x 200 with 4 (the CPC's at power on), 2 640 x "
      "200 with 2", FIXED(CPC_MODE) },
    { "cpc.mode0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Also mode 0", "A mode the Z51 program may change to as it runs (set_screen_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "cpc.mode1", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Also mode 1", "A mode the Z51 program may change to as it runs (set_screen_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "cpc.mode2", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Also mode 2", "A mode the Z51 program may change to as it runs (set_screen_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "cpc.output", IDE_SETTING_CHOICE, "\"cdt\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Program file", "The kind of CPC program built: a tape RUN\" loads, a snapshot, started, "
      "the firmware not set up, or a disk (a toolchain that makes some only says so)",
      FIXED(CPC_OUTPUT) },
    { "cpc.org", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Start address", "Where the program's code starts (0x4000 when empty)", NO_CHOICES },
    /* MSX */
    { "msx.machine", IDE_SETTING_CHOICE, "\"cbios\"", IDE_CATEGORY_PLATFORM, "msx", "Model",
      "The MSX msx51 runs the program on, and a Z51 program is built for: an MSX1, or an MSX2 "
      "(C-BIOS MSX2, the NMS 8245: SCREEN 5 too). C-BIOS is shipped, without MSX-BASIC; the "
      "other models' ROMs are yours, in config/msx51/roms",
      FIXED(MSX_MACHINE) },
    { "msx.output", IDE_SETTING_CHOICE, "\"rom\"", IDE_CATEGORY_PLATFORM, "msx",
      "Program file", "The kind of MSX program built: a cartridge the BIOS starts, or a tape's "
      "binary program (BLOAD\"CAS:\",R; msx51 starts it at once) (a toolchain that makes one "
      "only says so)", FIXED(MSX_OUTPUT) },
    { "msx.screen", IDE_SETTING_CHOICE, "\"2\"", IDE_CATEGORY_PLATFORM, "msx",
      "Screen mode", "The screen mode a Z51 program starts in and its library is compiled for "
      "(D-085), as MSX-BASIC's SCREEN: 0 text of 40 x 24, 1 text of 32 x 24, 2 256 x 192 "
      "pixels, 3 64 x 48 blocks, 5 256 x 212 pixels of 16 colors (an MSX2's)",
      FIXED(MSX_SCREEN) },
    { "msx.screen0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "msx",
      "Also SCREEN 0", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "msx.screen1", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "msx",
      "Also SCREEN 1", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "msx.screen2", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "msx",
      "Also SCREEN 2", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "msx.screen3", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "msx",
      "Also SCREEN 3", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "msx.screen5", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "msx",
      "Also SCREEN 5", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085; an MSX2's)",
      NO_CHOICES },
    /* Master System */
    { "sms.machine", IDE_SETTING_CHOICE, "\"sms\"", IDE_CATEGORY_PLATFORM, "sms", "Model",
      "The Master System sms51 runs the program on: the first model or the II (its VDP has 224 "
      "and 240 lines too), at 60 Hz (NTSC) or 50 Hz (PAL), or a Japanese one",
      FIXED(SMS_MACHINE) },
    { "sms.code", IDE_SETTING_CHOICE, "\"rom\"", IDE_CATEGORY_PLATFORM, "sms",
      "Code location", "Where a Z51 program's code runs: in the cartridge's ROM (its variables "
      "in the RAM), or copied to the RAM (about 8 KB at most)", FIXED(SMS_CODE) },
    /* NES */
    { "nes.machine", IDE_SETTING_CHOICE, "\"ntsc\"", IDE_CATEGORY_PLATFORM, "nes", "Model",
      "The NES nes51 runs the program on: the American and Japanese at 60 Hz (NTSC), the "
      "European at 50 Hz (PAL), the Famicom, or the Dendy (50 Hz, the NTSC's speed of play)",
      FIXED(NES_MACHINE) },
    /* Run */
    { "run.arguments", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RUN, NULL, "Arguments",
      "The program's command line (words between blanks; \"quotes\" keep blanks)",
      NO_CHOICES },
    { "dos.ram", IDE_SETTING_CHOICE, "\"16\"", IDE_CATEGORY_RUN, "msdos", "Memory",
      "The PC's memory dos51 runs the program on (extended memory above the first MB; a "
      "program that needs 8 MB needs 8 or more)", FIXED(DOS_RAM) },
    { "dos.cpu", IDE_SETTING_CHOICE, "\"program\"", IDE_CATEGORY_RUN, "msdos", "Processor",
      "The processor dos51 runs the program on (with its math coprocessor: a 386 DX and a "
      "387, a 486 DX): by default the program's (a 486 for a 486's, a 386 otherwise), or "
      "one chosen", FIXED(DOS_PROCESSOR) },
    { "dos.mhz", IDE_SETTING_CHOICE, "\"25\"", IDE_CATEGORY_RUN, "msdos", "Clock",
      "The processor's speed in dos51 (a game timed by the processor runs as fast as this)",
      FIXED(DOS_MHZ) },
    { "dos.video", IDE_SETTING_CHOICE, "\"svga\"", IDE_CATEGORY_RUN, "msdos", "Video card",
      "The PC's video card in dos51", FIXED(DOS_VIDEO) },
    { "dos.sound", IDE_SETTING_CHOICE, "\"sb16\"", IDE_CATEGORY_RUN, "msdos", "Sound card",
      "The PC's sound card in dos51", FIXED(DOS_SOUND) },
    { "run.fastLoad", IDE_SETTING_BOOL, "true", IDE_CATEGORY_RUN, Z80_PLATFORMS,
      "Fast tape loading", "A tape's program loads at once (each block the ROM reads put in "
      "memory, the machine at full speed while it loads), or as on the machine, at the "
      "tape's speed", NO_CHOICES },
    { "run.screen", IDE_SETTING_CHOICE, "\"panel\"", IDE_CATEGORY_RUN, NULL, "Screen",
      "Where the emulator shows the program: in the IDE's Screen panel (its keys and mouse "
      "there), or in a window of its own", FIXED(RUN_SCREEN) },
    /* Editor: IntelliJ's Editor ▸ General (Appearance, Smart Keys, Highlight on Caret
     * Movement); the IDE's only */
    { "editor.lineNumbers", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Show line numbers", "Each line's number in the editor's gutter", NO_CHOICES },
    { "editor.tstates", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Show T-states", "Z51: each line's T-states in the gutter, right of its number (what "
      "its code takes, as the compiler counts it)", NO_CHOICES },
    { "editor.whitespaces", IDE_SETTING_BOOL, "false", IDE_CATEGORY_EDITOR, NULL,
      "Show whitespaces", "Spaces shown as dots and tabs as arrows", NO_CHOICES },
    { "editor.indentGuides", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Show indent guides", "A vertical line at each level of indentation, through the "
      "blank lines of a block", NO_CHOICES },
    { "editor.rightMarginGuide", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Show right margin", "A vertical line after the column of the code style's right "
      "margin", NO_CHOICES },
    { "editor.matchedBrace", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Highlight matched brace", "The bracket at the cursor ((), [] or {}, outside strings "
      "and comments) and the one that matches it marked", NO_CHOICES },
    { "editor.autoIndent", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Auto-indent", "Enter starts the new line with the indentation of the line before",
      NO_CHOICES },
    /* Code Style: IntelliJ's Editor ▸ Code Style (Tabs and Indents, Hard wrap at) and its On
     * Save actions; the IDE's, a language's, a project's */
    { "editor.useTabs", IDE_SETTING_BOOL, "false", IDE_CATEGORY_CODE_STYLE, NULL,
      "Use tab character", "Indentation made of tabs (as many as fit, then spaces), or of "
      "spaces only", NO_CHOICES },
    { "editor.tabSize", IDE_SETTING_INT, "4", IDE_CATEGORY_CODE_STYLE, NULL, "Tab size",
      "The columns between tab stops: how wide a tab shows (1 to 16)", RANGE(1, 16) },
    { "editor.indent", IDE_SETTING_INT, "4", IDE_CATEGORY_CODE_STYLE, NULL, "Indent",
      "The columns of one level of indentation: what Tab and Shift+Tab add and take away "
      "(1 to 16)", RANGE(1, 16) },
    { "editor.rightMargin", IDE_SETTING_INT, "80", IDE_CATEGORY_CODE_STYLE, NULL,
      "Right margin (columns)", "The longest a line should be; the editor's guide shows "
      "after it (1 to 500)", RANGE(1, 500) },
    { "editor.stripTrailingSpaces", IDE_SETTING_CHOICE, "\"modified\"", IDE_CATEGORY_CODE_STYLE,
      NULL, "Strip trailing spaces on Save", "Spaces and tabs at the ends of lines removed "
      "when the file is saved: none, those of the lines changed since it was opened or "
      "saved, or all; the lines with a cursor keep theirs", FIXED(EDITOR_STRIP) },
    { "editor.ensureNewline", IDE_SETTING_BOOL, "false", IDE_CATEGORY_CODE_STYLE, NULL,
      "Insert final newline", "A line break added after the last line, if "
      "it has none, when the file is saved", NO_CHOICES },
};

static const char *const CATEGORY_NAMES[IDE_CATEGORY_COUNT] = {
    "Tools", "Build", "Platform", "Tool options", "Run", "Editor", "Code Style",
};

static const char *const TYPE_NAMES[IDE_SETTING_TYPE_COUNT] = {
    "a string", "a list of paths", "a choice", "true or false", "a list of strings",
    "a whole number",
};

static const char RUN_PREFIX[] = "run.";

/* ---- Lookup ----------------------------------------------------------------- */

/* The IDE's own settings, then the catalog's (its tools' and toolchains' own, D-097). */
static int builtInCount()
{
    return (int)CORE_ARRAY_COUNT(SETTINGS);
}

int IDESettingsSchema::count()
{
    return builtInCount() + IDECatalog::instance().settingCount();
}

const IDESettingInfo &IDESettingsSchema::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return index < builtInCount() ? SETTINGS[index]
                                  : IDECatalog::instance().setting(index - builtInCount());
}

const IDESettingInfo *IDESettingsSchema::findBuiltIn(const char *key)
{
    for (int i = 0; i < builtInCount(); i++) {
        if (strcmp(SETTINGS[i].key, key) == 0) {
            return &SETTINGS[i];
        }
    }
    return NULL;
}

int IDESettingsSchema::indexOf(const char *key)
{
    const IDECatalog &catalog = IDECatalog::instance();
    for (int i = 0; i < builtInCount(); i++) {
        if (strcmp(SETTINGS[i].key, key) == 0) {
            return i;
        }
    }
    for (int i = 0; i < catalog.settingCount(); i++) {
        if (strcmp(catalog.setting(i).key, key) == 0) {
            return builtInCount() + i;
        }
    }
    return -1;
}

const IDESettingInfo *IDESettingsSchema::find(const char *key)
{
    int index = indexOf(key);
    return index >= 0 ? &at(index) : NULL;
}

const char *IDESettingsSchema::categoryName(IDESettingCategory category)
{
    return CATEGORY_NAMES[category];
}

const char *IDESettingsSchema::typeName(IDESettingType type)
{
    return TYPE_NAMES[type];
}

bool IDESettingsSchema::appliesTo(const IDESettingInfo &info, const char *platform)
{
    return !info.platform || IDEToolchains::inList(info.platform, platform);
}

bool IDESettingsSchema::isRunKey(const char *key)
{
    const IDESettingInfo *info = find(key);
    return info ? info->category == IDE_CATEGORY_RUN   /* run.*, and the emulator's machine */
                : strncmp(key, RUN_PREFIX, sizeof RUN_PREFIX - 1) == 0;
}

bool IDESettingsSchema::isEditorCategory(IDESettingCategory category)
{
    return (int)category >= (int)IDE_BUILD_CATEGORY_COUNT;
}

bool IDESettingsSchema::isList(IDESettingType type)
{
    return type == IDE_SETTING_PATH_LIST || type == IDE_SETTING_STRING_LIST;
}

void IDESettingsSchema::choiceValues(const IDESettingInfo &info, const char *platform,
                                     UIStringList *out)
{
    const IDESettingValue *v;
    const IDEToolchain    *toolchains[16];
    const char            *assemblers[16];
    int                    i, n;

    switch (info.choices) {
    case IDE_CHOICES_NONE:
        break;
    case IDE_CHOICES_FIXED:
        for (v = info.values; v->value; v++) {
            out->add(v->value);
        }
        break;
    case IDE_CHOICES_TOOLCHAINS:
        n = IDEToolchains::platformToolchains(platform, toolchains,
                                              (int)CORE_ARRAY_COUNT(toolchains));
        for (i = 0; i < n; i++) {
            out->add(toolchains[i]->id);
        }
        break;
    case IDE_CHOICES_ASSEMBLERS:
        n = IDEToolchains::platformAssemblers(platform, assemblers,
                                              (int)CORE_ARRAY_COUNT(assemblers));
        for (i = 0; i < n; i++) {
            out->add(assemblers[i]);
        }
        break;
    }
}

/* ---- Checking --------------------------------------------------------------- */

/* Whether `value` is an array of strings, none empty if `nonEmpty`. */
static bool isStringArray(const CoreJsonValue &value, bool nonEmpty)
{
    size_t i;
    if (value.type != CORE_JSON_ARRAY) {
        return false;
    }
    for (i = 0; i < value.as.array.count; i++) {
        const CoreJsonValue *item = value.as.array.items[i];
        if (item->type != CORE_JSON_STRING || (nonEmpty && item->as.string.len == 0)) {
            return false;
        }
    }
    return true;
}

static bool hasType(IDESettingType type, const CoreJsonValue &value)
{
    switch (type) {
    case IDE_SETTING_STRING:
    case IDE_SETTING_CHOICE:
        return value.type == CORE_JSON_STRING;
    case IDE_SETTING_PATH_LIST:
        return isStringArray(value, true);
    case IDE_SETTING_BOOL:
        return value.type == CORE_JSON_BOOL;
    case IDE_SETTING_STRING_LIST:
        return isStringArray(value, false);
    case IDE_SETTING_INT:
        return value.type == CORE_JSON_NUMBER && value.as.number.is_integer;
    case IDE_SETTING_TYPE_COUNT:
        break;
    }
    return false;
}

bool IDESettingsSchema::check(const IDESettingInfo &info, const char *platform,
                              const CoreJsonValue &value, CoreError *why)
{
    UIStringList values;
    CoreStrBuf   list;
    int          i;
    bool         ok;

    if (!hasType(info.type, value)) {
        core_error_set(why, CORE_STATUS_INVALID_ARGUMENT, "%s must be %s", info.key,
                       typeName(info.type));
        return false;
    }
    if (info.type == IDE_SETTING_INT &&
        (value.as.number.integer < info.minimum || value.as.number.integer > info.maximum)) {
        core_error_set(why, CORE_STATUS_INVALID_ARGUMENT, "%s must be from %d to %d", info.key,
                       info.minimum, info.maximum);
        return false;
    }
    if (info.type != IDE_SETTING_CHOICE) {
        return true;
    }
    choiceValues(info, platform, &values);
    ok = values.find(value.as.string.ptr) >= 0;
    if (!ok) {
        core_strbuf_init(&list);
        for (i = 0; i < values.count(); i++) {
            core_strbuf_append_fmt(&list, "%s\"%s\"", i > 0 ? ", " : "", values.at(i).cStr());
        }
        core_error_set(why, CORE_STATUS_INVALID_ARGUMENT, "%s cannot be \"%s\" (it may be %s)",
                       info.key, value.as.string.ptr,
                       list.len > 0 ? core_strbuf_cstr(&list) : "nothing on this platform");
        core_strbuf_fini(&list);
    }
    return ok;
}

const CoreJsonValue *IDESettingsSchema::defaultValue(const IDESettingInfo &info,
                                                     const char *platform, CoreArena *arena)
{
    UIStringList values;
    CoreStrBuf   text;
    const CoreJsonValue *value = NULL;

    core_strbuf_init(&text);
    if (info.defaultJson) {
        core_strbuf_append_cstr(&text, info.defaultJson);
    } else {
        CoreJsonWriter w;
        choiceValues(info, platform, &values);
        if (values.count() > 0) {
            core_json_writer_init(&w, &text, 0);
            core_json_write_string(&w, core_str_from_cstr(values.at(0).cStr()));
        }
    }
    if (text.len > 0) {
        value = core_json_parse(arena, text.data, text.len, NULL, NULL);
    }
    core_strbuf_fini(&text);
    return value;
}
