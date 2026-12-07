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

Audit of the 31 objectives (each completion test against what the game does with the item):
- 15 exits (`VISITED`): no item involved; the floor files are the game's own.
- `ruins.journal`: the item is consumed on pickup and the flag proves the acquisition (fixed; it asked `party_has(41)`, which can
  never be true after the pickup).
- 15 held items: `ruins.afri_orb`, `ruins2.runecaster`, `sewers.cylinders`, `sewers.statue`, `mines.aquila_orb`,
  `fg1.feather`, `clanhall.smith_key`, `faerie.yoth_orb`, `ice.helion_orb`, `pits.saffrini_orb`, `tower2.crescent`,
  `tower2.cross`, `tower3.circle`, `tower4.khull`, `tower4.orbs`. The pickup case treats only type 41 specially: every other
  type goes to the hand, so `party_has` (which also finds worn items and keyring keys) is the game's own question for them. No
  call of the record-freeing routine `0x46D9E0` lies within 0x500 bytes of the comparisons with these types
  (it has 12 direct callers, none beside them except `0x4569BC` near a Mercury comparison), but whether the
  cylinders, the statue, the feather, the key or the orbs are consumed by their puzzles is not proven. Done objectives are latched
  while play goes on, so a consumption after completion changes nothing; after a load, an item used up would show its
  objective as pending again. That is unknown, not fixed.
- `tower4.orbs` and the `ALL` tests ask the party for every type at once: an orb placed on a pedestal would stop counting.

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

The journal is looked for by `OB_TEST_LIES` (it never completes anything) until its flag is set. When a goal has no cells the
HUD and the panel say why (`ob_goal_help`): not on this floor right now, held in a container or by a creature, no open cell
known beside it, or, for the rest, to explore; the objective's own instruction stays in the panel.

After the diary, `ruins.afri_orb` is current at once. Level01's MAZ gives the orb to the creature of type 8 that starts at
(14, 13) with three other items; the item record is on no cell, so the goal is the cells beside (14, 13), 17 steps from the
journal with 3 doors never seen open (tier 5). The orb comes to the party only when that creature drops it; what makes it
come out or die is not established.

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
a lethal hit calls nothing of Drake's death, and that slot 1 is a plain hit.

Music follows `songvol[handle] * live / applied` where `applied` is the setting when the game last gave the song its
volume, so the menu's half-volume fade is kept and a change in Options is heard at once, in steps of 8/127 per frame. Mouse
Sensitivity scales the moves of the OS pointer in frame pixels (`1 / table[sens]`, 50% to 200%); the setting 5 is today's
absolute pointer. The controller's cursor speed is separate.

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

`python -B tools/objective_regions.py` steps from each proven arrival by the side of the cell left and through the proven pushed
walls, and asks whether it reaches the cells beside an objective's place (static data, not play). Without actions 10 of the 16
objectives with places are reachable; `ruins2.runecaster`, `ice.helion_orb`, `tower2.cross` and `tower3.circle` are not.
With `--actions` the gates of `k_gates` count as opened and the warps of `k_warps` as taken, and all 14 objectives whose floor
has a proven arrival are reachable; `faerie.yoth_orb` and `pits.saffrini_orb` have none. Each fact below was obtained by
running the original routines under Unicorn on the floor built by the original loader and init (`tests/test_gates.py`).

| Fact | Where |
| --- | --- |
| level03 code 162 at (24, 20) speaks once (key field at phase 2 and 4), then is code 55's callback: (24, 20) east / (25, 20) west and (27, 29) / (27, 30) are pushed walls; the level handler only starts an ambient sound. The statue is reached from (28, 22) | `k_passages` |
| Phase 0x12C is the melee routine's strike at the wall ahead (`0x437AB7`): damage in `0x69C516`, attacker in `0x69C42A`, weapons at `0x6624B4 + member * 0x38` | `GT_ACTION_STRIKE` |
| level09 (floor 12) code 339 at (21, 27) facing west: field 5 (+0x0B) holds 5 hit points after the floor's first init; strikes subtract the damage, at 0 both sides open, with any weapon | `k_gates` |
| level09 code 340 at (24, 16) facing north: opens (24, 16) north / (24, 15) south only with type 71 (HAM3) in the attacking hand; HAM3 lies in the chest at (20, 27), behind the ice wall | `k_gates`, `k_sources` |
| level09 code 341 at (31, 1) opens (31, 11)/(31, 12) towards the stairs down on phase 0x43 with `[0x69C442] == 0x2B` (a spell); not modelled | pending |
| level13a's handler (`0x447D9D`) is `ret`; its init's first visit creates the ANKH (232) with `0x46D8A0` and places it at (6, 4) with `0x46D060`; 17 pushed-wall sides cross both ways | `tower1.ankh`, `k_passages` |
| level13b's init sets codes 490 at (4, 4) and 501 at (10, 10) through `mov eax, edx` (`sk_doors.init_codes` follows it). Phase 3 with the items held (`0x45B0D8`) calls `0x42C643`/`0x42C766` (same floor) or `0x492BA6` (destination floor in the first stack word) and the step is not taken: ankh warps (14, 8) N → (3, 11) W and (3, 11) E → (14, 8) S; crescent (8, 5) S → level13c (10, 7); cross (10, 10) N → level13a (11, 17); and back the same way | `k_warps` |
| level13b's closets: a push arms the closet ahead (field 4) and the step into it moves the party: (5, 4) W → (7, 2), (8, 2) W → (4, 4), (14, 6) S → (13, 9), (13, 8) S → (14, 7) | `k_warps` |
| level13c: the circle's region is reached only from the crescent portal's arrival at (10, 7); (6, 1) facing east with ANKH, CIRC, CRES and CROS goes to level13d (6, 6) | `k_warps`, `ob_entry` |

`gt_plan` asks for the action on the shortest chain (at most three gates or warps) that the party can get to now, the nearest of
those: the ice wall, then the hammer from its chest, then the hammer's wall. `gt_plan_floor` leads to a warp up or down whose
items are carried. An objective entered only by a warp (`tower3.circle`, from level13b) is led to that floor first.
`ob_floor_change_proven` takes a warp's arrival as play. Still open: the spell door (31, 1) on level09, the two-cell nook at
level13a's arrival from level13e (17, 6), and `sk_emu.transition()`, which reads ecx (the current floor) as the destination.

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
