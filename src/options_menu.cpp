#include "options_menu.h"
#include "config.h"
#include "display.h"
#include "gfx.h"
#include "log.h"
#include "patch.h"
#include "script.h"
#include "swf_patch.h"

#include <stdio.h>

using namespace script;

namespace options_menu {

namespace {

// Offsets in the MainMenu script's code (it's 217140 bytes, anything else and
// we don't touch it). Lines are the script's own source lines.
const uint32_t MAINMENU_CODE_SIZE = 217140;

// Every menu check for a button press goes through native 0x8884:4, so that's
// where we look at what the menus are doing.
Native real_input_pressed;

// The selected row, 1 to 10. Video_* functions all take it.
const uint32_t VIDEO_ROW = 0x17A0;

// p_video_config_loop, right after it asks if up/down/left/right was pressed.
// After up is also once a frame.
const uint32_t VIDEO_AFTER_UP = 0x303FC;
const uint32_t VIDEO_AFTER_DOWN = 0x30834;
const uint32_t VIDEO_AFTER_LEFT = 0x316E8;
const uint32_t VIDEO_AFTER_RIGHT = 0x32154;

// Up past row 1 wraps to 10 (line 429, "mov row, #10"), down past 10 wraps to
// 1 (line 451, "gt row, #10"). Both go to 12.
const uint32_t VIDEO_WRAP_UP = 0x3067C;
const uint32_t VIDEO_WRAP_DOWN = 0x30A8C;

// The up/down steps themselves (lines 420 and 443, "dec row" / "inc row").
// They get turned into "mov row, #n" so the rows can go in screen order
// instead of number order, n gets filled in when up/down is pressed.
const uint32_t VIDEO_STEP_UP = 0x30444;
const uint32_t VIDEO_STEP_DOWN = 0x3087C;

const int VIDEO_ROWS = 12;
const int ROW_DISPLAY_MODE = 11;
const int ROW_MONITOR = 12;
const int VIDEO_ORDER[VIDEO_ROWS] = {1, ROW_DISPLAY_MODE, ROW_MONITOR, 2, 3, 4, 5, 6, 7, 8, 9, 10};

// The game skips row 8 (transparency AA) on cards that can't do it and row 10
// (memory restrictions) when it's greyed out. Same checks it uses.
typedef int(__cdecl *Check)();
const Check TransparencyAASupported = reinterpret_cast<Check>(0x0052C860);
const Check MemoryRowDisabled = reinterpret_cast<Check>(0x00532FF0);

// How many rows the Gameplay screen has. 5, or 6/8 when the 3D settings are
// there (they need 3D Vision, so pretty much never on PC).
const uint32_t GAMEPLAY_ROWS = 0x1C34;
const uint32_t GAMEPLAY_AFTER_UP = 0x28B18;     // once a frame
const uint32_t GAMEPLAY_AFTER_LEFT = 0x293C0;
const uint32_t GAMEPLAY_AFTER_RIGHT = 0x29FE8;
// The "which row is it" switches for left and right (line 6278 and 6341).
const uint32_t GAMEPLAY_LEFT_SWITCH = 0x293E0;
const uint32_t GAMEPLAY_RIGHT_SWITCH = 0x2A008;

const int ROW_BACKGROUND_INPUT = 6;   // where the 3D on/off row would be

uint32_t main_menu;          // the MainMenu program we last looked at
bool main_menu_ok;           // and whether it's the one we know
bool gameplay_row_ready;

bool MakeVideoRoom(uint32_t program)
{
    uint32_t code = Code(program);
    uint32_t row = GlobalOperand(VIDEO_ROW);
    if (!InstructionIs(program, VIDEO_WRAP_UP, 2, 429) || Read32(code + VIDEO_WRAP_UP + 12) != row ||
        !InstructionIs(program, VIDEO_WRAP_DOWN, 3, 451) || Read32(code + VIDEO_WRAP_DOWN + 16) != row ||
        !InstructionIs(program, VIDEO_STEP_UP, 2, 420) || Read32(code + VIDEO_STEP_UP + 16) != row ||
        !InstructionIs(program, VIDEO_STEP_DOWN, 2, 443) || Read32(code + VIDEO_STEP_DOWN + 16) != row)
        return false;
    *reinterpret_cast<uint32_t *>(code + VIDEO_WRAP_UP + 16) = VIDEO_ROWS;
    *reinterpret_cast<uint32_t *>(code + VIDEO_WRAP_DOWN + 20) = VIDEO_ROWS;
    // copy the wrap's "mov row, #10" (handler and operand modes) over both steps
    const uint32_t steps[] = {VIDEO_STEP_UP, VIDEO_STEP_DOWN};
    for (uint32_t step : steps) {
        uint32_t *s = reinterpret_cast<uint32_t *>(code + step);
        s[0] = Read32(code + VIDEO_WRAP_UP);
        s[1] = Read32(code + VIDEO_WRAP_UP + 4);
        s[3] = row;
        s[4] = 1;
    }
    return true;
}

bool VideoRowShown(int row)
{
    if (row == 8)
        return TransparencyAASupported() != 0;
    if (row == 10)
        return MemoryRowDisabled() == 0;
    if (row == ROW_DISPLAY_MODE || row == ROW_MONITOR)
        return swf_patch::video_rows_added;   // no rows in the movie, nowhere to go
    return true;
}

int NextVideoRow(int row, int direction)
{
    int at = 0;
    for (int i = 0; i < VIDEO_ROWS; ++i)
        if (VIDEO_ORDER[i] == row)
            at = i;
    for (int tries = 0; tries < VIDEO_ROWS; ++tries) {
        at = (at + direction + VIDEO_ROWS) % VIDEO_ROWS;
        if (VideoRowShown(VIDEO_ORDER[at]))
            return VIDEO_ORDER[at];
    }
    return row;
}

void ShowVideoRows()
{
    void *movie = gfx::OptionsMovie();
    if (!movie || !swf_patch::video_rows_added)
        return;
    const wchar_t *mode = L"BORDERLESS";
    if (display::FullscreenNextLaunch())
        mode = L"FULLSCREEN*";
    else if (display::CurrentMode() == config::DISPLAY_WINDOWED)
        mode = L"WINDOWED";
    else if (display::CurrentMode() == config::DISPLAY_FULLSCREEN)
        mode = L"FULLSCREEN";
    wchar_t monitor[8];
    swprintf_s(monitor, L"%d", display::CurrentMonitor());
    // every frame, the rows get made again when you go back into the menu
    gfx::SetText(movie, "video.slider11.label.varLabel", L"DISPLAY MODE", true);
    gfx::SetText(movie, "video.slider11.optionLabel.varLabel", mode, true);
    gfx::SetText(movie, "video.slider12.label.varLabel", L"MONITOR", true);
    gfx::SetText(movie, "video.slider12.optionLabel.varLabel", monitor, true);
}

void ChangeVideoRow(int row, int direction)
{
    if (row == ROW_DISPLAY_MODE) {
        int next = (display::CurrentMode() + direction + 3) % 3;
        display::RequestMode(static_cast<config::DisplayMode>(next));
    } else if (row == ROW_MONITOR && display::MonitorCount() > 1) {
        int count = display::MonitorCount();
        display::RequestMonitor((display::CurrentMonitor() - 1 + direction + count) % count + 1);
    }
}

// Left/right on row 6 normally toggles 3D. Point that case at where the
// switch sends rows it doesn't know (does nothing) and handle it ourselves.
bool TakeOverRow6(uint32_t program)
{
    const uint32_t switches[2] = {GAMEPLAY_LEFT_SWITCH, GAMEPLAY_RIGHT_SWITCH};
    const uint32_t lines[2] = {6278, 6341};
    for (int i = 0; i < 2; ++i) {
        // handler, modes, argc|line, case count, default, row, (case, offset) * 8
        const uint32_t *s = reinterpret_cast<const uint32_t *>(Code(program) + switches[i]);
        if (!InstructionIs(program, switches[i], 19, lines[i]) || s[3] != 8 || s[5] != GlobalOperand(VIDEO_ROW) ||
            s[16] != 6)
            return false;
    }
    for (uint32_t at : switches) {
        uint32_t *s = reinterpret_cast<uint32_t *>(Code(program) + at);
        s[17] = s[4];
    }
    return true;
}

void GameplayFrame(uint32_t program)
{
    int &rows = Global(program, GAMEPLAY_ROWS);
    if (rows == 5 && !gameplay_row_ready)
        gameplay_row_ready = TakeOverRow6(program);
    void *movie = gfx::OptionsMovie();
    if (!gameplay_row_ready || !movie)
        return;
    bool just_opened = rows == 5;   // the screen sets 5 every time it opens
    if (just_opened)
        rows = 6;
    if (rows != 6)
        return;   // 3D rows are using it
    // Row 6 is the 3D row, hidden and dimmed. The panel gets the 6 row frame
    // swf_patch added.
    if (swf_patch::six_row_panel_added)
        gfx::Call(movie, "gameplay.backing.gotoAndStop", "SixRows");
    if (just_opened)
        gfx::Call(movie, "gameplay.option6.gotoAndPlay", "HighlightOff");
    gfx::SetVisible(movie, "gameplay.option6._visible", true);
    gfx::SetText(movie, "gameplay.option6.optionLabel.varLabel", L"BACKGROUND INPUT", true);
    gfx::SetText(movie, "gameplay.option6.optionText.var_valueTxt", display::BackgroundInput() ? L"ON" : L"OFF", true);
}

int __cdecl InputPressed()
{
    int pressed = real_input_pressed();
    uint32_t program = Program(), context = Context();
    if (!program || !context || CodeSize(program) != MAINMENU_CODE_SIZE)
        return pressed;
    if (program != main_menu) {
        main_menu = program;
        main_menu_ok = MakeVideoRoom(program);
        Log(main_menu_ok ? "MainMenu script patched" : "MainMenu script isn't the one I know, leaving the menus alone");
    }
    if (!main_menu_ok)
        return pressed;

    int row = Global(program, VIDEO_ROW);
    switch (Position(program, context)) {
    case VIDEO_AFTER_UP:
        ShowVideoRows();
        if (pressed)
            reinterpret_cast<uint32_t *>(Code(program) + VIDEO_STEP_UP)[4] = NextVideoRow(row, -1);
        break;
    case VIDEO_AFTER_DOWN:
        if (pressed)
            reinterpret_cast<uint32_t *>(Code(program) + VIDEO_STEP_DOWN)[4] = NextVideoRow(row, 1);
        break;
    case VIDEO_AFTER_LEFT:
    case VIDEO_AFTER_RIGHT:
        if (pressed)
            ChangeVideoRow(row, Position(program, context) == VIDEO_AFTER_LEFT ? -1 : 1);
        break;
    case GAMEPLAY_AFTER_UP:
        GameplayFrame(program);
        break;
    case GAMEPLAY_AFTER_LEFT:
    case GAMEPLAY_AFTER_RIGHT:
        if (pressed && gameplay_row_ready && row == ROW_BACKGROUND_INPUT)
            display::SetBackgroundInput(!display::BackgroundInput());
        break;
    }
    return pressed;
}

}  // namespace

void Install()
{
    uint32_t *entry = NativeEntry(0x8884, 4);
    if (entry)
        real_input_pressed = reinterpret_cast<Native>(patch::ReplacePointer(reinterpret_cast<uint32_t>(entry),
                                                                             reinterpret_cast<void *>(InputPressed)));
}

}  // namespace options_menu
