# Stonekeep Recompiled v0.1.0

The first release of **Stonekeep Recompiled**: Interplay's 1995 dungeon crawler running natively on modern PCs. The
game's DOS/4GW machine code is translated to C ahead of time and compiled into a native program, for Windows x64 and,
experimentally, for Linux x86_64 and Steam Deck. It is an unofficial fan project, not affiliated with or endorsed by
Interplay or any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never
changes the original.

## Highlights

- **Native static recompilation**: no DOSBox, no CPU emulation while you play, no Wine or Proton on Linux
- **Enhanced renderer**: the dungeon redrawn on your graphics card from the game's own sprites, up to the 4:3 picture of
  a 4K screen
- **Waypoints & Objective Tracking**, developed for this port: 40 campaign objectives, dynamic objective markers,
  compass, distances and route guidance
- **Minimap** with **Reveal Full Map**
- **Controller support** with rebindable buttons
- **Modern display options**, cleaner movies with subtitles, and SDL3 and FluidSynth audio
- **Cheats** including No Clip and a Damage Multiplier up to 100x, all off by default
- **Save Editor** with a backup before every change
- **Text in English, Português (Brasil), Français or Deutsch**, with your edition's voices
- **Six editions**, imported directly from a folder, ISO, BIN/CUE, ZIP or GOG.com installer
- **TRG launcher** with automatic updates and Bug Report

## Native static recompilation

Stonekeep's own game logic runs as native code, with a native runtime in place of DOS. Direct3D 11 (Windows) or Vulkan
(Linux) draws the picture, SDL3 plays the sound, and your copy of the game supplies its data, voices, music and movies.

## Enhanced graphics and display

- **Enhanced renderer** (optional, off by default): sprites composed on the GPU with the game's shading tables and
  palette, at a render resolution from 640 x 480 to 2880 x 2160. The original look is kept, and the original renderer is
  always available as an option and as a fallback
- Windowed or Borderless Fullscreen, monitor and graphics card selection, VSync
- Letterbox or Stretch, Integer scaling, Nearest Neighbor, Bilinear and Sharp filters, Vivid color
- Frame counter

## Video and audio

- **Video enhancements**: softened compression blocks, smoothed dithering and better scaling of the original movies
- **Movie subtitles** in four languages
- Sound mixed through **SDL3** with a peak limiter, spoken lines played as continuous tracks
- The game's music played by **FluidSynth** with the bundled GeneralUser GS SoundFont

## Waypoints, Objective Tracking and Minimap

Developed specifically for this port, the system reads the game's real state, follows your progress through the campaign
and points to the next objective with objective markers, a compass, the distance in steps and the route on the minimap.
The **Map & Objectives** panel (F1) is available at any time, and the items you still need are pointed out, whether they
lie on the floor, sit in a container or are carried by a creature. It only guides: it gives no items and completes
nothing.

The **Minimap** shows the explored dungeon during play, turning with the party. **Reveal Full Map** shows the rest
without changing your save or your exploration progress.

## Controller support

XInput controllers on Windows and SDL3 gamepads on Linux and the Steam Deck: movement, cursor control, both mouse
buttons, the game's menu, Map & Objectives, and **View + Menu** for the settings menu. Buttons can be rebound, with
cursor speed, stick deadzone and trigger threshold. Keyboard and mouse keep working.

## Cheats and quality of life

| Cheat | What it does |
| --- | --- |
| Infinite Health | Hits do not lower the party's health |
| Unlock All Doors | Doors that only wait for a key open without it |
| Unarmed Damage | Empty-handed punches hurt armored creatures |
| Damage Multiplier | 1x, 2x, 4x, 6x, 10x or 100x damage to hostile creatures, bosses and story characters excepted |
| No Clip | Walk through walls, doors and solid obstacles; creatures and scripted barriers still act |

Also: the **F10** settings menu inside the game, **Skip Dialogue** (which also skips movies), **enemy health bars**,
hotkeys for the display options, and portable game, saves, settings and logs beside the program.

## Save Editor

Built into the launcher: attributes, skills, current and maximum HP and the floor. It also imports saves from an
original installation and converts the localized releases' 1.3 saves to the version the port loads. The whole slot is
backed up and checked before any change, and **Restore Backup** puts it back.

## Localization

Choose the game text and subtitles under **Gameplay > Language**: **Original** (your edition's own), English,
Português (Brasil), Français or Deutsch. Voices and movies stay with the edition you imported. The game text comes from
each language's own commercial release; the English and German movie subtitles are the project's transcriptions of those
releases' audio. The port's own launcher and menus are in Portuguese when the game text is, and in English otherwise.
The Russian edition has English text with Russian voices.

## Supported game editions

| Edition | Version | Text / voices |
| --- | --- | --- |
| GOG.com English | 1.2 | English / English |
| Retail CD-ROM English (1995) | 1.05 | English / English |
| GOG.com French | 1.05 | French / English |
| GOG.com German | 1.1 | German / German |
| GOG.com Brazilian Portuguese | 1.05 | Brazilian Portuguese / English |
| Russian v1.05, an unofficial third-party compilation | 1.05 | English / Russian |

All run on the same recompiled code, that of Interplay's 1.2 executable, with their own data. The 1.2 corrections the
retail CD lacks are applied during the import, so no patch download is needed. Details:
[supported-versions.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/supported-versions.md).

## Direct game import

On the **Play** page, **Import Game File or Folder...** takes an installed folder or a folder holding installations, an
ISO, a BIN/CUE pair, a ZIP archive or a supported GOG.com Inno Setup installer, including media nested inside another.
The edition is detected automatically, and a source with several editions lets you choose. Nothing is mounted,
extracted by hand or run. The new copy is built and checked before it replaces an older one, and reinstalling keeps your
saves and settings.

## TRG launcher

Game import and reinstallation, several editions side by side, Display, Graphics, Gameplay, Controls and Cheats pages,
the Save Editor, **Bug Report** with a preview and **My reports**, and **automatic updates**.

The launcher checks for a newer release when it opens and installs it only when you choose **UPDATE NOW**. The package
must match the release's size and SHA-256, a failed installation is rolled back, and your game, saves, settings and logs
are not touched. This is the first release, so the first real update will come with the next one.

## Windows, Linux and Steam Deck

| | Windows | Linux / Steam Deck |
| --- | --- | --- |
| Program | Native x64 | Native x86_64, one AppImage |
| Picture | Direct3D 11, WARP and GDI fallbacks | Vulkan, SDL renderer fallback |
| Controller | XInput | SDL3 gamepads |
| File and folder pickers | Windows dialogs | zenity/kdialog, or the launcher's own |
| Updates | `trg-updater.exe` | The AppImage replaces itself (needs `curl`) |
| Crash report | Text report and minidump | Text report only |
| State | Primary platform, in testing | **Experimental: not yet run on Linux hardware or a Steam Deck** |

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and verify each file against its `.sha256`.

- **Windows**: unpack the ZIP to a folder you can write to, run `stonekeep.exe`, import your game on the Play page and
  press **Play**. The program is not code-signed: if SmartScreen warns, choose **More info**, then **Run anyway**.
- **Linux**: `chmod +x` the AppImage and run it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that).
- **Steam Deck**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam Game to My
  Library**. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/LINUX.md).

## Known limitations

- The original FM (OPL3) music is not implemented; music is the game's own songs through FluidSynth
- The game has not been played through from start to finish on this port; inventory and much of the interface still need
  testing, and objective tracking has known gaps
- Editions that import correctly have not all been played; a game imported from the CD alone and the Russian edition
  have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been
  tested in the running game
- Installer, ZIP and disc image import was tried by hand on Windows only; Linux is covered by headless tests
- **Linux and Steam Deck are experimental**. Feature by feature:
  [LINUX_PARITY.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/LINUX_PARITY.md)
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump
- The Windows executables are not code-signed

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | `029948a5c01c6b80e7c8024e32824772da157188c22b7c59e84868a9bc4f2f4c` |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | `cb1fe72e379f241ac6d3c45ca8498ed5f540c281aea299e7bccf6705f2375421` |

## VirusTotal

These are the two downloadable packages of v0.1.0. Each link opens the VirusTotal report for that file's exact SHA-256.

VirusTotal is an additional verification signal and not an absolute guarantee of safety.

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | `029948a5c01c6b80e7c8024e32824772da157188c22b7c59e84868a9bc4f2f4c` | [VirusTotal](https://www.virustotal.com/gui/file/029948a5c01c6b80e7c8024e32824772da157188c22b7c59e84868a9bc4f2f4c?nocache=1) |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | `cb1fe72e379f241ac6d3c45ca8498ed5f540c281aea299e7bccf6705f2375421` | [VirusTotal](https://www.virustotal.com/gui/file/cb1fe72e379f241ac6d3c45ca8498ed5f540c281aea299e7bccf6705f2375421?nocache=1) |

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth and the
GeneralUser GS SoundFont; the full list is in the
[README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/README.md#credits). To support the project:
[GitHub Sponsors](https://github.com/sponsors/saulob).

The releases contain no game data files, music, voices or movies. The programs do contain code translated from the
original executable, its code and initial data image, and the game's text and fonts; that material remains the property
of its owner, and the project does not claim any authorization from the rights holders to redistribute it.
