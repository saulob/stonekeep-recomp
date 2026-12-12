# Stonekeep Recompiled v0.1.0

**The first public release.** *Stonekeep* (Interplay, 1995) running as native code through static recompilation: the
DOS/4GW executable is translated to C ahead of time and compiled into a native program. No DOSBox, no CPU emulator, and
on Linux no Wine or Proton.

**No game files are included.** You need your own copy of Stonekeep: GOG.com English, French, German or Brazilian
Portuguese, or the retail CD-ROM with Interplay's official patch 1.2 (`SK_P12.ZIP`). The launcher imports it beside the
program and never changes the original.

## Downloads

| File | Platform | Size | SHA-256 |
| --- | --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | Windows 10/11 x64 | 42.5 MiB (44,563,691 bytes) | `2d1a5f02b9ea34157bebf55f11b8331643d6e33cf21bfeceb0b456394782550c` |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** | 44.1 MiB (46,274,880 bytes) | `eeb574db964450db62ca73c24dbc837b054c4e3602fa32f56688269da9309339` |

Each file has a `.sha256` beside it. The Windows program is `stonekeep.exe` inside the ZIP; the Linux program is
`usr/bin/stonekeep` inside the AppImage.

## Installing

- **Windows**: unpack the ZIP to a folder you can write to, start `stonekeep.exe`, choose your Stonekeep installation on
  the Play page and press Play. The executable is not code-signed: if SmartScreen warns, choose **More info**, then
  **Run anyway**.
- **Linux**: `chmod +x` the AppImage and start it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that).
- **Steam Deck (experimental)**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam
  Game to My Library**; no Proton is needed. In Gaming Mode the launcher has its own folder browser, and **View + Menu**
  opens the in-game settings menu. See [LINUX.md](LINUX.md).

## Platform at a glance

| | Windows | Linux / Steam Deck |
| --- | --- | --- |
| Program | Native x64 | Native x86_64, one AppImage |
| Picture | Direct3D 11, WARP and GDI fallbacks | Vulkan through SDL3 GPU, SDL renderer fallback |
| Enhanced renderer, filters, video enhancements | Yes | Same shaders, ported to Vulkan |
| Sound and music | SDL3 + FluidSynth + GeneralUser GS | Same |
| Controller | XInput | SDL3 gamepads (Steam Deck controls included) |
| Folder picker | Windows dialog | zenity/kdialog, or the launcher's own in Gaming Mode |
| Crash report | Text report and minidump | Text report only |
| State | In testing | **Experimental: not yet run on Linux hardware or a Steam Deck** |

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
- **Campaign GPS**: compass, minimap and a Map & Objectives panel (F1) that point to the next action across the campaign.
- **Cheats**: Infinite Health, Unlock All Doors, Unarmed Damage, Damage Multiplier and No Clip, Off by default.
- **Save Editor** for attributes, skills, HP and the floor, with a full backup of the slot before every change.
- **Automatic updates** for the Windows package and the Linux AppImage: the launcher checks this repository's releases,
  shows the release notes, downloads only when you ask, verifies the SHA-256, rolls back a failed installation and never
  touches your game copy, saves, settings or logs. SHA-256 checks integrity; it is not an independent signature.
- **F10 menu** in game, with the launcher's settings; on a controller, **View + Menu** opens it.
- **Bug Report** page: one privacy-filtered log per report, a preview of everything sent, nothing sent before you press
  Send.
- **Portable**: `game/`, `user/` and `logs/` beside the program (on Linux beside the AppImage, or
  `~/.local/share/stonekeep-recompiled` when that folder is read-only).

## Validation

| System | Test group | Result |
| --- | --- | --- |
| Windows 11 x64 | Headless suite: 54 C++ suites, 277 Python tests, Bug Report Worker tests | Pass (42 Python tests skipped: they need gameplay captures or Linux) |
| Ubuntu 20.04 (glibc 2.31, WSL) | Headless suite: 53 C++ suites (Vulkan on Lavapipe), 277 Python tests, Bug Report Worker tests | Pass (67 Python tests skipped: they need PowerShell, Windows or gameplay captures) |
| Windows and Linux | Import of the six supported sources (4 GOG, retail ISO, retail BIN/CUE with `SK_P12.ZIP`) | Pass: 6/6 on each platform, 13 checks per source, identical SHA-256 manifests on Windows and Linux, originals untouched |
| Windows and Linux | An update and a rolled-back update over each of the six imported editions, with synthetic releases | Pass: 6/6 on each platform, every imported file unchanged |
| Ubuntu 20.04 (WSL) | Final AppImage started from the command line in every start mode, without FUSE | Pass: extracted AppRun, extract-and-run, the file itself without FUSE, data beside the AppImage, `STONEKEEP_PORTABLE_DIR`, XDG fallback |
| Windows, Linux desktop, Steam Deck | The running game, picture, sound and controllers | Pending manual validation |

The automated tests run without a window, a sound device or a controller. The game itself is played by hand.

## Known limitations

- The original FM (OPL3) music is not implemented; music is the game's HMP songs through FluidSynth.
- Inventory and much of the interface have not been played through end to end.
- The Linux build and the Steam Deck support are **experimental**. Their state, feature by feature, is in
  [LINUX_PARITY.md](LINUX_PARITY.md); nothing there is marked verified without a recorded run.
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen.
- Linux writes no minidump; crash reports are text only.
- The Windows executable is not code-signed.

## Checksums

```
2d1a5f02b9ea34157bebf55f11b8331643d6e33cf21bfeceb0b456394782550c  Stonekeep-Recompiled-v0.1.0-windows-x64.zip
eeb574db964450db62ca73c24dbc837b054c4e3602fa32f56688269da9309339  Stonekeep-Recompiled-v0.1.0-x86_64.AppImage
```

## Security and VirusTotal

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | `2d1a5f02b9ea34157bebf55f11b8331643d6e33cf21bfeceb0b456394782550c` | PENDING |
| `stonekeep.exe` (inside the ZIP) | `9ea0b390401dc2837e44a5684ecf8da71ede2dd6e5d22f9a041d55e640ffaf4d` | PENDING |
| `trg-updater.exe` (inside the ZIP) | `50d41f807c0cc8a9ddeca147c88f7ad0732d9e4ff6f9dac1e8053ee61a02bd19` | PENDING |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | `eeb574db964450db62ca73c24dbc837b054c4e3602fa32f56688269da9309339` | PENDING |

A clean scan is an additional check, not a guarantee of safety: verify the SHA-256 before running a file, and download
only from this repository's Releases page.

See [README.md](../README.md), [LINUX.md](LINUX.md), [BUG_REPORTS.md](BUG_REPORTS.md) and
[storage-and-diagnostics.md](storage-and-diagnostics.md).
