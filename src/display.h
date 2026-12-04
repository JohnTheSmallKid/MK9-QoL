// Borderless, windowed and fullscreen, picking the monitor, and the
// background input switch.
//
// MK9 only does exclusive fullscreen, which breaks OBS game capture and
// alt-tab. This catches the game making its Direct3D 9 device (and resetting
// it), asks for a windowed one instead, then shapes the window: borderless
// covering the monitor, or a normal window with a title bar. Fullscreen is
// still there, done by the engine like before.
#pragma once
#include "config.h"

namespace display {

// Call from DllMain.
bool Install();

// For the Video menu rows. Changes get posted to the game window and happen
// on its next message.
config::DisplayMode CurrentMode();
bool FullscreenNextLaunch();     // Fullscreen picked on a monitor the game didn't start on
void RequestMode(config::DisplayMode mode);
int MonitorCount();
int CurrentMonitor();            // 1 = first
void RequestMonitor(int monitor);

// On: controllers keep working while another window has focus (not in
// exclusive fullscreen, that minimizes). Off: they're ignored then, like
// most games. Saved to mk9_qol.ini.
bool BackgroundInput();
void SetBackgroundInput(bool on);
bool GameHasFocus();

}  // namespace display
