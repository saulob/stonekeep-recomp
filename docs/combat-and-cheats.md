# Combat, Cheats and Show Enemy Health

Everything here was read from the lifted SK.EXE and from Alt+F8 captures. "Proven" means read in the disassembly or reproduced
with Unicorn on a capture; "hypothesis" is stated as such.

## Settings

The Cheats page and the F10 Cheats section hold Infinite Health, Infinite Ally Health, Unlock All Doors, Unarmed Damage, Damage
Multiplier and No Clip, in that order. The keys did not move: `gameplay.infinite_health`, the new `gameplay.infinite_ally_health`
(0 or 1, Off by default, no hotkey), `gameplay.unlock_all_doors`, the new `gameplay.unarmed_damage` (0 or 1,
Off by default; it has no hotkey) and the new `gameplay.damage_multiplier` (1, 2, 4, 6, 10 or 100; anything
else reads as 1), `gameplay.no_clip` (0 or 1, Off by default, no hotkey) and `gameplay.show_enemy_health`. A user's values therefore need no migration. Show Enemy Health stays in Gameplay.

## How the game hurts a creature (proven)

- Creatures live in the table at 0x6771F8 (0x60 records of 0x111): type word at +0, cell at +0x10 (y) and +0x12 (x), health at
  +0x46, damage waiting for the next tick at +0x62, class index at +0xD3, carried items at +0x36. The class table (0x4EDCC5,
  0x28 bytes each) holds the health a creature starts with at +2 and its armor and resistances.
- 0x4156C2 is the one routine that damages a creature: armor is taken off each of three components (or a resistance percent is
  applied), the sum goes to 0x4359B0, and the sum is returned. 0x4359B0 adds it to the pending word and starts the reaction. The
  creature's own tick (0x49070A) subtracts the pending word from its health and starts the death sequence at zero.
- Drake's attacks reach 0x4156C2 from the party melee routine 0x415607, from the projectile hit 0x464FB0 and from the effect
  impact 0x495DC0. Effect records (0x6980F0, 0x66 bytes) store their owner at +0x4F (1 for a party member) and +0x51 (slot).

## Do Drake's attacks hurt the Shargas near Afri's Orb?

Yes, when the weapon is strong enough. With empty hands Drake's components are (2,0,0) and (4,0,0); the original routine returns
0 for them against the armor of the Shargas of classes 29, 39 and 38 (Unicorn on the captures, test
`MonsterDamageTests.test_a_weak_hit_is_absorbed_by_the_armor`). (8,0,0) does 2 to a class 29 Sharga, (20,0,0) does 14, (40,0,0)
does 34. The captures show Drake's hands empty. This is the original game's behavior, not a regression of the port. Whether a
real click reached the routine in those sessions is not proven by the captures.

## Infinite Ally Health

Farli died with Infinite Health on because that cheat protects only slot 0 holding Drake (id 7): a companion is a party record
like his (slot 1 to 3, word id at +0, 8 Farli to 14 Wahooka) and its damage goes through the same routine, `0x4367A0`, with no
protection. `sk_apply_damage` (`infinite_health.c`) now lends the routine the damage of a hit on a living companion, runs it
and puts the health back, exactly as for Drake, so the pain voice and the other reactions still run.

- A hit is absorbed only when the cheat is on, the slot is 1 to 3, the record holds a character other than Drake, the damage is
  above zero and the companion's health is above zero. The party record is the classification; no companion id is listed.
- Enemies, NPCs and story creatures are not party records, so they are never seen by this path. A companion who is already dead
  (health 0) is left to the game: nothing revives them. The maximum health is never written.
- Only `0x4367A0` is overridden, and the override already existed: no re-lift. It is the only place a party member's health
  drops (every caller is a hit or a periodic loop), so joining, leaving and the heal routine `0x45A765` are untouched. The
  companion's death (`0x479397`, reached when health hits 0) is the only thing the loan skips. The callers compute the damage
  from hits, traps and periodic effects (random amounts); no scripted kill through `0x4367A0` was found, but the campaign
  scripts were not all read, so a story death that is a plain hit would be absorbed. A removal that does not go through the
  routine is unaffected.
- Independent of Infinite Health: either, both or none can be on, each read at every hit. The launcher sets them at start and
  F10 switches them in play. The start log line reports both and the exit summary counts the hits each absorbed.
- `tests/infinite_health_tests.cpp` runs the override against a stand-in routine; `tests/test_unicorn.py`
  (`DamageRoutineTests`) runs the original routine on a capture (needs the game and captures). The `ally-health` focus
  (`docs/TESTING.md`) runs the original routine on the clean image and the recompiled routine with the real override against
  the same rows, with no capture and no save.
- Where the party health can change (checked in the executable): `0x4367A0` is the only routine that lowers it; the heal routine
  `0x45A765` adds, clamps at the maximum and revives (calling `0x479397` when health goes from zero to above), and the level-up
  adds 20. `0x4367A0` has six direct callers and no other reference; none passes a fixed amount. Two damage sites take their
  amount from game data (the script event at `0x475557` and the maze cell callback at `0x4466A0`); the data was not read
  through, so a story death written as a plain hit through them would be absorbed.

## Damage Multiplier

`damage_multiplier.c` overrides 0x415607, 0x464FB0 and 0x495DC0 only to remember that the attack is Drake's while the game runs,
and 0x4359B0 to scale its damage argument (the damage the game calculated, once, before the creature's tick applies it). The game keeps computing armor, resistance, sounds, reactions, death, experience and
drops. 0x4156C2 still returns the unscaled sum, so skills and experience do not change.

- Applies to a hostile type only (the whitelist in `enemy_health.c`, from the type table's names; hypothesis for each name),
  alive, not dying, and only for damage above zero. NPCs, companions, bosses (KING, ICEQUEEN, DRAGON), the story creatures and GUARD
  take the game's damage.
- The factor multiplies in 64 bits and is limited so the pending word never leaves 0..32767. With no room left nothing more is
  queued (the creature dies on its next tick anyway). 1x does not touch any register.
- A hit outside Drake's three entry points (a companion, an enemy, a trap) is never scaled; damage to the party is not touched.
- Needs a re-lift (`py -3 tools/run_lift.py --exe <SK.EXE>`): the four addresses are new overrides.

## Unarmed Damage

Off by default. Makes Drake's empty-handed punches hurt armored creatures, with the numbers of the weapon he starts with. All of
the following was read in the disassembly or reproduced with Unicorn on the captures
(`UnarmedDamageTests` in `tests/test_unicorn.py`).

- **What a punch is (proven).** 0x415607 (party melee; AX = slot, DX = hand, BX = creature) reads the hand's type record from
  the party record (`0x69A1E0 + slot*0x4CF + 0x105 + hand*4`), asks 0x41554E for three components, passes them to 0x4156C2 and
  then to 0x415C52 (experience and skill). An empty hand holds the first record of the item type table (0x4ED785, 0x1C bytes
  each, id -1000): power 1 to 4, class 1, components (100%, 0, 0). Drake starts with a weapon of type id 62: power 1 to 4,
  class 1, components (0, 0, 100%), sound class 2. The same roll gives them the same power (asserted for many seeds), so the
  whole difference is the component: the fist's power is all component 1, the weapon's all component 3.
- **Why punches do 0 (proven).** The three Sharga classes of the captures (29, 39 and 38) absorb component 1 completely for
  powers 1 to 4. Component 3 of the weapon leaves 0, 1, 2 (class 29), 1, 2, 3 (class 39, power 1 gives 0) and 0, 0, 0 (class 38)
  for powers 2, 3, 4. A weapon of power 1 to 4 still gives 0 often, so a minimum of 1 is needed to kill a Sharga with punches
  alone.
- **What the override does.** `sk_party_melee` decides, before the game runs, that this is an Unarmed Damage punch: Drake's slot,
  the cheat on, hand 0 or 1 holding exactly the fist record (a held item with fist-like numbers, types 38 to 45, is not a
  fist), the creature hostile, alive and not dying, and the starting weapon found in the table. A companion's punch, a weapon,
  magic, interactions and clicks never reach this path. Then:
  1. 0x41554E (`sk_melee_components`) runs once. For that one call the hand's type pointer holds the starting weapon's record,
     so the game's own routine rolls the power once and returns the weapon's components; the pointer holds the fist again
     before the swing goes on. The game's generator state is not touched, so the game draws exactly once. The fist's
     components, which only the log needs, follow from the same power and the fist record's percentages.
  2. 0x4156C2 (`sk_monster_strike`) is only observed: it notes the armor selector the game passes and runs unchanged, once.
     Armor, resistance and the early exit for the creature type 0x2D (the scripted immunity) are the game's. It returns the
     game's own sum for the weapon's components, so experience and skill progress are the game's. What the game would have dealt
     with a bare fist is computed in C from the class table's armor words, for the log only (`sk_punch_armored`).
  3. 0x4359B0 (`sk_monster_damage`) raises a damage of 0 to 1 only for this punch, only when the weapon's components were above
     0, and then applies the Damage Multiplier once, with the same overflow limit. Health is never written; the creature's own
     tick takes the pending word, so death, drops and scripts are the game's.
- **Off** runs none of this: the lifted routines run unchanged and a punch armor absorbs deals 0.
- **Counted.** `combat:` summary: punches resolved with the weapon's numbers, how many dealt more than the game would have, how
  many were raised to the minimum of 1. With Detailed logging each punch writes one line: original damage, cheat base damage,
  damage after armor, whether the minimum applied, the multiplier, the final damage and the creature's HP before and after (the
  pending damage; the creature's tick applies it).
- **Limits.** Blocks that happen before 0x415607 is called (a miss) are the game's and never reach the cheat. The minimum of 1 is
  not returned by 0x4156C2, so a punch that deals 1 only because of the minimum gives no experience, as in the game. Which
  hostile types exist is the whitelist in `enemy_health.c` (hypothesis for each name). Needs a re-lift: 0x41554E and 0x4156C2 are
  new overrides.

### The crash an earlier version caused (fixed)

An earlier Unarmed Damage ran 0x4156C2 twice, the first time as a dry run that its override then skipped. A lifted routine ends
with a `ret` that pops the dummy return address 0xDEAD0000 `RECOMP_CALL` pushes; the skipped dry run left that address on the
guest stack and never restored `esi`, `edi` and `ebp`, so 0x415607 reached 0x415C52 (experience) with a garbage `ebp` and the
process died on the first punch at a Sharga (the log ended right after the punch line). The routines now each run exactly
once, with the stack and the caller's registers as the game left them. `tests/melee_flow_tests.cpp` runs the game's own
generated 0x415607, 0x41554E, 0x4156C2, 0x4359B0 and the creature tick (copied unchanged by `tools/extract_lifted.py`) against
the real overrides, 1x and 100x, several creatures, a kill, and checks `esp`, `esi`, `edi`, `ebp`, the experience call and
every guest write.

## Show Enemy Health

`enemy_health.c` reads the creature table at the retrace and never writes. It lists the hostile, living creatures that share the
party's cell or stand in the cell it faces with no wall or closed door between, the party's cell first. The maximum is the class
health and is shown only while the current health does not exceed it ("36 / 50 HP"); otherwise the current health alone is shown,
without a bar.

Limitation: the routine that draws a creature's sprite was not found, so a bar cannot be tied to its sprite. The bars are a
stack at the top right of the picture, one per creature in reach. Invisibility is not readable, so an invisible creature in reach
is still listed (unproven).

## Afri's Orb waypoint

The Sharga that carries the orb (class 38, 65 health, start cell x=14 y=13) holds the item in its carried list (creature +0x36).
When the objective's item is on no floor cell, the objectives code now follows the living creature that carries it; the table's
place stays as before when none is found. Nothing is given or completed.

## No Clip

Proven in SK.EXE (`tests/test_noclip.py`, headless, on the installed game's bytes):

- The party has forward and backward steps and turns, no strafing. The only routines that add or subtract a step from the party's
  x/y words (0x69C69A, 0x69C698) are `0x4726E3` (forward, called only from the key handler at 0x421815) and `0x472A0F`
  (backward, only from 0x4218C6). Keys, mouse and controller all arrive there.
- Each step refuses by one test: the wall bit of the cell it leaves, read with `0x42C14D` (`0x472714` forward, mask table
  `0x4EE97E`; `0x472A3A` backward, `0x4EE982`). The cell it enters is never tested. Before each step `0x472C8B` / `0x472E27`
  ask `0x4028E0` (objects that block a side), then creature and projectile markers; the cell script (callback phase 3, `[0x699DF4]`)
  can refuse as well (pushed walls, warps).
- After the position update the step runs `0x4039CB` (view build), the backward one `0x403646` first.
- View state: `0x40338B` (the step's first call, and the final frame's `0x40343A` with dx 0xFF) stores the distance to the first
  wall ahead within five cells, `[0x69C5C2]` (0..4, or -1), the limit `[0x69C3FA]` (0x3E8 when none), the slide index
  `[0x69C5C8]` (distance times eight) and the door mark of that wall `[0x69C4E4]`. The forward step's seven animation frames
  (`0x40343A`) run only for distances other than -1 and read their tables (`bwallNN.tbj`, 33 entries of 8 bytes at `0x6527E8`,
  and the backdrop records at `0x6758D8`) at the slide index minus the frame. The step is entered only with a distance of one
  or more, so the indices stay in 1..39; a wall in the party's own cell is distance 0 and the index goes below the table, where
  the blit parameters come from other data (proven by `tests/test_noclip.py` under Unicorn with the real tables).
- The forward key (`0x421770`) calls `0x41CE8B` to open the door ahead, and never steps, when `[0x69C4E4]` is not 0 and the
  distance is 0.
- Cell byte 0 bit 0x10 is solid/outside; the loader makes the last row and column solid. Rock between walkable cells is usually 1 to
  9 cells thick, rarely about 30. All 22 floors' entrance cells are walkable.

Design (`src/runtime/noclip.c`, policy in `noclip_policy.c`, guest access only through the hooks below):

- Steps the game allows are never touched. When it refuses because of a wall bit or a blocked object side, the hook asks the policy
  for the first valid cell (inside the floor, bit 0x10 clear) along the step, at most 8 solid cells away. The game makes its own
  one-cell step; the override of `0x4039CB`/`0x403646` then completes the move to the target, only if the party is exactly on the
  expected one-cell position of the same floor. The party never occupies rock, padding or a cell outside the floor, so saves,
  the minimap and the waypoints need nothing: `route.c` already gives no route from a non-walkable cell.
- Crash of session 028 (level13e, (8, 3) facing west, two rock cells): the wall in the party's own cell made the first step of
  No Clip start the slide animation at distance 0, which the game never does (proven: its table reads fall before the tables).
  The crash itself is `0x411337` writing through creature 3's sprite pointer `[0x67757F]`, which held `0xE4E7EAF5`, four
  bytes that look like pixel data; that a blit driven by the out-of-table values wrote them there is inferred from the sequence in the log
  (the first generated-sprite run, then the fault) and from the bytes, not reproduced, since the data before the tables is
  only in a running game. The position words and the displacement are not involved. Fix: before the animation of a step through a
  wall the view is the one `0x40338B` leaves when no wall is near ([0x69C5C2] -1, [0x69C3FA] 0x3E8, [0x69C5C8] -8,
  [0x69C4E4] 0), which the game itself shows in every corridor of five cells; the animation is skipped and the final frame's
  `0x40338B` rebuilds the real state at the cell reached. Not reproduced here: the writes of the blits themselves, which depend
  on the data the running game holds before its tables.
- Doors: with No Clip on, a door ahead that has a cell to stand on beyond it is stepped through; the door routine does not run,
  so the door stays as it was and a locked door needs no key. Without such a cell the door is opened as the game does.
- Not bypassed: creatures, projectiles, and the phase-3 and phase-2 callbacks (a scripted refusal stays a refusal, pushed walls
  and warps keep working). Rock deeper than 8 cells, and edges of the floor, are refused as in the game.
- Recovery: a party found on an invalid cell (an old save) may step toward any valid cell, with the cheat on or off, even through an
  open wall; a direction with no valid cell is refused. Nothing is teleported, nothing is written to the map or the save.
- If the floor state is not the layout the hooks know (grid pointer, width, height, row table = y*width, facing, step tables) they do
  nothing and the game's own tests stand. A floor change drops any pending move.
- Hooks (run_lift.py; a re-lift is needed): CALL_HOOKS at `0x472714`, `0x472A3A` (wall), `0x472C9A`, `0x472E27` (objects) and
  `0x421770` (the door ahead); OVERRIDES of `0x403646` (`sk_noclip_arrived`) and `0x4039CB` (`sk_noclip_viewed`). Log lines (always): refusals, recovery, stuck, unreadable state; with detailed logging also
  each opened step. No per-frame lines.

## Manual test

1. Cheats page: six rows, Off, Off, Off, Off, 1x, Off (Infinite Ally Health under Infinite Health, No Clip last). Existing Infinite Health and Unlock All Doors values are kept. Gameplay has Show Enemy
   Health and no cheat rows.
2. F10: a Cheats section with the six rows (Unarmed Damage before Damage Multiplier); Show Enemy Health in Gameplay; with a small window every row is reachable (the
   selected row scrolls into view) at 100%, 150% and 225%.
3. Level 1, walk to the Shargas, Show Enemy Health on: a bar and "HP" appear for creatures in the cell or ahead and disappear
   behind a wall, on death, in dialogue, in the Map & Objectives panel and in the F10 menu.
4. Damage Multiplier 1x, then 10x, with a weapon: compare the HP drop of the same enemy. Bare hands stay at zero. Then Unarmed
   Damage on, hands empty, in front of a Sharga: each punch takes at least 1 HP, both hands, and the bar shows it at once.
5. Detailed logging on: `combat:` lines and, at exit, the `combat:` summary.
5a. Infinite Ally Health: recruit Farli, turn only this cheat on and let the Shargas hit her: her bar stays
   full and she reacts, Drake loses health. Then Infinite Health only: Drake is protected, Farli can die. Both on, then both
   off in F10 during play: each follows its own row at the next hit. A companion who died before the cheat was switched on stays
   dead. `gameplay: Infinite Ally Health` appears in the start log and, with hits absorbed, in the exit summary.
6. No Clip (needs a re-lift and a build): Cheats page row Off by default, toggled in F10 and in the launcher with the same state;
   walk into a wall, a closed door, a locked door and a rock span: the party arrives on the first walkable cell, the view,
   minimap and waypoints follow it; map edge and 9+ cell rock refuse; creatures still block; turning it off beside a wall blocks again; save
   and load while crossing; floor changes and stairs unchanged.
