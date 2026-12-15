<div align="center">

# Stonekeep - PC Port

### Interplay's 1995 DOS dungeon crawler running natively on Windows, and experimentally on Linux and Steam Deck, with an enhanced renderer and the TRG launcher

[![Latest release](https://img.shields.io/github/v/release/saulob/stonekeep-recomp?style=for-the-badge&label=release&color=ed8c33&labelColor=1b1714&include_prereleases&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/saulob/stonekeep-recomp/total?style=for-the-badge&color=ed8c33&labelColor=1b1714&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20experimental%20%7C%20Steam%20Deck%20experimental-00acc1?style=for-the-badge&labelColor=1b1714)

<sub>The game's DOS/4GW machine code is translated to C ahead of time and compiled into a native program. It is not an emulator. <b>No game files are included</b>: bring your own legally obtained copy of Stonekeep.</sub>

</div>

## Status

- **v0.1.0 is the first public release**, as a Windows ZIP and a Linux AppImage. See the
  [release notes](docs/RELEASE_NOTES_v0.1.0.md)
- **Windows is the primary platform.** The game is playable and still in testing, not a final remaster
- **Linux and Steam Deck are experimental**: the Linux build passes its headless tests, but the game has not been run on
  a Linux desktop or on Steam Deck hardware

## Features

- **Native static recompilation** of the game's 1.2 executable: no DOSBox, no CPU emulator, and on Linux no Wine and no
  Proton
- **Enhanced renderer** (optional): the dungeon is composed on the GPU from the game's own sprites, at up to the 4:3
  picture of 4K. See [Graphics and display](#graphics-and-display)
- **Modern picture**: Direct3D 11 on Windows, Vulkan on Linux, Windowed or Borderless Fullscreen, Integer scaling, three
  filters and Vivid color
- **Enhanced video playback**: softened codec blocks, smoothed dither and subtitles in four languages
- **Modern audio**: SDL3 mixing with a peak limiter, and the game's music through FluidSynth with a bundled SoundFont
- **Controller support**: XInput on Windows, SDL3 gamepads on Linux and the Steam Deck, with rebindable buttons. See
  [Controls](#controls)
- **Campaign GPS** and **Minimap**: compass, waypoints and a Map & Objectives panel. See [Campaign GPS](#campaign-gps)
  and [Minimap](#minimap)
- **Cheats**, including **No Clip**, all Off by default. See [Cheats](#cheats)
- **Save Editor** with a full backup of the slot before every change; it also brings in saves from an original
  installation, those of the localized releases included. See [Save Editor](#save-editor)
- **Quality of life**: an in-game settings menu (F10), Skip Dialogue, enemy health bars and a frame counter
- **Four text languages**: English, Brazilian Portuguese, French and German. See
  [Supported languages](#supported-languages)
- **Six editions**: every GOG.com edition, the retail CD-ROM and an unofficial Russian compilation, kept side by side by the
  **TRG launcher**. See [What you need](#what-you-need)
- **Automatic updates** on Windows and in the Linux AppImage. See [Automatic updates](#automatic-updates)
- **Bug Report** in the launcher, with a preview of exactly what is sent. See [Bug Report](#bug-report)
- **Portable**: the game copy, saves, settings and logs stay beside the program

## What you need

| | Windows | Linux / Steam Deck (experimental) |
| --- | --- | --- |
| System | Windows 10 or 11, 64-bit | x86_64 with glibc 2.31 or newer (Ubuntu 20.04 and later, SteamOS 3), X11 or Wayland |
| Graphics | Direct3D 11 (WARP or GDI are used without it) | Vulkan driver (the SDL renderer is used without it) |
| Disk | your Stonekeep installation is copied beside the program | the same |
| Updates | built in | `curl`, and a writable folder of your own |

- **Your own legally obtained copy of Stonekeep**, one of:

| Release | What the launcher needs | Windows | Linux |
| --- | --- | --- | --- |
| GOG.com English | the installed game folder | Yes | Yes |
| GOG.com French | the installed game folder | Yes | Yes |
| GOG.com German | the installed game folder | Yes | Yes |
| GOG.com Brazilian Portuguese | the installed game folder | Yes | Yes |
| Retail CD-ROM (1995, version 1.05), installed | the installation and its CD: the ISO or BIN/CUE image, or a copy of the CD's files | Yes | Yes |
| Retail CD-ROM (1995, version 1.05), not installed | the CD alone: the ISO or BIN/CUE image, or a copy of the CD's files | Yes | Yes |
| GOG.com installers | the offline installer (`setup_stonekeep_*.exe` with its `-1.bin`), or an ISO or BIN/CUE holding installers | Yes | Yes |
| Russian v1.05, an unofficial third-party compilation | its ISO (`STONEKEEP.RUS.WINDOWS7.iso`): English text with Russian voices | Yes | Yes |

On **Play**, open **Import Game File or Folder...**. Choose **Import Game File** for an ISO, BIN, CUE, ZIP or GOG.com
installer (EXE), or **Import Game Folder** for an installation or a folder holding CDs or installers. A ZIP can contain
the complete installation, CD files, an ISO, a BIN/CUE pair or the installers. Keep a CUE, and an installer's `.bin`, with
the file that names it. No mounting, manual extraction or installer run is needed: GOG.com installers (Inno Setup 5.5 and
5.6, including the 2012 one that carries its CD as `STONKEEP.GOG`, imported as GOG.com English) are read, never started. The result of an
import (the edition added or reinstalled, or why nothing could be imported) shows at the top of the Play page.
Direct file import and the installers have been tried by hand on Windows with real files; they and the
[Russian edition](docs/supported-versions.md#russian) still await full validation on both platforms.

For an installed retail copy, keep the image or the CD's files in the same folder tree as the folder you choose. Interplay's patch
`SK_P12.ZIP` is not needed; when it is there it is used only for a script the import cannot make from the CD.

The CD can also be imported on its own, with no installation, no DOSBox and no installer: choose the folder holding the
image or the CD's files. The import makes the hard-disk files as Interplay's installer does for a full install: each
`DATA\GROUPnn` is the CD's group without its directory, and `CONFIG` is the one its setup writes, with the CD on drive D.
A GOG.com release's `CD` folder can be imported the same way. An installation found beside its CD is still imported as
the installation. It has been imported and checked from the real CDs, but not yet played from such an import (see
[Known limitations](#known-limitations)).

Every supported release plays the same recompiled code, that of Interplay's 1.2 executable (SHA-256
`5517ddeb...cdbdddd2`), over its own data. Each release is recognised by its own executable: `SK.EXE` for GOG.com
English, `CD\DATA\SK.EXE` for the retail CD (1.05) and the localized GOG releases (French and Brazilian Portuguese 1.05,
German 1.1). The two script corrections of the 1.2 patch (Dombur accepting the last piece of the stone shooter, and
Wahooka no longer locking up at x=25 y=8 on level 2) are already in the GOG releases' files; for the retail CD the
import makes them from the CD's own scripts. No `PATCH` folder is needed, and the originals are never modified.
Versions, hashes and differences: [docs/supported-versions.md](docs/supported-versions.md).

## Installing

### Windows

1. Download **Stonekeep-Recompiled-v0.1.0-windows-x64.zip** from the
   [latest release](https://github.com/saulob/stonekeep-recomp/releases/latest) and check it against its `.sha256`.
2. Unpack it to a folder you can write to (not `Program Files`).
3. Start `stonekeep.exe`. The launcher opens.
4. On **Play**, import a game file or select the folder of your Stonekeep installation. Subfolders are
   searched up to five levels down; with several installations you choose which one to import.
5. When the Play page says the game is ready, press **Play**.

The import copies the game into `game\prepared\<edition>` beside the program. The original installation is never
modified, and importing another edition keeps the ones already imported.

### Linux and Steam Deck

**Experimental.** A native x86_64 program in one AppImage; Wine and Proton are not needed.

1. Download **Stonekeep-Recompiled-v0.1.0-x86_64.AppImage** from the
   [latest release](https://github.com/saulob/stonekeep-recomp/releases/latest) and check it against its `.sha256`.
2. `chmod +x Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` (or Properties > Permissions) and start it.
3. Import your installation from the **Play** page, as on Windows.

Without FUSE the AppImage extracts itself to a temporary folder and runs from there (`APPIMAGE_EXTRACT_AND_RUN=1`
forces that).

**Steam Deck**: copy the AppImage to the Deck, add it with **Games > Add a Non-Steam Game to My Library** in Desktop
Mode, and start it from Gaming Mode. The launcher has its own folder browser there, usable with the controller, and
**View + Menu** opens the in-game settings menu. Steam Deck support is experimental: it has **not yet been run on
Steam Deck hardware**, and it is not Deck Verified. Details in [docs/LINUX.md](docs/LINUX.md) and
[docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).

### Windows SmartScreen

Windows may warn the first time the program starts, because the release is not code-signed. If you downloaded it from
this repository's releases page, choose **More info**, then **Run anyway**. The SHA-256 of every release file is
published beside it (`.sha256`) and in the [release notes](docs/RELEASE_NOTES_v0.1.0.md#checksums).

## Supported languages

**Gameplay > Language** chooses game text and subtitles. Original uses the imported release's text. Voices and movies
stay with the edition. The program's own interface (launcher, F10 menu, map, objectives and save editor) is in
Brazilian Portuguese when the game text is, and in English otherwise.

| Language | Game text | Program interface | Movie subtitles |
| --- | --- | --- | --- |
| English | complete | complete | all 12 movies |
| Português (Brasil) | complete | complete | all 12 movies |
| Français | complete | English | all 12 movies |
| Deutsch | complete | English | all 12 movies |

Game text covers dialogue, menus, items, spells, journal, books, fonts and word pictures. It comes from each
language's own release and is not translated for this program: where a release has no text of its own, a few error
messages and one item description appear in English. The Russian edition shows English text and keeps its Russian
voices and movies. Spanish, Italian and Russian text are not available. Details in
[docs/localization.md](docs/localization.md).

## Graphics and display

- **Display**: Windowed (with a window size) or Borderless Fullscreen (**F11** or **Alt+Enter**), monitor and graphics
  card selection and VSync.
- **Presentation**: Letterbox keeps the 4:3 picture with bars, Stretch fills the window. **Integer scaling** keeps
  every original pixel the same size.
- **Filters** (**F12** cycles them): Nearest Neighbor, Bilinear and Sharp. **Vivid color** (**F9**) adds saturation.
- **Enhanced renderer** (Graphics > Renderer, Off by default; Render resolution from 640x480 to the 4:3 picture of
  4K): the dungeon is composed on the GPU from the sprites the original blitter draws, with the game's own shading
  tables and palette. The interface and fonts show as the game draws them. A frame that does not match what the game
  put on screen is shown as the original 320x200 picture.
- **Video enhancements** (On by default): the movies' 8x8 codec block edges are softened where the picture is smooth,
  the palette dither is smoothed, and the frame is scaled once with Catmull-Rom.
- **Renderers**: Direct3D 11 on Windows, with WARP and GDI as fallbacks; Vulkan through SDL3's GPU API on Linux, with
  the SDL renderer as the fallback. The same shaders run on both.
- **Frame counter** (**F6**), and the frame rate or render resolution in the title bar if you want them.

## Controls

- **Keyboard and mouse**: the game's own controls. The arrow keys move and turn, the mouse uses the interface.
- **Controller**: the left stick and the d-pad move and turn, the right stick moves the cursor, X and A are the left
  and right mouse buttons, Menu is Esc (the game's menu) and View shows Map & Objectives. Space (skip speech and
  movies) and Enter (pause speech) can be bound to any button in the launcher's **Controls** page, with cursor speed,
  stick deadzone and trigger threshold. On Linux every gamepad SDL3 knows uses the same layout, by button position.
- **View + Menu** pressed together opens and closes the F10 menu.

| Key | Action |
| --- | --- |
| F1 | Map & Objectives |
| F6 | Frame counter |
| F9 | Vivid color |
| F10 | Settings menu in the game (display, graphics, gameplay, cheats) |
| F11 or Alt+Enter | Windowed / Borderless Fullscreen |
| F12 | Next filter |
| Alt+F4 | Exit |

With **Skip Dialogue** (Gameplay) on, A or Space also advances a dialogue page or skips a movie.

## Cheats

The launcher's **Cheats** page and the F10 menu hold them; every cheat is Off by default.

| Cheat | What it does |
| --- | --- |
| Infinite Health | Hits do not lower the party's health; the game still reacts to them |
| Unlock All Doors | Doors that only wait for their key open without it; keys and saves are unchanged |
| Unarmed Damage | Drake's empty-handed punches hurt armored creatures, with the numbers of his starting weapon |
| Damage Multiplier | 1x, 2x, 4x, 6x, 10x or 100x the damage Drake deals to enemies |
| No Clip | Drake and the party walk through walls, closed or locked doors and solid obstacles |

No Clip never leaves the party inside rock or outside the floor: a blocked step continues to the first walkable cell,
at most 8 cells deep. Creatures, projectiles and the scripts of pushed walls, warps and barriers still act as in the
game. Details in [docs/combat-and-cheats.md](docs/combat-and-cheats.md).

## Campaign GPS

The campaign GPS was added by this port. It follows the game's own state to show the next action: the sewer switches,
Farli's door, the statue pedestal, Sardin's chisel, flint and key halves, the daisy chain, Sweetie's clover, Yoth's
Orb, the Ice Queen, Saffrini's pressure plate, the palace switches, keys and portcullis, the mirror puzzle, the Shrink
rune and the last tower's orbs and altars. Required items are found on the floor, in containers and on the creatures
that carry them.

- **Map & Objectives** (**F1**, or **View** on a controller): the panel is available at any time.
- **Enable Compass**: a compass at the top of the game picture that turns with the party.
- **Enable Waypoints**: marks the current objective on the compass and the minimap, with its distance in steps.
- **Show Waypoint Route**: draws the way on the minimap and shows which way the next step goes.
- **Show Objective Text**: the current objective under the compass, hidden while a character speaks.

The Gameplay options are Off by default. The tested paths and the remaining gaps are in
[Campaign coverage](docs/reverse-engineering.md#campaign-coverage).

## Minimap

**Gameplay > Enable Minimap** (Off by default) shows the explored dungeon in the bottom left corner of the game picture,
turning with the party. **Reveal Full Map** shows the unexplored areas too, without changing your save or the game's own
exploration progress. With Enable Waypoints and Show Waypoint Route, the objective and the way to it are drawn on it.

## Save Editor

The launcher's **Save Editor** page edits the saves the game wrote. Close the game first.

- **Attributes**: Strength, Agility and Health (1 to 10), current and maximum HP (1 to 999).
- **Skills**: Axe, Brawl, Dagger, Hammer, Magick, Missile, Polearm, Shield, Sword and Stealth (0 to 5).
- **Floor**: any of the 22 floors the campaign reaches. The party arrives at that floor's main entrance; a floor the
  slot already holds keeps its saved state. Skipping floors skips the story events in between, so keep the backup.
- **Import Save**: copies a slot from an original installation (its `SAVEGAME` folder, or one `GAMEnn` slot) into a
  slot of this edition. The original files are only read; a slot already there is backed up first.
- **Save version**: the localized releases' own executables mark their saves 1.3, the others 1.05. The game here loads
  1.05 saves, and both mark the same data laid out the same way, so **Convert to 1.05** (and Import Save) changes only
  the version mark. Inventory, quests, the map and the position stay as they were.
- **Backups**: before anything is written, the whole slot is copied to
  `user/backups/saves/<edition>/gameNN/<date-time>` and checked. Only the changed fields are written, through a
  temporary file that replaces the save in one step and is read back. **Restore Backup** puts a slot back exactly as a
  backup holds it. Backups are never deleted automatically.

Inventory, items, quests, map state and the exact position are not edited. Every edition has its own saves, never
mixed. The editor was inspired by the classic Universal Game Editor (UGE) by Jack Hartman with its Stonekeep module,
and by the Stonekeep Save Editor published by Save Editors; no code from them is included.

## Saves and settings

Everything stays beside the program (on Linux beside the AppImage). Nothing is written to `%LOCALAPPDATA%` or to the
original installation.

| Folder | Contents |
| --- | --- |
| `game/prepared/<edition>` | the imported copy of the game |
| `user/stonekeep.ini` | the settings of the launcher, the game and the F10 menu |
| `user/saves/<edition>` | the save slots |
| `user/backups/saves` | the Save Editor's backups |
| `logs/` | `stonekeep_NNN.log`, `launcher_NNN.log`, crash reports and, on Windows, minidumps |

On Linux, when the AppImage's folder is read-only, they go to `$XDG_DATA_HOME/stonekeep-recompiled`
(`~/.local/share/stonekeep-recompiled`). `STONEKEEP_PORTABLE_DIR` chooses another folder on both systems. Details in
[docs/storage-and-diagnostics.md](docs/storage-and-diagnostics.md).

## Automatic updates

The launcher has a built-in updater that installs newer releases of this repository.

1. **Check**: each time the launcher opens, it asks GitHub for the latest release. **About > Updates** shows the
   installed version and the result, and **Check for updates** asks again. Nothing is downloaded or installed until you
   ask.
2. **Notification**: when a newer version exists, a panel at the top of the launcher shows it, with a
   **Release notes** link.
3. **UPDATE NOW**: the download shows a progress bar and can be stopped with **Cancel**.
4. **Verification**: the package is accepted only when its size and SHA-256 match the release.
5. **RESTART TO UPDATE**: the update is installed and the launcher opens again by itself. If something fails, the panel
   says why.

| | Windows | Linux and Steam Deck |
| --- | --- | --- |
| Installed by | `trg-updater.exe`, a small helper that waits for the launcher to close | the launcher itself |
| What is replaced | the release's own program files | the AppImage you started, which keeps its name and permissions, so shortcuts and Steam entries still work |
| If it fails | the previous files are put back; an update cut off by a crash or power failure is undone at the next start | the previous AppImage stays |

**Your data is never part of an update**: `game/` (the imported GOG and retail copies), `user/` (settings, saves,
backups, bug reports), `logs/` and your original installation are not touched, and the game does not have to be
imported again.

**Requirements**: an Internet connection, and a program folder that is yours and writable (on Linux, the AppImage and
its folder). Updates never ask for administrator rights; if the folder is protected or shared, download the new version
by hand. On Linux, `curl` must be installed. While an update is downloaded and installed, its files are kept in a
`stonekeep-update-...` folder in the system's temporary folder.

The SHA-256 shows that a download arrived as it was published. It is not an independent signature: it comes from the
same GitHub release as the package.

## Bug Report

The launcher's **Bug Report** page sends one report with one game log. Describe the problem, choose the session's log
(a crashed session is selected first), open the preview to see exactly what goes out, and press **Send report**. You
get an `SK-XXXXXX` report ID, and **My reports** shows the status and any reply.

Nothing is sent before you press Send report. Addresses, user and computer names, private folders, e-mail addresses
and passwords are removed from the log. On Windows a crashed session also writes a minidump, offered as **Attach crash
report**; it can contain process memory and is not filtered, so untick it if you prefer. Linux writes a text crash
report only. Details in [docs/BUG_REPORTS.md](docs/BUG_REPORTS.md).

## Reporting problems

You can also open an [issue](https://github.com/saulob/stonekeep-recomp/issues) with the newest log from `logs`. For
Linux add your distribution, GPU and driver, and on a Steam Deck whether you used Desktop or Gaming Mode.

- **The launcher refuses my installation**: it names the reason. The retail CD needs the installed copy and its CD (the
  ISO or BIN/CUE image, or a copy of the CD's files) in the same folder tree; `SK_P12.ZIP` helps only when the CD's
  scripts are a revision the import does not know, and the launcher says so.
- **The picture is black or the game says it uses WARP or GDI**: update the graphics driver, or choose another card in
  Graphics. The log in `logs` says which presenter started and why.
- **The AppImage does not start**: run it from a terminal. Without FUSE it extracts itself; `APPIMAGE_EXTRACT_AND_RUN=1`
  forces that. Check that a Vulkan driver is installed (`vulkaninfo`).
- **No folder dialog on Linux**: install `zenity` or `kdialog`, or set `STONEKEEP_FILE_CHOOSER=builtin` to use the
  launcher's own browser.
- **The update check fails**: check the connection and press **Retry**. On Linux install `curl`. `launcher_NNN.log`
  in `logs` holds the reason.
- **There is no UPDATE NOW button**: the panel says why, for example a read-only or shared folder. Move the program to a
  folder of your own, or download the new version from the releases page.
- **The old version opens again after an update**: the update was rolled back. Close other programs using the folder
  and try again; on Windows the helper's log is `trg-updater.log` in `%TEMP%\stonekeep-update-...`.
- **The game crashed**: the launcher says so when it opens, and the Bug Report page selects that session's log and
  marks it **Crash detected**.

## Known limitations

- The original FM (OPL3) music is not implemented; the music is the game's own HMP songs played by FluidSynth with the
  bundled GeneralUser GS SoundFont.
- Inventory and much of the interface have not been played through end to end, and the campaign GPS has known gaps
  ([Campaign coverage](docs/reverse-engineering.md#campaign-coverage)).
- The Save Editor does not edit inventory, quests or the exact position.
- Saves written by the localized releases' own executables (marked 1.3) are converted to 1.05 by the Save Editor. Their
  save routines were compared with the 1.2 ones and write the same fields in the same order, but no real 1.3 save was
  available to the project, and loading a converted save or a retail CD save has not been tested in the running game.
- A game imported from the CD alone (ISO, BIN/CUE or a copy of its files) passes the automated checks with the real CDs,
  but has not been played. The 1.0 and 1.1 executables of the patch notes were never available to the project.
- Linux and the Steam Deck are **experimental**: the Linux build passes its headless tests, but the game has not been
  run on a Linux desktop, on GPU hardware or on a Steam Deck. Feature by feature in
  [docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen.
- Linux writes no minidump; its crash reports are text only.
- The Windows executables are not code-signed.

## Building it yourself

Players do not need this: download the release instead. The released program already holds the recompiled 1.2 code,
so playing any edition needs no 1.2 executable. The build needs your own copy of Interplay's 1.2 executable:
`SK.EXE` of GOG.com English (its `CD\DATA\SK.EXE` is the same file), or `PATCH\SK_V12.EXE` (kept by the localized GOG
releases, and inside `SK_P12.ZIP`). The
recompiled C is generated from it on your machine, written to `src/recomp/gen/` and never committed. The executables of
the retail CD and of the localized releases are recognised but cannot be used for this.

Windows, with MSYS2 CLANG64 and Python 3.13:

```powershell
pacman -S --needed mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake `
  mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3
py -3 -m pip install -r tools\requirements.txt
.\tools\build.ps1                          # finds SK.EXE, generates the C when needed, builds, stages build\stage
.\tools\build.ps1 -Configuration Release   # build\cmake\clang64-release
.\tools\test.ps1                           # the importer focus and the quick shared checks
.\tools\test.ps1 -Full                     # every self-contained group in parallel lanes, then the Linux groups in WSL when available
.\tools\test.ps1 -FullSequential           # the same groups one at a time, to diagnose a failure
.\tools\package-release.ps1                # dist\: the Windows ZIP, then the AppImage in WSL
```

`-GamePath` (or `STONEKEEP_GAME`) points at an installation. Linux uses `bash tools/build.sh` and `bash tools/test.sh`
(`--full`, `--full-sequential`) on Ubuntu 20.04 ([docs/LINUX.md](docs/LINUX.md)). The tests need no game file: [docs/TESTING.md](docs/TESTING.md) lists
the commands (`-Full`, `--full`, focus areas) and the optional validation with real editions. The known executable is identified by SHA-256; an unknown one is
refused instead of being lifted on assumptions. The lift and the analysis tools are described in
[docs/reverse-engineering.md](docs/reverse-engineering.md) and [docs/bringup.md](docs/bringup.md).

## Repository layout

| Path | Purpose |
| --- | --- |
| `src/core/` | identity, import, settings, paths, saves, logging, crash report |
| `src/common/` | display arithmetic, monitors and graphics cards |
| `src/runtime/` | native host: dos32, presenter, enhanced renderer, overlay, controller, sound |
| `src/launcher/` | SDL3 + Dear ImGui + TRG launcher, Save Editor, Bug Report and updater |
| `src/recomp/gen/` | generated C (ignored by Git) |
| `third_party/` | pinned pcrecomp, TRG launcher and Dear ImGui |
| `tools/` | lift driver, build, test and packaging scripts |
| `tests/` | headless tests |

## Sponsoring

Stonekeep PC is maintained and developed in my free time. If you enjoy the project or find it useful, consider supporting its continued development.

<p align="center">
<a href="https://github.com/sponsors/saulob" target="_blank"><img src="https://img.shields.io/badge/GitHub%20Sponsors-Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white" alt="GitHub Sponsors"></a>
</p>

## Credits

- *Stonekeep* by Interplay Productions (1995). This is an unofficial fan project, not affiliated with or endorsed by
  Interplay, and it contains no game files.
- Built on [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp): the LE front end, the x86-32 lifter and the
  `dos32` runtime.
- [TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, the
  GeneralUser GS SoundFont by S. Christian Collins, AMD FidelityFX CAS, nanosvg and the other components listed in
  [THIRD-PARTY-NOTICES.txt](packaging/licenses/THIRD-PARTY-NOTICES.txt); their licences are in the `licenses` folder
  of the Windows ZIP and inside the AppImage.
- The Universal Game Editor by Jack Hartman, its Stonekeep module (created by David Melanson, preserved by Diego
  Kartones) and the Save Editors tool, which inspired the Save Editor.

## AI disclosure

AI tools were used to assist with code analysis, development, debugging and documentation. Changes were directed, tested and reviewed by the maintainer.

## License

The project's own code is under the MIT License ([LICENSE](LICENSE), [NOTICE](NOTICE)). Third-party components keep
their own licences ([THIRD-PARTY-NOTICES.txt](packaging/licenses/THIRD-PARTY-NOTICES.txt)).

Stonekeep is a trademark of its respective owner. This project is not affiliated with, endorsed by or sponsored by
Interplay Entertainment or any rights holder. It does not include and does not distribute the original game's data
files, music, voices or movies: you need your own legally obtained copy, which the launcher imports. The program
contains code translated from the original executable, that executable's code and initial data image, and the game's
own text and fonts for the four text languages; they remain the property of their owner.
