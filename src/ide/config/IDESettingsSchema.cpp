#include "ide/config/IDESettingsSchema.h"

#include "ide/build/IDEToolchains.h"
#include "ide/debug/IDEEmulators.h"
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

static const IDESettingValue DOS_PROCESSOR[] = {
    { "program", "Default" }, { "386", "386" }, { "486", "486" },
    { NULL, NULL },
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

static const IDESettingValue ZX81_MACHINE[] = {
    { "zx81", "ZX81" },
    { "zx81-1k", "ZX81 (1 KB)" },
    { "zx80-8k", "ZX80 (8 KB ROM)" },
    { NULL, NULL },
};

static const IDESettingValue ZX80_MACHINE[] = {
    { "zx80", "ZX80" },
    { "zx80-1k", "ZX80 (1 KB)" },
    { NULL, NULL },
};

static const IDESettingValue ZX_OUTPUT[] = {
    { "sna", ".SNA (snapshot)" },
    { "tap", ".TAP (tape)" },
    { "tzx", ".TZX (tape)" },
    { "trd", ".TRD (TR-DOS disk)" },
    { "dsk", ".DSK (+3 disk)" },
    { NULL, NULL },
};

static const IDESettingValue CPC_MACHINE[] = {
    { "464", "Amstrad CPC 464" },
    { "6128", "Amstrad CPC 6128" },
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

static const IDESettingValue GG_MACHINE[] = {
    { "gg", "Game Gear" },
    { "gg-jp", "Game Gear (Japan)" },
    { NULL, NULL },
};

/* The TMS9918's modes (the SG-1000's, the ColecoVision's) */
static const IDESettingValue TMS_SCREEN[] = {
    { "0", "Mode 0 (40 x 24 text)" },
    { "1", "Mode 1 (32 x 24 text)" },
    { "2", "Mode 2 (256 x 192)" },
    { "3", "Mode 3 (64 x 48 blocks)" },
    { NULL, NULL },
};

static const IDESettingValue SG1000_MACHINE[] = {
    { "sg1000", "SG-1000" },
    { "sc3000", "SC-3000" },
    { "sc3000-pal", "SC-3000 (PAL)" },
    { NULL, NULL },
};

static const IDESettingValue COLECO_MACHINE[] = {
    { "coleco", "ColecoVision" },
    { "coleco-pal", "ColecoVision (PAL)" },
    { NULL, NULL },
};

static const IDESettingValue NES_MACHINE[] = {
    { "ntsc", "NES (NTSC)" },
    { "pal", "NES (PAL)" },
    { "famicom", "Famicom" },
    { "dendy", "Dendy" },
    { NULL, NULL },
};

static const IDESettingValue SNES_MACHINE[] = {
    { "ntsc", "SNES (NTSC)" },
    { "pal", "SNES (PAL)" },
    { NULL, NULL },
};

static const IDESettingValue MD_MACHINE[] = {
    { "genesis", "Genesis (NTSC)" },
    { "pal", "Mega Drive (PAL)" },
    { "japan", "Mega Drive (Japan)" },
    { NULL, NULL },
};

static const IDESettingValue GB_MACHINE[] = {
    { "dmg", "Game Boy" },
    { "mgb", "Game Boy Pocket" },
    { "cgb", "Game Boy Color" },
    { NULL, NULL },
};

static const IDESettingValue C64_MACHINE[] = {
    { "pal", "C64 (PAL)" },
    { "ntsc", "C64 (NTSC)" },
    { "c64c", "C64C" },
    { NULL, NULL },
};

static const IDESettingValue ATARI_MACHINE[] = {
    { "800xl", "800XL" },
    { "130xe", "130XE" },
    { "65xe", "65XE" },
    { "xegs", "XE Game System" },
    { "800", "800" },
    { "400", "400" },
    { NULL, NULL },
};

static const IDESettingValue ATARI_SCREEN[] = {
    { "0", "Text" },
    { "1", "Tiles" },
    { "2", "Bitmap (320 x 192)" },
    { "3", "Multicolor bitmap (160 x 192)" },
    { NULL, NULL },
};

static const IDESettingValue C64_SCREEN[] = {
    { "0", "Text" },
    { "1", "Multicolor text" },
    { "2", "Extended color text" },
    { "3", "Bitmap (320 x 200)" },
    { "4", "Multicolor bitmap (160 x 200)" },
    { NULL, NULL },
};

static const IDESettingValue NES_MAPPER[] = {
    { "nrom", "NROM" },
    { "uxrom", "UxROM" },
    { "mmc1", "MMC1" },
    { "mmc3", "MMC3" },
    { NULL, NULL },
};

static const IDESettingValue SNES_POINTERS[] = {
    { "near", "Near" },
    { "far", "Far" },
    { NULL, NULL },
};

static const IDESettingValue RESOURCE_ACTION[] = {
    { "default", "Default" },
    { "convert", "Convert" },
    { "copy", "Copy" },
    { "none", "None" },
    { NULL, NULL },
};

/* a sprite's hardware pieces: the large ones each VDP has (one value, its size by platform) */
static const IDESettingValue IMAGE_PIECE[] = {
    { "default", "8 x 8", NULL },
    { "16", "16 x 16", "msx sg1000 coleco snes" },
    { "16", "8 x 16", "sms gg nes" },
    { NULL, NULL, NULL },
};

static const IDESettingValue IMAGE_BPP[] = {
    { "2", "2" },
    { "4", "4" },
    { "8", "8" },
    { NULL, NULL },
};

static const IDESettingValue IMAGE_TYPE[] = {
    { "sprite", "Sprite", NULL },
    { "tiles", "Tiles", "msx sms gg sg1000 coleco nes c64 snes atari" },
    { "background", "Background", "snes" },
    { "bitmap", "Bitmap", "c64 atari" },
    { "multicolor", "Multicolor bitmap", "c64 atari" },
    { NULL, NULL, NULL },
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
      "The oldest processor the program runs on: the code may use its instructions; ride-dos "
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
      "Model", "The model the program is built for (its memory and banks) and runs on: "
      "the +2A and the +3 have the 128K's memory (and RAM everywhere through 1FFDh), the +3 "
      "+3DOS disks; Pentagon 128 the 128K's memory, TR-DOS disks and Turbo Sound; "
      "Inves Spectrum+ the 48K's memory", FIXED(ZX_MACHINE) },
    { "zx.output", IDE_SETTING_CHOICE, "\"sna\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "Program file", "The kind of Spectrum program built: a snapshot, a tape LOAD \"\" "
      "loads (TAP or TZX), a TR-DOS disk Pentagon boots or a +3DOS disk the +3 boots",
      FIXED(ZX_OUTPUT) },
    { "zx.org", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_PLATFORM, "zxspectrum",
      "Start address", "Where the program's code starts (0x8000 when empty)", NO_CHOICES },
    /* ZX81 */
    { "zx81.machine", IDE_SETTING_CHOICE, "\"zx81\"", IDE_CATEGORY_PLATFORM, "zx81", "Model",
      "The machine ride-zx runs the program on: a ZX81 with 16 KB or its own 1 KB, or a ZX80 "
      "with ZX81's ROM (always in FAST)", FIXED(ZX81_MACHINE) },
    /* ZX80 */
    { "zx80.machine", IDE_SETTING_CHOICE, "\"zx80\"", IDE_CATEGORY_PLATFORM, "zx80", "Model",
      "The model ride-zx runs the program on: with 16 KB or its own 1 KB", FIXED(ZX80_MACHINE) },
    /* Amstrad CPC */
    { "cpc.machine", IDE_SETTING_CHOICE, "\"6128\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Model", "The model the program is built for and runs on: the 6128 has 128 KB (the "
      "PAL's banks) and a disk drive, the 464 64 KB and a tape deck", FIXED(CPC_MACHINE) },
    { "cpc.mode", IDE_SETTING_CHOICE, "\"1\"", IDE_CATEGORY_PLATFORM, "amstradcpc",
      "Screen mode", "The screen mode a Z51 program starts in and its library is compiled for "
      "(D-085): 0 160 x 200 with 16 pens, 1 320 x 200 with 4 (CPC's at power on), 2 640 x "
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
      "The model ride-msx runs the program on, and a Z51 program is built for: an MSX1, or an MSX2 "
      "(C-BIOS MSX2, the NMS 8245: SCREEN 5 too). C-BIOS is shipped, without MSX-BASIC; the "
      "other models' ROMs are yours, in config/ride-msx/roms",
      FIXED(MSX_MACHINE) },
    { "msx.output", IDE_SETTING_CHOICE, "\"rom\"", IDE_CATEGORY_PLATFORM, "msx",
      "Program file", "The kind of MSX program built: a cartridge the BIOS starts, or a tape's "
      "binary program (BLOAD\"CAS:\",R; ride-msx starts it at once) (a toolchain that makes one "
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
    { "sms.machine", IDE_SETTING_CHOICE, "\"sms2\"", IDE_CATEGORY_PLATFORM, "sms", "Model",
      "The model ride-sms runs the program on: the first model or the II (its VDP has 224 "
      "and 240 lines too), at 60 Hz (NTSC) or 50 Hz (PAL), or a Japanese one",
      FIXED(SMS_MACHINE) },
    { "sms.code", IDE_SETTING_CHOICE, "\"rom\"", IDE_CATEGORY_PLATFORM, "sms",
      "Code location", "Where a Z51 program's code runs: in the cartridge's ROM (its variables "
      "in the RAM), or copied to the RAM (about 8 KB at most)", FIXED(SMS_CODE) },
    /* Game Gear */
    { "gg.machine", IDE_SETTING_CHOICE, "\"gg\"", IDE_CATEGORY_PLATFORM, "gg", "Model",
      "The model ride-sms runs the program on: an export or a Japanese one",
      FIXED(GG_MACHINE) },
    { "gg.code", IDE_SETTING_CHOICE, "\"rom\"", IDE_CATEGORY_PLATFORM, "gg",
      "Code location", "Where a Z51 program's code runs: in the cartridge's ROM (its variables "
      "in the RAM), or copied to the RAM (about 8 KB at most)", FIXED(SMS_CODE) },
    /* SG-1000 */
    { "sg1000.machine", IDE_SETTING_CHOICE, "\"sg1000\"", IDE_CATEGORY_PLATFORM, "sg1000",
      "Model", "The machine ride-sms runs the program on: SG-1000, or SC-3000 (its "
      "keyboard and tape) at 60 Hz (NTSC) or 50 Hz (PAL)", FIXED(SG1000_MACHINE) },
    { "sg1000.screen", IDE_SETTING_CHOICE, "\"2\"", IDE_CATEGORY_PLATFORM, "sg1000",
      "Screen mode", "The screen mode a Z51 program starts in and its library is compiled for "
      "(D-085), the TMS9918's: 0 text of 40 x 24, 1 text of 32 x 24, 2 256 x 192 pixels, 3 64 "
      "x 48 blocks", FIXED(TMS_SCREEN) },
    { "sg1000.screen0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "sg1000",
      "Also mode 0", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "sg1000.screen1", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "sg1000",
      "Also mode 1", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "sg1000.screen2", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "sg1000",
      "Also mode 2", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "sg1000.screen3", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "sg1000",
      "Also mode 3", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    /* ColecoVision */
    { "coleco.machine", IDE_SETTING_CHOICE, "\"coleco\"", IDE_CATEGORY_PLATFORM, "coleco",
      "Model", "The machine ride-sms runs the program on: at 60 Hz (NTSC) or 50 Hz (PAL)",
      FIXED(COLECO_MACHINE) },
    { "coleco.screen", IDE_SETTING_CHOICE, "\"2\"", IDE_CATEGORY_PLATFORM, "coleco",
      "Screen mode", "The screen mode a Z51 program starts in and its library is compiled for "
      "(D-085), the TMS9918's: 0 text of 40 x 24, 1 text of 32 x 24, 2 256 x 192 pixels, 3 64 "
      "x 48 blocks", FIXED(TMS_SCREEN) },
    { "coleco.screen0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "coleco",
      "Also mode 0", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "coleco.screen1", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "coleco",
      "Also mode 1", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "coleco.screen2", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "coleco",
      "Also mode 2", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    { "coleco.screen3", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "coleco",
      "Also mode 3", "A screen mode the Z51 program may change to as it runs "
      "(set_screen_mode), its library's code for it compiled in too (D-085)", NO_CHOICES },
    /* NES */
    { "nes.machine", IDE_SETTING_CHOICE, "\"ntsc\"", IDE_CATEGORY_PLATFORM, "nes", "Model",
      "The model ride-nes runs the program on: the American and Japanese at 60 Hz (NTSC), the "
      "European at 50 Hz (PAL), the Famicom, or the Dendy (50 Hz, the NTSC's speed of play)",
      FIXED(NES_MACHINE) },
    { "nes.mapper", IDE_SETTING_CHOICE, "\"nrom\"", IDE_CATEGORY_PLATFORM, "nes", "Mapper",
      "The cartridge a Z51 program is compiled for (D-134): NROM's 32 KB, or a mapper whose "
      "16 KB banks bank { } fills (UxROM and MMC1 up to 256 KB, MMC3 up to 512 KB)",
      FIXED(NES_MAPPER) },
    /* Commodore 64 */
    { "c64.machine", IDE_SETTING_CHOICE, "\"pal\"", IDE_CATEGORY_PLATFORM, "c64", "Model",
      "The model ride-c64 runs the program on: the European at 50 Hz (PAL, a 6581 SID), the "
      "American at 60 Hz (NTSC), or the C64C (PAL, an 8580 SID)", FIXED(C64_MACHINE) },
    { "c64.screen", IDE_SETTING_CHOICE, "\"0\"", IDE_CATEGORY_PLATFORM, "c64", "Screen mode",
      "The screen mode a Z51 program starts in and its library is compiled for (D-085, "
      "D-139): 40 x 25 cells of text, or a bitmap's pixels (text drawn into it): 320 x 200, or "
      "the multicolor one's 160 x 200 in 4 colors",
      FIXED(C64_SCREEN) },
    { "c64.screen0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "c64", "Also text",
      "The text modes too, for a program that changes to them as it runs (c64_set_mode), its "
      "library's code for them compiled in too (D-085)", NO_CHOICES },
    { "c64.screen3", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "c64", "Also bitmap",
      "The bitmap too, for a program that changes to it as it runs (c64_set_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "c64.screen4", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "c64",
      "Also multicolor bitmap",
      "The multicolor bitmap too, for a program that changes to it as it runs (c64_set_mode), "
      "its library's code for it compiled in too (D-085)", NO_CHOICES },
    /* Atari 8-bit */
    { "atari.machine", IDE_SETTING_CHOICE, "\"800xl\"", IDE_CATEGORY_PLATFORM, "atari", "Model",
      "The model ride-atari runs the program on: the 800XL (64 KB), the 130XE (128 KB), the "
      "65XE, the XE Game System, the 800 (48 KB) or the 400 (16 KB)", FIXED(ATARI_MACHINE) },
    { "atari.screen", IDE_SETTING_CHOICE, "\"0\"", IDE_CATEGORY_PLATFORM, "atari", "Screen mode",
      "The screen mode a Z51 program starts in and its library is compiled for (D-085, "
      "D-150): 40 x 24 characters of text, 40 x 24 tiles of 4 colors (each row tiles or text), "
      "or a bitmap's pixels (text drawn into it): 320 x 192, or the multicolor one's 160 x 192 "
      "in 4 colors",
      FIXED(ATARI_SCREEN) },
    { "atari.screen0", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "atari", "Also text",
      "The text mode too, for a program that changes to it as it runs (atari_set_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "atari.screen1", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "atari", "Also tiles",
      "The tiles too, for a program that changes to them as it runs (atari_set_mode), its "
      "library's code for them compiled in too (D-085)", NO_CHOICES },
    { "atari.narrowText", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "atari",
      "Narrow text on tiles",
      "On a row of tiles, text 40 characters a row of 4 pixels across (ATARI_NARROW_TEXT); "
      "otherwise 20 of 8, twice as wide",
      NO_CHOICES },
    { "atari.screen2", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "atari", "Also bitmap",
      "The bitmap too, for a program that changes to it as it runs (atari_set_mode), its "
      "library's code for it compiled in too (D-085)", NO_CHOICES },
    { "atari.screen3", IDE_SETTING_BOOL, "false", IDE_CATEGORY_PLATFORM, "atari",
      "Also multicolor bitmap",
      "The multicolor bitmap too, for a program that changes to it as it runs (atari_set_mode), "
      "its library's code for it compiled in too (D-085)", NO_CHOICES },
    /* SNES */
    { "snes.machine", IDE_SETTING_CHOICE, "\"ntsc\"", IDE_CATEGORY_PLATFORM, "snes", "Model",
      "The model ride-snes runs the program on: the American and Japanese at 60 Hz (NTSC), or "
      "the European at 50 Hz (PAL)", FIXED(SNES_MACHINE) },
    { "snes.pointers", IDE_SETTING_CHOICE, "\"near\"", IDE_CATEGORY_PLATFORM, "snes", "Pointers",
      "The pointers a Z51 program is compiled with (D-142): near, 2 bytes (a bank's code reaches "
      "its own constants and the RAM), or far, 3 bytes with their bank (any bank's, a byte "
      "and a cycle more)", FIXED(SNES_POINTERS) },
    /* Mega Drive */
    { "md.machine", IDE_SETTING_CHOICE, "\"genesis\"", IDE_CATEGORY_PLATFORM, "md", "Model",
      "The console ride-md runs the program on: the American Genesis at 60 Hz, the European "
      "Mega Drive at 50 Hz or the Japanese one at 60 Hz", FIXED(MD_MACHINE) },
    /* Game Boy */
    { "gb.machine", IDE_SETTING_CHOICE, "\"dmg\"", IDE_CATEGORY_PLATFORM, "gb", "Model",
      "The model ride-gb runs the program on: Game Boy, Game Boy Pocket or Game "
      "Boy Color (a monochrome program in its colors)", FIXED(GB_MACHINE) },
    /* Run */
    { "run.arguments", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RUN, NULL, "Arguments",
      "The program's command line (words between blanks; \"quotes\" keep blanks)",
      NO_CHOICES },
    { "dos.cpu", IDE_SETTING_CHOICE, "\"program\"", IDE_CATEGORY_RUN, "msdos", "Processor",
      "The processor ride-dos runs the program on (with its math coprocessor: a 386 DX and a "
      "387, a 486 DX): by default the program's (a 486 for a 486's, a 386 otherwise), or "
      "one chosen", FIXED(DOS_PROCESSOR) },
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
    { "editor.foldingOutline", IDE_SETTING_BOOL, "true", IDE_CATEGORY_EDITOR, NULL,
      "Show code folding outline", "A marker in the gutter where each block that folds "
      "starts; a click on it folds or unfolds the block", NO_CHOICES },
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
    /* A resource's (D-143): its Properties, by target */
    { "resource.name", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RESOURCE, NULL, "Name",
      "Its name in the program; empty: its kind's prefix and its path in the resources' folder "
      "(ship.png: IMG_SHIP, enemy1/icon.png: IMG_ENEMY1_ICON; IMG_ images, PAL_ palettes, "
      "BIN_ a file's bytes)",
      NO_CHOICES },
    { "resource.action", IDE_SETTING_CHOICE, "\"default\"", IDE_CATEGORY_RESOURCE, NULL, "Action",
      "What the build does with it: converted into the program (Z51's import \"res\"), copied "
      "into dist, or nothing; by default an image is converted for Z51, any file copied on "
      "MS-DOS", FIXED(RESOURCE_ACTION) },
    { "resource.command", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RESOURCE, NULL,
      "Command line",
      "Its own command converting it (Z51's #include output) instead of the IDE's: {file} its "
      "file, {name} its name, and z51c's {machine} and {DEFINE}s; empty: the IDE's",
      NO_CHOICES },
    { "image.piece", IDE_SETTING_CHOICE, "\"default\"", IDE_CATEGORY_RESOURCE, NULL, "Piece",
      "The hardware sprites a sprite is made of: 8 x 8, or the VDP's large ones (16 x 16 on "
      "MSX, SG-1000, ColecoVision and SNES; 8 x 16 on Master System, Game Gear and NES)",
      FIXED(IMAGE_PIECE) },
    { "image.first", IDE_SETTING_INT, "0", IDE_CATEGORY_RESOURCE, NULL, "First tile",
      "The first pattern (MSX) or sprite tile the images take, one after another (on SNES "
      "with pieces of 16 x 16, bits 0 and 4 clear); the images' (Project settings, Resources)",
      RANGE(0, 1023) },
    { "image.palette", IDE_SETTING_BOOL, "false", IDE_CATEGORY_RESOURCE, NULL, "Palette",
      "Its colors made the program's palette (NAME_PALETTE) instead of the machine's nearest",
      NO_CHOICES },
    { "image.paletteFile", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RESOURCE, NULL,
      "Palette file",
      "A palette resource (res/game.gpl) whose colors it is drawn in: each pixel the index of "
      "its nearest, as set_palette(&PAL_GAME) shows it (a PNG with a palette: its own indexes); "
      "on a machine of fixed colors, their nearest", NO_CHOICES },
    { "image.type", IDE_SETTING_CHOICE, "\"sprite\"", IDE_CATEGORY_RESOURCE, NULL, "Type",
      "What each cell is made: a sprite's Image (more cells: NAME_FRAMES, NAME_COUNT); a "
      "background's tiles in their order for a map (NAME_TILES, NAME_TILE, NAME_CELL, "
      "NAME_COUNT; Master System, Game Gear, NES, SNES); on SNES a background's tiles and "
      "map (NAME_TILES, NAME_MAP); on C64 a graphic of the bitmap or the multicolor bitmap",
      FIXED(IMAGE_TYPE) },
    { "image.cell", IDE_SETTING_STRING, "\"\"", IDE_CATEGORY_RESOURCE, NULL, "Cell size",
      "Its cells, W x H pixels (16x16), a row after another; empty: the whole image",
      NO_CHOICES },
    { "image.bpp", IDE_SETTING_CHOICE, "\"4\"", IDE_CATEGORY_RESOURCE, "snes", "Bits a pixel",
      "A background's or tiles' bits, as its mode has them", FIXED(IMAGE_BPP) },
    { "image.cellPalette", IDE_SETTING_INT, "0", IDE_CATEGORY_RESOURCE, "snes", "Cell palette",
      "A background's cells' palette (0 to 7); its colors there with Palette", RANGE(0, 7) },
};

static const char *const CATEGORY_NAMES[IDE_CATEGORY_COUNT] = {
    "Tools", "Build", "Platform", "Tool options", "Run", "Editor", "Code Style", "Resource",
};

static const char *const TYPE_NAMES[IDE_SETTING_TYPE_COUNT] = {
    "a string", "a list of paths", "a choice", "true or false", "a list of strings",
    "a whole number",
};

static const char RUN_PREFIX[] = "run.";

/* ---- Lookup ----------------------------------------------------------------- */

/* The IDE's own settings, then the catalog's (its tools' and toolchains' own, D-097), then
 * the emulators' (D-135). */
static int builtInCount()
{
    return (int)CORE_ARRAY_COUNT(SETTINGS);
}

int IDESettingsSchema::count()
{
    return builtInCount() + IDECatalog::instance().settingCount() +
           IDEEmulators::instance().settingCount();
}

const IDESettingInfo &IDESettingsSchema::at(int index)
{
    int catalog = IDECatalog::instance().settingCount();
    CORE_ASSERT(index >= 0 && index < count());
    if (index < builtInCount()) {
        return SETTINGS[index];
    }
    index -= builtInCount();
    return index < catalog ? IDECatalog::instance().setting(index)
                           : IDEEmulators::instance().setting(index - catalog);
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
    for (int i = 0; i < IDEEmulators::instance().settingCount(); i++) {
        if (strcmp(IDEEmulators::instance().setting(i).key, key) == 0) {
            return builtInCount() + catalog.settingCount() + i;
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

IDESettingUse IDESettingsSchema::useOf(IDESettingCategory category)
{
    static const IDESettingUse USES[IDE_CATEGORY_COUNT] = {
        IDE_USE_BUILD, IDE_USE_BUILD, IDE_USE_BUILD, IDE_USE_BUILD, IDE_USE_BUILD,
        IDE_USE_EDITOR, IDE_USE_EDITOR, IDE_USE_RESOURCE,
    };
    return USES[category];
}

bool IDESettingsSchema::isList(IDESettingType type)
{
    return type == IDE_SETTING_PATH_LIST || type == IDE_SETTING_STRING_LIST;
}

/* Whether `word` is one of the words of `list`, between spaces. */
static bool isWordOf(const char *list, const char *word)
{
    size_t      n = strlen(word);
    const char *p = list;
    while ((p = strstr(p, word)) != NULL) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) {
            return true;
        }
        p += n;
    }
    return false;
}

const char *IDESettingsSchema::choiceLabel(const IDESettingInfo &info, const char *platform,
                                           const char *value)
{
    const IDESettingValue *v;
    for (v = info.values; info.choices == IDE_CHOICES_FIXED && v->value; v++) {
        if (strcmp(v->value, value) == 0 &&
            (!v->platforms || isWordOf(v->platforms, platform))) {
            return v->label;
        }
    }
    return value;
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
            if (!v->platforms || isWordOf(v->platforms, platform)) {
                out->add(v->value);
            }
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
