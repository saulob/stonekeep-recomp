# Storage, logs and crash reports

Where everything lives and what a crash leaves behind. The layout is resolved in one
place, `src/core/paths.cpp` (`sk::ResolveLayout`), and the launcher, the game, the build scripts and the tools
all use the same answer. Nothing depends on the working directory.

## Layout

The program finds its folders from where its executable is, in this order:

| Mode | When | `root` |
| --- | --- | --- |
| Development | the executable is in `<repo>\build\stage` or `<repo>\build\cmake\<toolchain>[\bin]` | the repository |
| Portable | anywhere else (a downloaded folder, an installer's target) | the executable's folder |
| User data | Linux only: an AppImage whose own folder is read-only | `$XDG_DATA_HOME/stonekeep-recompiled` (`~/.local/share/stonekeep-recompiled`) |

An AppImage uses the folder that holds the `.AppImage` file when it is writable (`$APPIMAGE`), never the read-only mount it
runs from. A Linux build run from `build/cmake/linux*` is a development build. `STONEKEEP_PORTABLE_DIR` chooses the root on
both systems. The Linux layout is covered by the storage tests; it has not yet been checked in a running AppImage
([LINUX.md](LINUX.md)).

```
<root>\
  game\prepared\<edition>\   the original files, prepared by the launcher's import (never written by the game)
  user\
    stonekeep.ini            the port's settings (launcher, game and F10 menu share it); controller.ini
    config\<edition>\CONFIG  the game's own configuration, kept apart so the prepared folder stays original
    saves\<edition>\savegame\gameNN\...   the save slots
    saves\<edition>\pending\...           a save being written, until it takes its slot's place
    saves\<edition>\previews\gameNN.skp   optional Enhanced previews
    backups\saves\<edition>\gameNN\<date-time>\   the Save Editor's whole-slot backups, never deleted automatically
    cache\<edition>\savegame\...          the game's per-session work files (level01a.SAV, bmap.dat, ...)
    cache\staging\           an import in progress
    bug_reports.json         the reports sent from this PC, shown in My reports
    bug_report_client_id     the random id used only for the report rate limits
  logs\                      stonekeep_NNN.log, launcher_NNN.log, crash reports, dumps, captures
```

In development `logs` is `<repo>\build\logs` and the build scripts write `<repo>\build\logs\build\build_NNN.log`. `game`
and `user` are in the repository (and in `.gitignore`), so `tools/build.ps1 -Clean`, which removes only the selected `build\cmake\clang64*` directory, never touches a save or a setting.

Development paths, relative to the repository: executables `build\stage`, prepared editions `game\prepared\<edition>`,
settings `user\stonekeep.ini`, saves `user\saves\<edition>`, runtime logs `build\logs`, build logs `build\logs\build`.

Overrides (all optional): `STONEKEEP_PORTABLE_DIR` (a folder holding `game`, `user` and `logs`), `STONEKEEP_USER_DIR`,
`STONEKEEP_LOGS_DIR`, `STONEKEEP_GAME_DIR` (the folder holding the editions), and `STONEKEEP_GAME` for the build and the
tools (a folder with `SK.EXE`).

## What the game may write

`dos32` builds every host path under the prepared edition's folder; `src/core/save_vfs.cpp` classifies each one and the
`dos32_map_path` hook (third_party/pcrecomp/PATCHES.md) redirects the writable ones:

| File | Class | Redirected to |
| --- | --- | --- |
| everything else (`SK.EXE`, `DATA`, `CD`, `PATCH`, movies, `install.ini`) | original | not redirected; never written |
| `CONFIG` | config | `user\config\<edition>\CONFIG` (the first write copies the release's file) |
| `savegame\gameNN\*` | persistent | `user\saves\<edition>\savegame\gameNN\*` |
| any other `savegame\*` (`bmap.dat`, `levelNNa.SAV`, `runes.dat`, ...) | session | `user\cache\<edition>\savegame\*` |
| `savegame\voiceshd` while another language's text is shown | session | `user\cache\<edition>\savegame\voiceshd.<language>` (never the release's copy) |

A read uses the redirected file when it exists and the original otherwise; a delete touches only the player's copy.
Names are matched without regard to case, as under DOS: a save brought over in upper case is read and written under its own
name on Linux too.
Editions never share a tree: `gog-en`, `gog-fr`, `gog-de` and `gog-ptbr` each have their own config, saves and cache, so
incompatible saves are never mixed.

## Writing a save

The game empties a slot before it writes to it, and ignores what closing a file answers: a file cut short at that point counts
as saved. So the port writes beside the slot and swaps (`src/core/save_guard.cpp`, the pattern of a committed save folder):

1. The game's files for the slot go to `pending\gameNN`. The slot keeps its earlier save.
2. The save is whole when the game reports success, no create, open, read, write or close failed (`dos32_file_errors`),
   `gameinfo.dat` has its fixed size, `gameinfo.sav` holds at least the party, and every file was flushed to the disk. The game's
   C library tries to open each file for writing before it creates it: that the file is not there yet is not a failure.
3. `pending\gameNN.complete` confirms it. The slot moves to `pending\gameNN.old`, the new save takes its place, the mark goes
   and then the old files.

Anything that fails before the mark, or while the slot is being moved, leaves or puts back the earlier save, and the game shows
its own "Unable to save game.". A save that could not be swapped in (a folder that cannot be written, a slot that holds a folder
or a link) is refused before anything is written. The next start settles what an ended session left, for every edition and
before the launcher opens: with the mark the new save is put in place, without it the earlier one stays. It can be interrupted
and repeated. The files keep the original format.

## Settings file

`user\stonekeep.ini` is shared by the launcher, the game and the F10 menu (`src/core/ini.cpp`). A write goes to
`stonekeep.ini.tmp`, is flushed, and replaces the file in one step (`MoveFileEx` with write-through on Windows, `rename` and a
folder flush elsewhere); when the replacement is refused for a moment by another program it is tried again, and when it
fails the earlier file stays and the error is logged. A file that exists but cannot be read (locked, no permission) is
read as the defaults for that session but is never replaced by them: every later write is refused and logged until it can be
read again. A file that does not exist yet is simply created. The launcher saves on **Save**, **Play**, before an update
and, if anything changed since, when it closes. The marker `session.last_exit` is written without touching other values.

## What the log records about storage

Every session log carries, whether or not Detailed logging is on:

- `storage:` lines at the start of a launcher session and again when the game starts: the layout mode, the root, the user
  folder and whether it takes a write (a probe file is written and removed), the settings file and its size, and for each
  edition that holds anything its saves folder, its slots (numbers only, never content), what is pending and whether the
  game's configuration exists; for the edition being played also whether its saves, configuration and session folders are
  writable;
- `settings:` lines: the values read and from which file, whether it did not exist yet, or existed and could not be read, and
  every save of it;
- `saves:` lines: where each slot is first read from, every save when it starts and when it ends, and what a start settled after
  an interrupted save. A slot that was not saved says what the game reported, how many file operations failed, which one failed
  first and why, and what refused the save;
- an `[error] storage:` line for each write that failed (settings, session marker, a slot, a redirected file whose folder could
  not be made, folders that are not writable). Such a session is marked `stonekeep_NNN.storage`, an empty file: its log is kept at a clean
  exit with Detailed logging off, is never pruned, and the Bug Report page offers it first.

The player's files are never written in the game's folder instead: when a folder under `user` cannot be made, the game's
open of that file fails and is counted, as a failed write is.

## Enhanced save previews

On a successful save, Enhanced keeps the last dungeon picture from before the menu opened at its render
resolution. Original tracks the same sprite data and renders a high-resolution picture off screen on save.
Only Enhanced displays these previews. Each slot has one optional file outside the original save folder. It contains uncompressed pixels
(up to 24 MiB at 2880 × 2160) and the SHA-256 hashes of the slot's `gameinfo.dat` and `gameinfo.sav`.
The menu uses the original thumbnail if the preview is missing, truncated or belongs to different save data.
Loading the game never requires this file. If the GPU or the scene data is unavailable, the game's own
thumbnail remains usable.

## Logs, retention and captures

- One log per session, numbered per program (`stonekeep_NNN.log`, `launcher_NNN.log`), created exclusively: a number is
  never reused while the log, a crash report, a dump or a capture folder of that session exists, and a file already there is
  never opened for writing.
- The first lines of a game log carry the port version and build, the effective paths and layout mode, the original game's
  edition and build, and the relevant settings.
- Detailed logging off discards a session's log at a clean exit unless the session left a crash report, a dump or a capture.
- The newest 50 sessions of each program are kept; a session that has a crash report, a dump or a capture folder is never
  pruned, and neither are captures.
- Alt+F8 writes `logs\stonekeep_NNN\scene_capture_K` (K counts per session), so a capture is tied to its session and never
  overwrites one from another run. Captures from before this change (`logs\scene_capture_N`) are still read by the tools
  (`tools\sk_maps.py capture_folders`, `tests/navigation_tests.c`, `tests/waypoint_tests.c`, `tests/test_scene_captures.py`).

## Crash reports

`src/runtime/crash_guard.c` (adapted from Alienation's guard) and `src/core/crash_report.c` (Odin Sphere's format) install
one reporter. `dos32` has its own vectored handler; it calls `dos32_on_fault` first, which is the guard, so there is one
handler and one report. The crashing thread writes a one-line emergency note from static memory, then a watchdog thread
writes, with the log already flushed:

- `stonekeep_NNN.crash.txt` and the same block in the log: exception code and name, address, faulting module and offset,
  access type and address, the thread, the native call stack, the guest registers and the last known guest routine, the
  effective paths, the relevant settings, and the combat context (the last Drake attack and hit);
- `stonekeep_NNN.dmp` (a second dump of one session is `stonekeep_NNN_2.dmp`), a minidump.

On Linux `src/runtime/crash_guard_posix.c` catches the fatal signals (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT) through the
same `dos32_on_fault` hook and writes the same block to the log and to `stonekeep_NNN.crash.txt`, from static buffers inside
the handler. Linux has no minidump: no `.dmp` is written, and none is faked.

The report holds no account name, machine name or environment dump; the paths in it are the layout's, so a portable install under a
user profile shows that profile's folder name. The native call stack is the code addresses found among the first stack
words (best effort, no unwinding, nothing run in the handler that could take a lock).

## Distribution

See `packaging/README.md`: game files, saves, settings, logs, dumps, captures, caches, temporary folders and developer paths
are never packaged.
