# Bring-up notes

## Installation used

GOG.com English build, game id `1207658671`, build id
`58502334408914892`. The only language in the manifest is `en-US`.

```
SK.EXE   1,203,449 bytes
SHA-256  5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2
```

Other measured fingerprints:

| File | Bytes | SHA-256 |
|---|---:|---|
| `CONFIG` | 246 | `dec107f1ac7240fcd202e729f7364f527153afaf77481f8bbc6a35267b85c5c4` |
| `CD/DATA/MASTER` | 46,186 | `d29db8dd09ec20ed0eadbb3187924e1d83b766481051da42c3ac5a49f703e350` |
| `CD/DATA/HMIDRV.386` | 261,092 | `3380b0be0ea3c0e0dc4c6264415bfabca993cd37ea80d9c1d8088cc7f6b0b1be` |
| `CD/DATA/HMIMDRV.386` | 115,909 | `35ba329d3eecd9033987a5c6e3e6aabf3a3a3d648cd6d862b84bd135afe3cbde` |
| `CD/DATA/VOICES` | 336,019,726 | `5c692d589681966fd1fcc136c20c4df39987e7dc25a7cd88c4b691aa523df756` |
| `CD/MOVIES/IPLOGOH.MVE` | 5,617,814 | `9876265d584d497ce38f93dc0e05a22d40e2a05444a951a90a35bd84677ec22d` |
| `DATA/GROUP01` | 576,824 | `808f2786fe794fe6359a2a1fe6a10f44f7115532a98e55246f2939e9082bd39b` |
| `DATA/GROUP24` | 22,275,650 | `1fe4aecfb4b3c4653c5203ae472d9997902268837ebb40d8e4e2327bc5031930` |

## Executable

`SK.EXE` is an MZ image with an LE (Linear Executable) payload at file offset
`0x2A50`:

| Object | Linked base | Size | Flags |
|---|---:|---:|---|
| 1 | `0x00010000` | `0x000C3DC9` | RX32 |
| 2 | `0x000E0000` | `0x00002000` | RW32 |
| 3 | `0x000F0000` | `0x001C5D30` | RW32 |

- 232 pages of 4 KB, 27,652 fixups.
- Entry `0x000B87F0`; initial stack `0x002B5D30`.
- DOS/4GW extender (`DOS4GW.EXE`, `DOS4GPATH`, "Stub exec failed").
- Watcom C/C++32 runtime banner, copyright 1988-1994.
- The image is relocated to `0x00400000` for the host; it then spans
  `0x00400000`-`0x006A5D30`.

## Pipeline

- pcrecomp `c15bbe6280b61a04baa62157c71962578f8f2827`, vendored and patched
  as listed in `third_party/pcrecomp/PATCHES.md`.
- `tools/le/le_parse.py` lays the objects out and writes a PE32 wrapper for
  the disassembler.
- `tools/disasm/disasm32.py` with the LE code-pointer seeds: 9,793 functions,
  218,891 instruction heads, 94.7% byte coverage of the code object.
- `tools/lift/lift32.py` with `dos=True`, `call_pop` and three self-modifying
  code patch sites (`0x4A5FD5`, `0x4A5FE1`, `0x4A5FEE`).
- 0 lift errors. Unknown functions are not stubbed; the generator refuses to
  finish if a function fails.
- The catalog is a set of entry points, not a partition. `run_lift.py`
  sanitizes the ranges before lifting: a function's extent comes from its own
  CFG blocks, not from the catalog's `end` (which is clamped to the next
  entry), and an entry that lies inside another body is lifted for dispatch
  but does not cut that body. Every address stays dispatchable.

## Boot evidence

The headless test host reached:

1. Watcom entry point.
2. DOS/4GW and DPMI setup.
3. CONFIG and CD validation.
4. VGA/VESA detection.
5. VESA mode `0x101` (640x480, 8 bpp).
6. `CD/MOVIES/IPLOGOH.MVE`, the Interplay logo/animation.
7. Actual movie frames, including the live-action intro, rendered at 640x480.
8. The transition out of the intro: the game switches to 320x200, loads the
   dungeon/menu sprite banks (`lastpc`, `jogwal`, wall banks) and keeps running
   its load/main loop for the full test window without faulting.
9. The first playable frame: after the second intro movie the game shows the
   dungeon, Thera's tutorial text and the interface; arrow keys move the view
   and mouse clicks reach the scenery and the scroll buttons.

## Fixed blocker: the null sprite descriptor after the intro

The first observed failure was:

```
Decompress image size too small.
Please adjust MAX_DECOMPRESSED_IMAGE_SIZE to 1213481296
```

The value `1213481296` is `0x48544150`, the ASCII bytes `PATH` from the guest
environment block at linear address 0: the decompressor had been handed a null
image pointer. The pointer came from the `lastpc`/`jogwal` descriptor table at
`0x675D98`, index 23. That index came from `si = 14` handed to the sprite
draw at `0x487BFE`, not from a missing file.

`si` was 14 because `sub_00466BE0` returned with `esi = 14`. Its own pushes and
pops are balanced, so the guest `esp` had already drifted: `sub_00467520`
leaked 0x150 bytes and `sub_00466D10` leaked 0x1C bytes per entity. The leak
was a tail call into `0x400020`'s body. The catalog had entries at `0x40003F`
and `0x40004E`, both inside `0x400020`; lifting them as functions emitted
`ITAIL 0x400046`, which does not resolve, and the unresolved tail call returns
without popping the frame. A later `0x471040` jump-table dispatcher had the
same shape (`0x47108A`, `0x47124E`, `0x471394` as "functions"), and its
unresolved arms left `ebp` zero.

The fix is the range sanitizer above: `0x400020` now spans its switch arms,
and the dispatchers keep their arms inside the body. The headless boot passes
the menu transition and runs to the end of the test window.

## Black framebuffer after the intro

The game was not loading. It was waiting for its own tick counter (`[0x4E4F38]`,
read by the timer poll at `0x416370`, waited on at `0x492985`). The counter is
advanced by the HMI timer event at `0x430715`, which starts with `cli`. The
lifted `iretd` of the timer ISR (`0x4BB7B9`) does not reload EFLAGS and
`dos32` did not restore IF after a handler, so the first tick left interrupts
masked for good and no timer interrupt was delivered again. `dos32`'s `irq()` now
restores IF after the handler (`third_party/pcrecomp/PATCHES.md`).

Three further defects were behind the rest of the black screen:

- The sprite blitter (`0x418750`..`0x41A52C`) writes its drawing routine into
  memory at run time and calls it (`call edx`). Those calls had no lifted
  target and drew nothing. The byte templates it copies (`0x418500`..`0x418568`,
  `0x4E48F0`) are replaced at start by a small opcode set that
  `src/runtime/sprite_code.c` executes natively; `dos32_resolve_hook` routes the
  calls there.
- `0x431ED1` is the voice index builder (`savegame\voiceshd`), not audio
  hardware. It had been replaced by a stub. It now runs its own code.
- Host overrides did not pop the return address (and, for `0x4B88D8`, the
  16 bytes of Watcom stack arguments), which left the guest stack shifted after
  every HMI call. The MIDI tick callback at `0x4BEEE6` was also missing from the
  function catalog; `run_lift.py` lifts it as a linear entry.

## Audio

HMI SOS is replaced at its API edge, the strategy of themepark-recomp, without running
HMIDRV.386 or HMIMDRV.386. SK.EXE links the Watcom register-call build of SOS 3 (WORD is
32 bits), so arguments arrive in eax, edx, ebx, ecx and the callee pops stack arguments.

Digital (src/runtime/sos_host.c): the game's own SOS library stays lifted and keeps its
32 sample slots (table at 0x4F92E8, one _SOS_SAMPLE each). The host replaces the driver:

| Function | Address | Host |
|---|---|---|
| sosDIGIInitDriver | 0x4AAC2F | allocates the slots, hands the timer a host fill handler (init +0x1C) |
| sosDIGIUnInitDriver | 0x4AB4EF | stops the voices |
| sosDIGIGetDeviceCaps | 0x4AB9A9 | SB16 8-bit stereo (E016) |
| sosDIGISetMasterVolume | 0x4AA58A | master volume |
| bytes heard (speech streamer) | 0x4AC7E0 | the slot's processed count |
| sosDIGIStartSample | 0x4A8B72 | lifted; the host notes speech callers for the voice volume |

The fill handler runs on the game's SOS timer and plays each active slot on pcrecomp's
mixer (volume when the sample asks for it with _VOLUME, pan with _PANNING, pitch, loops), asks for the next block with _SAMPLE_PROCESSED before a
block ends (sosDIGIContinueSample, used by the movie and speech streamers), and reports
_SAMPLE_LOOPING and _SAMPLE_DONE through the sample's far cdecl callback.

The intro movies are paced by their sound: with no digital driver they ran in about half a
second. IPLOGOH.MVE is 385 frames at 100 ms (38.5 s) and SKINTROH.MVE 1931 frames at
100.096 ms (193.3 s), both with 8-bit stereo PCM at 22050 Hz; headless, the first now
sounds from 2.09 s to 40.59 s.

Music: sosMIDIInitSong (0x4B5901), StartSong (0x4B6126), StopSong (0x4B61B5),
UnInitSong (0x4B60DC) and SongDone (0x4B5897) go to themepark-recomp's HMP parser and
player (src/runtime/sk_music.c), which sends the notes to the Windows MIDI mapper.
The installer's HMP files use the version-1 layout (tracks from 0x308) Theme Park reads; the
in-game songs in DATA/GROUP24 are the HMIMIDIP013195 revision, whose tracks start at 0x388.
The MIDI driver loader (0x4B88D8) still selects the built-in callback driver so the game's
own channel-volume messages reach the same output.

Not implemented: OPL3 synthesis of melodic.bnk/drum.bnk; music therefore uses the system's
General MIDI synth.

## Movie decoder and speech

- The MVE decoder patches the ModRM byte of the register moves in its block routines
  (`mov al/ah, r8` and `mov ax, r16`, 0x4AFF98..0x4B1544) and then runs them, a pattern a static
  lift froze. The movies showed flat blocks. `tools/stonekeep/dynamic_modrm.py` lifts those
  moves so they read the byte from memory. Compared with FFmpeg's decode of IPLOGOH.MVE the
  median frame error fell from 6.9 to 2.2 (`tools/mve_check.py`).
- The SOS driver reports a speech block done once it has been mixed into its DMA buffer, and
  the game starts the next block from that report. Each block therefore chains onto the playing
  voice and is played from a host copy (`src/runtime/sos_host.c`); as separate voices they left
  a gap at every block boundary.
- The launcher follows the Alienation/Trespasser launcher host: logical 16 px fonts, the display
  scale applied once (`FontScaleDpi` and the renderer scale), a window sized by the display's
  content scale, the shared SVG page icons and the TRG gradient header.
