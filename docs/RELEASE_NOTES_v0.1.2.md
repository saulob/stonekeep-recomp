# Stonekeep Recompiled v0.1.2

A release of **Stonekeep Recompiled**, Interplay's 1995 dungeon crawler running natively on modern PCs, for Windows x64
and, experimentally, for Linux x86_64 and Steam Deck. It adds the **Original FM (OPL3)** music. It is an unofficial fan
project, not affiliated with or endorsed by Interplay or any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never
changes the original.

## What's new

- **Original FM (OPL3)**: the game's music synthesized as on a Sound Blaster, from the instrument banks of your own copy.
  On by default; the launcher's Gameplay page and **F10 > Gameplay** switch it at any time, even during a song
- **German text**: menus, books, scrolls and character pages of the German release are readable again, with no setting and
  no new import
- **Creatures in the Enhanced renderer** look where they walk: ants, Shargas and the others no longer seem to move
  backwards when they turn to one side

- **Unknown editions can be diagnosed**: when the launcher cannot import a selection, it records, without running
  anything, each executable and key file with its size and SHA-256, and the **Bug Report** page can send that (after you
  read the preview) so the edition can be added, as asked in
  [#6](https://github.com/saulob/stonekeep-recomp/issues/6) for the 1995 French retail CD. Nothing is sent automatically
- **The journal** (Tab) opens every time on Linux and Steam Deck. After the first time it was a black screen with no way
  out, as in the bug reports SK-22U4S5, SK-3AHW7H and SK-JHNBLF. It also no longer has the minimap, compass or waypoint drawn
  over it

- **Settings and saves**: the settings file is written whole or not at all and is never replaced by defaults when it
  cannot be read; the launcher keeps the changes you made when it closes; the log records where everything is kept and every
  write that failed, even with Detailed logging off, and the Bug Report offers the session in which you played. Reported as
  SK-RYHYQ5, whose log held only the launcher, so its cause is not established

Otherwise it is as v0.1.1: the same six editions, the same four text languages, the same save format, and the same
minimum glibc (2.31) on Linux.

## Original FM (OPL3)

- **On**: the songs are played on an emulated OPL3 chip ([Nuked-OPL3](https://github.com/nukeykt/Nuked-OPL3)) by a
  reproduction of Stonekeep's own HMI FM driver, with the game's MELODIC.BNK and DRUM.BNK read from your installation.
  Only the parts the game writes for FM cards are played, as on DOS. The banks are not shipped or changed
- **Off**: FluidSynth with the GeneralUser GS SoundFont, exactly as in v0.1.1
- Settings from earlier versions have no value for it, so they start with it on; a saved choice is kept
- If the banks are missing or damaged, the music plays through FluidSynth and the log says why
- Switching keeps the song where it is. The notes sounding at that moment are released, and the next ones play in the
  new voice. The music volume, fades, pause and resume apply to both
- Voices, sound effects and movies are unchanged
- The FM voice follows the original driver, including its stereo panning, which is reversed compared with General MIDI

The log records the selected and effective music, the emulator, the banks and the sample rate.

## German text

The German release's fonts and book text rely on a conversion that its own 1.1 program made while reading them. The 1.2
program this port runs has no such step, so y and z were swapped ("yu", "nutye", "Beyahlung"), umlauts and ß disappeared
("f r"), and the menu button "Zurück" became "Zur" with a stray "n" beside "Optionen".
([#1](https://github.com/saulob/stonekeep-recomp/issues/1), thanks to Moonslade for the character table.)

- The text and the two fonts are corrected in memory when the game starts, with the German edition or with **Deutsch**
  chosen for another one. Copies imported by earlier versions need no new import; game files, saves and the original stay
  as they are, and the other languages do not change
- "Zurück" is also correct in the HD menus
- Mistakes of the release itself are repaired with its own words: "exyellent", the incomplete agility words of Karzak and
  Dombur, the missing last word of the fighting skill, and one scroll that stopped in the middle of a sentence
- If PATCH already holds a BOOKINT.ENC, MENUFONT.MMP or BOOKFONT.MMP of yours, it is used as it is

## Creatures walking backwards

Most creatures have pictures for one side only, and the game mirrors them for the other. The Enhanced renderer missed
the mark the game sets for creatures, so half of their sideways steps showed the wrong side.
([#5](https://github.com/saulob/stonekeep-recomp/issues/5), thanks to Moonslade.)

- The fault was in this port, in every edition and on both platforms. The original game and the Original renderer do
  not have it
- Creatures that back away on purpose still do. Their behavior, speed, animations and attacks do not change
- There is no setting, and saves and game files are not touched

## Unknown editions

A CD image, folder, ZIP or installer whose `SK.EXE` is not one of the catalogued releases is still refused, but the
launcher now says why and writes a technical description into the session's log: the sources, every executable and the
files that tell editions apart with their size and full SHA-256, what is missing or different, and the closest known
editions, with what was read from the files told apart from what is only inferred. It works without an installed game,
from a physical CD, a folder, an ISO, a BIN/CUE, a ZIP or a GOG.com installer, and uses only the readers the importer
already has: nothing is executed or extracted by hand. A CD executable inside a disc image that earlier versions
reported as "no executable" is now reported as unrecognised, with its hash.

To send it, open **Bug Report** (the Play page offers **Report this edition**): the session's log is selected and marked
**Unknown edition diagnostics**, the preview shows exactly what goes out (hashes and sizes are kept, folders, names and
addresses are removed) and the report is sent only when you press **Send report**. The report describes the refused
edition, not the one installed, if any. No edition is accepted because of its language or size, and the 1995 French
retail CD is still not supported: it needs a copy to be diagnosed first. `stonekeep_validate --discover <file or
folder> --diagnose` prints the same description from a terminal.

## The journal

On Linux and Steam Deck, Tab (or the keys 1 to 6) opened the journal once per new game; after that the screen went black and
the game stopped answering, with only the minimap still drawn.

- The journal keeps its notes in a file of the save, and looks at that file's last page each time it opens. The port's DOS
  file service went past the end of the file instead of back from it on 64-bit Linux, the game read nothing, and asked
  "Cannot read from file. Retry? (Y/N)" in a text mode the port does not show. Windows was not affected
- Nothing was written in the wrong place: saves and notes made with earlier versions open as they are
- While the journal is open the port shows the game's own picture with no HUD, no item outlines and the controller's left
  stick as a cursor, and the Enhanced renderer composes again as soon as the dungeon is back
- The log records when the journal opens, shows its picture and closes. When the game asks or reports something with a message
  of its own, the text is in the log and in the window title

The reports were reproduced with the original program's code in an emulator, where the fix was also checked. It has not yet
been confirmed on a Linux desktop or a Steam Deck.

## Updating

The launcher of an earlier version offers this release under **UPDATE NOW**. The package must match the release's size
and SHA-256, a failed installation is rolled back, and your game, saves, settings and logs are not touched.

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.2-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.2-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and verify each file against its `.sha256`. Installation is as in
the [v0.1.1 release notes](https://github.com/saulob/stonekeep-recomp/blob/v0.1.1/docs/RELEASE_NOTES_v0.1.1.md#downloads-and-installation)
and the [README](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/README.md).

## Known limitations

- The Original FM music is an emulation of the chip and of the driver's arithmetic; it has not yet been compared by ear
  or by recording with a real Sound Blaster
- The game has not been played through from start to finish on this port; inventory and much of the interface still need
  testing, and objective tracking has known gaps
- Editions that import correctly have not all been played; a game imported from the CD alone and the Russian edition
  have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been
  tested in the running game
- **Linux and Steam Deck are experimental**: the game has not been run on a Linux desktop or a Steam Deck, which includes
  the Original FM music. Feature by feature:
  [LINUX_PARITY.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/docs/LINUX_PARITY.md)
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump
- The Windows executables are not code-signed

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.2-windows-x64.zip` | *published with the release* |
| `Stonekeep-Recompiled-v0.1.2-x86_64.AppImage` | *published with the release* |

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, Nuked-OPL3,
the HMI SOS tables of libADLMIDI and the GeneralUser GS SoundFont; the full list is in the
[README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/README.md#credits). To support the project:
[GitHub Sponsors](https://github.com/sponsors/saulob).

The releases contain no game data files, music, instrument banks, voices or movies. The programs do contain code
translated from the original executable, its code and initial data image, and the game's text and fonts; that material
remains the property of its owner, and the project does not claim any authorization from the rights holders to
redistribute it.
