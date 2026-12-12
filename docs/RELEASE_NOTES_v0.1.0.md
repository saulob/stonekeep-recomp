# Stonekeep Recompiled v0.1.0

**The first public release.** *Stonekeep* (Interplay, 1995) running as native code through static recompilation: the
DOS/4GW executable is translated to C ahead of time and compiled into a native program. No DOSBox, no CPU emulator, and
on Linux no Wine or Proton.

**No game files are included.** You need your own copy of Stonekeep: GOG.com English, French, German or Brazilian
Portuguese, or the retail CD-ROM with Interplay's official patch 1.2 (`SK_P12.ZIP`). The launcher imports it beside the
program and never changes the original.

## Downloads

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | Windows 10/11 x64 |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | Linux x86_64, glibc 2.31 or newer, Vulkan; Steam Deck (**experimental**) |

Each file has a `.sha256` beside it.

## Platform at a glance

| | Windows | Linux / Steam Deck |
| --- | --- | --- |
| Program | Native x64 | Native x86_64, one AppImage |
| Picture | Direct3D 11, GDI fallback | Vulkan through SDL3 GPU, SDL renderer fallback |
| Enhanced renderer, filters, video enhancements | Yes | Same shaders, ported to Vulkan |
| Sound and music | SDL3 + FluidSynth + GeneralUser GS | Same |
| Controller | XInput | SDL3 gamepads (Steam Deck controls included) |
| Folder picker | Windows dialog | zenity/kdialog, or the launcher's own in Gaming Mode |
| Crash report | Text report and minidump | Text report only |
| State | In testing | **Experimental: not yet checked on Linux hardware or a Steam Deck** |

## Highlights

- **Native static recompilation** of the 1.2 executable shared by every supported release.
- **Launcher** with import of GOG and retail CD installs (ISO or BIN/CUE plus the official patch), several editions side
  by side, Display, Graphics, Gameplay, Cheats, Save Editor, Controls, Bug Report and About pages.
- **Picture**: Windowed or Borderless Fullscreen, monitor and graphics card choice, VSync, Letterbox or Stretch, Nearest
  Neighbor, Bilinear, Catmull-Rom, Sharp and CRT filters, Integer scaling, Vivid color, a frame limit, and the optional
  **Enhanced renderer** that composes the dungeon at up to the 4:3 picture of 4K.
- **Movies** with softened codec blocks, smoothed dither and subtitles in four languages.
- **Text languages**: English, Português (Brasil), Français and Deutsch for the game text and the program, with any
  imported release.
- **Campaign GPS**: compass, minimap and a Map & Objectives panel that point to the next action across the campaign.
- **Cheats**: Infinite Health, Unlock All Doors, Unarmed Damage, Damage Multiplier and No Clip, Off by default.
- **Save Editor** for attributes, skills, HP and the floor, with a full backup of the slot before every change.
- **F10 menu** in game, with the launcher's settings; on a controller, **View + Menu** opens it.
- **Bug Report** page: one privacy-filtered log per report, a preview of everything sent, nothing sent before you press
  Send.
- **Portable**: `game/`, `user/` and `logs/` beside the program (on Linux beside the AppImage, or
  `~/.local/share/stonekeep-recompiled` when that folder is read-only).

## Known limitations

- The original FM (OPL3) music is not implemented; music is the game's HMP songs through FluidSynth.
- Inventory and much of the interface have not been played through end to end.
- The Linux build and the Steam Deck support are **experimental**. Their state, feature by feature, is in
  [LINUX_PARITY.md](LINUX_PARITY.md); nothing there is marked verified without a recorded run.
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen.
- Linux writes no minidump; crash reports are text only.

See [README.md](../README.md), [LINUX.md](LINUX.md), [BUG_REPORTS.md](BUG_REPORTS.md) and
[storage-and-diagnostics.md](storage-and-diagnostics.md).
