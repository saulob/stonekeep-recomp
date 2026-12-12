# Stonekeep Recompiled

[![Latest release](https://img.shields.io/github/v/release/saulob/stonekeep-recomp?style=for-the-badge&label=release&include_prereleases&cacheSeconds=300)](https://github.com/saulob/stonekeep-recomp/releases/latest)
![Windows](https://img.shields.io/badge/Windows%20x64-supported-2f7a46?style=for-the-badge)
![Linux](https://img.shields.io/badge/Linux%20x86__64-experimental-c08a1e?style=for-the-badge)
![Steam Deck](https://img.shields.io/badge/Steam%20Deck-experimental-c08a1e?style=for-the-badge)

Static native recompilation of **Stonekeep** (Interplay, 1995) for Windows x64, with an experimental native Linux x86_64
and Steam Deck build (no Wine, no Proton; see [docs/LINUX.md](docs/LINUX.md)).
The original DOS/4GW program is analysed and lifted at build time and linked
against a native runtime; DOSBox, CPU emulation, JITs and virtual machines are
not used to run the game.

The project does not ship game data, the original executables, music, voices or
videos. The user's own installation is required. The generated C is derived
from a proprietary binary, is written to `src/recomp/gen/` and is gitignored.

## Status

This is the initial bring-up, version 0.1.0.

Implemented:

- LE parsing for the GOG `SK.EXE` (MZ stub + LE image, DOS/4GW, Watcom C/C++32).
- Function catalog, lifting, self-modifying-code patch sites and static C
  generation (`tools/run_lift.py`).
- Native Windows x64 runtime with pcrecomp's `dos32` host, the original
  framebuffer, keyboard, mouse, timer, DPMI, VESA and file access.
- D3D11 presentation with GDI fallback: Windowed or Borderless Fullscreen (F11
  or Alt+Enter), window size, monitor and graphics card, VSync, Letterbox or
  Stretch, Nearest Neighbor, Bilinear, Catmull-Rom, Sharp and CRT filters (F12), Integer
  scaling, Vivid color (F9) and a frame rate limit. Movies are shown as the
  576x320 picture the original player draws at the top of its 640x480 screen,
  centred and as large as the window allows.
  Video enhancements (Graphics, on by default): the decoded 432x320 frame is taken back from the widened
  one exactly, its 8x8 codec block edges are softened where the picture is smooth, the palette dither is
  smoothed and the frame is scaled once with Catmull-Rom (passes from Trespasser's video_gpu.c).
- Enhanced renderer (Graphics > Renderer, off by default; Render resolution 640x480 to the 4:3 picture of 4K): the
  dungeon is composed on the GPU at the render resolution from the sprites the original blitter draws, decoded from
  the run streams it reads, with the game's shading tables and the DAC palette applied in the shader in the
  blitter's order. The 320x200 framebuffer is still drawn; what the sprites were drawn over, and anything the game
  draws over them, come from it. The interface and fonts are not intercepted and show as the game draws them. A frame
  whose parts are not complete, or that does not match what the game put on screen, is shown as the framebuffer.
- Sound: one 48 kHz float mixer for voices, effects and music, played through SDL3 (WASAPI on Windows, PipeWire, PulseAudio or ALSA
  on Linux) with Trespasser's adaptive-queue pacer. The game's HMP songs are rendered by FluidSynth with the bundled GeneralUser GS
  SoundFont into that same mixer; nothing is downloaded or installed by the player, and the Windows MIDI synth is not used. The
  original FM (OPL3) sound is not implemented.
- Frame counter of the presented frames, drawn with Dear ImGui over the scaled
  picture (F6), and the F10 settings menu on the same Direct3D 11 device. With
  GDI the counter goes to the title bar and F10 has no menu.
- Xbox controller (XInput): left stick and d-pad move and turn (the arrow
  keys), right stick moves the mouse cursor, X and A are the left and right
  mouse buttons and Menu is Esc (the game's menu). Space (skip speech and
  movies) and Enter (pause speech) can be bound to any button in the launcher.
  With Skip Dialogue on, A or Space also advances a dialogue page or skips a movie.
  Windows' own key messages for the controller are dropped, so touching it never
  ends a movie. View + Menu pressed together opens and closes the F10 menu. On Linux any
  gamepad SDL3 knows is read with the same layout, by button position.
- Launcher (TRG, the author's other ports): Play, Display, Graphics, Gameplay, Cheats,
  Save Editor, Controls, Bug Report and About, Sponsor on GitHub, one settings.ini for the launcher, the
  game and its F10 menu.
- Cheats (launcher Cheats page and F10 menu, Off by default): Infinite Health, Unlock All Doors, Unarmed Damage,
  Damage Multiplier and **No Clip**. No Clip lets Drake and the party cross walls, closed or locked doors, secret walls
  and solid obstacles with the normal controls, on every floor, without editing the save or the map. The party never
  stops inside solid rock or outside the floor: a blocked step continues to the first walkable cell (at most 8 solid cells
  deep). Doors are stepped through without being opened. Creatures, projectiles and the scripts of pushed walls, warps and
  scripted barriers still act as in the game.
  Turning it off needs no teleport: a party that a save left on an invalid cell can only walk toward valid ones.
  Needs the lifted code regenerated with `tools/run_lift.py`; details in `docs/combat-and-cheats.md`.
- The lifted code reaches the intro movie and renders it at 640x480.
- The transition out of the intro, the first playable area (Thera's tutorial
  in the dungeon), movement, mouse interaction with the scenery and the
  portrait/scroll interface render and respond in the headless harness.
- Campaign GPS uses the compass, minimap and Map & Objectives panel to show the
  next action. It checks the sewer switches, Farli's door, the statue pedestal,
  the key to the temple stairs and Dombur's gate. It follows Sardin's chisel,
  flint and key halves, along with the daisy chain, Sweetie's clover and the carrier of
  Yoth's Orb. While the ice exit is closed it points to the Ice Queen, whose death
  opens the way to the stairs. It also guides the fall onto Saffrini's
  pressure plate and uses the palace switches, keys and portcullis timing to
  guide the approach. Inside the palace it follows the mirror puzzle, the
  Shrink rune for Marif and the tower entrance. The GPS looks for loose items,
  world containers and creatures carrying required items on the current or
  a saved floor. In the last tower it follows the
  native pedestal reset, then tracks the missing orbs and the altar placements
  through the original victory event. See the tested paths and
  remaining gaps in [Campaign coverage](docs/reverse-engineering.md#campaign-coverage).

Known blockers:

- Sound effects, Thera's speech and the movies' sound play on the host mixer; music is
  played from the game's HMP songs on the Windows General MIDI synth (no OPL3/FM yet). The
  game's own sound and music volumes (its options, kept in its CONFIG) apply to all of them.
- Inventory and the rest of the interface have not been exercised.

Supported releases (config/game_versions.ini), each imported into its own folder with its own saves:
GOG.com English, French, German and Brazilian Portuguese, all on the same executable, byte-identical
to SK_V12.EXE of Interplay's official 1.2 patch. The English release ships it as SK.EXE with the
patch's script fixes inside its data; the other three ship it as PATCH/SK_V12.EXE with the scripts
beside it and play it over their own data, as their GOG menus' 1.2 option does (French and
Brazilian Portuguese text with English voices; German text and voices). The localized releases'
own executables are recognised and refused with the reason. A retail CD-ROM install (1995, version 1.0) is imported as
the same 1.2 state: the CD is read from its ISO or BIN/CUE image and the official patch (SK_P12.ZIP) supplies the 1.2
files; see docs/install-discovery.md.

### Text languages

Gameplay > Language (the launcher's first Gameplay row) is the one language setting of the program. It
chooses the text of the game, independently of the release that is played: dialogue and its subtitles, the menus, the
inventory, items, spells, journal, books and scrolls, the compass letters, the launcher, the F10 menu, the Map & Objectives
panel and the campaign GPS texts. The voices, lip-sync and movies stay the release's own. The choice is kept in
`user\stonekeep.ini` (`gameplay.language`). It is chosen in the launcher only; the F10 menu has no language row, and its
own text, the GPS and the compass follow the launcher's choice. The game's own texts (dialogue, menus, books) are read once
at start.

The first choice, Original, is the default and shows the text of the release that was imported. Every other choice is part
of `stonekeep.exe`, so one imported release is enough to read the game in any of them.

| Language | Game text | Program interface | Movie subtitles |
| --- | --- | --- | --- |
| English, Português (Brasil), Français, Deutsch | complete: 1369 voiced entries, 389 menu, item, spell, journal and book texts, fonts and word pictures | complete | all four: 12 movies; the French and Português packs have 154 cues each, English and Deutsch follow their own speech |
| Español, Italiano, Русский | not available | not offered | not offered |

Gameplay > Video Subtitles (On by default) shows the spoken lines of the 12 movies over the picture, in the language of
the Language setting, with every release; Off hides them. They follow the frame the movie player has presented, so they
start with the picture, stop when the movie ends or is skipped, and never run on a clock of their own. The French and
Português texts are those of the French and Brazilian Portuguese releases. The English and Deutsch texts are transcribed
from the English audio and from the German dub, each timed to its own speech, and the German timing is used when the
imported release has German voices.

The messages the game executable itself prints (the farewell shown when the game ends, its error and retry messages) are
translated too. They go to the console the game was started from, or to the game's own message box, in the code page of
that window; they appear only in a build made after `tools/run_lift.py` is run again. The menu, book and word-picture
swap, the movie subtitles and these messages have not yet been checked in the running game. See docs/localization.md and
assets/translations/README.md.

## Requirements

- Windows 10/11 x64, or (experimental) Linux x86_64 with glibc 2.31 or newer and a Vulkan driver, or a Steam Deck:
  see [docs/LINUX.md](docs/LINUX.md) for the Linux build, the AppImage and what has been checked.
- A GOG.com installation of Stonekeep: English (build id `58502334408914892`), French, German
  or Brazilian Portuguese. The executable that is run, SK.EXE or PATCH\SK_V12.EXE, has SHA-256
  `5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2`. Alternatively a retail CD-ROM install with its
  ISO or BIN/CUE image and Interplay's official patch `SK_P12.ZIP` in the same folder tree.
- MSYS2 CLANG64 with clang, CMake, Ninja and SDL3.
- Python 3.13 with `capstone` and `pefile`.

```powershell
pacman -S --needed mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake `
  mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-sdl3
py -3 -m pip install -r tools\requirements.txt
```

## Build

```powershell
.\tools\build.ps1     # incremental: finds SK.EXE, regenerates the C only when needed, builds, stages
.\tools\build.ps1 -Run # the same, then opens the launcher
```

The outputs are staged in `build\stage`. `-GamePath` (or `STONEKEEP_GAME`)
points at an installation or at a folder that contains one: `SK.EXE` or
`PATCH\SK_V12.EXE` is searched up to five subfolder levels down, with the rules the
launcher uses ([docs/install-discovery.md](docs/install-discovery.md)). Without it the
script looks at the launcher settings, the editions already prepared, the GOG registry entry
and the usual GOG folders.
On Linux, `bash tools/build.sh` and `bash tools/test.sh` are the counterparts ([docs/LINUX.md](docs/LINUX.md)).
`-SkipLift`, `-ForceLift`, `-Configuration Release` (its own build directory,
`build\cmake\clang64-release`), `-Clean` (only the selected build directory) and `-NoStage` are available. `tools\test.ps1` runs the headless tests; with `-BootGamePath` it also
boots a private copy of the game headlessly and requires a lit frame.

## Run

Use the launcher and select your original installation, a folder that contains it, or
a folder with several editions (subfolders are searched up to five levels, never outside the
folder you pick). One valid installation is imported at once; with several you choose which. The
imported copy is placed in `game\prepared\<edition>` beside the program (in the repository
when built with `tools/build.ps1`); the original installation is never modified, and importing another
edition keeps the ones already imported. Saves,
settings and the game's CONFIG are in `user\`, numbered logs, crash reports,
dumps and captures in `logs\` (`build\logs` in development). Nothing is stored in
`%LOCALAPPDATA%`. See [docs/storage-and-diagnostics.md](docs/storage-and-diagnostics.md).

For a headless check (no window, no audio):

```powershell
.\build\cmake\clang64\stonekeep.exe --game "<imported folder>" --headless --seconds 20 --frames-dir build\frames
```

### Reporting problems

The launcher's **Bug Report** page sends one report with one game log. Describe the
problem, choose the session's log (the crashed or newest gameplay session is selected
first), preview exactly what will go out if you want, and press **Send report**. You get
an `SK-XXXXXX` report ID; **Copy report ID** puts it on the clipboard. **My reports**
keeps the reports sent from this PC and shows their status and any developer message.

Nothing is sent before you press Send report. The launcher removes addresses, user and
computer names, private folders, e-mail addresses and passwords from the selected log,
and sends only the fields shown in the preview. On Windows a crashed session also writes
a `stonekeep_NNN.dmp` beside its log; the page marks that log **Crash detected** and
offers **Attach crash report**, on by default. A crash dump can contain process memory
used for diagnostics and is not filtered like the log, so untick it if you would rather
not send it. On Linux a crashed session writes the text report `stonekeep_NNN.crash.txt` only, with no dump to
attach. The details are in [docs/BUG_REPORTS.md](docs/BUG_REPORTS.md).

### Save Editor

The launcher's **Save Editor** page, between Cheats and Controls, edits the saves the game wrote in
`user\saves\<edition>\savegame\gameNN`. Close the game first: while it runs, nothing can be applied or restored.

- Editions: GOG.com English, French, German and Brazilian Portuguese, and the original CD-ROM English. All of them run
  the same 1.2 executable and share one save format. Each edition's saves are listed on their own and never mixed: choose
  the edition, then the slot and the character. A slot shows its name, date, party and backups.
- Editable fields: Strength, Agility and Health (1 to 10); current and maximum HP (1 to 999, the current never above the
  maximum); and the Axe, Brawl, Dagger, Hammer, Magick, Missile, Polearm, Shield, Sword and Stealth skills (0 to 5). These
  are the ranges the game trains. A new level is written the way the game writes one, with no progress toward the next.
  Each Health level adds or removes 20 current and maximum HP, as in the game. A companion's two combat values follow its
  skills.
- **Floor**: a dropdown of the 22 floors the campaign reaches, in the order it reaches them, each with the game's own
  number and file name (`level01a`, `level04b`, `level13e`, ...), its area and whether the slot already holds it. Choosing
  one moves the party to that floor's main entrance, where the stairway or portal the campaign normally uses brings it
  (level01a is where a new game starts). Where that arrival is a closed stairwell facing its door, the party is placed in
  the cell past the door, facing on, instead of against it. Only the floor, the cell and the facing in `gameinfo.sav` change; the party,
  attributes, skills, HP and items stay as they are. A floor the slot already holds is loaded by the game from its own
  `levelNN.SAV`, so its saved state is kept; any other floor is loaded from the game's original map, as the game does the
  first time the party arrives. Skipping floors skips the story events in between, and the game was not designed for it:
  changing floors does not update story progression or quest objectives, so the objective shown stays the one the save
  already had. Keep the backup the editor makes first, and use **Restore Backup** to return to the previous floor.
- Characters: Drake and the companions in the saved party. Companions are never added, removed or brought back.
- Locked values: some values are shown but not offered for editing: one held by a potion or spell, one outside the game's
  range, and every value of a character with no HP left.
- Applying: edits stay in the launcher until **Apply Changes**, which lists every change and asks first. Switching edition
  or slot asks whether to apply, discard or cancel. Play and Quit stop while changes are unapplied, and the launcher's Save,
  Play and Quit never apply them.
- Backups: before anything is written, the whole slot is copied to `user\backups\saves\<edition>\gameNN\<date-time>`, and
  every file is checked. Only the changed fields of `gameinfo.sav` are then written, through a checked temporary file that
  replaces the save in one step and is read back. If the save changed on disk after it was loaded, it is reloaded instead
  of overwritten. Backups are never deleted automatically.
- **Restore Backup** puts the slot back exactly as a backup holds it, after backing up the current slot.

Limitations: inventory, items, equipment, quests, map state and the party's exact position are not edited or shown, and
no floor file (`levelNN.SAV`) is ever created, changed or removed. Floors are always entered by their main entrance; some
floors have several, and the editor offers the one the normal progression uses. Only the editions above, on the 1.2
executable, are supported. The automated checks use synthetic saves, so load an edited slot in the game to confirm it.

The integrated Save Editor was inspired by the classic Universal Game Editor (UGE) by Jack Hartman, the Stonekeep module
preserved by Diego (Kartones), and the Stonekeep Save Editor published by Save Editors.

- https://blog.kartones.net/post/uge-universal-game-editor-plus-stonekeep-module/
- https://saveeditors.wordpress.com/2016/08/17/stonekeep/

The format was read from the game's own save and load code. The Stonekeep module (created by David Melanson with UGE 1.0)
lists the same `gameinfo.sav` offsets and served only as a cross-check. The Save Editors tool, which sets the floor, X and Y
bytes of `gameinfo.sav` directly, was the evidence that moving a save to another floor works for the GOG game; this editor
writes a floor's own entrance instead of free coordinates, and backs up first. No code from UGE, its module or the Save
Editors tool is included. The backup and apply flow is adapted from the author's own Dragon's Crown Pro launcher.

## Analysis

```powershell
py -3 tools\run_lift.py --exe "<install>\SK.EXE" --force
Get-Content build\analysis\lift_stats.json
```

The known executable is identified by SHA-256. An unknown `SK.EXE` is rejected
instead of being lifted on assumptions. Isolated-function, differential and
map-export tools are described in
[docs/reverse-engineering.md](docs/reverse-engineering.md).

## Layout

```
src/core/        identity, import, settings contract, paths, saves redirect, logging, crash report, SHA-256, process
src/common/      display arithmetic, monitors and graphics cards (launcher and game)
src/runtime/     native host: dos32, presenter, ImGui overlay, controller, HMI boundary
src/launcher/    SDL3 + Dear ImGui + TRG launcher
src/recomp/gen/  generated C (gitignored)
third_party/     pinned pcrecomp, TRG launcher and Dear ImGui
tools/           lift driver, build/test scripts
config/          supported-installation fingerprints
tests/           headless identity, core, presenter, controller and launcher checks
```

The recompilation is built on [pcrecomp](https://github.com/sp00nznet/pcrecomp)
(LE front end, x86-32 lifter, `runtime/dos32`; `src/runtime/present` is its
`runtime/present` without the Win32 menu). The
launcher and its settings model come from the author's PC-port projects
(TRG Launcher). Compatible infrastructure was reused; only the title-specific
boundary and the Stonekeep identification were written here.
