# Stonekeep Recompiled v0.1.2

The third release of **Stonekeep Recompiled**, Interplay's 1995 dungeon crawler running natively on modern PCs, for
Windows x64 and, experimentally, for Linux x86_64 and Steam Deck. It adds the **Original FM (OPL3)** music, a **Modern Inventory**,
**Item Highlight** and **Infinite Ally Health**, and fixes the German text, a crash while saving, the journal on Linux and
creatures that seemed to walk backwards. It is an unofficial fan project, not affiliated with or endorsed by Interplay or
any rights holder.

**The game is not included.** You need your own legally obtained copy of Stonekeep. The launcher imports it and never
changes the original.

## What's new

- **Original FM (OPL3) music**, on by default: the game's songs as a Sound Blaster played them
- **Modern Inventory**, on by default: the backpack as a grid of the items' own pictures, with categories, search,
  sorting, drag and drop and the party's equipment
- **Item Highlight**, off by default: a yellow outline around the items on the floor, their markers on the minimap and the
  name of the one under the cursor
- **Infinite Ally Health** cheat, off by default ([#2](https://github.com/saulob/stonekeep-recomp/issues/2))
- **Diagnostics of unknown editions**: when the launcher cannot import a copy, the **Bug Report** page can send a
  technical description of it, so that the edition can be studied
  ([#6](https://github.com/saulob/stonekeep-recomp/issues/6))
- **Fixes** for a crash while saving, the German text, the journal on Linux, creatures that seemed to walk backwards and
  settings and saves that could be lost

Everything else is as in v0.1.1: the same six editions, the same four text languages, the same save format, and the same
minimum glibc (2.31) on Linux.

## Gameplay and Quality of Life

- **Infinite Ally Health** ([#2](https://github.com/saulob/stonekeep-recomp/issues/2)): the companions in your party
  (Farli, Karzak and the others) do not lose health or die from damage, independently of **Infinite Health**, which
  protects Drake. Enemies and characters outside the party are not protected, and a companion who is already dead stays
  dead. Set it on the launcher's **Cheats** page or in **F10**
- **Item Highlight** (**Gameplay > Item Highlight**): a yellow line follows the visible shape of each item on the floor
  that the game drew in the current view, in both renderers. Whatever stands in front of an item cuts its outline, and
  items behind walls, picked up or out of sight have none. With the minimap on, the items the party has seen on the
  current floor are small yellow dots on it, gone as soon as they are taken. Holding **Alt** (chosen on the **Controls**
  page) or a controller button bound to **Highlight items (hold)** shows them while the option is off. It is display only:
  the game is not changed. Chests, levers and other wall objects are not outlined
- **Waypoints** on the first floor now lead around its ring the way the floor's blue light goes, instead of the other side
- **The HUD stays out of the way**: the compass, minimap, waypoints and item outlines are no longer drawn over the
  journal, and item outlines are not drawn over the inventory
- **Controllers**: PlayStation and other controllers known to SDL3 now work on Windows too, beside Xbox controllers. With
  an Xbox and another controller connected, the last one used plays
- **Settings and saves are safer** (see Bug Fixes)

## Modern Inventory

**Gameplay > Modern Inventory** (on by default) shows the backpack over the game's own inventory screen, opened with the
game's usual key or button. Every move is made by the original inventory, with its own rules, so nothing is duplicated
or lost, and the saves stay exactly as the game writes them.

- Categories (**All, Weapons, Armor, Consumables, Keys, Magic, Misc.**), search by name, and sorting by category, name or
  the game's own order. Sorting and filtering only change what the panel shows
- Each item's own picture, read from your copy of the game, with the stack's quantity, its name in the chosen language
  and what each character has equipped in the same kind of slot
- **Take**, **Put here**, **Put at the end**, **Drop**, and drag and drop with the mouse: dragging an item onto an
  equipment slot equips it there
- The party under the grid with each character's hands, head, neck, torso and legs. **Hold in hand**, **Wear** and **Use**
  are offered only where the game allows it (two-handed weapons, what each character can hold, ammunition into its own
  bag); an equipped item can be put back in the backpack or given to another character. Whatever the game refuses goes
  back where it was
- **Keyboard, mouse and controller**: the d-pad or left stick moves over the grid and the equipment slots, **A** opens
  the actions, **B** goes back or closes, **LB/RB** change the category and **Y** the order
- **Button prompts follow the device you last used**: the keyboard's keys, or the controller's own button names on Xbox,
  PlayStation and Steam Deck
- **C** (or the **Classic screen** button) switches to the original screen and back; the item on the cursor stays on it.
  Rings, scrolls and spells, and taking several items of a stack at once, are done there, as in the original game
- The start of a new campaign still opens the original inventory by itself to teach it. When that lesson is closed, the
  modern inventory is available, and **Modern Inventory enabled** shows once for a few seconds
- The game stays paused while the inventory is open, as it always did

## Graphics and Audio

- **Original FM (OPL3)** (**Gameplay > Original FM (OPL3)** in the launcher and in **F10**): the songs are played on an
  emulated OPL3 chip ([Nuked-OPL3](https://github.com/nukeykt/Nuked-OPL3)) by a reproduction of Stonekeep's own HMI FM
  driver, with the instrument banks MELODIC.BNK and DRUM.BNK read from your installation; the banks are not shipped.
  Turned off, the music is played by FluidSynth with the GeneralUser GS SoundFont, exactly as in v0.1.1
- Switching keeps the song where it is: the notes sounding at that moment are released and the next ones play in the new
  voice. Music volume, fades, pause and resume apply to both
- If the banks are missing or damaged, the music plays through FluidSynth and the log says why
- Settings from earlier versions start with Original FM on; a choice you save is kept. Voices, sound effects and movies
  are unchanged
- The FM voice follows the original driver, including its stereo panning, which is reversed compared with General MIDI

## Bug Fixes

- **Crash while saving** ([#4](https://github.com/saulob/stonekeep-recomp/issues/4)): pressing Enter and clicking in the
  same moment on the save screen could crash the game. That click is now ignored, as the game ignores it while hovering
- **Saves are written safely** ([#4](https://github.com/saulob/stonekeep-recomp/issues/4)): a save takes its slot only
  when every file of it was written. If it fails, for example because the disk is full or the folder cannot be written, the
  game shows its own "Unable to save game." and the slot keeps its earlier save. A save interrupted by a crash or a power
  cut is completed or undone the next time the program starts. The save format is unchanged
- **Mouse pointer over the black bars** ([#3](https://github.com/saulob/stonekeep-recomp/issues/3)): in a letterboxed
  window the system pointer no longer appears over the bars while the game has the focus; the cursor waits at the edge it
  left by, and a click there is ignored. The F10 menu and other windows still show the system pointer
- **Creatures walking backwards** in the Enhanced renderer ([#5](https://github.com/saulob/stonekeep-recomp/issues/5),
  thanks to Moonslade): most creatures have pictures for one side only and the game mirrors them for the other. The
  Enhanced renderer missed that mark, so ants, Shargas and others seemed to step backwards when they turned to one side.
  Creatures that back away on purpose still do, and the Original renderer was never affected
- **The journal on Linux and Steam Deck** (bug reports SK-22U4S5, SK-3AHW7H and SK-JHNBLF): after the first time, Tab or the
  keys 1 to 6 showed a black screen and the game stopped answering. The port's DOS file service went past the end of the
  journal's file instead of back from it on 64-bit Linux. Windows was not affected, nothing was written in the wrong place,
  and saves and notes made with earlier versions open as they are. The fix was checked with the original program's code
  in an emulator; it has not yet been confirmed on a Linux desktop or a Steam Deck
- **Settings and saves kept between sessions** (bug report SK-RYHYQ5):
  - the settings file is replaced whole or not at all, and a settings file that exists but cannot be read is left as it
    is instead of being overwritten with defaults
  - the launcher keeps the changes you made when you close it, as **Save** would
  - every setting or save that could not be written is reported, never shown as saved, and a player's file is never
    written into the game folder instead
  - the log records where the settings, saves and logs are kept and every write that failed, and keeps that session's
    log even with **Detailed logging** off; the **Bug Report** page offers that session and includes those lines

  The report's log held only the launcher, so the cause of SK-RYHYQ5 itself is not established; these changes close the
  ways settings and saves could be lost that were found while investigating it
- **Folders with accents, Cyrillic or Chinese characters on Windows**: the game now reads and writes its files, and the
  player's saves and settings, in a folder whose name has characters outside the system's ANSI code page. A path that is not
  valid text, or too long, fails with an error to the game instead of reaching another file
- **Messages of the game**: when the game reports or asks something with a message of its own, the text is now in the log
  and in the window title
- A CD executable inside a disc image that was reported as "no executable" is now reported as unrecognised, with its
  SHA-256

## Localization

- **German text** ([#1](https://github.com/saulob/stonekeep-recomp/issues/1), thanks to Moonslade for the character
  table): the menus, books, scrolls and character pages of the German release are readable again. Its text and fonts
  rely on a conversion that only its own 1.1 program made, so y and z were swapped ("yu", "Beyahlung"), umlauts and ß
  disappeared ("f r"), and "Zurück" became "Zur". The port now makes that conversion in memory when the game starts, with
  the German edition or with **Deutsch** chosen for another one, also in the HD menus. Copies imported by earlier versions
  need no new import, and no game file, save or original is changed. Mistakes of the release itself are repaired with its
  own words, such as "exyellent" and a scroll that stopped in the middle of a sentence. If PATCH already holds your own
  BOOKINT.ENC, MENUFONT.MMP or BOOKFONT.MMP, it is used as it is
- The launcher and the F10 menu have the new options in English and Português (Brasil)

## Windows, Linux and Steam Deck

Every feature of this release is in both the Windows ZIP and the Linux AppImage, with the same headless tests on both
systems. **Linux and Steam Deck remain experimental**: the game has not yet been run on a Linux desktop or on
Steam Deck hardware, which includes the Original FM music, the Modern Inventory and Item Highlight. Feature by feature:
[LINUX_PARITY.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/docs/LINUX_PARITY.md). The minimum glibc on
Linux is still 2.31.

The AppImage's desktop entry and AppStream metadata now use the reverse-DNS ID
`io.github.saulob.stonekeep_recompiled`, so that desktop software catalogs can identify it. The file name of the AppImage
follows the same pattern as before, and settings and saves stay where they were.

## Supported Game Editions

The same six editions as v0.1.1, all running the same recompiled 1.2 code over their own data, text and voices: GOG.com
English v1.2, Retail CD-ROM English v1.05, GOG.com French v1.05, GOG.com German v1.1, GOG.com Brazilian Portuguese v1.05,
and Russian v1.05, an unofficial third-party compilation that is not an Interplay release.

**An edition the launcher does not know** is still refused, but the launcher now says why and writes a technical
description into the session's log: each executable and the files that tell editions apart, with their size and SHA-256,
what is missing or different, and the closest known editions. It reads the files without running anything, works
without an installed game, and accepts a physical CD, a folder, an ISO, a BIN/CUE, a ZIP or a GOG.com installer. Open
**Bug Report** (the Play page offers **Report this edition**), read the preview, which shows exactly what goes out
(hashes and sizes are kept, folders, names and addresses are removed), and press **Send report**. Nothing is sent
automatically. This is how a missing edition can be studied
([#6](https://github.com/saulob/stonekeep-recomp/issues/6)); it does not add support for any new edition by itself, and
the 1995 French retail CD remains unsupported.

## Updating

The launcher of an earlier version offers this release under **UPDATE NOW**. The package must match the release's size
and SHA-256, a failed installation is rolled back, and your game, saves, settings and logs are not touched. Saves and
settings from v0.1.0 and v0.1.1 are used as they are.

## Downloads and installation

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.2-windows-x64.zip` | Windows 10/11, 64-bit |
| `Stonekeep-Recompiled-v0.1.2-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Download only from this repository's Releases page and verify each file against its `.sha256`.

- **Windows**: unpack the ZIP to a folder you can write to (not `Program Files`), run `stonekeep.exe`, import your game on
  the Play page and press **Play**. The program is not code-signed: if SmartScreen warns, choose **More info**, then
  **Run anyway**
- **Linux**: `chmod +x` the AppImage and run it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that)
- **Steam Deck**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam Game to My
  Library**. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/docs/LINUX.md)

Settings and saves live beside the program you started: a new copy extracted to another folder starts without them. Copy
its `user` folder across, or use the in-place update. More in the
[README](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/README.md).

## Known limitations

- The Original FM music is an emulation of the chip and of the driver's arithmetic; it has not yet been compared by ear
  or by recording with a real Sound Blaster
- The game has not been played through from start to finish on this port; much of the interface still needs testing,
  and objective tracking has known gaps
- Editions that import correctly have not all been played; a game imported from the CD alone and the Russian edition
  have not been played through
- The Save Editor does not edit inventory, quests or the exact position, and loading a converted 1.3 save has not been
  tested in the running game
- **Linux and Steam Deck are experimental** (see above). A crash reported on a Linux system after the game had already
  closed (SK-JHNBLF) is not explained yet; it is separate from the journal fix
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen
- Linux writes no minidump
- The Windows executables are not code-signed

## Checksums

SHA-256, also published in the `.sha256` file beside each download:

| File | SHA-256 |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.2-windows-x64.zip` | `6fd981600d171d348c84fa5fc7dae66230e332b36d835c75da5dbacac5cc44c9` |
| `Stonekeep-Recompiled-v0.1.2-x86_64.AppImage` | `8781f5f3f92907d66f88f008d3d47655d2f0f0afc053d0fa2d8f7bcc3fbba67a` |

## VirusTotal

These are the two downloadable packages of v0.1.2. Each link opens the VirusTotal report for that file's exact SHA-256.

VirusTotal is an additional verification signal and not an absolute guarantee of safety.

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.2-windows-x64.zip` | `6fd981600d171d348c84fa5fc7dae66230e332b36d835c75da5dbacac5cc44c9` | [VirusTotal](https://www.virustotal.com/gui/file/6fd981600d171d348c84fa5fc7dae66230e332b36d835c75da5dbacac5cc44c9) |
| `Stonekeep-Recompiled-v0.1.2-x86_64.AppImage` | `8781f5f3f92907d66f88f008d3d47655d2f0f0afc053d0fa2d8f7bcc3fbba67a` | [VirusTotal](https://www.virustotal.com/gui/file/8781f5f3f92907d66f88f008d3d47655d2f0f0afc053d0fa2d8f7bcc3fbba67a?nocache=1) |

## Credits

Built on [pcrecomp](https://github.com/sp00nznet/pcrecomp), with the
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, Nuked-OPL3,
the HMI SOS tables of libADLMIDI and the GeneralUser GS SoundFont; the full list is in the
[README credits](https://github.com/saulob/stonekeep-recomp/blob/v0.1.2/README.md#credits). Thanks to Moonslade for the
German character table and the report of the creatures' animations. To support the project:
[GitHub Sponsors](https://github.com/sponsors/saulob).

The releases contain no game data files, music, instrument banks, voices or movies. The programs do contain code
translated from the original executable, its code and initial data image, and the game's text and fonts; that material
remains the property of its owner, and the project does not claim any authorization from the rights holders to
redistribute it.
