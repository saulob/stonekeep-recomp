# Reverse-engineering and differential tools

Development-only, headless Python tools. They read the installed game and Alt+F8 captures, run isolated original
functions under Unicorn and compare them with the lifted C. The game never loads Unicorn, and `SK.EXE` is never
started as a program. Unicorn is GPL (see `NOTICE`): keep it and these tools out of anything that is shipped.

Exported maps, reports and builds contain game data. Write them outside the repository.

## Install

The tools have their own Python environment in `build/research-venv` (ignored by Git, kept by `build.ps1 -Clean`).
Setup creates it if it is missing and installs the pinned `tools/unicorn/requirements.txt` with its own pip; global
and user packages are not touched, and running it again changes nothing.

```powershell
.\tools\setup.ps1 -Research
$py = 'build\research-venv\Scripts\python.exe'
```

```bash
python3 -I -B tools/unicorn/setup_env.py
py=build/research-venv/bin/python
```

`-ResearchVenv <folder>` (`--venv`) puts it elsewhere. Only an empty folder, a new one or an existing environment is
accepted, and inside the repository only the default. Debian and Ubuntu need the `python3-venv` package. Setup and
tests have run on Windows 11 and on Ubuntu 24.04 under WSL.

Every command below uses `$py` from the repository root, in PowerShell syntax; on Linux write `"$py"` and `/` paths.

| File | Role |
| --- | --- |
| `tools/unicorn/emu_core.py` | Game-independent engine: regions, limits, traces, stubs, structured results |
| `tools/unicorn/setup_env.py` | Creates and updates the research environment |
| `tools/unicorn/sk_emu.py` | Stonekeep target: LE loader, fingerprint, snapshots, navigation probes |
| `tools/unicorn/sk_diff.py`, `lifted_host.c` | Original instructions against the lifted C |
| `tools/unicorn/sk_sprites.py` | Captured blits through the original run-time generated drawing code |
| `tools/sk_maps.py` | Level decoder and exporter (no Unicorn needed) |

## Run one function

Arguments follow the Watcom register convention: `eax`, `edx`, `ebx`, `ecx`, then the stack.

```powershell
& $py -B tools\unicorn\sk_emu.py call 0x46EFE5 --reg eax=0x0E000000 --poke 0x0E000000=4C4556454C30312E4D415A00
```

`0x0E000000` is a scratch region. `--stop ADDRESS` ends the run before that instruction.

Every run ends in one of: `returned`, `stopped`, `instruction_limit`, `block_limit`, `timeout`, `memory_limit`,
`invalid_access`, `unknown_external`, `unsupported_instruction`, `stub_error`. Only the first two are complete.

Every limit must be positive (`emu_core.Limits`; Unicorn would read zero as unlimited). `--max-instructions` is
Unicorn's own count, enforced per executed instruction, each repeated string step included. `--max-blocks` bounds
entered translation blocks and `--timeout-ms` wall time. Mapped guest memory and distinct written bytes are bounded
too. The reported `block_instructions` adds a whole block when it is entered, so it is not an executed count and can
exceed the instruction limit.

## Load a snapshot

`--snapshot` takes an Alt+F8 `scene_capture_N` folder or its `memory.bin`. The dump holds guest memory below
`0x06000000` without all-zero pages. Image pages are overlaid, other pages are mapped only when the code touches
them. `patched_code_pages` lists code pages that differ from the file.

A dump has no registers, stack pointer, flags, segment registers or return address, so supply the function's
arguments yourself. It is the state at the end of the capture, not at the entry of any particular call.

## Investigate memory accesses

```powershell
& $py -B tools\unicorn\sk_emu.py call 0x42C0D9 --snapshot $capture --reg eax=21 --reg edx=7 `
  --watch-read 0x4ECD0D:4 --watch-write 0x69C000:0x1000 --blocks --out $env:TEMP\call.json
```

The result lists accesses with their `pc`, changed bytes against the initial state, calls, demand-mapped pages and
stubs. `--instructions` adds a per-instruction listing; logs are capped and set `truncated` when they overflow.

## Stubs

`Machine.stub(address, name, handler, why)` replaces a function. `why` must state how its behaviour is known; it is
exported with every result, which then reports `depends_on_stubs`. Do not stub something only to let a run finish.

## Differential comparison

```powershell
& $py -B tools\unicorn\sk_diff.py --snapshot $capture --out $env:TEMP\diff.json
```

Needs `src/recomp/gen` and clang or gcc (`CC`). Only the selected functions and their callees are compiled, in a
temporary folder. The contract is `eax`, `ebx`, `esi`, `edi`, `ebp`, `esp` and every byte written outside the stack;
`ecx`, `edx` and flags are reported separately. Functions replaced by hand-written overrides are refused. To compare
other functions, build `Case(function, arguments, pokes)` lists and pass them to `differential()`.

PCRecomp's randomized `tools/lift/difftest.py` (upstream, not vendored here) also works on a PE written by
`le_parse.py --pe`; it needs `-D CS_BASE=0` with this project's generated code. It stubs callees.

## Sprite blits

```powershell
& $py -B tools\unicorn\sk_sprites.py $capture --out $env:TEMP\sprites.json
```

The original blitter generates x86 from its templates and runs it; pixels and the store sequence are compared with
what the recompiled build recorded. `SKBLIT04` keeps only the clipped `width * height` source bytes, which can be
shorter than the run-length stream. Blits are therefore counted separately when the captured input is complete, and
only those decide the exit code.

## Navigation and maps

```powershell
& $py -B tools\unicorn\sk_emu.py shift-f8 $capture
& $py -B tools\unicorn\sk_emu.py maze-check --snapshot $capture
& $py -B tools\unicorn\sk_emu.py navigation --snapshot $capture --goal 3,16 --out $env:TEMP\nav
& $py -B tools\sk_maps.py --out $env:TEMP\maps --level 15
& $py -B tools\sk_maps.py --out $env:TEMP\maps --snapshot $capture --explored-only
& $py -B tools\sk_maps.py --out $env:TEMP\maps --save "<install>\savegame\level01a.SAV" --level-of 15
```

Each export is `.json`, `.txt` and `.png`. The origin is top left, x grows east, y south; directions are
0 north, 1 west, 2 south, 3 east.

### What the game keeps

| Item | Where |
| --- | --- |
| Player x, y, direction, floor | words `0x69C69A`, `0x69C698`, `0x69C6AE`, `0x69C6A0` |
| Turn in progress, frame | words `0x69C40A` (+2 left, -2 right; kept after the turn), `0x69C448` (1-7, 0 at rest); the new direction is stored before the frame word is cleared (`0x472899`) |
| Step frame | word `0x69C40E` (7 at rest); a forward step stores the position after its frames (`0x4726E3`) |
| Map height, width | words `0x69C4F2`, `0x69C4F4` |
| Cell grid | pointer `0x4ECD0D`; 21 bytes a cell, row major |
| Cell | `+0` flags (bit 0 visited, set when the player leaves the cell; `0x10` outside the walkable maze: padding and solid areas), `+2` walls, `+3` four side features (-100 none), `+7` behaviour code, `+0x0D` first floor item (-1 none), `+0x11` first object |
| Items | 2000 records of 0x2F bytes at `0x67E2E0`: word 0 type, word +6 y and +8 x of an item lying on a cell (-1 otherwise), +0x16 and +0x18 its links in a list; a cell's floor items and the backpack follow +0x18 |
| Walls | low nibble blocks: N 8, W 2, S 4, E 1; the high nibble bit above it marks a door side |
| Behaviour code | index into the native callback table `0x4EF16A`; `eax` is the phase |
| Floor change | `0x492BA6(y, x, direction, floor)` |
| Objects | array `0x695210`, stride `0x30` |
| Movies | `0x46A560(index)` plays entry `index` of the table at `0x4E542C` (0x20 bytes each: high and low resolution names); 2 is `failh.mve`/`faill.mve` |
| Journal map | `savegame\bmap.dat`; visited cells are also in `<level>.SAV` |

Limits of the navigation probes: a wall bit is only one condition of a step (objects, creatures and cell scripts can
refuse it); a callback that reaches a DOS service is reported as undetermined; no secret passage or hidden room rule
has been established, so routes prefer visited cells and leave them only when no route through them exists.

### Floor changes

Stairways are cell callbacks that call `0x42CFEE`, the floor change helper, with the destination floor, cell and facing.
Each level's init sets the cell codes. Running each init under Unicorn on the MAZ grid, then each callback with the
party standing on its cell and facing each way, gives the 49 stairways in `src/runtime/objective_policy.c`. For 47 of
them the arrival cell is proven. For two, the arrival is not determined because the callback reaches a DOS service:
level05a (2, 10) west and level05b (5, 30) south. `0x492BA6` and its twelve callers (teleports, pits and the final
floors) are not decoded. No objective relies on them.

Floors use the game's own index (word `0x69C6A0`). Index 15 is `level01a`, the entrance. The level name table is at
`0x4E5D44`, 9 bytes per name.

A floor change stores the floor word before the new floor's grid. level01a and level01 are both 29 × 26 and share the
grid buffer, so for some retraces the word says 1 over the entrance's cells. Log 091 shows it: "level 1 loaded, 15 of 124
open cells visited" is exactly that session's `level01a.SAV` (124 open, 15 visited), while level01 has 318 open cells. The
navigation source therefore treats a scan in which more than a quarter of the cells changed their walls, or left or
joined the maze, as a new map of the same floor (`rewritten`). A door changes one or two cells.

The item table holds the current floor's items and the party's only. In the level01a capture its 49 live records are
the 11 MAZ floor items, the 8 items its creatures carry and the party's; no other floor's MAZ item is in it. Every floor
item heads or follows in its cell's list, and its record's cell matches.

### Objectives

The game has no objective table, flag or journal field. The objectives in `objective_policy.c` are our own, built from
the game's data. Each one is done when one of these holds:

- **An item is held.** `0x45B0D8` (`party_has`, type in `eax`) checks, in this order:
  - the hand item (word `0x69C6A8`, -5 for none);
  - the backpack list (head word `0x69C69C`, next item at +0x18, -4 ends it);
  - for each present party member (`0x69A1E0` + i × 0x4CF, word 0 -1 when absent): the hands at +0x63 and +0x65, and
    the worn slots at +0x33 to +0x39.

  Items are records of 0x2F bytes at `0x67E2E0`, with the type at word 0. In the hand or the backpack, a keyring (type
  175) also holds key types 153 to 174, tested by `0x417D8D`:
  - types below 169: the mask word at `0x4ECA8B` + 2 × type, ANDed with the keyring's word +0x2B;
  - types 169 and up: `0x4ECA6B` + 2 × type and word +0x2D.

  `src/runtime/objectives.c` ports this, including the 16-bit compares and the wrapped item addresses.
  `tools/unicorn/party_has_cases.py` records the original's answers so the port can be checked against them.
- **A floor was reached.** Reaching a floor is the party standing on it, or `savegame\<name>.SAV` existing. The game
  writes that file when the party leaves the floor. It deletes all of them in three places:
  - at start-up (around `0x434BF5`, with the root `SAVEGAME\*.SAV` and `VOICESHD`);
  - in a new game (`0x44CD3A` from `0x44CDA9`, reached from `0x45D66D`);
  - in a load (`0x44CE7A`, which then copies the slot's files);
  - `0x49A319` also calls `0x44CD3A`; what reaches it is unknown.

  The files therefore describe the current campaign only. They are only read.

A floor change that matches a proven stairway, with only the floor just left newly saved, counts as play. Anything else
is treated as a load or a new game, and so are fewer visited marks on the same floor or a change in the saved files.
After one of those, progress is rebuilt from the game's state without notices.

Where things are:
- MAZ placements, checked by `tests/objectives_retail.py`:
  - level01: satu (14, 13);
  - level02: RC01 (11, 14);
  - level03: CYLN (3, 16) and (14, 30), STAT (23, 21);
  - level04a: venu in a chest (18, 28);
  - level06a: FETH (27, 27);
  - level07: KY18 (2, 7);
  - level08: nept (15, 26);
  - level09: merc (31, 3);
  - level10b: uran (19, 4);
  - level13b: CRES (14, 5), CROS (4, 12);
  - level13c: CIRC (1, 5);
  - level13d: eart and plut carried by a creature (5, 10).
- The journal (DIARY, 41) is created by level01's init: `0x44E084` calls `0x423A6C(eax -1, edx 41, ebx 5, ecx 10, push 3)`.
  Run under Unicorn on a capture, it fills a free record with type 41, y 5 and x 10, and writes the record's index into
  cell (10, 5) +0x0D. Its open neighbours are (10, 4) and (11, 5).
- How the MAZ holds the items asked for (`tests/objectives_retail.py`): on the floor (RC01, CYLN, FETH, uran, CRES, CROS,
  CIRC), in a container (venu, a chest at (18, 28)), carried by a creature that starts on the cell (satu, STAT, FETH,
  KY18, nept, merc, eart, plut). The table marks each place so (`FLOOR`, `CREATED`, `CHEST`, `CARRIER`).
- The game gives these items to the party through `0x46D8A0` (owner -1, y -2):
  - ANKH (`0x447D5F`);
  - jupi, type 0xB6 = 182 (`0x45880D`);
  - KY18 (`0x4535FF`).

  OBJTYPE.DEF types: 180 eart, 181 mars, 182 jupi.

Not established:
- where mars is, and what triggers the jupi and ANKH gifts;
- the Faerie, Pits, Gate, Palace and final transitions;
- switches and puzzles (drains, pedestals, the relic gate);
- generic door locks;
- where creatures are now (the MAZ gives only their starting cells).

Objectives that depend on these are marked partial or unknown in the table. No objective needs optional content, and
none is completed by standing near something.

Where an objective's items are now is read from the item table (`ob_locate`), on the guest thread every fourth read of
what the party holds, and at once when the objective, the map or the party's items change. Only the types the party
lacks are looked for, and an item counts as lying on a cell only when that cell's list holds it:
- lying on cells of this floor: the goal is beside those cells, wherever the item was dropped;
- on this floor but on no cell: only a container's or a carrier's place can hold it;
- not on this floor: no goal ("not created yet, or taken elsewhere"); a missing item is never shown as there.

The presenter works the goal out again whenever the objective, the map, the cells or that result change, so an unknown
goal is never kept past one of them. The log names the reason when there is no goal.

### Routes

The route (`src/runtime/route.c`) is a breadth-first search over the snapshot, to the nearest of the objective's goal
cells. A step needs both cells walkable and no wall on either side of the edge (walls are not always mirrored).

A closed door is used in the second tier when either of these holds:
- the party saw it open since the floor loaded;
- neither of its cells has a behaviour code.

Only the first is proof. Over every floor's closed doors, with the codes its init sets, the Unicorn door probes (the
cell's callback asked whether the door may open) gave: no code, 67 open and 265 undetermined; with a code, 76 open, 6 refused and 46 undetermined. No
script by a door therefore does not prove it unlocked. A route through a door never seen open is conditional: its steps
are marked `ROUTE_STEP_UNPROVEN`, the log says "conditional route", and the panel adds "a door may be locked". A door with
a code by it may be locked and is used only in the last tier.

The search tries five tiers, in order, and stops at the first that reaches a goal:
1. explored cells, through open passages only (a cell with a behaviour code only as the goal);
2. explored cells, adding doors that open and cells with a behaviour code;
3. any cell, through open passages only;
4. any cell, adding doors that open and cells with a behaviour code;
5. any cell, adding doors that may be locked.

Reveal Full Map only changes what is drawn: the minimap and the panel stop drawing a route at the first cell they do
not show.

A goal for an item, container or creature is a cell beside it, facing it, never its own cell. A goal for a stairway is
its stand cell. The tool never writes the game's memory, opens doors or runs scripts.

## Tests

```powershell
$env:STONEKEEP_SCENE_CAPTURES = "$env:LOCALAPPDATA\Stonekeep Recompiled\logs"
& $py -B -m unittest tests.test_unicorn
```

`STONEKEEP_GAME` overrides the installed folder. Tests that need the game, captures or a compiler are skipped
without them. The CTest `waypoint_floors` checks the runtime's routes on level02 and level05b decoded from the
installed game, in a temporary folder of its own. `objectives_progression` replays log 091 on level01a and level01 built
from the installed game (new game, the stairway, the floor word over the entrance's grid, level01's grid in the same
buffer, routes from (3, 23), (3, 24) and (5, 24), the journal taken), then evaluates every objective from each proven
arrival on its stage's floor and its own, against a route search of its own. `objectives_retail` checks the objective table against the game's
files (with this venv it also reads SK.EXE's level names). To check the party_has port against the original:

```powershell
& $py -B tools\unicorn\party_has_cases.py $env:TEMP\party_has.bin
$env:STONEKEEP_PARTY_CASES = "$env:TEMP\party_has.bin"; .\build\cmake\tests\stonekeep_objective_tests.exe
```

## Another project

`emu_core.py` imports only Unicorn and Capstone. A target supplies the mapped image (`map`), captured pages
(`authorise`), segment selectors if the code loads them (`flat_segments`), proven stubs and a stack top, as
`sk_emu.Stonekeep` does. `lifted_host.c` works with any PCRecomp `recomp32` output; `sk_diff.py` carries the
title-specific case list and register convention.
