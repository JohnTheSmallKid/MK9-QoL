// Any controller through SDL3.
//
// MK9 reads controllers with XInput (Xbox pads only) plus an old DirectInput
// path with bad button mappings. The game's XInput calls get answered by
// SDL3 instead, so anything SDL supports (PlayStation, Switch Pro, 8BitDo,
// generic pads, Xbox too) shows up as an Xbox controller, up to four, in the
// order they're plugged in. Rumble goes back through SDL. The DirectInput
// controllers can be hidden so a pad doesn't show up twice.
//
// Needs SDL3.dll next to MKKE.exe, without it this part does nothing.
#pragma once

namespace gamepads {

// Call from DllMain.
bool Install();

}  // namespace gamepads
