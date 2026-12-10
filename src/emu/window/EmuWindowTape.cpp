/*
 * emu/window/EmuWindowTape.cpp - EmuWindow's tape browser (see EmuWindow.h): apart, so only
 * the emulators with tapes link the tape player.
 */
#include "emu/window/EmuWindow.h"

#include "emu/tape/tape.h"
#include "ui/widgets/UIPickDialog.h"

bool EmuWindow::pickTapeBlock(const Tape *tape, size_t *block)
{
    UICompletions blocks;
    CoreStrBuf label;
    char text[TAPE_DESCRIPTION_SIZE];
    size_t i;
    bool picked;
    core_strbuf_init(&label);
    for (i = 0; i < tape->block_count; i++) {
        tape_describe(tape, i, text, sizeof text);
        core_strbuf_clear(&label);
        core_strbuf_append_fmt(&label, "%3u  %s", (unsigned)(i + 1), text);
        blocks.add(core_strbuf_view(&label), CORE_STR_LIT(""),
                   i == tape->cursor.block ? CORE_STR_LIT("current") : CORE_STR_LIT(""),
                   CORE_STR_LIT(""), -1, UI_TOKEN_TEXT, 0);
    }
    core_strbuf_fini(&label);
    UIPickDialog pick("Browse tape", blocks);
    hold(true);
    picked = pick.exec(root()) == UI_COMMAND_OK;
    hold(false);
    if (picked) {
        *block = (size_t)pick.picked();
    }
    return picked;
}
