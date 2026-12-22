# Reverse-engineering and differential tools

Development-only, headless Python tools. They read the installed game and Alt+F8 captures, run isolated original
functions under Unicorn and compare them with the lifted C. The game never loads Unicorn, and `SK.EXE` is never
started as a program. Unicorn is GPL (see `NOTICE`): keep it and these tools out of anything that is shipped.

Exported maps, reports and builds contain game data. Write them outside the repository.

## Install

The tools have their own Python environment in `build/research-venv` (ignored by Git, kept by `tools/build.ps1 -Clean`).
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

`--snapshot` takes an Alt+F8 capture folder (`stonekeep_NNN\scene_capture_K`, or `scene_capture_N` from an older version) or its `memory.bin`. The dump holds guest memory below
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

Descriptor word `+0x2C` is the mirror, and the blitter (`0x418EA0`, `0x418C40`, through `0x60A100`) only tests it against zero.
Creatures pass `0xFFFF8000`: the frame choice `0x4200C0` gives bit `0x8000`, which `0x4201E0` sign-extends. The other wrappers
pass 1. A sprite drawn narrower than its source is mirrored by its screen columns, any other by its source columns.

A creature's side is its facing minus the view, modulo 4 (0 away, 1 moving left, 2 toward, 3 moving right). Most types have
art for the left only and mirror it for 3; some have a single view or rows of their own. `tests/test_npc_animation.py` runs
the whole chain.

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
level05a (2, 10) west and level05b (5, 30) south. The campaign also follows decoded calls to `0x492BA6` and
other native transition helpers for the pits, palace mirrors and final portal.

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

The game has no objective table. The objectives in `objective_policy.c` are our own, built from the game's data. Each one
is done when one of these holds:

- **The diary was picked up.** The diary (type 41) is never held. Taking it from the floor runs the case at `0x4239B8` of
  the floor-item click handler: it sets the word `0x69C6AC` to 1, calls the cell's item callbacks (`0x46E650`), and frees
  the item's record with `0x46D9E0` (type -1, the item count `0x69C584` down by one), after taking it off its cell's list.
  The hand (`0x69C6A8`), the backpack and every slot are untouched. `0x46DA60` (acting on the item word `0x69C496`) does the
  same for type 41 inline. Other routines test the word (`0x404292`, `0x406041`, `0x4382BD`, `0x44E95B`, `0x45C3AF`,
  `0x4698DC`; what each enables is not decoded). `0x44C9D1` saves it and `0x44C0A2` loads it among the game's words, and
  `0x49A046` clears it (a new game). `ruins.journal` is therefore done by the flag, not by `party_has`: once picked up, no record of type 41
  exists and `party_has(41)` is 0. `tests/test_unicorn.py` (`JournalPickupTests`) runs the original case on a level-1 capture
  with the diary on the floor and checks all of this. The flag only rises in play, so a fall means a load or a new game and
  the objectives are rebuilt from the state without notices.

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
- The journal (DIARY, 41) is created by level01's init (the item lies until it is picked up, see above): `0x44E084` calls `0x423A6C(eax -1, edx 41, ebx 5, ecx 10, push 3)`.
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

The journal is consumed upon pickup, which sets its acquisition flag. The native possession check covers the pointer,
backpack and worn items, including keyrings for keys. Ordinary play remembers completed objectives. Loading reconstructs
them from the game's data. Entering the final temple proves the nine orbs were brought to its portal, so correctly offered
orbs no longer affect collection objectives. The altar has its own placement and victory checks. See the
[campaign matrix](#campaign-coverage) for the native mechanism and remaining gaps of each objective.

The guest thread reads the original item, creature and object lists every fourth inventory check, and when the
objective, map or party items change. It looks beside the live location of a dropped, stored or carried item.
On those changes it also checks already visited floors for items linked from saved cells and world containers.
An item found on a saved floor takes priority over the source listed in the campaign table.

The journal is looked for by `OB_TEST_LIES` (it never completes anything) until its flag is set. When a goal has no cells the
HUD and the panel say why (`ob_goal_help`): not on this floor right now, held in a container or by a creature, no open cell
known beside it, or, for the rest, to explore; the objective's own instruction stays in the panel.

After the diary, `ruins.afri_orb` is current at once. Level01's MAZ gives the orb to the creature of type 8 that starts at
(14, 13) with three other items; the item record is on no cell, so the goal is the cells beside (14, 13), 17 steps from the
journal with 3 doors never seen open (tier 5). The carrier's original inventory-drop routine places the same item on
its current cell. The full approach and battle remain to be tested in gameplay.

The presenter works the goal out again whenever the objective, the map, the cells or that result change, so an unknown
goal is never kept past one of them. The log names the reason when there is no goal.

### Routes

The route (`src/runtime/route.c`) is a breadth-first search over the snapshot, to the nearest of the objective's goal
cells. A step needs both cells walkable and no wall on either side of the edge (walls are not always mirrored).
Where two ways round a ring meet again, `k_guides` names the side to take: on level01a, to (3, 23) through (5, 22), 15 steps
where the other side is 13. That is the way the floor's blue light was seen to take in play; the code that moves the light was
not found. The guided way is searched tier by tier, because a narrow tier may reach the guide's cell only by the other side.
It is used only if it crosses no door that may be locked, visits no cell twice and takes at most two more steps; otherwise the
shortest route stands.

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

## Damage, volumes and the mouse

The game's Options values and the health of the party are plain words in the guest image. Addresses are virtual addresses of
SK.EXE 1.2.

| What | Where |
|---|---|
| Music, Sound FX, Mouse Sensitivity (0..9) | words at `0x69C6C6`, `0x69C6C2`, `0x69C6A6`; `CONFIG` keys `music_vol`, `sfx_vol`, `mouse_sen`, read at start (`0x414E91`) and never written by the game; the saves hold the same words (writer `0x44CA9x`, reader `0x44C1xx`) |
| Adjusters | `0x422D69` Music, `0x422D9F` Sound FX, `0x422E2F` Mouse Sensitivity; called by the Options screen and the hotkeys, not by a load |
| Party records | `0x69A1E0`, four of `0x4CF` bytes; word id at +0 (-1 empty, 7 Drake), current health at +0x145, maximum at +0x147 |
| Damage | `0x4367A0(eax = slot, edx = damage)`: the only place health drops. It subtracts in 16 bits, clamps at 0, kills Drake at 0, then plays the pain voice and updates the low-health display. Damage 0 leaves at once. Callers: `0x45A99E` (every melee, missile and trap hit), the periodic loops `0x4435ED`, `0x456BC5`, `0x48D492`, `0x48D62C` |
| Music volume | `0x46FAC8` and friends: `music * 127 / 9`; `0x46FAA3` fades to half in menus; both reach `sosMIDISetSongVolume` (`0x4B6FF1`, `eax` handle, `dl` volume), which the original sequencer applies to every channel's volume and this host's `sk_music` did not |
| Sound FX effects | each sample is scaled once in `0x470715` by `sfx / 9` (callers `0x4708B8`, `0x470B0A`, `0x470B94`), then started from `0x47092D`: steps, doors, UI, magic and ambient all go through it. Movie sound starts from the library (`0x4C09FC`, `0x4C1F9D`) and is not scaled by the setting |
| Speech volume | `0x43090C` stores `3276 * (n + 1) + 7` in the dwords `0x6385F0` and `0x6385F4`; each speech session (`0x43129A`) builds its amplitude tables from them (`0x430FF6`). Only the Options adjuster calls it, so a loaded save left the speech at the old level |
| Mouse | `0x46955D` asks DOS for `mickeys per 8 pixels = base * table[sens] / 100` with `table` at `0x4E541B` = 200 180 160 140 120 100 90 80 70 50; INT 33h AX=0Fh has no effect in dos32, whose pointer is absolute |

Infinite Health lends `0x4367A0` the damage (health + damage in the record), runs the game's own routine so every reaction
still happens, and puts the health back; `tests/test_unicorn.py` (`DamageRoutineTests`) runs the original routine on an
Alt+F8 capture with its callees recorded and checks that the borrowed hit calls exactly what an unprotected hit calls, that
a lethal hit calls nothing of Drake's death, and that slot 1 is a plain hit. Infinite Ally Health lends the same way to a
living companion in slots 1 to 3 (record id above 0 and not Drake's); the Unicorn tests also run slot 1 with Farli (8) through
a lethal hit and check that the companion's death (`0x479397`) is not reached.

Music follows `songvol[handle] * live / applied` where `applied` is the setting when the game last gave the song its
volume, so the menu's half-volume fade is kept and a change in Options is heard at once, in steps of 8/127 per frame. Mouse
Sensitivity scales the moves of the OS pointer in frame pixels (`1 / table[sens]`, 50% to 200%), and the presenter puts
the OS pointer back on the game pointer (`present/pointer_follow.c`). The controller's cursor speed is separate.

The game's cursor is at `0x504A98` / `0x504A94` (picture pixels), held to `0x638AE0..0x638AE8` / `0x638AE4..0x638AF0`,
limits that follow the cursor shape. The handler `0x4A6CE6` moves it, halving the driver's x once its first event sets
`0x638914` to `0x280`; the game also moves it itself through `0x469FCA` (INT 33h AX=04h), which the presenter reads back
once no pointer has been sent for 100 ms.

## Saved party (gameinfo.sav)

The launcher's Save Editor (`src/launcher/save_game.cpp`) writes only what this section proves. Offsets are file offsets,
little-endian words. The writer is `0x44D252`/`0x44B81C` and the reader `0x44CE28`/`0x44CDC5`.

| What | Where |
|---|---|
| Header | word type 1 at 0 (else "BAD TYPE"), `"1.05\0"` at 2 (else "BAD MAZE VERSION"); no checksum; the tail after the party (creatures, items, the variable level data from `0x46CD56`) makes the length vary |
| Position | x 7 (`0x69C69A`), y 9, facing 11 (0 N, 1 W, 2 S, 3 E), floor index 13 (level name table `0x4E5D44`, `ob_floor_file`) |
| Party | 4 records of `0x4CF` bytes from 15 (memory `0x69A1E0`); word +0 is -1 empty, 7 Drake, 8 Farli, 9 Karzak, 10 Dombur, 11 Skuz, 12 Enigma, 13 Sparkle, 14 Wahooka |
| Attributes | Strength, Agility, Health at record +0x121, +0x12D, +0x139 (Drake: 304, 316, 328): word level, progress, threshold (-1 = no more training), saved base level, dword effect time (non-zero while a potion or spell holds it) |
| HP | current +0x145 (340), maximum +0x147 (342); 0 ends the game for Drake (`0x422C1D`); the HUD prints at most three digits (`0x477B5C`) |
| Skills | from +0x149 (344), 6 bytes each: Missile, Axe, Brawl, Dagger, Hammer, Polearm, Sword, Shield, Stealth, Magick; word level, progress, threshold |
| Companion values | +0x275 and +0x277, recomputed from the skills by `0x416082` after a companion's skill level-up (Farli Hammer, Shield + Axe; Karzak Axe, Shield + Hammer; Dombur Dagger, Axe + Shield; Skuz Dagger, Polearm + Sword; Enigma Missile, Shield + Magick; Sparkle Magick, Sword + Shield; Wahooka Magick, Shield + Sword) |

Training (`0x415F67`) adds to the progress and, at the threshold, raises the level, clears the progress and asks `0x415BEA`
for the next threshold. Strength and Agility use type 1 (`0x4E47F8`: 1, 40, 100, 200, 350, 500, 700, 900, 1100, 1400, -1),
the weapon skills and Shield type 2 (`0x4E480E`: 20, 100, 220, 450, 1000, -1), Stealth and Magick type 6 (`0x4E4826`: 40,
150, 300, 600, 1500, -1). Health is raised by `0x415EFA` on every even Strength or Agility level while it is below 10, with
20 current and maximum HP. The game's own attribute setter `0x45ADxx` refuses levels outside 1..10. So the editor offers
attributes 1..10, skills 0..5 and HP 1..999. It writes a new level with no progress and that level's threshold, and moves
HP by 20 per Health level.

### Floor and position in a save

The Save Editor moves a save to another floor by writing the header's four words (x 7, y 9, facing 11, floor 13) and nothing
else. A save holds the current floor in `<level>.SAV` like any other visited floor: `0x44D252` first writes it through
`0x44D378`/`0x44D731` (grid, objects, creatures `0x6771F8` records 0 to 0x5F), then `gameinfo.sav` (the party, the party
actors 0x60 to 0x67, the global words `0x44C5F2` and the item table `0x46CD56`), then copies every `savegame\<level>.SAV`
into the slot. The load (`0x44CE28`) copies them back and runs `0x434EB0` for the floor in the header: the MAZ loader
(`0x402260`, `0x4024F0`), the floor's init (`0x4EF10E[floor]`), the cell lists rebuilt by `0x4932BD`, and the floor's own
`.SAV` over the MAZ when the slot holds one (`0x44D2F1`). A normal floor change (`0x44DC10`) does the same after saving the old
floor with `0x44D378`; its other writes (removing the party actors from their cells with `0x4933AB`, `0x45C7E5`,
`0x467630`, `0x46CC05`, `0x4603F0`) were not found in the part of the load that was read; whether a load needs them is not
proven. The item table is global, so the items of the floor left behind stay live and the floor's own `.SAV` still points to
them.

Version 1 of the Stonekeep Save Editor (Save Editors, 2016; .NET 4.5, `Stonekeep - Save Game Editor.exe`, SHA-256
`b74faf087c2444f10418d2429d20506cdb168287ca0d5abedbf5504452143642`) was read statically, never run. It opens the chosen
`GAMEINFO.SAV` with `FileMode.Open`, reads one byte at 7 (x), 9 (y), 13 (floor), 340 (HP), 304, 316, 328 (Strength, Agility,
Health) and the ten skill levels from 344 in steps of 6, and on Update writes the same bytes back in place with `WriteByte`
(HP to both 340 and 342), only when every field is 0 to 255. It writes no other file, no `levelNN.SAV`, no facing and no
backup, and checks nothing else.

Arrivals are the first proven arrival into a floor from the floor before it in the campaign: the stairway callbacks (`0x42CFEE`
with the cell and the facing in `ecx`, run with the party on the cell, phase 2, under Unicorn for all but level01 to level02,
level04b to level05a and level05b to level06a, whose callback reaches a DOS service and whose constants were read from the lifted
call sites `0x44F081`, `0x4418BE`, `0x443A55`), the proven warps of `gates.c`, and a new game for level01a (`0x49A33F`: floor
15, x 3, y 16, facing south). The table is `src/runtime/floor_entry.c`; `tests/objective_tests.c` checks each against the
stairway and warp tables, and `tests/objectives_retail.py` the entrance and its view against the MAZ grids.

A stairway's arrival is a one-cell stairwell on most floors: the MAZ closes the cell on all four sides, the only way out is
the marked door on the side the arrival faces (`walls & 0x0F` plus the same bit in `walls & 0xF0`, the same edge marked on
the next cell, which is the stairway's own cell), and a stairs object (`SS__`, `SSA_`, `SSB_`, `SSC_` in `OBJTYPE.DEF`) fills
the cell. The party arrives facing that door (`0x492BA6` stores x, y and the facing it is given in `0x69C404`, `0x69C406` and
`0x69C414`, and `0x44DC10` copies them to `0x69C69A`, `0x69C698`, `0x69C6AE` with no turn or step), so the view is a door and
a staircase at distance zero. Loading a moved save shows the same, which is what the first in-game tests reported on level02 and level13e. The entrance is therefore the cell
behind the door, facing on, where the stairway's own cell is open ahead; level07's arrival has an open north side and is only
turned to it, and level13c's stairway cell has stairs on its north and south sides and is left by its open east side. Arrivals
that are open cells (level03, level04a, level08, level09, level10b, level01a, level12, level13a, end_game) are kept. Each
entrance is checked on the MAZ and again, when the slot holds the floor's `levelNN.SAV`, on the saved grid (cell flags at
byte 0, walls at byte 2): the entrance is used only while the cell is not rock and nothing is walled or rock ahead, and the
arrival cell is used when only that is still open.

| Floor | File | Entrance (x, y, facing) | Arrival | Floor | File | Entrance (x, y, facing) | Arrival |
|---|---|---|---|---|---|---|---|
| 15 | level01a | 3, 16 S (new game) | same | 12 | level09 | 17, 11 S | same |
| 1 | level01 | 3, 2 N | 3, 3 N | 13 | level10a | 13, 31 N | 13, 32 N |
| 2 | level02 | 2, 6 N | 2, 7 N | 14 | level10b | 9, 11 S (pits) | same |
| 3 | level03 | 23, 17 E | same | 16 | level12 | 17, 12 N (palace portal) | same |
| 4 | level04a | 32, 19 N | same | 17 | level13a | 13, 19 N | same |
| 5 | level04b | 16, 19 N | 16, 20 N | 18 | level13b | 2, 13 E | 1, 13 E |
| 6 | level05a | 32, 5 S | 32, 4 S | 19 | level13c | 5, 6 E | 5, 7 N |
| 7 | level05b | 2, 7 S | 2, 6 S | 20 | level13d | 5, 2 N | 5, 3 N |
| 8 | level06a | 27, 13 W | 28, 13 W | 21 | level13e | 8, 2 S | 8, 1 S |
| 9 | level06b | 5, 17 E | 4, 17 E | 22 | end_game | 8, 9 N | same |
| 10 | level07 | 8, 4 N | 8, 4 S | 11 | level08 | 39, 1 S (faerie portal) | same |

level00 has no stairway or portal into it and is not offered. Floors with more than one arrival (level03, level06b, level13b and
others) use the first stairway listed in `objective_policy.c`. Changing the floor writes no objective, quest flag or story state, so the on-screen objective stays the one the save already had. Not proven by running the game: that the game loads a save moved this
way without a fault on every floor, the entrances of the floors the in-game test did not reach, and the floors whose first-visit scripts (the Ankh on level13a, the palace's mirrors) expect
the party to have come by their own stairs.

### The Save screen

- `0x40A080` is one pass of the book's pages; page 7 (`0x69C64C`) is Save and Load. State `0x6388C6`: 10 save, 11 load, 0x10
  and 0x11 closing after each. `0x5CA418` is the name field being edited (0 for none).
- `0x409D44` reads the mouse click and the key of the pass. Enter saves (`0x409FCB`, `0x408CEE`), sets state 0x10 and clears
  `0x5CA418`; the click of the same pass then reaches `0x408219`, which outside states 10 and 11 hands that field to `0x4080C0`
  without a check (`0x4082D9`). `0x40CD10` reads the text pointer at `[NULL+0x10]`, where the DOS environment holds `UIET` of
  `DOS4G=QUIET`, and `repne scasb` at `0x40CD61` reads `0x54454955`. `sk_menu_slot_click` answers "no field hit" there.
- `0x408C57` deletes the files of the slot at `0x4E4344`. `0x408CEE` calls it before it writes, `0x40A014` after a save that
  failed and `0x426303` at exit. `sk_menu_save_slot` has the save written beside the slot (`src/core/save_guard.cpp`).
- `0x430B5E` (fopen) and `0x430B84` (fwrite) show "Unable to save game." (`0x4E11E6`, prompt `0x41B000`) when they fail. The
  callers of `0x418354` (fclose) drop its answer, so a last buffer that does not reach the disk goes unnoticed.

## Book text

- `0x498E6E` (eax = label, edx = 1 to draw) reads the script line by line (`0x498D9B`, then `0x498C12` per character); a
  bracket command goes through `0x4989EC` to the table at `0x4ECB14`. `0x4287B8` draws a string and `0x428706` one glyph, found
  by `0x428418` in the order table at `0x4F4060`. `0x42843E` holds the per-glyph offsets, different for `MENUFONT`.
- `0x4287B8` takes 80h to 87h for cursor commands and skips the bytes that follow them, past the end of the string when it
  is that short; a character without a glyph is skipped.
- The German 1.1 `SK.EXE` has the same routines at `0x497991`, `0x4281A7`, `0x4280ED` and `0x427F68`, plus the character
  conversion 1.2 lacks (`0x49783E`, `0x497690`). `tests/test_german_text.py` runs both; the correction is in
  [localization.md](localization.md#the-german-release).

## Doors

| What | Where |
|---|---|
| Door routine | `0x41CE8B`: copies the party's x, y and facing to `0x69C41A`, `0x69C41C`, `0x69C402`, calls the party cell's callback (`[0x699DF4]`) with `eax = 0x0F` at `0x41CEC2`. AX 0 refuses at `0x41CED1` (rattle sound); otherwise `0x41CFA7` clears the door's wall bit on both cells, keeps its mark, animates and plays the door sound. Callers: `0x421797` (walking into a closed door), the level scripts `0x441643`, `0x44409F` |
| Cell callbacks | table `0x4EF16A` indexed by the cell's word +7; each level's init (`0x4EF10E[level]`) sets the codes with `0x42DFBA`. Code 0 runs the level handler `[0x699DDC]` and always opens |
| Lock word | cell word +9, `-1` locked; key type in word +0xB. The generic lock (`0x45A239`, `0x45A2FB`) refuses phase 0x0F only while +9 is -1. Using the key (`0x45A433`, hand `0x69C6A8` or the keyring `0x417D8D`) toggles +9 between 1 and -1; keys are not consumed |
| Cell fields | `0x42C14D(eax = field, edx = y, ebx = x)` reads, `0x42C231` writes; rows at `0x699DF8[y]`, 21-byte cells |

`tools/unicorn/sk_doors.py --snapshot <capture>\memory.bin [levels]` builds each floor with the original MAZ loader and
level init, then asks every door side's callback with the lock word -1, 0 and 1, undoing every write. Sides are plain,
lock-word, never (code 97 on level01 at (14, 6)/(14, 7); 209, 211, 212 on level05b), condition (87, the stairway door on
level01; 231; 415) or undetermined (the callback reaches DOS). The 32 codes whose every side is a pure lock-word refusal
are the list in `src/runtime/door_policy.c`. Unlock All Doors turns AX 0 into 1 after `0x41CEC2` only for those codes,
with +9 = -1, the facing side a closed door and the callback the cell's own; it writes nothing in the guest, so the lock
word, keys and saves stay as the game keeps them. `DoorUnlockTests` checks this on level01's key door at (14, 10);
with `STONEKEEP_DOOR_AUDIT=1` it also audits every floor against the list.

### Gates: the runecaster on level02

Log 001 (2026-12-06) showed "no route: blocked from 2,7" for `ruins2.runecaster` at (11, 14). The MAZ grid explains it: the
walkable cells of level02 fall in regions (walls and doors), and the party's region (the arrival at (2, 7)), the runecaster's
26 cells and the creature that carries key type 158 (KY07, at (21, 5)) are three different ones. The initial grid has no
passage between them, so the breadth-first search was right. Facts, each with how it was obtained:

| Fact | How |
| --- | --- |
| The forward step (`0x4726E3`, called by the forward key at `0x421815`) reads only the wall bit of the cell it leaves; the backward step (`0x472A0F`) likewise. With one side of an edge walled the party leaves through the open side and cannot come back | original routine executed: each of the three pushed-wall edges with both, either and no bit set (`tests/test_gates.py`) |
| Cell codes 53-59 and 161 wrap `0x42C7E5` with a side mask (N, S, E, W, N+S, E+W, all; 161 as 53). Phase 3 clears the party's side and returns 1, the same key press steps through, phase 2 of the cell reached sets the bit behind the party again. On level02 (10, 4)/(10, 5), (10, 11)/(10, 12) and (22, 13)/(22, 14) are crossed both ways and the walls are as before | original routine executed (only the animation `0x4734D0`, the view call `0x40338B` and a redraw flag setter are stubbed) |
| On other floors 56 crossings pass and 23 are refused by the floor's level handler or change the walls (levels 3, 13, 16, 17, 20); they stay out of the route until each handler is read (levels 3 and 17 since read, below) | original routine executed with one capture's flags |
| Cell code 121 at (6, 19): item type 0x9E in hand with phase 0x13 sets the lock word to 1 (`0x45A433`) and `0x45B392` clears the east wall of (4, 19) and the west wall of (5, 19). Type 0x9F (159) leaves both shut | original routine executed |
| With that wall open the party's region and the runecaster's are one | static data on the MAZ grid |
| Type 158 is carried by the creature of type 1 that starts at (21, 5); no other copy on level02 | MAZ (`tests/test_gates.py`) |
| The level handler of level02 (`0x45005E`) is a no-op; no other cell callback writes a wall of these regions for phases 0 to 79 | original routines executed (phases 0-79 on every cell code with the party on its cell facing each way; only the codes above wrote a wall; the key lock needs the item in hand, so it was run with one) |
| The door between (10, 20) and (10, 21) (codes 128/129) is a lock word door; the MAZ lock word is 0, which the routine answers as open | original routine executed (`sk_doors.py`) |
| The scripted room (4-9, 19-22) with codes 132-139 writes cell fields and spawns; whether it stops the party is not proven | not yet validated |

The route is therefore: walk into the wall at (10, 4) facing south (or one of the other two), defeat the creature at (21, 5)
for its key, come back through the wall, use the key on the lock at (6, 19) facing south, walk to (11, 14). `src/runtime/route.c`
steps by the side of the cell left and walks the proven pushed walls (`gt_passage`); `src/runtime/gates.c` plans the first
action for an objective whose cells have no route: it opens each gate's wall in a copy of the snapshot and asks the same route
search whether the target is then reachable. It reads the snapshot and `party_has` only. The objective panel and the HUD show the
immediate action; the compass and the route point to its cell. With no proven action the log line carries the regions found.

`python -B -m unittest tests.test_gates` runs the proofs (research environment, a scene capture and the installed game).

### Regions of the objectives (initial grid)

`python -B tools/objective_regions.py --actions` finds paths to all 16 objectives with item locations on the MAZ geometry.
It starts from the recorded arrivals and accounts for the listed passages, gates, warps and the fall onto the plate in the Pits.
It treats closed doors as conditional links. See `tests/test_gates.py` for original routine evidence.

| Fact | Where |
| --- | --- |
| level03 code 162 at (24, 20) speaks once (key field at phase 2 and 4), then is code 55's callback: (24, 20) east / (25, 20) west and (27, 29) / (27, 30) are pushed walls; the level handler only starts an ambient sound. The statue is reached from (28, 22) | `k_passages` |
| Phase 0x12C is the melee routine's strike at the wall ahead (`0x437AB7`): damage in `0x69C516`, attacker in `0x69C42A`, weapons at `0x6624B4 + member * 0x38` | `GT_ACTION_STRIKE` |
| level09 (floor 12) code 339 at (21, 27) facing west: field 5 (+0x0B) holds 5 hit points after the floor's first init; strikes subtract the damage, at 0 both sides open, with any weapon | `k_gates` |
| level09 code 340 at (24, 16) facing north: opens (24, 16) north / (24, 15) south only with type 71 (HAM3) in the attacking hand; HAM3 lies in the chest at (20, 27), behind the ice wall | `k_gates`, `k_sources` |
| level09 code 341 at (31, 1) opens (31, 11)/(31, 12) towards the stairs down on phase 0x43 with `[0x69C442] == 0x2B` | `k_gates`, `CampaignTransitionTests` |
| level13a's handler (`0x447D9D`) is `ret`; its init's first visit creates the ANKH (232) with `0x46D8A0` and places it at (6, 4) with `0x46D060`; 17 pushed-wall sides cross both ways | `tower1.ankh`, `k_passages` |
| level13b's init sets codes 490 at (4, 4) and 501 at (10, 10) through `mov eax, edx` (`sk_doors.init_codes` follows it). Phase 3 with the items held (`0x45B0D8`) calls `0x42C643`/`0x42C766` (same floor) or `0x492BA6` (destination floor in the first stack word) and the step is not taken: ankh warps (14, 8) N → (3, 11) W and (3, 11) E → (14, 8) S; crescent (8, 5) S → level13c (10, 7); cross (10, 10) N → level13a (11, 17); and back the same way | `k_warps` |
| level13b's closets: a push arms the closet ahead (field 4) and the step into it moves the party: (5, 4) W → (7, 2), (8, 2) W → (4, 4), (14, 6) S → (13, 9), (13, 8) S → (14, 7) | `k_warps` |
| level13c: the circle's region is reached only from the crescent portal's arrival at (10, 7); (6, 1) facing east with ANKH, CIRC, CRES and CROS goes to level13d (6, 6) | `k_warps`, `ob_entry` |

`gt_plan` asks for the action on the shortest chain (at most three gates or warps) that the party can get to now, the nearest of
those: the ice wall, then the hammer from its chest, then the hammer's wall. `gt_plan_floor` leads to a warp up or down whose
items are carried. An objective entered only by a warp (`tower3.circle`, from level13b) is led to that floor first.
`ob_floor_change_proven` takes a warp's arrival as play.

The barrier between level13a (17, 4) and (17, 5) is code 481: it opens both sides only on phase `0x43` with effect `0x2D`,
and never closes again. The party's own casting reaches cells with other phases (`0x21`–`0x24` for projectiles, `0x49`–`0x4B`
for casts), which this cell ignores. Phase `0x43` comes from creature scripts and native script functions: `FARLI.S17`
casts `0x2D` at (17, 4) once Farli's conversation word `0x1C` is 2, and native function 38 (`0x4130A7`, called by
`CHNDWARF.MMS`) does the same. `gt_plan` points at the barrier when it blocks the Ankh's route; the tracker asks for a talk
with Farli when Farli is in the party and promises no action otherwise. The tower dwarf's trigger for function 38 is not
established.
The barrier closes no objective off. The Ankh at (6, 4) is walked to from every other arrival, and the barrier is the only
way into (17, 5)-(17, 6), whose stairs are the only way into `level13e`. A party without Farli therefore cannot be caught
behind it; it only goes without that room and its mana circle.

### Campaign coverage

`EarlyCampaignTests`, `CampaignTransitionTests`, `PalaceTransitionTests` and `FinaleTransitionTests` use SK.EXE 1.2
and the English GOG resources.
They run original callbacks, script blocks and state
writes in Unicorn with fixture inventory and in-memory streams. The C test cases exercise the planner and tracker with
modeled inventory, visits, loads and new games.

- **Item recovery.** SK.EXE's `0x4010B0` connects a world container's head at object offset `0x22` to the original
  item IDs, linked at item offset `0x18`. The floor writer at `0x44D731` preserves the grid and those object records.
  The tracker traverses these lists and the floor cell lists against the current global item table. This works with objects
  outside the recorded source and with the prefixes of the session's floor saves. Current-floor creature inventory
  comes from the creature records. Off-floor creatures in saved floors are located by walking the variable-length saved
  script sections after the object table using each creature's MMS header sizes. The native party check and altar order
  remain the sources for held and offered orbs. A Runecaster needed by a learned spell is located the same way.
  Containers do not nest: item lists hang only from cells, world objects, creatures and the backpack, `0x4010B0` takes
  a world object as the destination and `party_has` looks inside no item. The exception is the keyring, which holds keys
  as bits of its own record, so a wanted key on a stored or dropped keyring leads to wherever the ring is.
- **Clan Hall trade.** The dwarf script keeps each accepted key half in words 0x46 and 0x47 shared by creature type 29
  (type definition `+0x2F`), and the flint in the receiving dwarf's inventory. Both are read from the live floor, or from
  `level07.SAV` after leaving it. The key Sardin still holds does not count as a stored item to fetch.
- **Sewers and Mines.** `0x4513D7` and `0x451297` install type 127 at the west switches on (19, 19) and (19, 22).
  They consume the items and set the side bytes to 12 and 11. The drain callbacks set `0x69C712` when the repaired
  switches' positions match. Opposed positions set `0x69C708`, and entering level03 through stairway codes 154–156 with
  `0x69C708 == 1` clears the floodgates between (16, 18)/(16, 19) and (22, 12)/(22, 13), connecting all three sewer wings
  to the statue and the return stairs (28, 21). The tracker directs installation at the unfilled switch, then operation of a
  repaired switch. With the statue type 236 in hand, code 142 consumes it and opens the exit. Code 143 hands off to
  floor 4 at (32, 19). The switch animation and full traversal still need gameplay verification.
- **Temple and Feeding Grounds.** In the Lower Mines the exit at (2, 10) starts with lock word `-1` and key type 163
  in its auxiliary word, from init block `0x440DCB`. The Upper Mines chest at (18, 28) holds the key and Aquila's
  Orb. The transition reaches floor 6 at (32, 4). At (5, 30) in the Temple, code 231 tests for party member type 10
  (Dombur), then enables the transition to floor 8 at (28, 13). The tracker reads the state of Dombur's grille to guide the
  west lever at (13, 14) and the approach to his cell. The complete rescue dialogue and natural lock interaction remain
  to be tested in gameplay.
- **Ice exit.** The walls at (31, 11) and (31, 12) open when the Ice Queen dies. The test runs the original creature script
  entry `0x483AF0` on `ICEQUEEN.MMS`: with zero health the script casts effect `0x2B` at (31, 1) and the code 341 callback
  changes the wall bytes from `07 0B` to `03 03`; with health left nothing changes. It is the only script in the game that
  casts `0x2B`. Only the item drop is stubbed. Code 333 then hands off to `0x492DC7` for level10a (13, 32). The player's
  Firebolt does not open them: the projectile reaches the cell as phases `0x21` to `0x24` and a direct cast as `0x49`, and
  code 341 only melts the throne on `0x49`.
  The Lower Keep init puts scroll 004 on the middle shelf at (11, 18). `BOOKINT.ENC` assigns rune 21 to scrolls 004 and 065.
  The scroll reader writes the learned word at `0x69C188 + 2*21`. The five runecaster records at `0x69C804` use stride `0x91`,
  remaining mana at `+2` and eight inscriptions at `+0x5F`. The base rune costs one mana. Native tests cover charging at
  the circle, rejecting insufficient mana, selecting the projectile, serializing learned rune and charge, and resetting for a
  new game. While the party is in the Lower Keep with a runecaster, the tracker uses those fields to select the shelf, reading,
  recharging or inscription; the Palace tower door is the later use.
- **Faerie Realm.** level06b code 260 checks for primrose type 137 on (28, 10) and opens the east wall. Code 261 takes the
  party from (29, 10) to level08 (39, 1). The return reaches level06b (29, 10), facing west. On level08 the real daisy chain
  lies at (10, 11), Sweetie carries two clovers at (31, 3), and the troll of type 28 starts at (15, 26) with item 185. The
  native VM accepts chain 129 in `FAEGIRL.S08`, opens the offer for clover 140, and taking it increments `0x69C6DC`.
  `TROLL.MMS` takes a different branch with that counter set. A lethal native melee hit feeds the damage into the original
  VM, which kills the troll and drops item 185 through its inventory routine. The native pickup puts it in the hand.
  The tracker follows the chain, Sweetie, clover, carrier and dropped orb. The original routines run on prepared scenes.
- **Saffrini.** The pushed wall at (12, 9) west opens the way to the west pit at (9, 11). The ladder at (17, 11) leads back up
  to the area with the pit at (18, 8). On level10b, code 395 clears the north wall of (18, 8) only with the falling flag
  `0x69C70E` set. The original pit callback writes that flag before calling the fall transition. This clears the one-way
  passage to item 184 at (19, 4), which the geometry check cannot reach from the landing with its initial wall. The tracker
  distinguishes the ladder and the fall onto the plate. The native item routines put item 184 into the hand after the
  plate. The tracker waits for possession, reconstructing the earlier objective when a save predates the pickup.
- **Palace.** Item 184 lets Drake rise through the pits, including into the nook (13, 25), whose south wall yields to a push.
  The level10a init sets lock code 392 at (13, 17) with lock word `-1` and key 173 at (25, 13). The original key routine
  sets the lock word to `1` with key 173. Wolf key 168 at level10b (13, 19) and Eagle key 156 at level10a (22, 14) each
  change both lock words on their own doors. The fire at (22, 14) clears its state when it receives the native extinguishing
  effect `0x19`. The north button at (21, 35) disables the fireball trigger at (22, 17). The button at (9, 22) can open the
  crossing between (8, 20) and (8, 21) for the return from the Wolf room. Downstairs, face south at (7, 19) to open the
  wall behind Drake. At the timed pair on row 37, the north switch at (13, 34) is reachable from between the grilles.
  The original portcullis update loops through 22 rising and 22 falling advances. The native crossing check accepts
  frames 15–21 while rising, or a grille held open. The falling grille can spring a spear trap. The tracker points at the
  first grille on the path and changes its instruction when the safe window opens. From (13, 16), the portal queues
  `0x492BA6`. The test executes
  the queued callback through the write of floor 16 at (17, 12), facing north, with resource and file calls stubbed. The
  tracker completes on the arrival or a visit recorded in the current save.
- **Palace towers.** Take Yin or Yang from one frame, cross the mirror and join both at the other frame. The combined
  symbol opens the route to Marif at (17, 18). Shrink releases the orb. The upper buttons open the route to the lower
  mirrors, where carrying Marif qualifies Drake to pass the mirror guards. The lower Scourge ambush, the Shadow Weapon
  and the Farli, Wahooka and King encounters do not supply the stairway latch. Firebolt at (20, 29) or the mirror shard
  used on Drake reveal the stairs to level13a (13, 19), with a return stair. Palace return portals also link to level10b
  and level05b. The Gatekeeper checks for seven orbs and accepts No, then Yes. Its cell stores the unlocked state.
- **Khull-Khuum.** Level13d places Khull-Khuum at (5, 10) carrying types 180 and 186. Three silver symbols establish the
  approach to the center. E, S, W, N is the order the tracker suggests when all four pedestals are empty. The original
  `KING_SPC.MMS` marks the king eligible for capture. The fourth placement can then queue `trapking.mve` (movie 21).
  A premature fourth placement clears the armed count and queues action 13. The original handler at `0x475474` runs
  center phase `0x14`, and the timers in slots 7 and 6 release the four symbols back onto the pedestals. Unicorn checks
  that the symbol records reappear and the capture flag stays clear. The tracker waits during the timers and can guide the
  approach to Khull-Khuum again. Replaying the complete encounter and handover after recovery still needs gameplay.
- **Nine orbs and the ending.** Types 178–186 originate with Helion, Aquila, Thera, Azrael, Marif, Afri, Saffrini,
  Yoth and Kor respectively. The portal at level13d (5, 14) checks all nine together using native party possession.
  This covers the pointer, backpack and equipment slots. Items stored in the world must be recovered, and the tracker can
  locate a loose orb on the current floor. At `end_game` (8, 9), the altar callback consumes each offered orb and the
  save stores the ordered stack at `0x69C2D8` and count at `0x69C6D8`. The first seven types go in ascending order.
  Neptune and Pluto may go in either order. The altar can return the last placement. The tracker recognizes only the
  nine accepted placements together with native success byte `0x69CAF7 == 1`. The native dispatcher distinguishes
  the ordinary and captured-king endings (`end2*.mve` and `end1*.mve`). The emulation checks the dispatcher before movie playback.

The 40 objectives have destinations supported by resource placements, native mechanisms or transition targets. The
20 with static interaction cells are reachable from at least one proven arrival on the MAZ model with known actions
enabled. The remaining rows describe routes through stairs, warps, state-dependent actions or retrieval from different
floors. The earlier audit records route evidence for 37 objectives, including conditional routes. Additional native
segments prove how the three incomplete exits lead into the Mines, the Temple entrance and the Feeding Grounds.
The table records the remaining prerequisites and gaps. **Guided** marks existing guidance even where a chain
still needs gameplay verification.

The order below is the normal progression. The objectives on a floor remain active until the corresponding exit or
a later exit is recorded. Earlier collection objectives can reappear when returning to their floor. Across saves,
**Visit** uses the current floor or the native floor save, **Item** reads current possession, and named states read
the original flag, saved cell or altar fields. A later proven visit can satisfy earlier steps that the game allowed
the player to pass. The tracker adds no fields to the save. These are static and native-segment results. The full
campaign and the HUD still need runtime testing with Unlock All Doors off.

| Objective | Destination evidence | Unicorn | Route | Prerequisites and gaps | Tracker |
| --- | --- | --- | --- | --- | --- |
| `entrance.descend` | Ruins arrival | Stairs | Earlier replay | Stairway | Visit |
| `ruins.journal` | Init creates diary | Creation, pickup | Earlier replay | Read the diary flag | Flag |
| `ruins.afri_orb` | MAZ carrier | Initial lock words, keys 154/155, ant fetch and drop, inventory drop and pickup | Conditional grid | **Guided** brass key carrier, keyed doors, both grain sacks, bronze key and carrier. Every external arrival reaches the chain. Combat and the ants' flight await gameplay | Item |
| `ruins.descend` | Lower Keep arrival | Stairs | Conditional | Door states | Visit |
| `ruins2.runecaster` | MAZ item | Wall and ivory key | Conditional grid | **Guided** pushed wall, creature, key, lock | Item |
| `sewers.cylinders` | MAZ items | Both installations, drain and floodgate opening (`0x69C708` on codes 154–156) | Grid and conditional return | **Guided** unfilled switch and drain. Switch animation and continuous gameplay round trip pending | Drain flag |
| `sewers.statue` | MAZ carrier | Pushed walls, floodgate wing connection and statue consumption | Conditional grid | **Guided** the stairway at level02 (23, 16) into the statue's wing, live carrier and pedestal. Continuous gameplay traversal pending | Item |
| `ruins2.mines` | Mines (32, 19) | Farli's join and opening script, floodgate link, pedestal consumption and transition | Conditional after floodgates, Farli's door and pedestal | **Guided** recruit Farli, cross sewers to (28, 21), open Farli's door, use the statue and descend. Continuous runtime traversal pending | Visit |
| `mines.aquila_orb` | MAZ chest | — | Grid | Chest route | Item |
| `mines.descend` | Lower Mines arrival | Stairs | Conditional | Door states | Visit |
| `mines2.temple` | Temple entrance (32, 4) | Lock init, key applied through the original interaction, authorization and transition | Conditional with key 163 | **Guided** Upper Mines chest and west-facing keyed stairs | Visit |
| `temple.descend` | Stairway | Stairs | Conditional | Door states | Visit |
| `temple.azrael` | Throggi Temple (18, 4) N | Red-eye reward | Local interaction | **Guided** select the red eye | Item or final visit |
| `throggi.descend` | Feeding Grounds (28, 13) | Lever, rescue dialogue region and stage, scripted join, party check and transition | Conditional with Dombur | **Guided** lever, dialogue at the cell and stairs. Continuous dialogue playback awaits runtime | Visit |
| `fg1.feather` | MAZ item and carrier | Native drop and pickup, both guard-rune checks | Grid | **Guided** take the loose feather or find its carrier. It spares the party from the trap at (25, 26) E and (26, 26) W; the passage itself is not gated | Item |
| `clanhall.smith_key` | Chisel, rock, shaman, chest and Sardin | Chisel gate, one flint release, item acceptance, shared half words, half consumption and repaired key drop | Cross-floor and conditional | **Guided** chisel, flint, key halves and repaired key, with progress kept across floors and loads. Continuous dialogue choices await runtime verification | Item |
| `fg1.onward` | Upper Feeding Grounds arrival | Stairs | Conditional | Arrival selection | Visit |
| `faerie.yoth_orb` | Portal and MAZ carrier | Primrose, portal, trade, clover, lethal hit, VM death, drop and pickup | Cross-floor and conditional | **Guided** live chain, clover and carrier. Complete encounter needs manual play | Item |
| `fg2.ice` | Ice Caves arrival | Stairs and Faerie return | Cross-floor | **Guided** return from Faerie Realm | Visit |
| `ice.helion_orb` | MAZ carrier | Ice wall and hammer | Conditional grid | **Guided** hammer chest and walls. Combat untested | Item |
| `ice.gate` | Gate of the Ancients arrival | Ice Queen death script, code 341 walls and stairs | Conditional and cross-floor | **Guided** the Ice Queen while the exit is closed, then the stairs. Combat awaits gameplay | Visit |
| `pits.saffrini_orb` | Pits arrival and MAZ item | Wall, falls, ladder, plate and pickup | Cross-floor and conditional | **Guided** fall without Feather Fall. Save/load of the whole route needs runtime testing | Item |
| `gate.palace` | Palace arrival | Wolf switches, timed grilles, levitation, keys, fire and portal | Cross-floor and conditional | **Guided** switch and trap sequence, three keys and levitation. Uninterrupted run still pending | Visit |
| `palace.symbols` | Yin/Yang frames and northern mirror | Taking, joining and opening the passage | Conditional grid | **Guided** frame state and opposite symbol | Combined frame or Tower 1 visit |
| `palace.marif` | Palace (17, 18) | All three Shrink scroll IDs (`14`, `41`, `63`), mana cost and orb release | Conditional grid and alternate mirror returns | **Guided** follow relocated scrolls and Runecasters, learn, charge and inscribe Shrink. Runtime playthrough pending | Item or Tower 1 visit |
| `palace.towers` | Palace (20, 29) E to Tower 1 | Stair reveal and transition | Cross-floor and conditional | **Guided** mirror guards, Marif and Firebolt or mirror shard | Visit |
| `tower1.gatekeeper` | Tower 1 (13, 18) | Seven-orb check and both responses | Conditional and cross-floor | **Guided** missing orb, dialogue and saved unlock | Cell flag or Tower 2 visit |
| `tower1.ankh` | Init creates ANKH | Creation, pushed walls, barrier phase and effect, Farli's scripted cast | Conditional grid | **Guided** pushed walls. The nook barrier guards only the optional `level13e`. Dialogue playback pending | Item |
| `tower1.climb` | Tower 2 arrivals | Stairs | Conditional | Arrival selection | Visit |
| `tower2.crescent` | MAZ item | — | Grid | Tower passage routing | Item |
| `tower2.cross` | MAZ item | Closets and portals | Conditional grid | **Guided** ANKH and closet warps | Item |
| `tower2.climb` | Tower 3 arrivals | Stairs and crescent portal | Conditional | Portal inventory check | Visit |
| `tower3.circle` | MAZ item | Crescent portal | Cross-floor and conditional | **Guided** enter via crescent portal | Item |
| `tower3.climb` | Tower 4 arrivals | Stairs and four-symbol portal | Cross-floor and conditional | **Guided** ANKH, cross, crescent and circle | Visit |
| `tower4.arm` | Four silver pedestals around (5, 10) | Placement and armed count | Conditional grid | **Guided** place the first three silver symbols | Cell count or latch |
| `tower4.khull` | Khull-Khuum at (5, 10) | Native arming event, capture eligibility, `0x43CD66` handover of orbs `180`/`186` and native pickup | Conditional grid | **Guided** approach, wait for recovery, take dropped orbs and advance automatically. Full encounter runtime playback pending | Items or final visit |
| `tower4.capture` | Remaining pedestal | Capture, latch and premature-placement recovery | Conditional grid | **Guided** fourth placement and wait for the two native timers to release symbols. Reload during the encounter pending | Capture state or released latch |
| `tower4.orbs` | Nine native sources | Native party inventory and saved cell, object and variable-length creature records | Cross-floor and conditional | **Guided** first missing orb across live/saved floors, containers, carriers and alternate Palace mirror returns. Full backtracking runtime pending | Items or final visit |
| `tower4.portal` | Tower 4 (5, 14) S to (8, 9) N | Nine-orb check and transition | Cross-floor and conditional | Nine orbs and native portal latch | Visit |
| `final.altar` | `end_game` (8, 9) | Placement, undo, save/load and movie dispatcher | Local interaction | **Guided** native order and last placement undo | Ordered stack and success byte |

`tools/objective_regions.py --actions --audit` checks all 22 MAZ grids. The floor links below are the entries in the
stairway and warp tables. They can require different arrivals, live mechanisms or items.

| Floor | MAZ | Size | Outgoing floor IDs |
| --- | --- | --- | --- |
| 1 | `level01` | 29×26 | 2, 15 |
| 2 | `level02` | 27×30 | 1, 3, 4 |
| 3 | `level03` | 34×35 | 2 |
| 4 | `level04a` | 36×35 | 2, 5 |
| 5 | `level04b` | 39×32 | 4, 6 |
| 6 | `level05a` | 34×35 | 5, 7 |
| 7 | `level05b` | 34×34 | 6, 8, 16 |
| 8 | `level06a` | 33×36 | 7, 9, 10 |
| 9 | `level06b` | 31×34 | 8, 11, 12 |
| 10 | `level07` | 36×26 | 8 |
| 11 | `level08` | 41×35 | 9 |
| 12 | `level09` | 37×36 | 9, 13 |
| 13 | `level10a` | 27×40 | 12, 14, 16 |
| 14 | `level10b` | 24×39 | 13, 16 |
| 15 | `level01a` | 29×26 | 1 |
| 16 | `level12` | 35×42 | 7, 14, 17 |
| 17 | `level13a` | 25×21 | 16, 18, 21 |
| 18 | `level13b` | 18×16 | 17, 19 |
| 19 | `level13c` | 16×14 | 18, 20 |
| 20 | `level13d` | 11×16 | 19, 22 |
| 21 | `level13e` | 12×13 | 17 |
| 22 | `end_game` | 17×17 | — |

### No Clip

The forward and backward steps (`0x4726E3`, `0x472A0F`) test only the wall bit of the cell they leave, read at `0x472714` and
`0x472A3A`; `0x4028E0` (call sites `0x472C9A`, `0x472E27`) refuses object-blocked sides. No Clip hooks these four calls and
completes the move after `0x4039CB` / `0x403646`. The forward step's slide animation (`0x40343A`) needs the wall distance of
`0x40338B` to be 1 or more (or -1); No Clip stores the -1 state before it, and the forward key's door gate (`0x421770`) is
hooked so a door ahead is crossed. Details, limits and the proving test: `docs/combat-and-cheats.md`,
`tests/test_noclip.py`.

## Inventory

What Modern Inventory and Item Highlight read and click (`src/runtime/inventory.c`, `inventory_hook.c`), read from the
lifted SK.EXE:

- Items: 2000 records of `0x2F` bytes at `0x67E2E0`: word 0 the type, `+6`/`+8` the floor cell (y, x), `+0x18` the next
  item of a list, `+0x1A` the stack's count, `+0x23`..`+0x29` the left, right, top and bottom of the rectangle the last
  frame drew it in, widened by 5 pixels on every side (`0x41EABD`). Types: OBJTYPE.DEF (GROUP24) at the pointer `0x69A170`, 56 bytes each, word 0 the slot class bits,
  the code at `+6`; keys are types 153-175 (175 the keyring). Item names are the book's `item_<code>` records.
- Backpack: head `0x69C69C` (ends with -4), count `0x69C678`, first row shown `0x69C682`, visible rows `0x69C506`. The hand:
  item `0x69C6A8` (-5 none), state `0x69C6B4` (-7 free, -5 holding). Party: `0x69A1E0` + n × `0x4CF`, word 0 the
  character (-1 when absent), hands `+0x63`/`+0x65` (-100 empty), worn `+0x33`..`+0x39` (head, neck, torso, legs: the
  masks `0x40`, `0x200`, `0x80`, `0x100` at `0x4EFAD5`), each hand's opening `+0xD1`/`+0xD3` (0 to 2), finger rings at
  `+0xD5`, `+0x145` non-zero when the character can wear.
- `0x4380E3` is the original inventory screen, modal (the world waits). Each loop calls `0x43A4B0` (the click code at
  `0x69C5E6`) and `0x469B13` (the mouse buttons, at `0x438356`), then dispatches at `0x438385`: 1 to rows take
  (`0x43AF32`, splits one off a stack) or store (`0x43AF9D`, merging stacks), 0 and 8 store first or last while holding,
  100 drops the held item in front of the party (`0x43AD52`), 53 closes and opens the journal (`0x438720` queues the main loop's command 3), any other code beyond the
  rows closes (`0x43878C`), 102-126 the portraits, the doll and the party.
  The port overrides the screen and hooks `0x438356`: with Modern Inventory up it writes one code and the row to show,
  and the screen runs it with its own rules.
- The doll (the character shown, `0x69C61E`, -1 none; answered only while `0x69C618` is set): after each code
  `0x478189` runs. 116-119 show character 0-3 (both hands of the one shown close a step first; the switch waits until
  they are closed). 110/111 open hand 0/1 a step (`0x47B14F`, not while region 0 `0x69BB12` is 1); at 2 the code takes
  the hand's item (`0x47B574`) or gives it the held one (`0x47B32A`, below). 112-115 (worn slots 3, 0, 2, 1): empty-handed they take that slot (`0x47BA07`);
  holding, `0x47BF3A` picks the slot from the class and `0x47B7FE` wears it (a full slot swaps, `0x47BAA9`) or, with no
  slot, gives it to the character: class `0x20` eats (-0x1C) and `0x2000` drinks (-0x1D) through the type's handler.
  With region 0 set and the caster's spell slot (`0x69C893` + `0x91` × `[0x4EB9A4 + 2 × [0x69C47E]]`) not -1, `0x47C7F5`
  takes those and the portraits' clicks for the spell. 108/109 are the ring slots of the open hand (`0x47BBF7`,
  `0x47BD42`).
- What `0x47B32A` takes in hand: class bits `0x17`; nothing for characters 12-14; Drake (7) any type, the others only the
  types `0x42F363` lists (Farli and Karzak 8-9: `0x2B`-`0x32`, `0x34`, `0x45`-`0x47`, `0x49`, `0x4A`, `0xBC`; Dombur 10:
  `0x2B`-`0x32`, `0x34`, `0x3E`-`0x41`, `0xBC`; Skuz 11: `0x3B`-`0x41`, `0x4D`, `0x4F`, `0x50`, `0x58`). The types of
  `0x47B2CF` (`0x30`, `0x49`, `0x4A`, `0x4D`, `0x4F`, `0x50`, `0x54`, `0x58`, `0xBC`, `0xBD`) need the other hand empty and allow
  nothing beside them. Ammunition (class `0x02`) and type `0x7D` are refused, except ammunition whose bag is in that hand
  (`0x4178B3`): it joins the bag's count and its record is freed. An occupied hand swaps (`0x47B648`) only for class
  `0x15` in slot 0, `0x05` in the others. Any refusal leaves the item on the cursor.
- Modern Inventory's exchanges (equip, put back, use, give) are those clicks, one per loop, each chosen from the state
  the last one left, within 32 clicks; a refused item is stored back on its stack or where it was.
- Floor items drawn: count `0x69C47C`, item indexes at `0x699E64`; `0x46E140` is the game's hit test (last to first,
  inclusive, no rectangle starts below row 189). The cell grid is at the pointer `0x4ECD0D`, 21 bytes per cell,
  the first item at `+0x0D`; map width `0x69C4F4`, height `0x69C4F2`. Item Highlight keeps a drawn item only while it is
  still in its cell's list, and outlines the pixels its sprite still shows in the recorded frame; the minimap marks only
  items that were drawn at least once, per floor, while they are still on a cell.
- The cursor's item needs its picture: `0x42DC7A(item)` loads it (`0x46E030`) and sets the hand, then `0x439880` draws
  it. With the hand set and no picture loaded, `0x439880` copies an empty handle (`0x69C778`) that `0x499A20` refuses:
  the fatal message of `0x41AF20`, which waits for a key and ends the program. Letting go is `0x439880` with the hand
  free, then `0x439BC9`.
- The inventory's lesson: cell script code 410 (table `0x4EF16A`, `0x43F862`) at level01a's start (level 15, cell 3,16)
  plays Thera's speech once and posts the event that opens the inventory. Its one-time mark is the cell field read by
  `0x42C14D(4, 0x10, 3)`, set by `0x42C231`; the override of `0x43F862` takes the screen opened after the mark went from
  clear to set as the lesson's and keeps it classic, every other opening is Modern Inventory's.
- Item pictures: `0x41A9A6` draws the cursor's item with `0x46DFB0(type, frame)`, the frame being OBJTYPE `+0x0F`
  (property 5, jump table `0x46EDE8`) and the file `<code>.POJ` (OBJTYPE `+6`), in group 24 of the CD. A POJ starts with
  `0x8000 | count`, then `count` × {u32 offset, u16 size}; each frame is {u16 1, w, h, ax, ay, 0x140, u32 unpacked size
  (bit 31: stored as it is), u32 packed size} and the data. `0x4A0F20` unpacks it (the generic tail at `0x4A5DF0`: flag
  bits LSB first, 0 a literal byte, 1 a u16 `w` copying `(w & 15) + 3` bytes from `w >> 4` back) into the blitter's run
  stream. Frame 1 is usually the small inventory picture and frame 0 the one drawn in the world; four types (SPHERE,
  RVMIRROR, SCROLL, BOULDER) name a frame their file does not have.

## Journal

- Tab and the keys `1` to `6` are one key: `0x422554` stores the page in `[0x623F26]` (`1`..`6` give 0..5, Tab gives 5) and
  answers 3. Entry 3 of the main dispatch table (`0x420FA2`) is `0x421A61`, which opens the screen with `0x40601E(page)`
  between `0x46FD83(12)` / `0x42B9C3` and `0x46FD60(12)` / `0x42BA00`.
- `0x40601E` is a screen of its own with its own loop that presents through `0x4007C0`. It is not a `0x45D0DE` menu, so
  nothing in the menu session counter tells the port it is open; the override `sk_journal_screen` (run_lift `OVERRIDES`)
  brackets it for the port.
- Its files are `bmap.dat`, `imptext.txt`, `inven.txt`, `notes.dat` and `runes.dat` of the save folder. A new game
  (`0x405719`) deletes `notes.dat`; `0x405B5E` (called at `0x406148`, whatever the page) reads them all and ends in
  `0x405956` -> `0x40582F`, which opens `notes.dat`, or creates it with one blank 0x400-byte page, and otherwise seeks to
  -0x400 from the end and reads the last page to know whether it is blank.
- The fread `0x430AF8` asks "ERROR:  Cannot read from file.  Retry? (Y/N)" through `0x41B000` while it gets less than it
  asked for; `N` ends the program. On Linux int 21h 42h went 4 GB past the end for a negative offset (`long` has 64 bits
  there), so every opening but the one that creates the file asked that. This is the black screen of SK-22U4S5, SK-3AHW7H
  and SK-JHNBLF.
- The other constant backward seeks are the checksum of a group file copied from the CD (`0x44B617`, -4 from the end, twice).
- The screen replaces the whole 320x200 picture, so the Enhanced composition refuses it (more than a quarter of the pixels
  differ: a stale frame) and the Original framebuffer is shown; the HUD is hidden while it is open.
- `tests/test_journal.py` runs the key handler, the dispatch table and the call sequence on the original SK.EXE under
  Unicorn, and writes `tests/journal_cases.txt` (`--write-cases`), which `tests/journal_flow_tests.cpp` checks the generated
  copy of `0x422554` against.
- `0x41AF20` is `error(format, ...)`, which ends the program with `0x4262F2(1)`, and `0x41B000` is `ask(answer, format, ...)`,
  which returns the key. Both format with `0x4A84F1`, draw with `0x45EC7A` and wait in `0x43C478`. `0x45EC7A` sets the BIOS text
  mode 3 (`0x4177E0`), of which `dos32_frame` has no picture, so the player sees black and the game waits for a key. The
  overrides are `sk_message_error` and `sk_message_prompt` (`exit_text.c`), which also log the text and give it to the title.
- `0x43C478` returns when the key ring `[0x4E4FC0]`/`[0x4E4FC4]` or `[0x4E4FC8]` has a key (`0x43C458`). Which caller waits can be
  told from the registers of a report: `ebp=0x400` (the size `0x430AF8` was given) and `ebx` (the answer's address) are
  `0x41B000`'s; `0x41AF20` leaves the length of its text in `ebx`.

## Tests

```powershell
$env:STONEKEEP_SCENE_CAPTURES = "<repo>\build\logs"   # or the logs folder of a portable install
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
