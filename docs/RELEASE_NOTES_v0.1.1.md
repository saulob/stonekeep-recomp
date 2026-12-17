# Stonekeep Recompiled v0.1.1

The second release of **Stonekeep Recompiled**, Interplay's 1995 dungeon crawler running natively on modern PCs, for
Windows x64 and, experimentally, for Linux x86_64 and Steam Deck. It adds high-resolution game menus, dialogue subtitles
and save previews, and a rewritten mouse pointer. It is an unofficial fan project, not affiliated with or endorsed by
Interplay or any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never
changes the original.

## What's new

- **HD game menus**: the start menu, the in-game menu, Options, Save, Load and the confirmation dialogs
  drawn at your window's resolution
- **HD save previews**: full-resolution thumbnails in Save and Load, with names and thumbnails that scroll
  together
- **HD dialogue subtitles**: the game's dialogue lettering redrawn at your window's resolution
- **Mouse pointer** that stays on the game's cursor, with fixes for the edges, other windows, touch and Wayland
- **Waypoints & Objective Tracking** is the name of what earlier documentation called the Campaign GPS
- A Windows build without compiler warnings, and a shared Ubuntu 20.04 build environment for the Linux AppImage

Everything else is as in v0.1.0: the same six editions, the same four text languages, the same save format, and the same
minimum glibc (2.31) on Linux.

## HD game menus

With the **Enhanced** renderer, the game's menus are drawn on your graphics card instead of enlarging the original
320 x 200 artwork: the lettering, the double gold borders, the arrows, the option values and a smaller gold mouse pointer
all follow the window's resolution. This covers the start menu, the in-game menu, Options, New Game, Quit, Save, Load, the
Game Saved message, in English, Português (Brasil), Français and Deutsch.

- Switch between **Original** and **Enhanced** at any time in **F10 > Graphics > Renderer**, even while a menu is open.
  Original keeps the game's own lettering
- The game keeps its own click areas, menu logic and save format. A screen the new menus do not recognize keeps the game's
  artwork

## HD save previews

- Saving stores a full-resolution picture of the dungeon, at your render resolution, in an extra file next to your
  saves. Enhanced shows it in Save and Load; Original still shows the game's own thumbnail, but also stores the picture,
  so you can switch renderers later
- Slot names are drawn in the same lettering, including while you type them and behind the Game Saved message
- Names and thumbnails scroll together, including when an empty slot comes into view
- Older slots keep their original thumbnails until they are saved again. A preview that is missing, damaged or no longer
  matches its save is ignored, and loading a game never needs it
- The game's save files are not changed. Details: [storage-and-diagnostics.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/docs/storage-and-diagnostics.md#enhanced-save-previews)

## HD dialogue subtitles

With Enhanced, the dialogue text is drawn as vector letters at the window's resolution. The game still decides the speaker
color, the shaded background, the line breaks and the timing. Letters the new lettering does not cover, and any line
it cannot match to the picture, keep the game's own artwork. This is separate from the movie
subtitles.

## Mouse pointer

- The system pointer follows the game's cursor: coming into the picture, or back from the controller, a menu or another
  window, it continues from where the cursor is, and it leaves the window at the cursor's edge
- Mouse Sensitivity, the controller's cursor and the game's own cursor moves keep the system pointer in step
- Touch and pen input place the cursor where you point
- On a native Wayland session the pointer is captured while over the picture and released when the cursor is pushed past
  an edge

## Build and packaging

- The Windows Release build compiles with no compiler warnings
- The Linux AppImage is built on Ubuntu 20.04, whose glibc 2.31 remains the minimum, in a shared build environment with
  cached pinned downloads. The pinned AppImage runtime, appimagetool and SoundFont checks are unchanged
- Anyone building from source must regenerate the recompiled code once (`-ForceLift`, `--force-lift`): the HD menus and
  subtitles hook four more places in the game's code
- Project metadata for [recomp.fyi](https://recomp.fyi) was added

## Updating

The launcher of v0.1.0 offers this release under **UPDATE NOW**. The package must match the release's size and SHA-256,
a failed installation is rolled back, and your game, saves, settings and logs are not touched. The update of a v0.1.0
installation is covered by headless tests with synthetic packages; the first update of a real installation has not yet
been tried.

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.1-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.1-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and verify each file against its `.sha256`.

- **Windows**: unpack the ZIP to a folder you can write to, run `stonekeep.exe`, import your game on the Play page and
  press **Play**. The program is not code-signed: if SmartScreen warns, choose **More info**, then **Run anyway**.
- **Linux**: `chmod +x` the AppImage and run it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that).
- **Steam Deck**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam Game to My
  Library**. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/docs/LINUX.md).

The editions, text languages, cheats, controller support and launcher are described in the
[v0.1.0 release notes](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/RELEASE_NOTES_v0.1.0.md) and the
[README](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/README.md).

## Known limitations

- The original FM (OPL3) music is not implemented; music is the game's own songs through FluidSynth
- The game has not been played through from start to finish on this port; inventory and much of the interface still need
  testing, and objective tracking has known gaps
- Editions that import correctly have not all been played; a game imported from the CD alone and the Russian edition
  have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been
  tested in the running game
- Installer, ZIP and disc image import was tried by hand on Windows only; Linux is covered by headless tests
- **Linux and Steam Deck are experimental**: the game has not been run on a Linux desktop or a Steam Deck, which includes
  the HD menus, subtitles and previews and the pointer capture on Wayland. Feature by feature:
  [LINUX_PARITY.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/docs/LINUX_PARITY.md)
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump
- The Windows executables are not code-signed

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.1-windows-x64.zip` | `829b2ca421e4fc6f21d82bada83d60b97e69105ddb734d70a4605cfcad2837ca` |
| `Stonekeep-Recompiled-v0.1.1-x86_64.AppImage` | `1a091919dd6c24db329cd5d82fc42b59fea195514563dbe03aa8fc2bb9062c7d` |

## VirusTotal

These are the two downloadable packages of v0.1.1. Each link opens the VirusTotal report for that file's exact SHA-256. Both packages passed the VirusTotal analysis.

VirusTotal is an additional verification signal and not an absolute guarantee of safety.

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.1-windows-x64.zip` | `829b2ca421e4fc6f21d82bada83d60b97e69105ddb734d70a4605cfcad2837ca` | [VirusTotal](https://www.virustotal.com/gui/file/829b2ca421e4fc6f21d82bada83d60b97e69105ddb734d70a4605cfcad2837ca?nocache=1) |
| `Stonekeep-Recompiled-v0.1.1-x86_64.AppImage` | `1a091919dd6c24db329cd5d82fc42b59fea195514563dbe03aa8fc2bb9062c7d` | [VirusTotal](https://www.virustotal.com/gui/file/1a091919dd6c24db329cd5d82fc42b59fea195514563dbe03aa8fc2bb9062c7d?nocache=1) |

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth and the
GeneralUser GS SoundFont; the full list is in the
[README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/README.md#credits). To support the project:
[GitHub Sponsors](https://github.com/sponsors/saulob).

The releases contain no game data files, music, voices or movies. The programs do contain code translated from the
original executable, its code and initial data image, and the game's text and fonts; that material remains the property
of its owner, and the project does not claim any authorization from the rights holders to redistribute it.
