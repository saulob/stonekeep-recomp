<div align="center">

# Stonekeep - PC Port

### Interplay's classic 1995 dungeon crawler running natively on Windows, and experimentally on Linux and Steam Deck, with an enhanced renderer, waypoints, objective tracking, minimap, controller support, cheats, a Save Editor and the TRG launcher

[![Latest release](https://img.shields.io/github/v/release/saulob/stonekeep-recomp?style=for-the-badge&label=release&color=ed8c33&labelColor=1b1714&include_prereleases&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/saulob/stonekeep-recomp/total?style=for-the-badge&color=ed8c33&labelColor=1b1714&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20experimental%20%7C%20Steam%20Deck%20experimental-00acc1?style=for-the-badge&labelColor=1b1714)

<sub>The game's DOS/4GW machine code is translated to C ahead of time and compiled into a native program. It is not an emulator. <b>The game is not included</b>: bring your own legally obtained copy of Stonekeep.</sub>

</div>

<img width="1163" height="926" alt="2026-12-15_22-26_1" src="https://github.com/user-attachments/assets/bdc4fe97-f1f9-45e7-8dd8-b6ad2e7af9b0" />

> **Version 0.1.3**, for Windows (ZIP) and Linux (AppImage), fixes **saving**, which v0.1.2 refused with "Unable to
> save game.", adds the **French CD-ROM**, corrects the French text and fixes the closing of the **Modern Inventory**.
> Windows is the primary platform and the port is still being play-tested. **Linux and Steam Deck are experimental**:
> the Linux build passes its headless tests, but the game has not been run on a Linux desktop or on Steam Deck hardware.
> See the [release notes](docs/RELEASE_NOTES_v0.1.3.md).

## Highlights

- **Native static recompilation**: the 1995 game runs as a native program. No DOSBox, no CPU emulation while you play,
  and no Wine or Proton on Linux
- **Enhanced renderer** (optional): the dungeon is redrawn on your graphics card from the game's own sprites, up to the
  4:3 picture of a 4K screen
- **Waypoints & Objective Tracking**, developed for this port: 40 campaign objectives, dynamic objective markers,
  compass, distances and route guidance.
- **Minimap** with **Reveal Full Map**, turning with the party
- **Controller support** with rebindable buttons, alongside the original keyboard and mouse controls
- **Modern display options**: Windowed or Borderless Fullscreen, monitor and graphics card choice, VSync, scaling and
  filters
- **Cleaner movies** with subtitles in four languages, and **modern audio** through SDL3, with the music as
  **Original FM (OPL3)** or through FluidSynth
- **Cheats** (all off by default), including **No Clip** and a **Damage Multiplier** up to 100x
- **Save Editor** in the launcher, with a backup before every change
- **Play the text in English, Português (Brasil), Français or Deutsch** and keep your edition's voices
- **TRG launcher**: imports your copy directly from a folder, ISO, BIN/CUE, ZIP or GOG.com installer, keeps several
  editions side by side and updates the port

## Native static recompilation

Stonekeep was a 32-bit DOS program. This port translates its machine code to C ahead of time and compiles it for
today's PCs, with a native runtime in place of DOS: Direct3D 11 or Vulkan for the picture, SDL3 for sound, and your
system's own input and files. The game logic is the original one. Your copy of the game supplies its data, voices,
music and movies.

## Enhanced renderer and display

With **Graphics > Renderer** set to **Enhanced** (Off by default), the dungeon is composed on the GPU from the game's own
sprites, using its shading tables and palette, so scaled walls and creatures keep detail that the 320 x 200 picture
drops. The style stays the original one: there are no replacement textures.

- **Render resolution** from 640 x 480 up to the 4:3 picture of a 4K screen (2880 x 2160)
- **HD dialogue subtitles** draw vector letters at the window's resolution. The game controls
  the speaker color, shaded background, line breaks and timing. Original keeps the game's bitmap lettering.
- **HD game menus** draw the lettering, double borders, arrows, option values and a smaller gold mouse pointer
  at the window's resolution. Switch between **Original** and **Enhanced** in **F10 > Graphics > Renderer** while a
  menu is open. Save and Load draw slot names in the same lettering, including while typing and behind Game Saved.
  Names and thumbnails scroll together, including when an empty slot comes into view.
  Both renderers can store a [full-resolution preview](docs/storage-and-diagnostics.md#enhanced-save-previews)
  for Enhanced to display, even when you save in Original.
  Older slots keep their original thumbnails until saved again. The game keeps its own click areas and save format.
  Unrecognized screens keep the game's artwork.
  Not yet viewed on Linux.
- **Original** is always available. A frame the enhanced picture cannot reproduce exactly is shown as the original one,
  and the original renderer is used when the graphics card cannot run the enhanced one

| Option | Choices |
| --- | --- |
| Window mode | Windowed (with a window size), Borderless Fullscreen (**F11** or **Alt+Enter**) |
| Monitor and graphics card | any connected |
| VSync | On (default), Off |
| Presentation | Letterbox (keeps 4:3), Stretch |
| Integer scaling | Off, On |
| Filter (**F12**) | Nearest Neighbor, Bilinear, Sharp (with FidelityFX CAS on the enhanced sprites) |
| Vivid color (**F9**) | Off, On |
| Frame counter (**F6**) | Hidden, Shown; frame rate and render resolution can also go in the window title |

## Video and audio

**Video enhancements** (on by default) work on the original movies: the codec's 8 x 8 block edges are softened where
the picture is smooth, the palette dithering is smoothed and the frame is scaled once with Catmull-Rom. **Video
Subtitles** adds subtitles in the chosen language where people speak.

Sound is mixed through **SDL3** with a peak limiter, and spoken lines are played as whole, continuous tracks. The
game's own music has two voices, chosen with **Original FM (OPL3)** on the launcher's Gameplay page or in **F10 >
Gameplay**, and switched at once, even while a song plays:

- **On** (the default): the classic Sound Blaster FM sound. The songs are played on an emulated OPL3 chip
  ([Nuked-OPL3](https://github.com/nukeykt/Nuked-OPL3)) by a reproduction of Stonekeep's own HMI FM driver, with the
  game's own instrument banks, MELODIC.BNK and DRUM.BNK, read from your installation. The banks are not shipped with
  the port.
- **Off**: **FluidSynth** with the bundled GeneralUser GS SoundFont, as in earlier versions.

If the banks are missing or damaged, the music falls back to FluidSynth and the log says why. A switch keeps the song
where it is; the notes sounding at that moment are released and the following ones play in the new voice. The FM music
is an emulation: the chip and the driver's arithmetic are reproduced, but it has not been compared by ear or by
recording with a real Sound Blaster. The FM voice follows the original driver, so its stereo panning is reversed, as in
the game on DOS. Voices, sound effects and movies are not affected.

## Controller and controls

Xbox controllers (XInput), PlayStation controllers and the other ones SDL3 knows on Windows; every SDL3 gamepad on Linux
and the Steam Deck. With an Xbox and another controller connected on Windows, the last one used plays.

- Left stick and d-pad move and turn; the right stick moves the cursor; **X** and **A** are the left and right mouse
  buttons; **Menu** opens the game's menu and **View** shows Map & Objectives
- **View + Menu** together opens the in-game settings menu
- The launcher's **Controls** page rebinds buttons (also Space, to skip speech and movies, and Enter, to pause speech)
  and sets cursor speed, stick deadzone and trigger threshold
- The game's own keyboard and mouse controls keep working with a controller connected
- The system pointer follows the game's cursor: coming into the picture, or back from the controller, a menu or another
  window, continues from where the cursor is, and it leaves the window at the cursor's edge. On a native Wayland session
  the pointer is captured while over the picture and released when the cursor is pushed past an edge
  Over the black bars of a letterboxed window the system pointer stays hidden while the game has the focus, the cursor
  waits at the edge it left by, and a click there is ignored. The F10 menu and other windows show the system pointer

| Key | Action |
| --- | --- |
| F1 | Map & Objectives |
| F6 | Frame counter |
| F9 | Vivid color |
| F10 | Settings menu in the game (display, graphics, gameplay, cheats) |
| F11 or Alt+Enter | Windowed / Borderless Fullscreen |
| F12 | Next filter |
| Alt+F4 | Exit |

## Waypoints & Objective Tracking

Stonekeep tells you very little about where to go next. **Waypoints & Objective Tracking** was developed for this port
to answer that without playing the game for you. It reads the game's real state, so it follows what you have actually
done:

- **40 objectives** across the campaign, updated as you progress: the sewer switches, Farli's door, the statue pedestal,
  Sardin's chisel, flint and key halves, the daisy chain, Yoth's Orb, the Ice Queen, the palace switches and portcullis,
  the mirror puzzle, the Shrink rune, the last tower's orbs and altars and more
- **Required items** are pointed out on the floor, in containers and on the creatures that carry them
- **Map & Objectives** (**F1**, or **View** on a controller) is available at any time
- **Enable Compass**: a compass at the top of the picture that turns with the party
- **Enable Waypoints**: the current objective on the compass and the minimap, with its distance in steps
- **Show Waypoint Route**: the way on the minimap, and which way the next step goes
- **Show Objective Text**: the objective under the compass, hidden while a character speaks

It only guides: it gives no items and completes nothing. The options are off by default. The campaign has not been
played through with it from start to finish, so some steps may still be missing or wrong; what has been checked is in
[Campaign coverage](docs/reverse-engineering.md#campaign-coverage).

## Modern Inventory

**Gameplay > Modern Inventory** (on by default) shows the backpack as a grid over the game's own inventory screen, opened
with the game's usual key or button:

- Categories **All, Weapons, Armor, Consumables, Keys, Magic** and **Misc.**, search by name, and sorting by category,
  name or the game's own order. Sorting and filtering only change what the panel shows: the backpack, its order and the
  saves stay as the game keeps them
- Square cells with each item's own picture, read from the player's install and drawn with the game's palette, the
  stack's quantity in the corner and a glowing border on the selected cell; the picture follows the pointer while
  dragging. The item's name from the game text of the chosen language, its category and what each character has
  equipped in the same kind of slot are in the details panel (no statistics are shown: the game does not expose ones
  the port could read reliably). **Cursor item** names what the game's cursor is holding, apart from the characters'
  hands
- **Take**, **Put here** (onto a stack of the same kind, or before an item), **Put at the end**, **Drop**, and drag and
  drop with the mouse: a click only selects an item, dragging it onto an equipment slot equips it there, and while the
  cursor holds an item a click on a slot of the character shown puts it in. Every move is a click the original screen makes itself, with its own rules, so nothing is
  duplicated or lost
- The party under the grid: each character's **Hand 1**, **Hand 2**, **Head**, **Neck**, **Torso** and **Legs** with
  the pictures of what is equipped, and the character the game has selected marked. For the selected item, **Hold in hand
  1/2**, **Wear** and **Use** (food and drink) for the chosen character, offered only where the game's own rules allow it
  (what each character can hold, two-handed weapons, ammunition only into its own bag); for an equipped slot, **Put in the backpack** and
  **Give to** another character. These are also clicks on the original screen's character picture, made one at a time
  and checked against the game after each one: whatever the game refuses goes back where it was, and an item replaced
  in a slot goes to the end of the backpack. A spell ready to cast stops them, since the game would cast it on the click
- The footer and the buttons show the controls of the device last used: the keyboard's keys, or the controller's buttons
  by their own names (**A**, **LB** on an Xbox one, **Cross**, **L1** on a PlayStation one, **L1** on the Steam Deck).
  A key, a mouse button, a real move of the mouse or a controller's button or stick changes them; a drifting stick does
  not. Other brands get the Xbox names, by position
- Keyboard (arrows, Enter, E, D, Tab, F, S, **Q/W** character, **G** equipment, **1-4** actions, Esc), mouse and
  controller: the d-pad or left stick moves over the grid and, past its last row, the equipment slots (**X** goes
  straight there and back); **A** opens the actions of the selected item or slot, up and down choose one, **A** runs it
  and **B** goes back; **B** on the grid closes the inventory. **LB/RB** change the category and **Y** the order
- **C** or the **Classic screen** button switches to the original screen, and **C** there comes back to the modern one; the
  item on the cursor stays on it. No controller button is set aside for it. Rings on the fingers,
  scrolls and spells, and taking more than one item of a stack at a time are done there, as in the original game. The
  game stays paused while the inventory is open, as it always did
- The start of a new campaign opens the inventory by itself to teach it, and that one opening stays on the original
  screen, whatever the option says. As soon as it is closed the modern inventory is available, on any later opening
  and in the same room, and **Modern Inventory enabled** shows for 5 seconds (or until the inventory or F10 is opened).
  It shows once, not with the option off, and saves are never held back by it

## Item Highlight

**Gameplay > Item Highlight** (off by default) draws a yellow line around the visible part of each item on the
floor that the game drew in the current view, following the shape of its picture in both renderers, and names the one
under the cursor. An item whose picture cannot be told apart in the frame gets no line. Whatever is drawn in front of an item cuts its outline; items behind walls, picked up or out of sight
are not outlined, and the outline updates as soon as an item is taken or the party moves. With the minimap on, the
items the party has seen on the current floor are small yellow dots on the minimap, one for each cell with such an item, gone as soon
as an item is taken and moved when one is dropped or moved. Holding **Alt** (chosen on
the launcher's **Controls** page; the game still receives the key) or a controller button bound to **Highlight items
(hold)** shows them while the option is off. It is display only and the game is not changed. Chests, levers and other
wall objects are not outlined yet: the game keeps no record of where it drew them, and outlining them from the map
could show switches and passages the player has not found.

## Minimap

**Gameplay > Enable Minimap** shows the explored dungeon in the bottom left corner of the game picture, turning with the
party. **Reveal Full Map** also shows the unexplored areas, without changing your save or the game's own exploration
progress. With waypoints and the route enabled, both are drawn on it.

## Cheats

Set them on the launcher's **Cheats** page or in the F10 menu. Every cheat is optional and **off by default**.

| Cheat | What it does |
| --- | --- |
| Infinite Health | Hits do not lower the party's health; the game still reacts to them |
| Infinite Ally Health | The same for the companions in your party (Farli, Karzak and the others), independently of Infinite Health. Enemies and characters outside the party are not protected, and a companion who is already dead stays dead |
| Unlock All Doors | Doors that only wait for a key open without it; keys, saves and essential story events are preserved |
| Unarmed Damage | Drake's empty-handed punches hurt armored creatures, with the numbers of his starting weapon |
| Damage Multiplier | 1x, 2x, 4x, 6x, 10x or 100x the damage Drake deals to hostile creatures. A hit that does no damage stays at zero; bosses, companions and story characters take normal damage |
| No Clip | Drake and the party walk through walls, closed or locked doors and solid obstacles |

No Clip has limits on purpose: creatures and projectiles still block and hit, pushed walls, warps, barriers and other
scripts still act, and a step never ends inside rock or outside the floor (it needs a walkable cell at most 8 cells
ahead). Details in [docs/combat-and-cheats.md](docs/combat-and-cheats.md).

## Quality of life

- **F10** settings menu inside the game
- **Skip Dialogue**: A or Space advances dialogue pages and skips movies
- **Show Enemy Health**: health bars for the enemies in reach
- **Modern Inventory** and **Item Highlight** (see above)
- Frame counter, hotkeys for the display options, and a note in the launcher after a crash
- **Portable**: the imported game, saves, settings and logs stay beside the program
- **Automatic updates** and **Bug Report** in the launcher

## Save Editor

The launcher's **Save Editor** page edits the saves the game wrote. Close the game first.

- **Attributes**: Strength, Agility and Health (1 to 10), current and maximum HP (1 to 999)
- **Skills**: Axe, Brawl, Dagger, Hammer, Magick, Missile, Polearm, Shield, Sword and Stealth (0 to 5)
- **Floor**: any of the 22 floors the campaign reaches, arriving at its main entrance. Skipping floors skips the story
  events in between, so keep the backup
- **Import Save**: copies a slot from an original installation; the original files are only read
- **Convert to 1.05**: saves marked 1.3 by the localized releases' own executables are converted to the version the port
  loads, changing only the version mark
- **Backups**: the whole slot is copied and checked before anything is written, only the changed fields are replaced,
  and **Restore Backup** puts a slot back exactly. Backups are never deleted automatically

Inventory, items, quests, the map and the exact position are not edited. Every edition has its own saves. The editor was
inspired by Jack Hartman's Universal Game Editor with its Stonekeep module and by the Save Editors tool; no code from
them is included.

## Languages

**Gameplay > Language** chooses the game's text and subtitles; the change applies from the next start. **Original** uses
your edition's own text. Voices and movies always stay with the edition you imported, so you can, for example, keep the
German voices and read in Portuguese.

| Language | Game text | Launcher and in-game menus of the port | Movie subtitles |
| --- | --- | --- | --- |
| English | yes | English | all 12 movies |
| Português (Brasil) | yes | Português (Brasil) | all 12 movies |
| Français | yes | English | all 12 movies |
| Deutsch | yes | English | all 12 movies |

The game text (dialogue, menus, items, spells, journal, books, fonts and word pictures) comes from each language's own
commercial release; nothing was machine-translated for this port. French and Portuguese movie subtitles also come from
those releases; the English and German ones are the project's transcriptions of those releases' own audio. Where a
release has no text of its own, a few error messages and one item description appear in English. The Russian edition
has English text with Russian voices. The German release's own text needs a conversion that only its 1.1 program made;
the port makes it by itself, also for a copy imported by an earlier version, without changing any game file (menus,
books, scrolls and character pages showed "Zur", "yu" or "f r" before). The French text, which lost its accented letters
and swapped others, is corrected in the same way. Spanish, Italian and Russian text are not available. Details in
[docs/localization.md](docs/localization.md).

## The TRG launcher

- **Direct import** with automatic detection of the edition, and a choice when a source holds several
- **Independent installations** of different editions, side by side, each with its own saves
- **Safe reinstallation**: the new copy is built and checked aside, and replaces the old one only when it is complete
- **Display**, **Graphics**, **Gameplay**, **Controls** and **Cheats** pages
- **Save Editor**, **Bug Report**, **My reports** and **automatic updates**
- **Portable data** beside the program

## Supported editions

| Edition | Version | Text / voices | What to import |
| --- | --- | --- | --- |
| GOG.com English | 1.2 | English / English | the installed game folder, or the offline installer |
| Retail CD-ROM English (1995) | 1.05 | English / English | the installation with its CD, or the CD alone (ISO, BIN/CUE or a copy of its files) |
| GOG.com French | 1.05 | French / English | the installed game folder, or the offline installer |
| French CD-ROM (1995) | 1.05 | French / English | the CD alone: its drive, a copy of its files, or an ISO or BIN/CUE image |
| GOG.com German | 1.1 | German / German | the installed game folder, or the offline installer |
| GOG.com Brazilian Portuguese | 1.05 | Brazilian Portuguese / English | the installed game folder, or the offline installer |
| Russian v1.05, an unofficial third-party compilation | 1.05 | English / Russian | its ISO |

All editions run on the same recompiled code, that of Interplay's 1.2 executable, with their own data, text and voices.
The corrections of the 1.2 patch that the retail CD lacks are made during the import, so **no patch download is
needed**. Other files and releases are refused, whatever their name. Versions, hashes and differences:
[docs/supported-versions.md](docs/supported-versions.md).

The French CD-ROM is recognised by the files that a player's original disc shares with the CD folder of the GOG.com French
release. No original disc was available to the project, so not all of its files could be verified
([details](docs/supported-versions.md#the-french-cd-rom)).

On the **Play** page open **Import Game File or Folder...**:

- **Import Game File**: an ISO, BIN, CUE, ZIP or GOG.com offline installer (`setup_stonekeep_*.exe` with its `-1.bin`)
- **Import Game Folder**: an installation, a folder holding several, the CD's files, or a folder of images or installers

ZIP files and disc images may hold an installation, CD files, images or installers, including one inside another.
Keep a CUE, and an installer's `.bin`, beside the file that names it. Nothing has to be mounted, extracted or run:
installers are read, never started. The supported installers are GOG.com's (Inno Setup 5.5 and 5.6), including the 2012
one that carries its CD as `STONKEEP.GOG`, imported as GOG.com English. **Your original copy is never modified.**
Reinstalling an edition keeps your saves and settings.

## What you need

| | Windows | Linux / Steam Deck (experimental) |
| --- | --- | --- |
| System | Windows 10 or 11, 64-bit | x86_64 with glibc 2.31 or newer (Ubuntu 20.04 and later, SteamOS 3), X11 or Wayland |
| Graphics | Direct3D 11 (WARP or GDI are used without it) | Vulkan driver (the SDL renderer is used without it) |
| Disk | space for a copy of your Stonekeep installation | the same |
| Updates | built in | `curl`, and a writable folder of your own |
| Game | your own legally obtained copy of one of the [supported editions](#supported-editions) | the same |

## Installing

### Windows

1. Download **Stonekeep-Recompiled-v0.1.3-windows-x64.zip** from the
   [latest release](https://github.com/saulob/stonekeep-recomp/releases/latest) and check it against its `.sha256`.
2. Unpack it to a folder you can write to (not `Program Files`).
3. Start `stonekeep.exe`. The launcher opens.
4. On **Play**, import your game.
5. When the page says the game is ready, press **Play**.

### Linux and Steam Deck

**Experimental.** A native x86_64 program in one AppImage.

1. Download **Stonekeep-Recompiled-v0.1.3-x86_64.AppImage** from the
   [latest release](https://github.com/saulob/stonekeep-recomp/releases/latest) and check it against its `.sha256`.
2. `chmod +x Stonekeep-Recompiled-v0.1.3-x86_64.AppImage` (or Properties > Permissions) and start it.
3. Import your game from the **Play** page, as on Windows.

Without FUSE the AppImage extracts itself to a temporary folder and runs from there (`APPIMAGE_EXTRACT_AND_RUN=1`
forces that).

**Steam Deck**: copy the AppImage to the Deck, add it with **Games > Add a Non-Steam Game to My Library** in Desktop
Mode, and start it from Gaming Mode. The launcher has its own folder browser there, usable with the controller. Steam
Deck support is experimental: it has **not yet been run on Steam Deck hardware**, and it is not Deck Verified. Details
in [docs/LINUX.md](docs/LINUX.md) and [docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).

### Windows SmartScreen

Windows may warn the first time the program starts, because the release is not code-signed. If you downloaded it from
this repository's releases page, choose **More info**, then **Run anyway**. The SHA-256 of every release file is
published beside it (`.sha256`) and in the [release notes](docs/RELEASE_NOTES_v0.1.3.md#checksums).

## Saves and settings

Everything stays beside the program (on Linux beside the AppImage). Nothing is written to `%LOCALAPPDATA%` or to the
original installation.

| Folder | Contents |
| --- | --- |
| `game/prepared/<edition>` | the imported copy of the game |
| `user/stonekeep.ini` | the settings of the launcher, the game and the F10 menu |
| `user/saves/<edition>` | the save slots |
| `user/backups/saves` | the Save Editor's backups |
| `logs/` | game and launcher logs, crash reports and, on Windows, minidumps |

On Linux, when the AppImage's folder is read-only, they go to `$XDG_DATA_HOME/stonekeep-recompiled`
(`~/.local/share/stonekeep-recompiled`). `STONEKEEP_PORTABLE_DIR` chooses another folder on both systems. Details in
[docs/storage-and-diagnostics.md](docs/storage-and-diagnostics.md).

A save takes its slot only when it is completely written. When it fails, for example because the disk is full, the game says so
and the slot keeps its earlier save.

The settings file is replaced whole or not at all, and a file that exists but cannot be read is never overwritten with
defaults. The launcher keeps the changes you made when it closes, as **Save** would. Each edition has its own saves.
Settings and saves live beside the program you started, so a new copy extracted to another folder starts without them:
copy its `user` folder across, or use the in-place update. When something cannot be written, the log says so
(`storage:` lines) and that session's log is kept even with **Detailed logging** off.

## Automatic updates

The launcher checks this repository's latest release each time it opens; **About > Updates** shows the installed version
and has **Check for updates**. Nothing is downloaded or installed until you press **UPDATE NOW**. The package is
accepted only when its size and SHA-256 match the release, and **RESTART TO UPDATE** installs it and opens the launcher
again.

| | Windows | Linux and Steam Deck |
| --- | --- | --- |
| Installed by | `trg-updater.exe`, a small helper that waits for the launcher to close | the launcher itself |
| What is replaced | the release's own program files | the AppImage you started, which keeps its name and permissions |
| If it fails | the previous files are put back, also after a crash or power failure, at the next start | the previous AppImage stays |

**Your data is never part of an update**: `game/`, `user/`, `logs/` and your original installation are not touched.
The program folder must be yours and writable; updates never ask for administrator rights. On Linux, `curl` must be
installed. The SHA-256 shows that a download arrived as it was published; it is not an independent signature.

## Bug Report

The launcher's **Bug Report** page sends one report with one game log. Describe the problem, choose the session's log
(a crashed session is selected first), open the preview to see exactly what goes out, and press **Send report**. You
get an `SK-XXXXXX` report ID, and **My reports** shows the status and any reply.

Nothing is sent before you press Send report. Addresses, user and computer names, private folders, e-mail addresses
and passwords are removed from the log. On Windows a crashed session also writes a minidump, offered as **Attach crash
report**; it can contain process memory and is not filtered, so untick it if you prefer. Linux writes a text crash
report only. Details in [docs/BUG_REPORTS.md](docs/BUG_REPORTS.md).

**An edition the launcher does not know.** If the launcher cannot import what you select (a retail CD in another
language, a CD image, an installer or a folder whose `SK.EXE` is not one of the catalogued releases), it reads the files
without running anything and writes a technical description into the session's log: each executable with its size and
SHA-256, the same for the files that tell editions apart, what is missing or different, and the closest known editions.
No game has to be installed. Open **Bug Report** (the Play page offers **Report this edition**), where the log is
already selected, read the preview and press **Send report**; the preview shows exactly what goes out, and nothing is
sent without that press. This is how a missing edition can be added. The same description is available from a
terminal with `stonekeep_validate --discover <file or folder> --diagnose`.

## Reporting problems

You can also open an [issue](https://github.com/saulob/stonekeep-recomp/issues) with the newest log from `logs`. For
Linux add your distribution, GPU and driver, and on a Steam Deck whether you used Desktop or Gaming Mode.

- **The launcher refuses my installation**: it names the reason. The retail CD needs the installed copy and its CD (the
  ISO or BIN/CUE image, or a copy of the CD's files) in the same folder tree, or the CD alone. If it says the version
  or executable is unknown, send the diagnostics through **Bug Report** (see above); that is what is needed to support it.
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

- The Original FM (OPL3) music has not yet been compared with a real Sound Blaster, and it has not been heard on Linux or
  the Steam Deck. Switching it during a song releases the notes sounding at that moment.
- Inventory and much of the interface have not been played through end to end, and objective tracking has known gaps
  ([Campaign coverage](docs/reverse-engineering.md#campaign-coverage)).
- The Save Editor does not edit inventory, quests or the exact position. Loading a converted 1.3 save or a retail CD
  save has not been tested in the running game, and no real 1.3 save was available to the project.
- Importing an edition has been checked, but not every edition has been played. A game imported from the CD alone and
  the Russian edition have not been played through.
- Direct file and installer import was tried by hand on Windows; on Linux it is covered by headless tests only.
- Linux and the Steam Deck are **experimental**: the game has not been run on a Linux desktop, on GPU hardware or on a
  Steam Deck. Feature by feature in [docs/LINUX_PARITY.md](docs/LINUX_PARITY.md).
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
  Interplay or any rights holder.
- Built on [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp): the LE front end, the x86-32 lifter and the
  `dos32` runtime, and on [themepark-recomp](https://github.com/sp00nznet/themepark-recomp) for the music player and the
  sound driver boundary.
- [TRG Launcher](https://github.com/TekRantGaming/trg-launcher), SDL3, SDL3_mixer, Dear ImGui, FluidSynth, Nuked-OPL3, the
  HMI SOS tables of libADLMIDI, the GeneralUser GS SoundFont by S. Christian Collins, AMD FidelityFX CAS, nanosvg and the other components listed in
  [THIRD-PARTY-NOTICES.txt](packaging/licenses/THIRD-PARTY-NOTICES.txt); their licences are in the `licenses` folder
  of the Windows ZIP and inside the AppImage.
- The Universal Game Editor by Jack Hartman, its Stonekeep module (created by David Melanson, preserved by Diego
  Kartones) and the Save Editors tool, which inspired the Save Editor.
- Code shared with the author's other PC ports: the audio output, compass, minimap and Bug Report from
  [Jurassic Park: Trespasser](https://github.com/saulob/jurassic-park-trespasser-recomp), the Save Editor's backup and
  editor design from [Dragon's Crown Pro](https://github.com/saulob/dragons-crown-pro-pc), the updater from
  [Catherine: Full Body](https://github.com/saulob/catherine-full-body-pc), and launcher parts from
  [Alienation](https://github.com/saulob/alienation-pc).

## AI disclosure

AI tools were used to assist with code analysis, development, debugging and documentation. Changes were directed, tested and reviewed by the maintainer.

## License

The project's own code is under the MIT License ([LICENSE](LICENSE), [NOTICE](NOTICE)). Third-party components keep
their own licences ([THIRD-PARTY-NOTICES.txt](packaging/licenses/THIRD-PARTY-NOTICES.txt)).

Stonekeep is a trademark of its respective owner. This project is not affiliated with, endorsed by or sponsored by
Interplay Entertainment or any rights holder. The repository and the releases do not include the game's data files,
music, voices or movies: you need your own legally obtained copy, which the launcher imports.

The released programs do contain material from the original game: code translated from its executable, that
executable's code and initial data image, and its text and fonts for the four text languages. That material remains the
property of its owner and is not covered by the MIT License. The project does not claim any authorization from the
rights holders to redistribute it.
