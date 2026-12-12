<div align="center">

# Stonekeep - PC Port

### Native recompilation of the 1995 DOS game, with modern Windows support, experimental native Linux and Steam Deck support, an enhanced renderer, a campaign GPS, four text languages, cheats, a Save Editor and the TRG launcher

[![Latest release](https://img.shields.io/github/v/release/saulob/stonekeep-recomp?style=for-the-badge&label=release&color=b08a4a&labelColor=1b1714&include_prereleases&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/saulob/stonekeep-recomp/total?style=for-the-badge&color=b08a4a&labelColor=1b1714&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20experimental%20%7C%20Steam%20Deck%20experimental-5a7a46?style=for-the-badge&labelColor=1b1714)

<sub>The game's DOS/4GW machine code is translated to C once, ahead of time, and compiled into a native program. <b>It is not an emulator</b>: no DOSBox, no CPU emulation, and on Linux <b>no Wine and no Proton</b>. <b>No game files are included</b>: bring your own copy of Stonekeep.</sub>

</div>

<!-- Hero screenshot goes here: the dungeon with the Enhanced renderer, 16:9 window, 1920 pixels wide. -->

*Stonekeep* was released for DOS by Interplay in 1995. This project is a static recompilation of the game's 1.2
executable: the dungeon, the party, the combat, the magick, the movies and the voices run as native code on a modern
host, with a modern presenter, display modes, navigation aids, controller support and a launcher around it. It is the
first public release, version 0.1.0: the game is playable and still in testing, not a final remaster.

## Features

- **Native static recompilation**: the original executable is lifted to C and compiled for Windows x64 and Linux
  x86_64. No DOSBox, no CPU emulator, no Wine, no Proton
- **Modern picture**: Direct3D 11 on Windows, Vulkan through SDL3 on Linux, Windowed or Borderless Fullscreen,
  Letterbox or Stretch, Integer scaling, five filters and Vivid color
- **Enhanced renderer** (optional): the dungeon is composed on the GPU at up to the 4:3 picture of 4K from the
  game's own sprites
- **Movies** with softened codec blocks, smoothed dither and subtitles in four languages
- **Campaign GPS**: compass, minimap, waypoints and a Map & Objectives panel (F1) that point to the next action across
  the whole campaign, none of which existed in 1995
- **Four text languages**: English, Brazilian Portuguese, French and German, for the game text and the program, with
  any imported release
- **Cheats**: Infinite Health, Unlock All Doors, Unarmed Damage, Damage Multiplier and No Clip, all Off by default
- **Save Editor**: attributes, skills, HP and the floor, with a full backup of the slot before every change
- **Controllers**: XInput on Windows, every SDL3 gamepad on Linux and the Steam Deck, rebindable buttons
- **TRG launcher** that imports GOG and retail CD installations, keeps several editions side by side, holds every
  setting and sends privacy-filtered bug reports
- **Portable**: the game copy, saves, settings and logs stay beside the program
- **Automatic updates** from this repository's releases, on Windows and in the Linux AppImage: you choose when to
  install, the download is checked against its SHA-256 and your data is left alone
- **Experimental native Linux and Steam Deck** AppImage

## What you need

- **Windows 10 or 11 x64** with a Direct3D 11 graphics card (WARP or GDI are used without one), or **Linux x86_64**
  (experimental) with glibc 2.31 or newer (Ubuntu 20.04 and later, SteamOS 3) and a Vulkan driver, or a
  **Steam Deck** (experimental).
- Your own copy of **Stonekeep**, one of:

| Release | What the launcher needs |
| --- | --- |
| GOG.com English | the installed game folder |
| GOG.com French, German or Brazilian Portuguese | the installed game folder (they play the 1.2 executable from their `PATCH` folder, as their GOG menu's 1.2 option does) |
| Retail CD-ROM (1995, version 1.0) | its ISO or BIN/CUE image and Interplay's official patch `SK_P12.ZIP`, in the same folder tree |

Every supported release runs the same 1.2 executable (SHA-256 `5517ddeb...cdbdddd2`). The localized releases' own
older executables are recognised and refused with the reason.

## Installing

### Windows

1. Download `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` from the
   [latest release](https://github.com/saulob/stonekeep-recomp/releases/latest) and check it against its `.sha256`.
2. Unpack it to a folder you can write to (not `Program Files`).
3. Start `stonekeep.exe`. The launcher opens.
4. On the **Play** page, choose the folder of your Stonekeep installation, or a folder that holds it. Subfolders are
   searched up to five levels down; with several installations you choose which one to import.
5. When the Play page says the game is ready, press **Play**.

The import copies the game into `game\prepared\<edition>` beside the program. The original installation is never
modified, and importing another edition keeps the ones already imported.

The Windows executable is not code-signed, so SmartScreen may warn on the first start; choose **More info**, then
**Run anyway** if you downloaded it from this repository's releases.

### Linux and Steam Deck (experimental)

1. Download `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` and check it against its `.sha256`.
2. `chmod +x Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` (or Properties > Permissions) and start it.
3. Import your installation from the **Play** page, as on Windows.

Without FUSE the AppImage extracts itself to a temporary folder and runs from there (`APPIMAGE_EXTRACT_AND_RUN=1`
forces that). Nothing needs to be installed, and Proton is not needed.

**Steam Deck**: copy the AppImage to the Deck, add it with **Games > Add a Non-Steam Game to My Library** in Desktop
Mode, and start it from Gaming Mode. The launcher has its own folder browser there, usable with the controller, and
**View + Menu** opens the in-game settings menu. Steam Deck support is experimental: it has **not yet been run on
Steam Deck hardware**, and Valve has not rated it (it is not Deck Verified). Details in [docs/LINUX.md](docs/LINUX.md) and
[docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).

## Updates

The launcher asks GitHub for the newest release of this repository each time it opens; nothing else is sent, and nothing
is downloaded or installed until you ask. **About > Updates** shows the installed version, the result of the last check
and a **Check for updates** button.

When a newer version exists, a panel at the top of the launcher offers **Update now** and links the release notes. The
download shows its progress and can be cancelled. The package is accepted only when its size and SHA-256 match the
release, and **Restart to update** then installs it and opens the launcher again.

- **Windows**: a small helper, `trg-updater.exe`, waits for the program to close, replaces the release's own files and
  starts the new version. If a file cannot be replaced, the previous files are put back; an update cut off by a crash or
  a power failure is undone at the next start.
- **Linux and Steam Deck**: the AppImage file itself is replaced in one step and keeps its name, so shortcuts and Steam
  entries still work. If that fails, the previous AppImage stays.
- **Your data is never part of an update**: `game/`, `user/` (settings, saves, backups, cache, bug reports), `logs/`,
  `stonekeep.ini` and the original installation are not touched, and the game does not have to be imported again.
- **Permissions**: the program's folder (on Linux the AppImage and its folder) must be yours and writable. Updates never
  ask for administrator rights; if the folder is protected or shared, download the new version by hand. On Linux the
  download also needs `curl`.

The SHA-256 shows that a download arrived as it was published. It is not an independent signature: it comes from the same
GitHub release as the package.

## Graphics

- **Display**: Windowed (with a window size) or Borderless Fullscreen (**F11** or **Alt+Enter**), monitor and graphics
  card selection, VSync and a frame rate limit.
- **Presentation**: Letterbox keeps the 4:3 picture with bars, Stretch fills the window. **Integer scaling** keeps
  every original pixel the same size.
- **Filters** (**F12** cycles them): Nearest Neighbor, Bilinear, Catmull-Rom, Sharp and CRT. **Vivid color** (**F9**)
  adds saturation.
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
  and right mouse buttons, Menu is Esc (the game's menu). Space (skip speech and movies) and Enter (pause speech) can
  be bound to any button in the launcher's Controls page, with cursor speed, stick deadzone and trigger threshold. On
  Linux every gamepad SDL3 knows uses the same layout, by button position.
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
| Damage Multiplier | 1x, 2x, 4x, 6x, 10x or 100x the damage the party deals |
| No Clip | Drake and the party walk through walls, closed or locked doors and solid obstacles |

No Clip never leaves the party inside rock or outside the floor: a blocked step continues to the first walkable cell,
at most 8 cells deep. Creatures, projectiles and the scripts of pushed walls, warps and barriers still act as in the
game. Details in [docs/combat-and-cheats.md](docs/combat-and-cheats.md).

## Campaign Navigation

The compass, minimap, waypoints and the **Map & Objectives** panel (**F1**) were added by this port. They follow the
game's own state to show the next action: the sewer switches, Farli's door, the statue pedestal, Sardin's chisel,
flint and key halves, the daisy chain, Sweetie's clover, Yoth's Orb, the Ice Queen, Saffrini's pressure plate, the
palace switches, keys and portcullis, the mirror puzzle, the Shrink rune and the last tower's orbs and altars. Required
items are found on the floor, in containers and on the creatures that carry them.

The Gameplay page turns each part on or off: Enable Compass, Enable Minimap, Reveal Full Map, Enable Waypoints, Show
Waypoint Route, Show Objective Text and Show Enemy Health. The tested paths and the remaining gaps are in
[Campaign coverage](docs/reverse-engineering.md#campaign-coverage).

## Text languages

Gameplay > Language chooses the text of the game and the program, independently of the release that is played. The
voices, lip-sync and movies stay the release's own. Original, the default, shows the imported release's own text.

| Language | Game text | Program interface | Movie subtitles |
| --- | --- | --- | --- |
| English, Português (Brasil), Français, Deutsch | complete: dialogue, menus, items, spells, journal, books, fonts and word pictures | complete | all 12 movies |

Spanish, Italian and Russian are not available. Details in [docs/localization.md](docs/localization.md).

## Save Editor

The launcher's **Save Editor** page edits the saves the game wrote. Close the game first.

- **Attributes**: Strength, Agility and Health (1 to 10), current and maximum HP (1 to 999).
- **Skills**: Axe, Brawl, Dagger, Hammer, Magick, Missile, Polearm, Shield, Sword and Stealth (0 to 5).
- **Floor**: any of the 22 floors the campaign reaches. The party arrives at that floor's main entrance; a floor the
  slot already holds keeps its saved state. Skipping floors skips the story events in between, so keep the backup.
- **Backups**: before anything is written, the whole slot is copied to
  `user/backups/saves/<edition>/gameNN/<date-time>` and checked. Only the changed fields are written, through a
  temporary file that replaces the save in one step and is read back. **Restore Backup** puts a slot back exactly as a
  backup holds it. Backups are never deleted automatically.

Inventory, items, quests, map state and the exact position are not edited. Every edition has its own saves, never
mixed. The editor was inspired by the classic Universal Game Editor (UGE) by Jack Hartman with its Stonekeep module,
and by the Stonekeep Save Editor published by Save Editors; no code from them is included.

## Bug Reports

The launcher's **Bug Report** page sends one report with one game log. Describe the problem, choose the session's log
(a crashed session is selected first), open the preview to see exactly what goes out, and press **Send report**. You
get an `SK-XXXXXX` report ID, and **My reports** shows the status and any reply.

Nothing is sent before you press Send report. Addresses, user and computer names, private folders, e-mail addresses
and passwords are removed from the log. On Windows a crashed session also writes a minidump, offered as **Attach crash
report**; it can contain process memory and is not filtered, so untick it if you prefer. Linux writes a text crash
report only. Details in [docs/BUG_REPORTS.md](docs/BUG_REPORTS.md).

You can also open an [issue](https://github.com/saulob/stonekeep-recomp/issues) with the newest log from `logs`. For
Linux add your distribution, GPU and driver, and on a Steam Deck whether you used Desktop or Gaming Mode.

## Locations

Everything stays beside the program (on Linux beside the AppImage). Nothing is written to `%LOCALAPPDATA%` or to the
original installation.

| Folder | Contents |
| --- | --- |
| `game/prepared/<edition>` | the imported copy of the game |
| `user/stonekeep.ini` | the settings of the launcher, the game and the F10 menu |
| `user/saves/<edition>` | the save slots |
| `user/backups/saves` | the Save Editor's backups |
| `logs/` | `stonekeep_NNN.log`, `launcher_NNN.log`, crash reports and, on Windows, minidumps |

While an update is downloaded and installed, its files are kept in a `stonekeep-update-...` folder in the system's
temporary folder.

On Linux, when the AppImage's folder is read-only, they go to `$XDG_DATA_HOME/stonekeep-recompiled`
(`~/.local/share/stonekeep-recompiled`). `STONEKEEP_PORTABLE_DIR` chooses another folder on both systems. Details in
[docs/storage-and-diagnostics.md](docs/storage-and-diagnostics.md).

## Troubleshooting

- **The launcher refuses my installation**: it names the reason. The localized GOG releases need their `PATCH` folder,
  and the retail CD needs its ISO or BIN/CUE image and `SK_P12.ZIP` in the same folder tree.
- **The picture is black or the game says it uses WARP or GDI**: update the graphics driver, or choose another card in
  Graphics. The log in `logs` says which presenter started and why.
- **The AppImage does not start**: run it from a terminal. Without FUSE it extracts itself; `APPIMAGE_EXTRACT_AND_RUN=1`
  forces that. Check that a Vulkan driver is installed (`vulkaninfo`).
- **No folder dialog on Linux**: install `zenity` or `kdialog`, or set `STONEKEEP_FILE_CHOOSER=builtin` to use the
  launcher's own browser.
- **The update check fails**: check the connection and press **Retry**. On Linux install `curl`. `launcher_NNN.log`
  in `logs` holds the reason.
- **There is no Update now button**: the panel says why, for example a read-only or shared folder. Move the program to a
  folder of your own, or download the new version from the releases page.
- **The old version opens again after an update**: the update was rolled back. Close other programs using the folder
  and try again; on Windows the helper's log is `trg-updater.log` in `%TEMP%\stonekeep-update-...`.
- **The game crashed**: the launcher says so when it opens, and the Bug Report page selects that session's log and
  marks it **Crash detected**.

## Known Limitations

- The original FM (OPL3) music is not implemented; the music is the game's own HMP songs played by FluidSynth with the
  bundled GeneralUser GS SoundFont.
- Inventory and much of the interface have not been played through end to end, and the campaign GPS has known gaps
  ([Campaign coverage](docs/reverse-engineering.md#campaign-coverage)).
- The Save Editor does not edit inventory, quests or the exact position.
- Linux and the Steam Deck are **experimental**: the Linux build passes the same headless tests as Windows, but it has
  not been run on a desktop, on GPU hardware or on a Steam Deck. Feature by feature in
  [docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen.
- Linux writes no minidump; its crash reports are text only.
- The Windows executable is not code-signed.

## Security

The SHA-256 of every release file is published beside it (`.sha256`) and in the
[release notes](docs/RELEASE_NOTES_v0.1.0.md#checksums). VirusTotal results for v0.1.0 are **pending** and will be
linked there. A clean scan is an additional check, not a guarantee of safety: verify the SHA-256 before running a file,
and download only from this repository's Releases page.

## Building

The build needs your own `SK.EXE` (or `PATCH\SK_V12.EXE`): the recompiled C is generated from it on your machine, written
to `src/recomp/gen/` and never committed.

Windows, with MSYS2 CLANG64 and Python 3.13:

```powershell
pacman -S --needed mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake `
  mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3
py -3 -m pip install -r tools\requirements.txt
.\tools\build.ps1                          # finds SK.EXE, generates the C when needed, builds, stages build\stage
.\tools\build.ps1 -Configuration Release   # build\cmake\clang64-release
.\tools\test.ps1                           # every headless test
.\tools\package-release.ps1                # dist\: the Windows ZIP, then the AppImage in WSL
```

`-GamePath` (or `STONEKEEP_GAME`) points at an installation. Linux uses `bash tools/build.sh` and `bash tools/test.sh`
on Ubuntu 20.04 ([docs/LINUX.md](docs/LINUX.md)). The known executable is identified by SHA-256; an unknown one is
refused instead of being lifted on assumptions. The lift and the analysis tools are described in
[docs/reverse-engineering.md](docs/reverse-engineering.md) and [docs/bringup.md](docs/bringup.md).

```
src/core/        identity, import, settings, paths, saves, logging, crash report
src/common/      display arithmetic, monitors and graphics cards
src/runtime/     native host: dos32, presenter, enhanced renderer, overlay, controller, sound
src/launcher/    SDL3 + Dear ImGui + TRG launcher
src/recomp/gen/  generated C (ignored by Git)
third_party/     pinned pcrecomp, TRG launcher and Dear ImGui
tools/           lift driver, build, test and packaging scripts
tests/           headless tests
```

## Sponsoring

Stonekeep PC is maintained and developed in my free time. If you enjoy the project or find it useful, consider
supporting its continued development.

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

AI tools were used to assist with code analysis, development, debugging and documentation. Changes were directed,
tested and reviewed by the maintainer.

## License

The project's own code is under the MIT License ([LICENSE](LICENSE), [NOTICE](NOTICE)). Third-party components keep
their own licences ([THIRD-PARTY-NOTICES.txt](packaging/licenses/THIRD-PARTY-NOTICES.txt)).

## Legal Disclaimer

Stonekeep is a trademark of its respective owner. This project is not affiliated with, endorsed by or sponsored by
Interplay Entertainment or any rights holder. It does not include and does not distribute the original game's data
files, music, voices or movies: you need your own legally obtained copy, which the launcher imports. The program
contains code translated from the original executable and the game's own text and fonts for the four text languages;
they remain the property of their owner.
