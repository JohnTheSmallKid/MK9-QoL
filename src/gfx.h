// The game's menus are Scaleform (GFx 3, AS2) movies. This hooks the movie's
// SetVariable to find out which movie is which, gives the menu code a few
// ways to change things in them, and swaps in our patched copies of the
// options and pause menu movies as they load (see swf_patch.h).
#pragma once

namespace gfx {

// Call from DllMain.
void Install();

// The options menu movie ("video.", "gameplay." ...) and the pause menu movie
// ("mc_selections."), once the game has written something into them.
void *OptionsMovie();
void *PauseMovie();

// keep = also put it back whenever the clip gets made again (backing out of
// a menu and going back in makes the rows again, with their placeholder text).
void SetText(void *movie, const char *path, const wchar_t *text, bool keep = false);
void SetVisible(void *movie, const char *path, bool visible);

// Calls an ActionScript function with one string argument, like
// gotoAndPlay("HighlightOff").
void Call(void *movie, const char *function, const char *argument);

}  // namespace gfx
