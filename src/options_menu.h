// Options > Video gets Display Mode and Monitor right under Resolution.
// Options > Gameplay gets Background Input.
//
// Both screens are run by the MainMenu script. Its rows are just numbers in
// script globals, so it's mostly making room for one more number and catching
// left/right on the new rows. The rows themselves are drawn by the options
// movie, which swf_patch.cpp changes as it loads.
#pragma once

namespace options_menu {

// Call from DllMain.
void Install();

}  // namespace options_menu
