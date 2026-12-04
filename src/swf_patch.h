// Changes to the menu movies, made on the movie's bytes before Scaleform loads
// it (gfx.cpp hands us the bytes). Going in before it loads means the rows are
// part of the menu's own timeline, so the intro animations play into the new
// layout instead of it snapping into place after.
//
// ui_s_options (Options):
//   Video gets two more rows, slider11 (Display Mode) and slider12 (Monitor),
//   under Resolution, the rest move down a bit and the panel gets taller.
//   The Gameplay panel gets a 6 row frame for the Background Input row.
// ui_i_pause_menu (pause menu):
//   The 8 row layout (Practice) gets a 9th row slot.
//
// Only touches the movies if they're exactly the layout we expect, so a menu
// mod's movie gets left alone.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace swf_patch {

// What actually got added, the menu code checks these.
extern bool video_rows_added;
extern bool six_row_panel_added;
extern bool pause_row_nine_added;

// True with `out` filled in if `data` is the movie and it got patched.
bool PatchOptionsMovie(const uint8_t *data, size_t size, std::vector<uint8_t> &out);
bool PatchPauseMovie(const uint8_t *data, size_t size, std::vector<uint8_t> &out);

}  // namespace swf_patch
