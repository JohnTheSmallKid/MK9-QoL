#include "config.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>

namespace config {

namespace {

Settings settings;
char ini_path[MAX_PATH];

const char DEFAULT_INI[] =
    "; MK9 QoL settings. Delete this file to get the defaults back.\r\n"
    "\r\n"
    "[Display]\r\n"
    "; borderless = fills the screen, no exclusive fullscreen (works with OBS, alt-tab)\r\n"
    "; windowed   = a normal window at the game's resolution\r\n"
    "; fullscreen = the game's own exclusive fullscreen\r\n"
    "; Alt+Enter in game cycles borderless -> windowed -> fullscreen (and saves it here).\r\n"
    "Mode=borderless\r\n"
    "; Which monitor to start on: 0 = main monitor, 1, 2, ... = that monitor. After\r\n"
    "; that, borderless/windowed stay on whichever monitor you drag the window to.\r\n"
    "Monitor=0\r\n"
    "; Sharp picture on scaled (125%, 150%...) displays.\r\n"
    "DpiAware=1\r\n"
    "\r\n"
    "[Controllers]\r\n"
    "; Any controller SDL supports (PlayStation, Switch, 8BitDo, generic) shows up\r\n"
    "; in the game as an Xbox controller.\r\n"
    "SDL=1\r\n"
    "; Hide controllers from the game's old DirectInput support, so the same pad\r\n"
    "; doesn't show up twice. Keyboard still works.\r\n"
    "HideDirectInputPads=1\r\n"
    "Rumble=1\r\n"
    "; Button icons: auto = follow the first controller (PlayStation icons for a\r\n"
    "; PlayStation pad, Xbox otherwise), switching live when you swap. Needs\r\n"
    "; mk9_qol_prompts.bin next to MKKE.exe. xbox / playstation = always that set.\r\n"
    "Prompts=auto\r\n"
    "; Keep playing with a controller while another window (OBS, a browser...) has\r\n"
    "; focus. Borderless and windowed only. Also in Options > Gameplay and the pause menu.\r\n"
    "BackgroundInput=0\r\n";

bool ReadBool(const char *section, const char *key, bool fallback)
{
    return GetPrivateProfileIntA(section, key, fallback ? 1 : 0, ini_path) != 0;
}

}  // namespace

const Settings &Get() { return settings; }
const char *IniPath() { return ini_path; }

void Load()
{
    GetModuleFileNameA(nullptr, ini_path, MAX_PATH);
    char *slash = strrchr(ini_path, '\\');
    if (slash)
        strcpy_s(slash + 1, ini_path + MAX_PATH - (slash + 1), "mk9_qol.ini");

    if (GetFileAttributesA(ini_path) == INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileA(ini_path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written;
            WriteFile(file, DEFAULT_INI, sizeof(DEFAULT_INI) - 1, &written, nullptr);
            CloseHandle(file);
        }
    }

    char mode[32];
    GetPrivateProfileStringA("Display", "Mode", "borderless", mode, sizeof(mode), ini_path);
    if (_stricmp(mode, "windowed") == 0)
        settings.display = DISPLAY_WINDOWED;
    else if (_stricmp(mode, "fullscreen") == 0)
        settings.display = DISPLAY_FULLSCREEN;
    else
        settings.display = DISPLAY_BORDERLESS;

    settings.monitor = static_cast<int>(GetPrivateProfileIntA("Display", "Monitor", 0, ini_path));
    settings.dpi_aware = ReadBool("Display", "DpiAware", true);
    settings.sdl_controllers = ReadBool("Controllers", "SDL", true);
    settings.hide_directinput_pads = ReadBool("Controllers", "HideDirectInputPads", true);
    settings.rumble = ReadBool("Controllers", "Rumble", true);
    settings.background_input = ReadBool("Controllers", "BackgroundInput", false);
    settings.fake_pad = ReadBool("Debug", "FakePad", false);

    char prompts[32];
    GetPrivateProfileStringA("Controllers", "Prompts", "auto", prompts, sizeof(prompts), ini_path);
    if (_stricmp(prompts, "xbox") == 0)
        settings.prompts = PROMPTS_XBOX;
    else if (_stricmp(prompts, "playstation") == 0)
        settings.prompts = PROMPTS_PLAYSTATION;
    else
        settings.prompts = PROMPTS_AUTO;
}

}  // namespace config
