// MK9 QoL, for Mortal Kombat Komplete Edition on Steam (MKKE.exe).
//
// Borderless/windowed/fullscreen and monitor picking (also in Options >
// Video), any controller through SDL3, PlayStation button icons, and
// background input (Options > Gameplay and the pause menu).
//
// Loaded by Ultimate ASI Loader. Settings are in mk9_qol.ini next to the exe.
// Everything is hard coded for one build of MKKE.exe, on anything else it
// doesn't do anything.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#include "config.h"
#include "display.h"
#include "gamepads.h"
#include "gfx.h"
#include "log.h"
#include "options_menu.h"
#include "pause_menu.h"
#include "prompts.h"

static bool IsSupportedBuild()
{
    uint8_t *base = reinterpret_cast<uint8_t *>(GetModuleHandleA(nullptr));
    IMAGE_NT_HEADERS32 *nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(
        base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
    return reinterpret_cast<uint32_t>(base) == 0x400000 && nt->FileHeader.TimeDateStamp == 0x53DBF399 &&
           nt->OptionalHeader.SizeOfImage == 0x00CAE000;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(module);
    if (!IsSupportedBuild())
        return TRUE;
    config::Load();
    display::Install();
    gamepads::Install();
    prompts::Install();
    gfx::Install();
    options_menu::Install();
    pause_menu::Install();
    Log("MK9 QoL loaded");
    return TRUE;
}
