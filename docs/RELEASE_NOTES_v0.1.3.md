# Stonekeep Recompiled v0.1.3

The fourth release of **Stonekeep Recompiled**, Interplay's 1995 dungeon crawler running natively on modern PCs, for
Windows x64 and, experimentally, for Linux x86_64 and Steam Deck. It fixes **saving**, which v0.1.2 refused, adds the
**French CD-ROM**, corrects the French text and fixes the closing of the **Modern Inventory**. It is an unofficial fan
project, not affiliated with or endorsed by Interplay or any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never
changes the original.

**If you use v0.1.2, please update**: it could load a game but not save it.

## Saves

- **Saving works again** ([#4](https://github.com/saulob/stonekeep-recomp/issues/4), bug reports SK-XWQ7R8 and
  SK-R9HXME): v0.1.2 refused every save with "Unable to save game." and a log line such as "slot 0 was not saved (8
  failed file operations)". The port counted the game's own check for a file that does not exist yet as a failed
  operation. Nothing is wrong with your files: the refused saves left each slot as it was
- **Saves of earlier versions** load and can be saved over in the same slot. Nothing has to be converted or moved
- **Linux and Steam Deck: save files in other letter case** are now found. A save copied from a DOS installation (upper
  case) or imported with the Save Editor (lower case) could be read only in part: a floor file under another case was
  silently taken from the original game, and the progress on that floor was lost on the next save. Files are now matched
  without regard to case, and no second copy of a file is made
- **A save that fails now says more** in the log: what the game reported and which file operation failed first

## French

- **French CD-ROM** ([#6](https://github.com/saulob/stonekeep-recomp/issues/6)): the CD alone can now be imported, from
  its drive, a copy of its files or an ISO or BIN/CUE image. It is recognised by the files that a player's original disc
  shares with the CD folder of the GOG.com French release, and uses the same folder and saves. No original disc was
  available to the project: not all of its files could be verified, and the game has not been played from one
- **French text**: accented letters that were missing or replaced by other characters, and numbers and names drawn with
  the wrong characters, are corrected in memory when the game starts, with the French release or with **Français** chosen
  for another one. The **ï** of the subtitles is drawn, the fighting skills that lost two words have them, and two states
  that stood in each other's place (Ivre, Inconscient) are swapped back. No game file is changed
- A French copy imported by an earlier version needs no new import

## Inventory

- **Closing the Modern Inventory** with **Esc** or the controller's **B** could open the journal. It now returns to the
  game

## Updating

The launcher of an earlier version offers this release under **UPDATE NOW**. The package must match the release's size
and SHA-256, a failed installation is rolled back, and your game, saves, settings and logs are not touched. Saves and
settings from v0.1.0, v0.1.1 and v0.1.2 are used as they are.

Everything else is as in v0.1.2: the same four text languages, the same save format, and the same minimum glibc (2.31)
on Linux.

## Supported Game Editions

GOG.com English v1.2, Retail CD-ROM English v1.05, GOG.com French v1.05, French CD-ROM v1.05, GOG.com German v1.1,
GOG.com Brazilian Portuguese v1.05, and Russian v1.05, an unofficial third-party compilation that is not an Interplay
release. All run the same recompiled 1.2 code over their own data, text and voices.

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.3-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and verify each file against its `.sha256`.

- **Windows**: unpack the ZIP to a folder you can write to (not `Program Files`), run `stonekeep.exe`, import your game on
  the Play page and press **Play**. The program is not code-signed: if SmartScreen warns, choose **More info**, then
  **Run anyway**
- **Linux**: `chmod +x` the AppImage and run it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that)
- **Steam Deck**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam Game to My
  Library**. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/docs/LINUX.md)

Settings and saves live beside the program you started: a new copy extracted to another folder starts without them. Copy
its `user` folder across, or use the in-place update. More in the
[README](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/README.md).

## Known limitations

- The French CD-ROM of 1995 is supported on the evidence above only (see **French**)
- The game has not been played through from start to finish on this port; much of the interface still needs testing,
  and objective tracking has known gaps
- Editions that import correctly have not all been played; a game imported from the CD alone and the Russian edition
  have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been
  tested in the running game
- **Linux and Steam Deck are experimental**: the game has not yet been run on a Linux desktop or on Steam Deck hardware.
  A crash reported on a Linux system after the game had already closed (SK-JHNBLF) is not explained yet
- The Original FM music has not yet been compared with a real Sound Blaster
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump
- The Windows executables are not code-signed

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.3-windows-x64.zip` | `41103cc6e548378ef2c3d06853c6f8669cd8c64df2f61ef9d0b1ff25516ca641` |
| `Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` | `8d45acfbc45c9fb82b4d13f02297ad3c66bb9aec9f009b7356887a4eb3c03788` |

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, Nuked-OPL3,
the HMI SOS tables of libADLMIDI and the GeneralUser GS SoundFont; the full list is in the
[README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.3/README.md#credits). Thanks to the players whose
bug reports and logs made these fixes possible. To support the project:
[GitHub Sponsors](https://github.com/sponsors/saulob).

The releases contain no game data files, music, instrument banks, voices or movies. The programs do contain code
translated from the original executable, its code and initial data image, and the game's text and fonts; that material
remains the property of its owner, and the project does not claim any authorization from the rights holders to
redistribute it.
