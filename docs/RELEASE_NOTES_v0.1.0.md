# Stonekeep Recompiled v0.1.0

**The first public release.** *Stonekeep* (Interplay, 1995) running as native code through static recompilation: the
DOS/4GW executable is translated to C ahead of time and compiled into a native program. No DOSBox, no CPU emulator, and
on Linux no Wine or Proton.

**No game files are included.** You need your own copy of Stonekeep. The launcher imports it beside the program and never
changes the original. It reads a folder (an installation, a CD's files or a folder of installers), an ISO, a BIN/CUE
pair, a ZIP archive or a GOG.com offline installer directly: nothing is mounted, extracted by hand or run, and installers
are read, never started. A retail CD works with or without an installation, and its hard-disk files are made from the CD
as its installer makes them.

## Supported editions

| Edition | Text / voices | Version in the catalog |
| --- | --- | --- |
| GOG.com English | English / English | 1.2 |
| Retail CD-ROM, English (1995) | English / English | 1.05 |
| GOG.com French | French / English | 1.05 |
| GOG.com German | German / German | 1.1 |
| GOG.com Brazilian Portuguese | Brazilian Portuguese / English | 1.05 |
| Russian v1.05, an unofficial third-party compilation | English / Russian | 1.05 |

Every edition plays the same recompiled code, that of Interplay's 1.2 executable, over its own data, text and voices; each is
recognised by its own executable. The two script corrections of Interplay's 1.2 patch that the 1995 retail data lacks (Dombur
and Wahooka) are made by the import from the CD's own scripts, so the patch archive (`SK_P12.ZIP`) is not needed. The GOG.com
editions already hold them. Versions, hashes and differences:
[supported-versions.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/supported-versions.md).

The program itself contains code translated from the 1.2 executable, that executable's code and initial data, and the
game's text and fonts for the four text languages. They remain the property of their owner.

## Downloads

| File | Platform |
| --- | --- |
| `Stonekeep-Recompiled-v0.1.0-windows-x64.zip` | Windows 10/11 x64 |
| `Stonekeep-Recompiled-v0.1.0-x86_64.AppImage` | Linux x86_64 (glibc 2.31 or newer, Vulkan) and Steam Deck, **experimental** |

Each file has a `.sha256` beside it: verify it before running the file, and download only from this repository's
Releases page. The Windows program is `stonekeep.exe` inside the ZIP; the Linux program is
`usr/bin/stonekeep` inside the AppImage.

## Installing

- **Windows**: unpack the ZIP to a folder you can write to, start `stonekeep.exe`, choose your Stonekeep installation on
  the Play page and press Play. The executable is not code-signed: if SmartScreen warns, choose **More info**, then
  **Run anyway**.
- **Linux**: `chmod +x` the AppImage and start it. Without FUSE it extracts itself and runs
  (`APPIMAGE_EXTRACT_AND_RUN=1` forces that).
- **Steam Deck (experimental)**: in Desktop Mode, make the AppImage executable and add it with **Games > Add a Non-Steam
  Game to My Library**; no Proton is needed. In Gaming Mode the launcher has its own folder browser, and **View + Menu**
  opens the in-game settings menu. See [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/LINUX.md).

## Platform at a glance

| | Windows | Linux / Steam Deck |
| --- | --- | --- |
| Program | Native x64 | Native x86_64, one AppImage |
| Picture | Direct3D 11, WARP and GDI fallbacks | Vulkan through SDL3 GPU, SDL renderer fallback |
| Enhanced renderer, filters, video enhancements | Yes | Same shaders, ported to Vulkan |
| Sound and music | SDL3 + FluidSynth + GeneralUser GS | Same |
| Controller | XInput | SDL3 gamepads (Steam Deck controls included) |
| File and folder pickers | Windows dialogs | zenity/kdialog, or the launcher's own in Gaming Mode |
| Automatic updates | `trg-updater.exe` replaces the program files | The AppImage is replaced in its folder (needs `curl`) |
| Crash report | Text report and minidump | Text report only |
| State | In testing | **Experimental: not yet run on Linux hardware or a Steam Deck** |

## Highlights

- **Direct import**: **Import Game File or Folder...** on the Play page takes a file (ISO, BIN, CUE, ZIP or GOG.com
  installer) or a folder (installed copies, CD directories, folders of installers). ZIP files and images may hold a full
  installation, CD files, images or installers, even one inside another. An image with several installers offers each
  edition it holds, an installed edition can be reinstalled, and the outcome shows at the top of the page. The new
  copy is built in a staging folder, checked, and only then replaces the old one, which stays in place if anything fails;
  saves and settings are kept.
- **Native Windows x64** and **native Linux x86_64** programs, with **experimental Steam Deck support**, from the static
  recompilation of the 1.2 executable shared by every supported release.
- **Six editions**, side by side, as in the table above; the official patch is optional.
- **Enhanced Renderer** (optional): the dungeon composed on the GPU at up to the 4:3 picture of 4K.
- **Picture**: Windowed or Borderless Fullscreen, monitor and graphics card choice, VSync, Letterbox or Stretch, Nearest
  Neighbor, Bilinear and Sharp filters, Integer scaling and Vivid color.
- **Enhanced video playback**: softened codec blocks, smoothed dither and subtitles in four languages.
- **Modern audio**: SDL3 mixing with a peak limiter, and the game's music through FluidSynth.
- **Controller support** with rebindable buttons, on Windows and Linux.
- **Languages**: the game text is the edition's own (**Original**), or English, Português (Brasil), Français or Deutsch;
  voices and movies stay with the edition. The program's own interface (launcher, F10 menu, map, objectives, Save Editor)
  is in Brazilian Portuguese when the game text is, and in English otherwise; it has no separate language setting.
- **Quality of life**: the F10 menu in game, Skip Dialogue, enemy health bars, frame counter, and portable `game/`,
  `user/` and `logs/` beside the program.
- **Cheats**: Infinite Health, Unlock All Doors, Unarmed Damage, Damage Multiplier and No Clip, Off by default.
- **Campaign GPS**: compass, minimap, waypoints and a Map & Objectives panel (F1) that point to the next action.
- **Save Editor** for attributes, skills, HP and the floor, with a full backup of the slot before every change. It
  imports slots from an original installation and converts the localized releases' 1.3 saves to 1.05.
- **Bug reporting**: one privacy-filtered log per report, a preview of everything sent, nothing sent before you press
  Send.
- **Automatic Updates** (see below).

## Automatic Updates

Built in from this first release, for the Windows package and the Linux AppImage.

- The launcher checks this repository's latest release each time it opens; **About > Updates** has **Check for updates**.
- A new version is announced with its release notes. Nothing is downloaded until you press **UPDATE NOW**; the download
  has a progress bar and **Cancel**.
- The package is accepted only when its size and SHA-256 match the release. SHA-256 checks integrity; it is not an
  independent signature.
- **RESTART TO UPDATE** installs it and opens the launcher again. A failed installation is rolled back.
- Imported GOG and retail copies, saves, settings, backups and logs are never touched.
- It needs a folder of your own that is writable, never administrator rights; Linux also needs `curl`.

This release has no newer release to update to: the first real update will be to the version that follows it.

## Validation

| System | Test group | Result |
| --- | --- | --- |
| Windows 11 x64 and Linux (WSL, Ubuntu) | Self-contained headless suite (`tools\test.ps1 -Full`): C++ suites, Python tests, Bug Report Worker tests; every fixture is generated by the tests | To be recorded on the release candidate |
| Windows and Linux | Import of thirteen real sources: the four GOG installations and their `CD` folders, the installed retail CD with its ISO, the retail BIN/CUE with and without `SK_P12.ZIP`, and the retail ISO and BIN/CUE alone | Pass: 13/13 on each platform, identical SHA-256 manifests, originals untouched |
| Windows | Import by hand of a GOG.com installer with its `.bin`, an ISO holding four GOG.com installers, a reinstallation, and the retail CD image | Imported; a ZIP without its CD image was refused with the reason |
| Windows and Linux | An update and a rolled-back update over each of the thirteen imports, with synthetic releases | Pass: 13/13 on each platform |
| Windows 11 x64 | Updater in the launcher, by hand: simulated 0.1.1 served locally | Pass |
| Windows | An update from a published GitHub release | Not done: it needs a release after this one |
| Linux desktop, Steam Deck | The launcher, the updater and the running game | Pending manual validation |
| Windows, Linux desktop, Steam Deck | The running game, picture, sound and controllers of every edition | Pending manual validation |

The automated tests run without a window, a sound device or a controller, on test builds rather than on the downloads, and
synthetic fixtures prove the importer's rules, not that a real release is accepted. The game itself is played by hand.
Importing an edition does not mean it has been played through: the localized editions and games imported from a CD alone
have been imported and checked, not played end to end, and the Russian edition has not been imported from its real ISO on
either platform yet.

## Known limitations

- The original FM (OPL3) music is not implemented; music is the game's HMP songs through FluidSynth.
- Inventory and much of the interface have not been played through end to end.
- The Save Editor does not edit inventory, quests or the exact position.
- Saves written by the localized releases' own executables (save version 1.3) are converted to 1.05 by changing their
  version mark; their save routines match the 1.2 ones, but no real 1.3 save was available and loading a converted save
  has not been tested in the running game.
- A game imported from the CD alone passes the automated checks with the real CDs, but has not been played. The same
  holds for the localized editions and the Russian edition, which play the 1.2 code over their own data.
- Importing from installers, ZIP files and disc images has been tried with real files by hand on Windows only; Linux is
  covered by headless tests.
- The Linux build and the Steam Deck support are **experimental**. Their state, feature by feature, is in
  [LINUX_PARITY.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/LINUX_PARITY.md); nothing there is marked verified without a recorded run.
- On Wayland the program cannot place its window; the monitor setting applies to Borderless Fullscreen.
- Linux writes no minidump; crash reports are text only.
- The Windows executables are not code-signed.

See [README.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/README.md), [LINUX.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/LINUX.md), [BUG_REPORTS.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/BUG_REPORTS.md) and
[storage-and-diagnostics.md](https://github.com/saulob/stonekeep-recomp/blob/v0.1.0/docs/storage-and-diagnostics.md).
