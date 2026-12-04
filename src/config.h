// Settings from mk9_qol.ini next to MKKE.exe. It gets made on the first run,
// anything missing uses the defaults below.
#pragma once

namespace config {

enum DisplayMode { DISPLAY_BORDERLESS, DISPLAY_WINDOWED, DISPLAY_FULLSCREEN };
enum Prompts { PROMPTS_AUTO, PROMPTS_XBOX, PROMPTS_PLAYSTATION };

struct Settings {
    DisplayMode display = DISPLAY_BORDERLESS;
    int monitor = 0;                      // 0 = main monitor, n = the nth monitor
    bool dpi_aware = true;                // sharp on scaled displays
    bool sdl_controllers = true;          // any controller SDL knows, as an Xbox pad
    bool hide_directinput_pads = true;    // so a pad doesn't show up twice
    bool rumble = true;
    Prompts prompts = PROMPTS_AUTO;       // button icons
    bool background_input = false;        // controllers keep working when another window has focus
    bool fake_pad = false;                // testing, see FakeButtons() in gamepads.cpp
};

const Settings &Get();
void Load();
const char *IniPath();

}  // namespace config
