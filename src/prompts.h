// Button icons that follow the controller.
//
// mk9_qol_prompts.bin (made by tools/make_prompts.py from your own game files)
// has pairs of the same texture, Xbox and PlayStation: the fight button font
// page and the menu button icons. When the game puts one of them on the
// graphics card it gets recognised by its pixels and remembered. When the
// first controller changes kind, all of them get rewritten on the card with
// the other set, so the icons switch on screen right away.
#pragma once

struct IDirect3DDevice9;

namespace prompts {

// Call from DllMain (loads the pairs).
bool Install();

// display.cpp calls this for every device the game makes.
void HookDevice(IDirect3DDevice9 *device, bool is_ex);

// gamepads.cpp, when the first controller becomes (or stops being) a PlayStation one.
void ControllerChanged(bool playstation);

}  // namespace prompts
