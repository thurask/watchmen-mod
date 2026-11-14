# Watchmen Menu

A ReShade add-on for **Watchmen: The End Is Nigh Part 2** (PC). It adds a panel to the ReShade overlay with a status
readout of both heroes, cheats (invulnerability, infinite rage and charge, game speed, damage multipliers, one-hit kills,
enemy mood), checkpoint and level select, teleports, a camera group (field of view, photo mode, first person), world
overlays, a physics group, profile backups and a save editor, a ReShade self-test, and the Bordello content switch (all
enemies female, Dominatrix_3 restored, softer eyelashes). Everything is off when the game starts unless you saved it in
the settings file. The add-on never writes game files; it changes your saves only when you restore a backup or apply a
save edit yourself.

Box-by-box description: [docs/FEATURES.md](docs/FEATURES.md). What is known not to work or has not been run in the game:
[docs/KNOWN_LIMITS.md](docs/KNOWN_LIMITS.md). How the hooks and the data loader work: [docs/INTERNALS.md](docs/INTERNALS.md).

Current release: **0.2.0**, `watchmen_menu.addon32` sha256
`be5e3daa86323dc3163637390f227b66e55050bb6ce3bc338f139085272db055` (reproducible, see [Build](#build)). Changes:
[CHANGES.txt](CHANGES.txt).

Most of the 0.2 feature set was built from code research and has been tested offline only (fake game memory and code
under Wine, see [Test](#test)); `docs/KNOWN_LIMITS.md` says which parts have run in the game.

## Supported executables

The add-on hooks fixed addresses, so it checks the exe at start-up against a table of two known exes (`src/game.h`
`kKnownExes`) and stays inactive, with a message in its panel and log, for anything else:

- **`Data\Engine\KapowMultiDEDRM.exe`**: the game's `KapowMulti.exe` with the Steam DRM wrapper removed (Steamless). A `.text`
  CRC32 other than `0xDC316EC5` gives a yellow warning only.
- **The Steam `Data\Engine\KapowMulti.exe`**: its code section is encrypted on disk and decrypted by its SteamStub wrapper
  before the game's own code runs; after that it is byte for byte the code above. It is accepted only when that CRC32 is
  `0xDC316EC5`. Start it with Steam running. It is not large-address-aware, so the game has 2 GB of memory (the panel says
  so); see `docs/KNOWN_LIMITS.md`.

Both also pass the same 14 16-byte code signatures and two vtable slots. The panel's "Exe: ..." line and the start-up line in
`watchmen_menu.log` name the exe found. On an exe the table does not know, the add-on writes a read-only probe (PE header,
sections, code CRC32, every signature, loaded modules) to its log and installs nothing.

## Requirements

- Watchmen: The End Is Nigh Part 2 (Steam), started as `KapowMulti.exe` (with Steam running) or `KapowMultiDEDRM.exe`.
- ReShade 6.8.0 **with full add-on support** (the version the add-on is built against, API 20), installed for
  the game's exe with the Direct3D 9 API, so that `d3d9.dll` and `ReShade.ini` sit in `Data\Engine`.
- No other add-on built against an older ReShade API in `Data\Engine`: the AutoReload add-on built for API 14 crashes this
  game on device reset.

## Install

1. Close the game.
2. Copy `watchmen_menu.addon32` (from a release, or your own build) into `<game folder>\Data\Engine\`, next to
   the game's exe, `d3d9.dll` and `ReShade.ini`. Only one `watchmen_menu.addon32` may be there.
3. Optional: copy a `watchmen_menu_data\` folder next to it (see [Not included](#not-included)).
4. Start the game (`KapowMulti.exe` with Steam running, or `KapowMultiDEDRM.exe`), press **Home**, and open the **Watchmen**
   tab. The Steam overlay (Shift+Tab) and ReShade's (Home) are separate.

Before you use the profile backups or the save editor, copy your `<game folder>\SaveData\Profile1` folder somewhere safe by
hand, with the game closed. The add-on makes its own backups too.

**Controller:** turn on ReShade's gamepad navigation (overlay **Settings > Gamepad navigation**, or `GamepadNavigation=1`
in the `[INPUT]` section of `ReShade.ini`). Opening the overlay still needs the keyboard. The game sees the pad too while
you use the menu, so tick **Freeze the game while this menu is open**.

## Uninstall

Close the game and delete from `Data\Engine`: `watchmen_menu.addon32`, `watchmen_menu_data\` (if you added it),
`watchmen_menu.ini` (and `watchmen_menu.ini.bad` / `.tmp` if present), `watchmen_menu.log`, and the
`watchmen_menu_reports\` folder. Game files were never changed. Profile backups live in
`<game folder>\SaveData\watchmen_menu_backups` and, as copies, in `%LOCALAPPDATA%\WatchmenMenu\backups`; delete them when
you no longer need them, and never delete `SaveData\Profile1`.

## If something goes wrong

- **Crash or the game will not start:** remove `watchmen_menu.addon32`; if the crash came right after a level started,
  also delete `watchmen_menu.ini` (saved boxes are applied then).
- **A fight seems stuck:** set Enemy mood back to "game default" (idle enemies never walk into the level's scripted
  spots), untick one-hit kills and knockback, and restart from the checkpoint.
- **The profile looks wrong after a restore or an edit:** at the title screen or main menu, restore the backup made just
  before it (reason "auto-before-restore" or "auto-before-edit"). By hand, with the game closed: copy `PROGRESS.kpw` and
  `SETTINGS.kpw` from a backup folder into `SaveData\Profile1`.
- **Reporting a problem:** press **Send logs (make a report folder)** right after it happens (after a crash: as soon as the
  game runs again), zip the folder it opens, and say what you did. The report holds full paths, which may include your
  Windows user name, and crash dumps hold a copy of the game's memory: remove anything you do not want to share. Without
  the menu, send `watchmen_menu.log`, `ReShade.log` and `watchmen_menu.ini` from `Data\Engine`.

## Build

The build runs on Linux (or WSL) with the MinGW-w64 cross compiler; no Microsoft tools are involved.

```sh
git clone --recursive <repository URL>
cd <repository folder>
sudo apt install g++-mingw-w64-i686-win32 binutils-mingw-w64-i686 python3-pefile python3-capstone
sh build.sh
```

`build.sh` verifies the third-party headers against `third_party/SOURCES.sha256`, checks that every header compiles on its
own, builds `build/watchmen_menu.addon32`, runs static checks on the binary (exports, imports, calling conventions of the
hooks, no x87 code where the game owns the FPU stack) and writes the toolchain and the sha256 to `build/BUILD_INFO.txt`.
Two clean builds are byte-identical. The release bytes are reproducible with `i686-w64-mingw32-g++ (GCC) 13-win32` and
`GNU windres (GNU Binutils) 2.41.90.20240122` (the Ubuntu 24.04 packages); another MinGW release may produce different
bytes. If you cloned without `--recursive`, run `git submodule update --init` first.

GitHub Actions (`.github/workflows/build.yml`) runs `build.sh` on every push with the same packages; for a pushed `v*` tag it
also creates the GitHub release with `watchmen_menu.addon32` and its sha256. The offline tests need the game's files and
are not run there.

## Test

The offline tests run the add-on against fake game objects and fake code at the real addresses, under 32-bit Wine. They
are not the game.

```sh
sudo apt install wine32:i386 wine gcc-mingw-w64-i686-win32
sh build.sh
WM_EXE=/path/to/KapowMultiDEDRM.exe WM_TOOLKIT_DIR=/path/to/watchmen-toolkit \
  sh test_host/run_tests.sh <Enemies.fragment> <Sound.fragment>
```

- `WM_EXE`: your `KapowMultiDEDRM.exe`; the code signatures and constants are compared with its bytes.
- `WM_TOOLKIT_DIR`: a checkout of [watchmen-toolkit](https://github.com/thurask/watchmen-toolkit); its `savemeta` command
  cross-checks the add-on's save writer.
- `Enemies.fragment`, `Sound.fragment`: the original Bordello files from your game's `game.naz`, extracted with
  watchmen-toolkit (`watchmen extract game.naz OUT`, then
  `OUT/extracted/Levels/Game_Levels_Part2/Bordello/Gameplay/Enemies.fragment` and `.../Bordello/Sound.fragment`). They
  check the Bordello patch tables against the game's data.
- An optional third argument, a folder with a `watchmen_menu_data` block pair, tests the Dominatrix_3 loader on real files.

With `WM_EXE` and `WM_TOOLKIT_DIR` both set, every input is required and a missing one fails the run. Without them, each
missing input is reported as a `SKIPPED:` line naming what to supply, and the result line says the run was partial. The
profile and ReShade fixtures are always synthetic (`test_host/gen_fixtures.py`).

## Not included

- **`watchmen_menu_data\`** (the Bordello block pair with Dominatrix_3, about 136 MB). It is built from the game's own
  `game.naz`, so it is game data and is not distributed here. Without it the Bordello box still makes the enemies female
  (an in-memory patch of the game's original files, `src/bordello_patch.h`) and the log says the original blocks are used;
  Dominatrix_3 is not restored.
- The data builders, because they need inputs extracted from the game.
- The game executable, the game files and any save file. The test fixtures are generated.

## Licence

MIT, see [LICENSE](LICENSE). The ReShade add-on headers and Dear ImGui are git submodules under their own licences; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Watchmen: The End Is Nigh is a trademark of its owners; this project is
not affiliated with them.
