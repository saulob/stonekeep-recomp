# Testing

The automatic tests need no Stonekeep file. A fresh clone runs them on Windows and on Linux without an installation, a
CD image, an installer, a save or any folder of the developer: every fixture is generated in a temporary folder by the
tests themselves.

## Commands

| | Windows (PowerShell 7) | Linux (Ubuntu 20.04, bash) |
| --- | --- | --- |
| Current focus (importer) and the quick shared checks | `.\tools\test.ps1` | `bash tools/test.sh` |
| The whole self-contained suite, groups in parallel lanes | `.\tools\test.ps1 -Full` | `bash tools/test.sh --full` |
| The whole suite, one group at a time | `.\tools\test.ps1 -FullSequential` | `bash tools/test.sh --full-sequential` |
| One area | `-Focus navigation`, `-NavigationOnly`, `-LocalizationOnly`, `-BugReportOnly`, `-SaveEditorOnly`, `-NoClipOnly`, `-UpdaterOnly`, `-PlatformOnly` | `--focus navigation`, `--navigation`, `--localization`, `--bug-report`, `--save-editor`, `--noclip`, `--updater`, `--platform` |
| Named groups | `-Groups retail,discovery` | `--groups retail,discovery` |
| What would run, without building or running | `-List` (with `-Full`, `-Focus` or `-Groups`) | `--list` |
| Workers (1 to 4, default 2) | `-Jobs 4` | `--jobs 4` |
| The test infrastructure itself | `-Focus test-infra` | `--focus test-infra` |
| Diagnostics of an unknown edition (log block, fingerprints, Bug Report without a game) | `-Focus edition-diagnostics -Jobs 4` | `--focus edition-diagnostics --jobs 4` |
| Settings and saves kept between separate processes, whole save and load cycles, failed writes, the Bug Report's storage lines (SK-RYHYQ5) | `-Focus persistence -Jobs 4` | `--focus persistence --jobs 4` |
| Infinite Ally Health against the original executable | `-Focus ally-health -Jobs 4` | `--focus ally-health --jobs 4` |
| Saving and loading: the crash of issue 4, whole saves, whole save and load cycles, and the saves a failed write keeps | `-Focus save-crash -Jobs 4` | `--focus save-crash --jobs 4` |
| The German text of issue 1 (needs `STONEKEEP_EDITIONS`) | `-Focus german-text -Jobs 4` | `--focus german-text --jobs 4` |
| The French edition: import from its CD, text, fonts, names, subtitles, voices, the first lesson, inventories, journal, every floor, saves and loads (`<folder>` holds the French CD or release, read only) | `-Focus french -OriginalReleases <folder> -Jobs 4` (`-WithLinux` runs both systems) | `--focus french --releases <folder> --jobs 4` |
| Which way creatures look while they walk (issue 5) | `-Focus npc-animation -Jobs 4` | `--focus npc-animation --jobs 4` |
| The journal (Tab): its state, the HUD over it, the files it reads each time it opens, and the original routines under Unicorn (bug reports SK-22U4S5, SK-3AHW7H, SK-JHNBLF) | `-Focus journal -Jobs 4` | `--focus journal --jobs 4` |
| Every line of every group on the terminal | `-Verbose` | `--verbose` |
| A full run without the Linux step | `-Full -SkipLinux` | (not applicable) |

`tools/test_groups.json` is the one list of groups for both platforms: each group names its CTest tests, Python modules or
command, the targets it needs, the lane it runs in and a nominal duration. Focus areas are lists of groups. The runners
configure and build only the targets the selected groups need (an incremental build), run the groups, and print for each
one `PASS`/`FAIL`/`SKIPPED`, its time and its test count, then the progress, the estimated end, the slowest groups and
the change against the previous run. Durations are kept in `build/test-history/timings.json` (median of the last eight
passes per platform, mode and group) and drive the estimates; a failed group's output is copied to
`build/test-history/failures/`. Every group has its own timeout (120 s per CTest test, longer only for the groups named
in the manifest) and the lanes are at most four, so one run never uses more than four workers.

`git diff --check` runs in every selection.

## Terminal output and logs

A run prints one compact area that is redrawn in place (a plain line per change when the output is redirected or `CI` is
set): the progress bar and percentage, the stage, the group running, the groups completed out of the total and the elapsed
time. Each group's output goes to its own log; only the result and, for a failure, the first assertions reach the terminal.

```text
Tests - logs: build\logs\validation\run_005
== WINDOWS
    PASS     python-edition-matrix
    FAILED   python-self-contained
   Running: Tests (01:00) - test-validation | Elapsed: 01:00
STONEKEEP VALIDATION FAILED
  Tests: FAIL (01:05) - exit code 1, 0x00000001
    python-self-contained: FAIL (00:02) - exit code 1, 0x00000001
    test-runner: PASS (00:25)
Test groups: 4 passed of 5
Passed: 4 | Failed: 1 | Crashed: 0 | Timed out: 0 | Skipped: 0 | Blocked: 0
```

`-Verbose` (`--verbose` on Linux) prints every line instead, in the order the groups finish:

```text
==> Running the core library: versions, catalogs, paths, text
    PASS (14 tests)
[3/10] 30% | core | Group 0:02 | Total 0:09 | ETA 0:41 | Finish 14:32
```

Each run has a numbered folder under `build/logs/validation/` (`run_001`, `run_002`, ...) with `validation.log`, one log per
group in `suites/`, `summary.txt` and `summary.json`; the newest run is also copied to `latest/`. The summary lists every
group with PASS, FAIL, CRASH, TIMEOUT, SKIPPED or BLOCKED, groups the repeated errors, keeps compiler and linker context and
masks values of variables named like a password, token or key. A group that was not built because its target failed to
build is `BLOCKED`, never run with a stale executable. Ctrl+C stops the running group's process tree and, for the Linux
step, only the processes of this run inside WSL; the summary then says `INTERRUPTED` and lists the groups that never started.

A group that exceeds its limit (four times its nominal duration, at least 300 s, or the limit the manifest names) is stopped
and counted as `TIMEOUT`. The limit is never raised to hide a timeout.

`-Full` and `-FullSequential` on Windows end with the Linux step: `bash tools/test.sh --full` (or `--full-sequential`) in the
WSL distribution `UbuntuBuild`, shared with the other projects, with the same worker count. `STONEKEEP_WSL_DISTRO` names another
distribution; no other one is probed. `tools/test.sh` enters `ub-run` itself (project `stonekeep`, configuration `test`), so the
step has a private temporary folder and is refused while another `test` run of this project is active. Without the distribution
the step is skipped with its reason, as with `-SkipLinux`. The Linux groups
appear in the report one by one. The default and focused runs are Windows only. `STONEKEEP_TEST_JOBS` sets the default worker
count, `STONEKEEP_TEST_ANIMATE=0` turns the animation off and `STONEKEEP_PROGRESS=0|1` forces the compact area off or on.

The only extra tools are those a developer needs to build the project anyway:

* Windows: MSYS2 CLANG64 toolchain, CMake and Ninja ([README](../README.md#building-it-yourself)), PowerShell 7.
* Linux: `UbuntuBuild`, provisioned once for all projects (`ub-doctor` checks it); the renderer and Worker tests also need
  `/opt/stonekeep-test`, which `UbuntuBuild` provisions on request (`provision-focal.sh --test-deps stonekeep`). On a separate
  Ubuntu 20.04 machine: `packaging/linux/ci-deps.sh` and `packaging/linux/test-deps.sh` ([LINUX.md](LINUX.md)).
* Python 3 with `pip install -r tools/requirements.txt` (`capstone`, `pefile`) for the Python groups that read the
  project's own tools. The runner stops with that command when they are missing.
* Node.js for the Worker (bug report) tests. Without it that group reports `SKIPPED` with its reason; it is never
  counted as passed.
* The pinned SoundFont, FluidSynth and Nuked-OPL3 are fetched by CMake at the first configure (network needed once).

## What the fixtures are

Nothing in the automatic suite reads a file of the game. The importer tests build, in a temporary folder:

* a test catalog (`STONEKEEP_VERSIONS_FILE`) that is appended to the built-in one and describes small synthetic releases
  with their own hashes; the production fingerprints stay enforced and are not touched. Synthetic stand-ins exist for GOG.com
  English (`t-gog`), the French and Brazilian Portuguese releases that carry their own `SK.EXE` (`t-fr`, `t-ptbr`),
  the retail CD (`t-retail`, `t-cd`), the CD without captions (`t-cd-nocaptions`, German GOG.com's shape) and the
  Russian repack (`t-repack`, the retail CD plus a marker file and Russian dubbing);
* ISO 9660 images, BIN/CUE pairs and ZIP archives written by `tests/disc_builder.h`, `tests/support/zip_fixture.h` and the
  official patch archive embedded in `tests/media_tests.cpp`;
* Inno Setup installers, GOG Galaxy parts with slices, installers that carry a CD image, and a CD image inside an installer
  on a BIN/CUE, written by `tests/inno_builder.h`;
* import-lock tests, which start the retail test executable again as a second process (`--import-paused`) that stops
  between the two renames of an import; the processes agree through files, never through timing, and one is killed to show
  that the lock and an interrupted import are settled by the next one;
* folders with upper- and lower-case names, incomplete installs, corrupt and truncated files, unknown executables and
  archives, which must be refused with the right message.

* `edition_diagnostics` (`tests/edition_diagnostics_tests.cpp`, `-Focus edition-diagnostics`): an executable no release
  uses in a folder, a CD folder, an ISO, a BIN/CUE and a ZIP (also an ISO inside one), a known executable with a
  different or missing `MASTER`/`GROUP24` and the same size with another hash, several executables and editions in one
  selection, truncated or foreign executable headers, cancellation, nothing in the source changed, the log's retention,
  and the Bug Report page's side: no game installed or another edition installed, the selected attempt, the privacy
  filter keeping the hashes and removing folders and names, the 64 KiB limit, nothing sent without the Send button.

The synthetic tests prove the importer's rules, the parsers and the refusals through the production code. They do **not**
prove that a real GOG.com, retail or repack release is accepted: the hashes of the real releases are in
`config/game_versions.ini` and are checked against real files only by the optional validation below.

## Optional validation with real files (never part of the suite)

These need a folder the developer names on the command line. Nothing looks for the files by itself, and no
runner, CI job, review step or package build starts them.

```powershell
.\tools\test.ps1 -EditionsRoot D:\path\to\editions        # imports every edition and runs the research checks on each
.\tools\test.ps1 -ResearchGame D:\path\to\prepared-game   # the same checks on one prepared game
.\tools\test.ps1 -SceneCaptures <folder> -AudioBlocks <folder> -EditionsRoot <folder>
.\tools\test.ps1 -EditionsRoot D:\path\to\editions -EditionsOnly German,French   # only the sources whose id holds a text
```

```bash
bash tools/test.sh --editions /path/to/editions
bash tools/test.sh --research-game /path/to/prepared-game
bash tools/test.sh --editions /path/to/editions --editions-only German
```

The progress area counts the sources. `-Jobs 2` or more (`--jobs`) runs two checks of one import at once; the checks that
measure time run alone. A partial run writes `editions_*_partial*.json` and leaves the full results as they were.

On Linux a full matrix read from a Windows drive (`/mnt/...`) takes hours, because every source searched inside the folder
reads most of it through WSL. It is stopped after 5 h; each import and check keeps its own limit.

From PowerShell, pass the arguments straight to the script. Inside `bash -c "..."` PowerShell expands `$name` before Bash
sees it:

```powershell
wsl.exe -d UbuntuBuild --cd /mnt/s/path/to/repository --exec bash tools/test.sh --focus journal --jobs 4
```

The checks are the entries of `research` in `tools/test_groups.json`: speech, SOS host, text, updater, waypoints, objectives,
No Clip, campaign, movies and cheats with the original `SK.EXE` (Unicorn emulation, memory captures, maps, scripts, videos,
audio). They need the research Python environment (`unicorn`, `pillow`, `capstone`, `pefile`; `packaging/linux/test-deps.sh`
on Linux). `melee_flow` needs the code generated from the original executable (`src/recomp/gen/`), so it is a research
test as well. Editions whose files are identical (same manifest) are validated once and the other rows reuse the result;
the report says `taken from identical rows`, and a check is reused only for the same edition, manifest, test version and
executable.

### Real-data groups (`ally-health`, `save-crash`, `persistence`, `npc-animation`, `german-text`, `french`)

A group marked `real_data` in `tools/test_groups.json` reads the original `SK.EXE` (`game/prepared/<edition>`, or
`STONEKEEP_CODE_EXE`; read only, never started) and is selected only by a focus other than the default or by name: the default
focus and `-Full` do not run it, except the groups of the French release marked `default_when_available`, which they run when
that release is there and report SKIPPED when it is not. Every variable that hands game data to a test is still removed but that one and
`STONEKEEP_EDITIONS`, which names the folder of the original releases for `german-text` and `french`. `save_load_flow` also reads
the game data of every prepared edition and copies the saves in `user/saves` to its temporary folder. `ally-health` holds
the Infinite Ally Health checks next to the groups that already cover its settings, launcher page, F10 menu and translations
(`infinite_health`, `core`, `present`, `launcher`, `l10n`, `save_editor`, `python-contracts`):

- `python-ally-health` (`tests/test_ally_health.py`, the Python with `unicorn` and `capstone`, 24 checks): the damage routine
  `0x4367A0` of the original executable under Unicorn on the clean image, with its callees replaced by recording stubs. It
  pins the callers of the routine and of the generic hit and party-damage routines, the stores to the party health word,
  Farli, Karzak, Dombur, Skuz, Enigma, Sparkle and Wahooka in slots 1 to 3, normal and lethal hits, the limits of the 16-bit
  health, an item that cancels the hit, a dead companion, empty slots, invalid records and slots outside the party. It also
  regenerates `tests/ally_health_cases.txt` in memory and fails when the committed table differs
  (`python -B tests/test_ally_health.py --write-cases` rewrites it).
- `ally_flow` (`tests/ally_flow_tests.cpp`, CTest, needs the generated recompilation): `sub_004367A0_lifted` copied unchanged
  by `tools/extract_lifted.py` runs with the real `sk_apply_damage` against every row of that table: health left, leaves reached
  in order, every guest byte changed, the caller's registers and stack, and the counters of absorbed hits. The same table
  drives consecutive hits, switching the cheats during play, recruiting and removing companions and a companion dead before
  the cheat is switched on.

`french` holds the checks of the French edition (issue 6) next to `retail`, `discovery`, `edition_diagnostics`, `inventory`,
`journal_flow`, `save_flow`, `save_load_flow`, `persistence`, `l10n`, `storage`, `core`, `launcher` and `python-contracts`:

- `french_campaign` (`tests/save_load_flow_tests.cpp --french`, CTest, needs the generated recompilation): the product's own
  discovery and importer bring the French CD folder into a temporary folder, selected both by its folder and by its `INSTALL.EXE`,
  and a whole GOG installation is recognized as such; the SHA-256 of every file of the source is compared before and after.
  The recompiled program then plays that import in separate processes, with the game's own text setup (`src/runtime/text_setup.cpp`):
  first start, first lesson, Classic and Modern Inventory and the switch between them, closing Modern Inventory by key and
  by gamepad without opening the journal, the journal, every floor and the stairs between them, and saves and loads.
- `french_resources` (`tests/l10n_tests.cpp --french`): the release's item names, subtitles, voices index and the caption
  glyph of every character its dialogue uses.
- `french_speech` (`tests/speech_tests.cpp --french` and `tests/sos_host_tests.cpp --french`): the French voices are found,
  read, decoded and mixed by the game's speech and SOS hosts into memory; no audio device is opened.
- `french_text`, `french_text_release` (`tests/french_text_tests.cpp`) and `python-french-text` (`tests/test_french_text.py`,
  the Python with `unicorn` and `capstone`): the corrected book text and fonts, on made-up files, on the release's files, and
  drawn by the 1.2 executable and the French one.

`-OriginalReleases` (`--releases`) sets `STONEKEEP_EDITIONS`; without it the groups use `game/prepared/gog-fr` when it exists.
Without either they are BLOCKED in `french` or by name, and SKIPPED in the default focus and `-Full`, never a pass. The focus
also runs the German text groups, which share the text setup and need the German release under the same folder.

The default focus also runs `french_text` and `product_compile`, which compiles the game's and the launcher's `main.cpp` as
objects without linking or running them.

What these groups cannot show: that the player's own 1995 CD is byte for byte the CD files read here beyond the fingerprints
it reported (`SK.EXE` and code SHA-256, file count and size, voices entries, first voice line), and anything seen or heard,
since screen, window, sound device and controller are stand-ins.

`npc-animation` holds the checks of the side creatures look to (issue 5) next to `gfx_scene`, `sprite_code`, `inventory` and
`python-contracts`:

- `python-npc-animation` (`tests/test_npc_animation.py`, the Python with `unicorn` and `capstone`, 13 checks): the original step
  (`0x465AE0`), pose (`0x465770`), frame choice (`0x4200C0`), drawing (`0x4201E0`) and blitter (`0x419DB0`) under Unicorn, with a
  made-up creature and with the frame tables and sprites of the installed game (ants, Shargas and the other types that have them;
  read only, nothing is copied). It also regenerates `tests/npc_animation_cases.txt` in memory and fails when the committed table
  differs (`python -B tests/test_npc_animation.py --write-cases` rewrites it). The table holds the made-up creature only.
- `npc_animation_flow` (`tests/npc_animation_tests.cpp`, CTest, needs the generated recompilation): the recompiled drawing, from
  the creature's record to the generated blit code, with the real `gfx_trace.c`. For every row of the table the Original
  framebuffer and the Enhanced composition (on the CPU, `gs_raster`) are the original executable's picture. The copied
  routines are closed over every indirect call, tail jump and jump table (`extract_lifted.py --close`, `tests/test_extract_lifted.py`),
  resolved by a binary search like the game's dispatch, and a target nothing resolves ends the test at once with its address. `tests/test_extract_lifted.py` also runs every `extract_lifted.py` command of
  `CMakeLists.txt` in a temporary folder and checks that each writes the output its `add_custom_command` declares.
- `npc_animation` (the same file without the recompilation, part of the self-contained suite): the same comparison of the
  Enhanced composition with a stand-in for the blitter. Both also check walks, retreats, turns, every view, and pictures shown
  many times or skipped.

`save-crash` holds the checks of the crash while saving (issue 4) next to `save_click`, `dos32_files`, `save_redirect`, `storage`,
`save_editor`, `present`, `crash_guard` and `python-contracts`. The focus generates `src/recomp/gen` again by itself when
`tools/run_lift.py` or the lifter is newer than it (`python tools/test_groups.py lift`, read only on the original `SK.EXE`), then
builds the test targets, so no separate build is needed. The checks, by what they run:

- `python-save-crash` (`tests/test_save_crash.py`, the Python with `unicorn` and `capstone`, 22 checks), the original executable
  under Unicorn: one pass of the Save screen (`0x40A080`). Enter and a click on a row in the same pass end with the registers of
  the report; the same pass with the port's answer ends like a click outside the rows. The game's own save routine (`0x408CEE`)
  writes real files in a temporary folder: names in the code pages of the English and German releases, slots, repeated saves, a full
  disk and a folder that cannot be written. With the game's own C library on int 21h, a file cut short at its close is still taken
  for a save, and every such fault is counted. The game's own slot reader (`0x408EFF`) then reads back the names and thumbnails of
  what the game saved, across consecutive saves and overwrites, without touching another slot. The game's C library opens every file
  for writing before it creates it: the checks pin those eight misses of a whole save, that they are not failures, and that counting
  them refuses the save. This is a model of the game's file calls (int 21h answered by Python), not `dos32.c`; a check ties its
  counting to the source of `dos32.c`. `test_unicorn.SeparationTests` runs here too: Unicorn stays out of the game's build files.
- `save_flow` (`tests/save_flow_tests.cpp`, CTest, needs the generated recompilation): the whole path in one program. The recompiled
  Save screen, save routine and C library (copied with `extract_lifted.py --follow`) run on the real `dos32.c`, redirect, save hook
  and `save_guard.cpp`, from the Enter key to the files of the slot, in a temporary folder: empty, overwritten and last slots, a click
  that picks a row, saves of earlier versions, every write and every close of a save failing in turn, a program that ends during a
  save, and the names read back by the game's slot reader in another session; in folders with spaces and Unicode names. Sound,
  drawing, the mouse, memory and the current floor's file are stand-ins, and a routine outside the save ends the test with its address.
- `save_load_flow` (`tests/save_load_flow_tests.cpp`, CTest, needs the generated recompilation and an edition in `game/prepared`; also in
  the `persistence` focus): whole save and load cycles. Each session is a process of its own that runs the recompiled program from its
  entry point (menus, Save and Load screens, floor loader, main loop) on the prepared data, read only, with the real `dos32.c`,
  redirect, save hook and `save_guard.cpp`. It compares, before the save and after the load in another process: level, position,
  facing, party records (health, attributes, skills), companions, items and quantities, hand and backpack, equipment, keyrings, runes,
  journal, campaign events, creatures, map cells and level objects; then the party walks. Cases: new and overwritten slots, every floor,
  a campaign on floor 12 in four slots of an earlier version, saved over and saved anew (SK-XWQ7R8), four kinds of folder names, saves
  written straight into the slot (0.1.0 and 0.1.1) and refused (0.1.2), a program that ends during a save, missing, cut and wrong files,
  slots and editions side by side, and copies of the saves in `user/saves`, when there are any.
  A session that has not ended after 30 s fails. In WSL, prepared data on a Windows drive is copied to the test's temporary folder
  first (about 580 MB per edition), because the file lookups of a session take longer than that limit through the drive's mount.
  Values made wrong on purpose, in memory and in the files, must each be reported by name.
  Stand-ins: the mouse, sound, movies, the dungeon picture, the question box (it answers No), the frame limiter and the creatures' own
  turns. The heap addresses in the records, given anew by every run, are left out of the comparison. An address nothing resolves ends
  the test at once.
- `save_click_flow` (`tests/save_click_tests.cpp`, CTest, needs the generated recompilation): the recompiled `0x408219` with the
  real override from `menu_state.c`, against the routine without it.
- `save_click` (the same file without the recompilation): the real `sk_menu_save_slot` around the real `save_guard.cpp` and
  real files, with the game's routine replaced by a stand-in that writes the files the game writes: a new save, replaced and
  consecutive saves, a write the host counted as failed, the game's own failure, a slot that cannot be swapped, and the files read
  back; another slot and another edition stay as they were.
- `storage` (`tests/storage_tests.cpp`, the real `save_guard.cpp`): the swap with a fault at every step, once and as if the program
  had ended there; every pair of faults in one save (a swap and the rollback that follows it); a recovery interrupted at every
  step from every state a save leaves, run again and again; incomplete files; slots, editions and case-different folders.
- `dos32_files` (`dos32.c` itself, CTest): int 21h on real files with a write or a close of the host that fails, a short write and
  a full disk, each counted and named; a file that is missing when it is opened for writing is not a failure, a failed create is.
  Also every file call in roots named with spaces, Portuguese, German, Cyrillic, Chinese and emoji characters, a name that is not
  valid UTF-8 (refused on Windows, byte for byte on Linux) and a path past every limit; the host side is checked with the
  platform's own wide calls.
- `save_redirect` (CTest, `dos32.c` with the real redirect of the player's files): every operation with a path that fits, at the limit and
  past it, in a plain and a Unicode folder; changes that do not fit fail and leave the originals alone, reads and searches fall back, and the
  failure is logged once per report limit. No path of that length is created.

The Save screen has one way to confirm: the Enter key. A mouse click only picks the row, and a controller confirms with the button
mapped to Enter, so the three reach the same routine.

What no check runs: combat, the creatures' turns, drawing and sound around a save, and the programs of the earlier releases, whose way of
writing is reproduced. Companions, items and values are put in place through the game's routines and records, not won by playing. The German release plays the same recompiled `SK.EXE` as the others (one fingerprint), so its saves differ from the
English ones only in their text and in the case of its folders, which the checks above cover; no German folder is used.

`german-text` holds the checks of the German book text (issue 1) next to `l10n`, `present`, `core`, `storage`, `inventory`
and `python-contracts`. Set `STONEKEEP_EDITIONS` to a folder with the original German release (its `CD/DATA/GROUP24` and
`CD/DATA/SK.EXE`, read only):

- `german_text` (`tests/german_text_tests.cpp`, CTest, no game data): the real `german_text.cpp` on a script and fonts made by the
  test: every character, one conversion each, commands, names and pictures, both fonts, damaged and already converted files, and an
  edition imported before, whose files and saves stay byte for byte the same.
- `python-german-text` (`tests/test_german_text.py`, the Python with `unicorn` and `capstone`, 14 checks): the font loader, script reader and
  glyph placement of the 1.2 executable on the release's resources, with the German 1.1 executable as the reference. "Zur" and
  the stray "n" appear before the correction; after it every menu and text leaves the same pixels in the same places as
  the German program, the texts that program drew wrong being checked by their words. The correction here is a second
  implementation in `tools/german_text.py`.
- `german_text_release` (the same test program as `german_text`, CTest): what `german_text.cpp` makes of the release has the SHA-256 of the
  files proved by `python-german-text`, also when German is composed over an installation.

`present` checks "Zurück" in the HD menus. The running game is started by none of them.

A real-data group whose requirement is missing (no generated recompilation, no original `SK.EXE`, no German release, no Python with Unicorn) is
`BLOCKED`, never `PASS` or `SKIPPED`, and the run ends `INCOMPLETE` with exit code 2; an essential Python group that skips any
check ends with exit code 3 for the same reason. The report counts `PASS`, `FAIL`, `SKIPPED` and `BLOCKED` separately.

A run with real files documents what the developer's files proved on that day. A synthetic run says nothing about them,
and the other way round.

## What the suite does not cover

For dialogue subtitles, regenerate the lifted code with `-ForceLift` on Windows or `--force-lift` on Linux
when upgrading from a build without the caption hooks. In Thera's opening dialogue, switch between Original
and Enhanced with F10. Check the red speaker name, pale text, shaded background, two lines and the second
page without a name. Advance a page, end the line and check for leftover letters. Repeat with accented
text and check that changing the graphics filter leaves the vector strokes intact.

The `present` group checks the game menu layouts in all four text languages, vector drawing with synthetic frames
and cursor matching, size and tip alignment. For a visual check, open the start menu and switch between
**Original** and **Enhanced** in **F10 > Graphics > Renderer**. Repeat in the in-game menu, Options, Save,
Load and both confirmation dialogs. Check that the 12.5% smaller Enhanced pointer still clicks at its tip
on button edges. Check the gold selection, changing numbers, occupied slots and the return to the dungeon.
Check Letterbox, Stretch and integer scaling. The HD interface was checked by hand on Windows; the same check on Linux and the Steam Deck is still pending.

The `storage` group checks preview replacement, slot identity, file bounds and fallback with synthetic saves.
Regenerate the lifted sources with `-ForceLift` on Windows or `--force-lift` on Linux when updating from a build
without the save menu hooks.
For the in-game check, enter Save from an Enhanced dungeon scene and use an empty test slot. Type a name with
spaces, move the caret, save and reopen Load after restarting. Check the preview against the scene before opening
the menu. Scroll quickly in both directions past the last occupied slot in Save and Load. Check that each
name moves with its preview and neither briefly reappears in an empty row. Switch renderers and repeat.
Cancel an edit, then overwrite the test slot from a different
view. Only a completed save should change the preview. An older save should still show its original thumbnail
and a high-resolution name.

Repeat with Original selected before opening Save. Switch to Enhanced while editing and back to Original
before confirming. Check each character and backspace, then switch to Enhanced on Game Saved and check
the rows behind the message. Reopen Load and check that the new preview survives a restart. Move between
Options, Save, Load and the main menu and watch for any frame of original artwork during the transition.
The `gfx_scene` group checks the off-screen preview against a synthetic scene and a separate screen cursor.

The `opl` group checks the Original FM music with synthetic banks, never the game's: bank validation, the HMI fmmidi3
driver's register writes, allocation, bend, sustain and drums, the SOS track routing, rendering on Nuked-OPL3 (pitch,
pan, volume, fades, no stuck notes) and a switch between FluidSynth and OPL3 that keeps the song state. `-Focus music`
runs it with `synth`, `audio`, `sos_host`, `present` and `launcher`. By hand: start a game with Original FM on and off,
switch it in F10 during a song, pause and resume, change the music volume, and check the log's `music:` lines for the
selected and effective synthesizer.

The game, the launcher, the renderers on real hardware, the sound, controllers and gameplay are tested by hand. The
Linux build has been exercised by the headless tests only. Real-release compatibility is covered only by the optional
validation above.
