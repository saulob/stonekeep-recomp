# Stonekeep Recompiled v0.1.3

The fourth release of **Stonekeep Recompiled**, Interplay's 1995 dungeon crawler running natively on modern PCs, for Windows x64 and, experimentally, for Linux x86_64 and Steam Deck. It fixes a problem that could stop the game from **saving**, adds import support for the **French CD-ROM** and improves the **French** text. It is an unofficial fan project, not affiliated with or endorsed by Interplay or any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never changes the original.

**If you use v0.1.2, please update**: it could load a game but fail to save it.

## Highlights

- **Fixed an issue preventing players from saving their game**
- **Improved save compatibility and protection against failed writes**
- **Fixed case-sensitive save file handling on Linux**
- **Added support for importing the original French CD-ROM** (see the note under **French**)
- **Improved French localization**, including accented characters and subtitles
- **Fixed closing the Modern Inventory incorrectly opening the journal**
- **Improved Windows and Linux compatibility**

## Saves

- **Saving fixed** ([#4](https://github.com/saulob/stonekeep-recomp/issues/4)): in v0.1.2, saving could fail with "Unable to save game.". A save refused this way left its slot as it was
- **Saves from earlier versions** load and can be saved over in the same slot. Nothing has to be converted or moved
- **Protection against failed writes**: a slot is replaced only when every file of the save was written. If a save fails, the earlier save stays in the slot, and the log now says which file operation failed
- **Linux and Steam Deck**: save files are now found whether their names are in upper or lower case, for example in saves copied from a DOS installation. Before, part of the progress in such a save could be lost

## French

- **French CD-ROM** ([#6](https://github.com/saulob/stonekeep-recomp/issues/6)): you can now import the game from the CD alone, using its drive, a copy of its files, or an ISO or BIN/CUE image
- **Please note**: support was built and tested with the files of the GOG.com French release, not with an original disc. Full compatibility with the original French CD-ROM is not confirmed, and the game has not been played from one
- **French text**: missing or wrong accented letters, including the **ï** in subtitles, and wrongly displayed numbers and names are fixed. Truncated fighting skill names are complete, and the states *Ivre* and *Inconscient* are no longer swapped
- The text fixes also apply when you choose **Français** for another edition. No game file is changed, and French copies you already imported do not need to be imported again

## Inventory

- Closing the **Modern Inventory** with **Esc** or the controller's **B** button now returns you to the game instead of possibly opening the journal

## Supported game editions

- GOG.com English v1.2
- Retail CD-ROM English v1.05
- GOG.com French v1.05
- French CD-ROM v1.05 (see the note above)
- GOG.com German v1.1
- GOG.com Brazilian Portuguese v1.05
- Russian v1.05, an unofficial third-party compilation that is not an Interplay release

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.3-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and check each file against its SHA-256 below.

- **Windows**: unpack the ZIP to a folder you can write to (not `Program Files`), run `stonekeep.exe`, import your game on the **Play** page and press **Play**. The program is not code-signed: if SmartScreen warns, choose **More info**, then **Run anyway**
- **Linux**: make the AppImage executable (`chmod +x`), run it and import your game on the **Play** page. Without FUSE it extracts itself and runs (`APPIMAGE_EXTRACT_AND_RUN=1` forces that)
- **Steam Deck**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam Game to My Library**. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/docs/LINUX.md)

More in the [README](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/README.md).

## Updating

The launcher of an earlier version offers this release under **UPDATE NOW**. A failed installation is rolled back, and your game, saves, settings and logs are not touched. Saves and settings from v0.1.0, v0.1.1 and v0.1.2 are used as they are.

### Moving saves and settings by hand

The in-place update needs none of this. If you set up this release in another folder, close the program and copy the whole `user` folder, which holds your saves, settings and backups, to the new location. If a `user` folder is already there, back it up first. Then import your game again on the **Play** page.

| Setup | Where the `user` folder is |
| --- | --- |
| Windows | beside `stonekeep.exe` |
| Linux and Steam Deck | beside the AppImage |
| Linux, AppImage in a read-only folder | `$XDG_DATA_HOME/stonekeep-recompiled/user`, usually `~/.local/share/stonekeep-recompiled/user` |
| `STONEKEEP_PORTABLE_DIR` set | `user` inside that folder |
| `STONEKEEP_USER_DIR` set | that folder itself |

With either variable still set, the new copy uses the same data and there is nothing to copy.

## Known limitations

- **Linux and Steam Deck are experimental**: the game has not yet been run on a Linux desktop or on Steam Deck hardware. A crash reported on a Linux system after the game had already closed is not explained yet
- The game has not been played through from start to finish on this port. Much of the interface still needs testing, and objective tracking has known gaps
- Editions that import correctly have not all been played. A game imported from a CD alone and the Russian edition have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been tested in the running game
- The Original FM music has not yet been compared with a real Sound Blaster
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.3-windows-x64.zip` | `bd59d870d6a094c8a0287da9cc636831831f85787b133e1d6e5235fcbeeb7317` |
| `Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` | `e2e014d6753a44aeda93538571b9c81f888c738579d4eb2a4f86d3650586f574` |

## VirusTotal

Each link opens the VirusTotal report for that file's exact SHA-256.

| File | Result | Report |
| --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.3-windows-x64.zip` | 0/68 detections | [VirusTotal](https://www.virustotal.com/gui/file/bd59d870d6a094c8a0287da9cc636831831f85787b133e1d6e5235fcbeeb7317) |
| `Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` | 0/65 detections | [VirusTotal](https://www.virustotal.com/gui/file/e2e014d6753a44aeda93538571b9c81f888c738579d4eb2a4f86d3650586f574) |

VirusTotal is an additional verification signal and not an absolute guarantee of safety.

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the [TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, Nuked-OPL3, the HMI SOS tables of libADLMIDI and the GeneralUser GS SoundFont; the full list is in the [README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/README.md#credits). Thanks to the players whose bug reports and logs made these fixes possible. To support the project: [GitHub Sponsors](https://github.com/sponsors/saulob).

The packages do not include the original game's data files, music, instrument banks, voice recordings or movies.

The programs do contain material from the original game: code translated from its executable, that executable's code and initial data image, its text in the four text languages (including dialogue, menus, books, messages and movie subtitles, some of them transcribed from the movies' audio), font glyphs and small pieces of interface pictures that contain words. This material remains the property of its owners and is not covered by the project's MIT License. The project does not claim any authorization from the rights holders to redistribute it.
