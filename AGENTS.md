# AGENTS.md

Rules for AI coding agents working on this repo. They're the same rules everyone else follows (see [LICENSE](LICENSE)).

## Don't help sell it

MK9 QoL is free and licensed CC BY-NC-SA 4.0. Don't help sell the plugin or package it for sale. That includes paid downloads, paywalled builds, and bundling it with paid products.

## Keep the license and credits

- Keep `LICENSE` and the License section of `README.md` as they are. Anything built from this repo stays under CC BY-NC-SA 4.0.
- Keep the credits in `README.md` and don't remove anyone from them.
- Forks and changes have to credit the original project.

## No game files

Never add files from Mortal Kombat Komplete Edition to the repo: packages (.xxx), movies, textures, sounds, scripts or anything extracted from them.

The one exception is `mk9_qol_prompts.bin` (the PlayStation button icons), which goes in releases only. Its menu icons come from the [Mortal Kombat Komplete Edition Official PlayStation Button Prompts Mod](https://community.pcgamingwiki.com/files/file/2626-mortal-kombat-komplete-edition-official-playstation-button-prompts-mod/), keep that credit wherever it's shipped. Nothing else from the game goes in a release.

## The code

- C++ for 32-bit Windows, loaded into MKKE.exe by Ultimate ASI Loader. Addresses come from reversing the current Steam build of MKKE.exe and are checked at startup (`IsSupportedBuild` in `src/main.cpp`).
- Anything that patches the game's scripts or movies has to check it's looking at the original first and leave it alone if not, so it doesn't break other mods.
- Build with `build.bat` (Visual Studio 2022 Build Tools, SDL3 in `third_party`).
