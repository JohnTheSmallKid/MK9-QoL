#include "pause_menu.h"
#include "display.h"
#include "gfx.h"
#include "log.h"
#include "patch.h"
#include "script.h"
#include "swf_patch.h"

#include <stdio.h>
#include <string.h>

using namespace script;

namespace pause_menu {

/*
 * The pause_menu script picks a table of rows for the game mode it's in,
 * 6 dwords a row:
 *   slot clip ("mc_option_1"...), text field ("menuOp"), row handle,
 *   disabled, label key ("Resume"...), callback (script function number)
 * The strings are pointers once the script is loaded. The table, the row
 * count and which layout frame of the movie to use are in globals.
 *
 * Right before StartPauseMenu makes the rows, we give it a copy of the table
 * with our row added above the exit rows (Player Select, Main Menu...) and
 * the next layout up. The movie's layouts are frames of sprite 111:
 * frame 3 = 4 rows, 2 = 5 rows, 1 = 6 rows, 4 = 8 rows, plus the 9th row
 * swf_patch adds for Practice. Accept on our row toggles it instead of going
 * through the script.
 *
 * Tower menus hide their last row (a different setup) and 2 player versus
 * uses another movie, those stay as they are.
 */
namespace {

const uint32_t PAUSE_CODE_SIZE = 74532;

// StartPauseMenu, right after it calls frame.gotoAndPlay(layout) (native
// 0x2329:10, line 363). Nothing made yet at that point.
const uint32_t AFTER_LAYOUT = 0x1458;
// p_pause_loop, right after "accept pressed?" (native 0xFD94:25, line 592),
// once a frame.
const uint32_t AFTER_ACCEPT = 0x308C;

const uint32_t TABLE = 0x664, COUNT = 0x668, LAYOUT = 0x670, SELECTED = 0x644;
const uint32_t HIDES_LAST_ROW = 0x10, LAYOUT_ARGUMENT = 0x30;   // StartPauseMenu locals

const uint32_t RESUME = 9;   // TryScreenExit
// OnlineQuitGame, GotoPlayerSelect, SaveAndExit, GotoMainMenu, the towers
const uint32_t EXIT_ROWS[] = {21, 24, 25, 26, 27, 28};

Native real_layout, real_accept;

uint32_t table[16 * 6];
uint32_t table_program;
int our_row = -1;

// Offset of `text` in the script's strings, -1 if it's not there.
int FindString(uint32_t program, const char *text)
{
    const char *start = reinterpret_cast<const char *>(Names(program));
    const char *end = reinterpret_cast<const char *>(Globals(program));   // the strings end where the data starts
    size_t length = strlen(text) + 1;
    for (const char *p = start; p && p + length <= end; ++p)
        if (memcmp(p, text, length) == 0 && (p == start || p[-1] == 0))
            return static_cast<int>(p - start);
    return -1;
}

// "mc_option_N" for row N. The script only goes up to 8, for 9 we reuse a
// message nobody sees ("CONTROLLER MESSAGE MISSING", only shown if a
// translation is missing).
int SlotName(uint32_t program, int slot)
{
    char name[16];
    sprintf_s(name, "mc_option_%d", slot);
    int at = FindString(program, name);
    if (at < 0 && slot == 9) {
        at = FindString(program, "CONTROLLER MESSAGE MISSING");
        if (at >= 0)
            memcpy(reinterpret_cast<char *>(Names(program)) + at, name, strlen(name) + 1);
    }
    return at;
}

bool IsExitRow(uint32_t callback)
{
    for (uint32_t exit : EXIT_ROWS)
        if (callback == exit)
            return true;
    return false;
}

void AddOurRow(uint32_t program, uint32_t context)
{
    const uint32_t *rows = reinterpret_cast<const uint32_t *>(Global(program, TABLE));
    int count = Global(program, COUNT);
    if (!rows || Read32(Locals(context) + HIDES_LAST_ROW))
        return;
    int layout;
    if (count == 4)
        layout = 2;
    else if (count == 5)
        layout = 1;
    else if (count == 8 && swf_patch::pause_row_nine_added)
        layout = 4;
    else
        return;

    int slots[9];
    for (int s = 1; s <= count + 1; ++s)
        if ((slots[s - 1] = SlotName(program, s)) < 0)
            return;
    uint32_t names = Names(program);
    if (rows[0] != names + slots[0]) {
        Log("pause menu table isn't what I expected, leaving it alone");
        return;
    }

    int at = count;
    for (int i = 0; i < count; ++i)
        if (IsExitRow(rows[i * 6 + 5])) {
            at = i;
            break;
        }
    for (int i = 0, out = 0; out <= count; ++out) {
        uint32_t *row = &table[out * 6];
        if (out == at) {
            row[1] = rows[1];   // "menuOp"
            row[2] = row[3] = 0;
            row[4] = rows[4];   // any label, ours replaces it
            row[5] = RESUME;    // never runs, Accept on this row is ours
        } else {
            memcpy(row, &rows[i++ * 6], 6 * 4);
        }
        row[0] = names + slots[out];
    }
    Global(program, TABLE) = reinterpret_cast<int>(table);
    Global(program, COUNT) = count + 1;
    Global(program, LAYOUT) = layout;
    *reinterpret_cast<int *>(Locals(context) + LAYOUT_ARGUMENT) = layout;
    table_program = program;
    our_row = at;
}

int __cdecl Layout()
{
    uint32_t program = Program(), context = Context();
    if (program && context && CodeSize(program) == PAUSE_CODE_SIZE && Position(program, context) == AFTER_LAYOUT &&
        InstructionIs(program, AFTER_LAYOUT - 36, 6, 363))
        AddOurRow(program, context);
    return real_layout();
}

int __cdecl Accept()
{
    int pressed = real_accept();
    uint32_t program = Program(), context = Context();
    if (!program || !context || CodeSize(program) != PAUSE_CODE_SIZE || Position(program, context) != AFTER_ACCEPT ||
        !InstructionIs(program, AFTER_ACCEPT - 24, 3, 592))
        return pressed;

    void *movie = gfx::PauseMovie();
    if (program != table_program || our_row < 0 || Global(program, TABLE) != reinterpret_cast<int>(table)) {
        // not our table this time, so the extra slot from the movie patch stays empty
        if (swf_patch::pause_row_nine_added)
            gfx::SetVisible(movie, "mc_selections.frame.mc_option_9._visible", false);
        return pressed;
    }
    if (pressed && Global(program, SELECTED) == our_row) {
        display::SetBackgroundInput(!display::BackgroundInput());
        Result(context) = 0;   // the script doesn't see the press
        pressed = 0;
    }
    char path[64];
    sprintf_s(path, "mc_selections.frame.mc_option_%d.menuOp_text", our_row + 1);
    gfx::SetText(movie, path, display::BackgroundInput() ? L"BACKGROUND INPUT: ON" : L"BACKGROUND INPUT: OFF");
    return pressed;
}

}  // namespace

void Install()
{
    uint32_t *layout = NativeEntry(0x2329, 10), *accept = NativeEntry(0xFD94, 25);
    if (!layout || !accept)
        return;
    real_layout = reinterpret_cast<Native>(patch::ReplacePointer(reinterpret_cast<uint32_t>(layout),
                                                                  reinterpret_cast<void *>(Layout)));
    real_accept = reinterpret_cast<Native>(patch::ReplacePointer(reinterpret_cast<uint32_t>(accept),
                                                                  reinterpret_cast<void *>(Accept)));
}

}  // namespace pause_menu
