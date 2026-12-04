# MK9 QoL

Quality of life plugin for Mortal Kombat Komplete Edition on Steam.

MK9 on PC only does exclusive fullscreen, which breaks OBS and alt-tab, and only really works with Xbox controllers. This fixes that and adds a few things on top: borderless and windowed modes you can switch between in the game's own Video menu, any controller through SDL, PlayStation button icons that switch when you swap controllers, and background input so you can keep playing while another window has focus.

Nothing on disk gets changed. It's an ASI plugin and everything happens in memory while the game runs.

If you just want to use it, grab the zip from the [releases](../../releases) page.

## Screenshots

| | |
| --- | --- |
| ![Video menu](screenshots/video_menu.jpg) | ![Gameplay menu](screenshots/gameplay_menu.jpg) |
| ![Pause menu](screenshots/pause_menu.jpg) | ![PlayStation button icons](screenshots/playstation_prompts.jpg) |

![Windowed mode](screenshots/windowed.jpg)

## What it does

**Display**
- Borderless, windowed or the game's normal exclusive fullscreen. Borderless works with OBS game capture and alt-tab.
- Display Mode and Monitor right under Resolution in Options > Video, they change right away.
- Alt+Enter goes borderless -> windowed -> fullscreen.
- Windowed gets a normal Windows 10/11 title bar. Minimize and close work, maximize switches to borderless.
- Alt-tabbing out of fullscreen doesn't break the game anymore.
- Black screen while the game loads instead of a white window.

**Controllers**
- Any controller SDL supports (PlayStation, Switch Pro, 8BitDo, generic pads, Xbox) works as an Xbox controller, rumble included. No DS4Windows or x360ce.
- The game's old DirectInput controller support gets hidden so a pad doesn't show up twice. Keyboard still works.
- PlayStation button icons for PS3/PS4/PS5 controllers, in menus and fights. They switch over when you swap controllers.
- Background input: keep playing with a controller while OBS or anything else has focus. It's in Options > Gameplay and in the pause menu during a match (regular and Practice).

## Installing

1. Get the 32-bit `dinput8.dll` from [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases).
2. Put these in `steamapps\common\MortalKombat_KompleteEdition\DiscContentPC` (where MKKE.exe is):
   - `dinput8.dll`
   - `mk9_qol.asi`
   - `SDL3.dll`
   - `mk9_qol_prompts.bin` (PlayStation button icons)
3. Start the game from Steam like normal. `mk9_qol.ini` gets made on the first run.

To get rid of it, delete `mk9_qol.asi`, `SDL3.dll`, `mk9_qol_prompts.bin` and `mk9_qol.ini` (and `dinput8.dll` if nothing else uses it).

## Settings

`mk9_qol.ini`, next to MKKE.exe:

```ini
[Display]
Mode=borderless        ; borderless, windowed or fullscreen
Monitor=0              ; 0 = main monitor, 1, 2... = that one
DpiAware=1             ; sharp picture on scaled (125%, 150%) displays

[Controllers]
SDL=1                  ; any controller through SDL (0 = the game's own XInput)
HideDirectInputPads=1  ; so a pad doesn't show up twice
Rumble=1
Prompts=auto           ; button icons: auto, xbox or playstation
BackgroundInput=0      ; 1 = controllers keep working when another window has focus
```

Display Mode, Monitor and Background Input can all be changed in the game too, they get saved here.

**Fullscreen and more than one monitor.** The game's exclusive fullscreen can only go on the monitor the game started on, its renderer can't move to another screen while it's running. If you pick Fullscreen while the game's on another monitor it shows FULLSCREEN\*, stays there as borderless (looks the same) and starts in real fullscreen there next time. Borderless and windowed can go on any monitor whenever.

**Background input not working?** Check that Steam Input is off for the game (right click it in Steam > Properties > Controller). Steam stops sending controller input to games that don't have focus.

## PlayStation button icons

The release comes with `mk9_qol_prompts.bin`, put it next to MKKE.exe with the rest. With `Prompts=auto` the icons follow the first controller and switch over when you plug in a different one.

The menu icons come from the [Mortal Kombat Komplete Edition Official PlayStation Button Prompts Mod](https://community.pcgamingwiki.com/files/file/2626-mortal-kombat-komplete-edition-official-playstation-button-prompts-mod/), the fight icons from the PS3 button font that's already in the PC game's `Startup.xxx`. The file isn't in this repo since it's made from game files. To build it yourself:

```
python tools\make_prompts.py "<...>\DiscContentPC" "<PlayStation ui_c_buttonLib.xxx>" mk9_qol_prompts.bin
```

## What's in here

| File | What it does |
| --- | --- |
| `src/display.cpp` | Borderless/windowed/fullscreen, monitors, the window, background input switch |
| `src/gamepads.cpp` | Controllers through SDL3, hiding the DirectInput ones |
| `src/prompts.cpp` | Swapping the button icon textures |
| `src/options_menu.cpp` | Display Mode and Monitor in Video, Background Input in Gameplay |
| `src/pause_menu.cpp` | Background Input in the pause menu |
| `src/swf_patch.cpp` | Changes to the menu movies (the new rows, panel sizes) |
| `src/gfx.cpp` | Scaleform stuff, and loading the patched movies |
| `src/script.h` | Getting at MK9's menu scripts (MKScript) |
| `src/config.cpp` | mk9_qol.ini |
| `tools/mkscript.py` | Disassembler for MK9's compiled MKScript (.mko) files |
| `tools/make_prompts.py` | Builds mk9_qol_prompts.bin |
| `tests/swf_check.cpp` | Runs the options movie patch on an extracted movie, for checking without the game |

Everything is hard coded for the current Steam build of MKKE.exe. On a different build it does nothing. The menu changes check the scripts and movies they patch first, so if a mod changed one of them that part just stays off.

## Building

You need the Visual Studio 2022 Build Tools (C++) and the SDL3 development package for Visual C++ ([SDL 3.4.22](https://github.com/libsdl-org/SDL/releases), `SDL3-devel-3.4.22-VC.zip`) unzipped to `third_party\SDL3-3.4.22`.

```
build.bat
```

That gives you `build\mk9_qol.asi` with `SDL3.dll` next to it.

## License

[CC BY-NC-SA 4.0](LICENSE). Share it and change it all you want, as long as you give credit, keep it under the same license, and don't make money from it. **Selling this plugin, or bundling it with something you sell, isn't allowed.** Mortal Kombat and everything from the game belong to their owners. This isn't affiliated with or endorsed by Warner Bros. or NetherRealm Studios.

## Credits

- NetherRealm Studios for Mortal Kombat Komplete Edition
- ThirteenAG for [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
- The [SDL](https://www.libsdl.org/) team, SDL3 is what makes every controller work (zlib license)
- The creator of the [Mortal Kombat Komplete Edition Official PlayStation Button Prompts Mod](https://community.pcgamingwiki.com/files/file/2626-mortal-kombat-komplete-edition-official-playstation-button-prompts-mod/), the PlayStation menu icons come from it
