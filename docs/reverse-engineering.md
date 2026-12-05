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
| Cell | `+0` flags (bit 0 visited, set when the player leaves the cell; `0x10` outside the walkable maze: padding and solid areas), `+2` walls, `+3` four side features (-100 none), `+7` behaviour code, `+0x11` first object |
| Walls | low nibble blocks: N 8, W 2, S 4, E 1; the high nibble bit above it marks a door side |
| Behaviour code | index into the native callback table `0x4EF16A`; `eax` is the phase |
| Floor change | `0x492BA6(y, x, direction, floor)` |
| Objects | array `0x695210`, stride `0x30` |
| Movies | `0x46A560(index)` plays entry `index` of the table at `0x4E542C` (0x20 bytes each: high and low resolution names); 2 is `failh.mve`/`faill.mve` |
| Journal map | `savegame\bmap.dat`; visited cells are also in `<level>.SAV` |

Limits of the navigation probes: a wall bit is only one condition of a step (objects, creatures and cell scripts can
refuse it); a callback that reaches a DOS service is reported as undetermined; no secret passage or hidden room rule
has been established, so routes must stay inside visited cells by default.

## Tests

```powershell
$env:STONEKEEP_SCENE_CAPTURES = "$env:LOCALAPPDATA\Stonekeep Recompiled\logs"
& $py -B -m unittest tests.test_unicorn
```

`STONEKEEP_GAME` overrides the installed folder. Tests that need the game, captures or a compiler are skipped
without them.

## Another project

`emu_core.py` imports only Unicorn and Capstone. A target supplies the mapped image (`map`), captured pages
(`authorise`), segment selectors if the code loads them (`flat_segments`), proven stubs and a stack top, as
`sk_emu.Stonekeep` does. `lifted_host.c` works with any PCRecomp `recomp32` output; `sk_diff.py` carries the
title-specific case list and register convention.
