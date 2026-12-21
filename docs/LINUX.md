# Linux and Steam Deck (experimental)

Stonekeep Recompiled builds as a native Linux x86_64 program from the same recompiled C as the Windows build. It does not
use Wine, Proton, DOSBox or an emulator. It ships as one AppImage, `Stonekeep-Recompiled-v<version>-x86_64.AppImage`,
and runs on glibc 2.31 or newer (Ubuntu 20.04 and later, SteamOS 3).

**State:** the previous headless runs on Ubuntu 20.04 (glibc 2.31) passed without build warnings, including the
import of every supported edition (GOG English, French, German, Brazilian Portuguese and the retail CD), which is
byte-identical to the Windows import. It has not yet been run on a desktop, on GPU hardware or on a Steam Deck, and it is
not Deck Verified. Treat Linux and the Steam Deck as experimental until the rows of
[LINUX_PARITY.md](LINUX_PARITY.md) are RUNTIME VERIFIED.

[LINUX_PARITY.md](LINUX_PARITY.md) is generated from `tests/feature_contract.json` and gives each feature one of these
states, per platform:

| State | Meaning |
| --- | --- |
| IMPLEMENTED | the code and its tests are in the tree, but they were not run in this state |
| HEADLESS PASS | its automated suites passed without a window, a sound device or a controller |
| RUNTIME VERIFIED | checked in the running game by a person |
| PENDING MANUAL VALIDATION | implemented, waiting for a run on a real desktop, GPU or Steam Deck that tests cannot replace (`PENDING` in the table) |

## What is the same as on Windows

- The game: the same supported releases (GOG English, French, German, Brazilian Portuguese and the retail CD, installed
  or the CD alone, with or without Interplay's patch 1.2), the same import into `game/prepared/<edition>`, and the original installation is never
  modified.
- Launcher pages, `user/stonekeep.ini` with the same keys, the F10 menu, cheats, Save Editor, waypoints and
  objective tracking, text languages (en, pt-BR, fr, de), movie subtitles and the Bug Report page on the same service.
- Sound: SDL3 output (PipeWire, PulseAudio or ALSA). Music as Original FM (OPL3) on Nuked-OPL3 (`libnukedopl3.so`,
  built from the pinned source and bundled) with the game's own banks, or FluidSynth with the bundled GeneralUser GS
  SoundFont.
- Picture: the presenter and the Enhanced renderer are the D3D11 shaders ported to Vulkan through SDL3's GPU API, with the
  same filters, scaling, Vivid color, VSync and video enhancements. Without Vulkan the picture falls back to an
  SDL renderer, as Windows falls back to GDI.
- Controller: any gamepad SDL3 knows, mapped by position (south button = A). **View + Menu** pressed together opens and
  closes the F10 menu, which matters on a Steam Deck without a keyboard.

## What differs

| Area | Linux |
| --- | --- |
| Folders | Beside the AppImage when that folder is writable, else `$XDG_DATA_HOME/stonekeep-recompiled` (`~/.local/share/stonekeep-recompiled`). `STONEKEEP_PORTABLE_DIR` chooses another one ([storage-and-diagnostics.md](storage-and-diagnostics.md)). |
| File and folder pickers | The desktop uses zenity or kdialog. Gaming Mode (gamescope) and systems without either use the controller-friendly built-in browser. `STONEKEEP_FILE_CHOOSER=builtin` or `native` forces one. |
| Graphics card | The Graphics card setting lists the Vulkan devices and selects one through the Vulkan loader (`MESA_VK_DEVICE_SELECT`, NVIDIA PRIME offload). A selection already made in the environment (`DRI_PRIME`, `MESA_VK_DEVICE_SELECT`, ...) wins. |
| Window position | Wayland does not let a program place its window; the monitor setting applies to Borderless Fullscreen. |
| Crash report | `logs/stonekeep_NNN.crash.txt` and the crash block in the log. There is no minidump, so Attach crash report is not offered. |
| One session | A lock file in `$XDG_RUNTIME_DIR` replaces the Windows named mutex. |
| Fonts | The launcher and F10 menu use DejaVu, Noto or Liberation from the system. |

The Windows-only evidence tools (scene capture comparison, navigation evidence) are not built on Linux; their results do
not depend on the platform.

## Requirements

- x86_64 Linux with glibc 2.31 or newer: Ubuntu 20.04 and later, Debian 11 and later, Fedora, Arch, SteamOS 3.
- A Vulkan driver (Mesa RADV, ANV, NVK or the NVIDIA driver). Without one the picture falls back to the SDL renderer.
- X11 or Wayland. SDL3 is inside the AppImage; nothing else needs to be installed.
- FUSE lets the AppImage mount itself; without it the AppImage extracts itself instead.
- Optional: `zenity` or `kdialog` for the system folder picker.

## Playing

1. `chmod +x Stonekeep-Recompiled-v<version>-x86_64.AppImage` (or Properties > Permissions > Allow executing) and start
   it.
2. On **Play**, open **Import Game File or Folder...** and choose **Import Game File** (ISO, BIN, CUE, ZIP or a GOG.com
   installer) or **Import Game Folder**.
3. Press Play.

Direct import, GOG.com installer import and the [Russian edition](supported-versions.md#russian) await Linux
validation.

Without FUSE the AppImage extracts itself to a temporary folder and runs from there; nothing needs to be installed.
`APPIMAGE_EXTRACT_AND_RUN=1` forces that mode, and `--appimage-extract` unpacks the AppImage into `squashfs-root` for a
look inside. Wine and Proton are not needed and should not be used: the AppImage is a native Linux program.

### Folders

`game/`, `user/` and `logs/` are created beside the AppImage file when that folder is writable, never inside the
AppImage. Otherwise they go to `$XDG_DATA_HOME/stonekeep-recompiled` (`~/.local/share/stonekeep-recompiled`).
`STONEKEEP_PORTABLE_DIR=/some/folder` chooses the folder explicitly. Details in
[storage-and-diagnostics.md](storage-and-diagnostics.md).

### Updates

The launcher checks GitHub for a newer release when it opens, and **About > Updates** checks on request. Nothing is
downloaded until you choose **Update now**; **Restart to update** then replaces the AppImage you started and opens the
new one.

- The AppImage file is replaced in one step, keeps its name and stays executable, so desktop shortcuts and Steam entries
  keep working. The read-only mount is never written to. If the new file cannot take its place or cannot be started, the
  previous AppImage is restored.
- The download is accepted only when its size and SHA-256 match the release and it is an x86_64 AppImage.
- `game/`, `user/` and `logs/` are not touched, wherever they are.
- The AppImage and its folder must belong to you and be writable only by you; a shared folder such as `/tmp` or a
  read-only one is refused with the reason. Started through a symbolic link, the file the link points to is updated.
- `curl` must be installed (it is on SteamOS and most distributions). Without FUSE, updates work the same way.

On a Steam Deck the update panel is used with the controller in Desktop and Gaming Mode, without a keyboard. Like the
rest of the Linux port, it has not yet been tried on a Deck.

### Logs and crash reports

Every session writes `logs/stonekeep_NNN.log` (the launcher `logs/launcher_NNN.log`). A crash adds a report block to the
log and writes `logs/stonekeep_NNN.crash.txt`; there is no minidump on Linux. The launcher's Bug Report page sends one log
with a preview of everything that goes out ([BUG_REPORTS.md](BUG_REPORTS.md)).

### Steam Deck

Desktop Mode:

1. Copy the AppImage to a folder of its own on the Deck, for example `~/Games/Stonekeep`: the program
   creates its folders beside it.
2. Right-click the AppImage > Properties > Permissions > Is executable (or `chmod +x` in Konsole).
3. Start it once from Desktop Mode and import the game: the system folder picker is used there.
4. In Steam, **Games > Add a Non-Steam Game to My Library**, browse to the AppImage and add it. No compatibility tool
   (Proton) is needed; leave "Force the use of a specific Steam Play compatibility tool" off.

Gaming Mode:

1. Start Stonekeep Recompiled from the library. The launcher opens.
2. In the built-in browser, move with the d-pad. A opens a folder or selects a file. In folder mode,
   **Choose this folder** imports it. Removable cards are under `/run/media`.
3. In game, the left stick and the d-pad move and turn, the right stick moves the cursor, X and A are the mouse buttons,
   and **View + Menu** opens the F10 menu.

The Deck's screen is 1280x800 (16:10). The 4:3 game picture is pillarboxed at full height (about 1067x800); with Integer
scaling it fills the screen exactly as four times 320x200, which is how the original DOS picture was shown. Movies are
letterboxed. None of this has been tried on a Deck yet.

## Building

The release build environment is Ubuntu 20.04, whose glibc is the oldest the AppImage supports. On Windows it is the WSL
distribution `UbuntuBuild`, provisioned once for all projects and checked with `ub-doctor`; `ci-deps.sh` does nothing there.
On a fresh, separate Ubuntu 20.04 machine or container, run once as root (it needs network access and changes system packages):

```bash
sudo bash packaging/linux/ci-deps.sh
```

It installs clang 20, CMake 3.31.8, Ninja, glslang 15.1.0, OpenSSL 3.5.9 and SDL 3.4.16, each from a pinned and verified
source. FluidSynth is fetched by CMake from its pinned commit at the first configure, as on Windows. Python 3 with
`capstone` and `pefile` (`tools/requirements.txt`) is needed to generate the recompiled C from your own copy of
Interplay's 1.2 executable (`SK.EXE` of GOG.com English, or `PATCH/SK_V12.EXE`). When `test-deps.sh` (under Testing)
has run, `tools/build.sh` and `tools/test.sh` use its Python by themselves, with no virtual environment to activate.

```bash
bash tools/build.sh --game /path/to/Stonekeep   # generate src/recomp/gen when missing, build build/cmake/linux/stonekeep
bash tools/build.sh --skip-lift                 # reuse src/recomp/gen (for example generated by tools/build.ps1)
bash tools/build.sh --release --skip-lift       # build/cmake/linux-release, what the AppImage ships
bash tools/test.sh                              # the importer focus and the quick shared checks
bash tools/test.sh --full                       # every headless check
bash tools/test.sh --platform                   # the Linux port's own checks
bash tools/test.sh --verbose                    # every line instead of the compact area; logs in build/logs/validation
```

`tools/build.sh` uses at most four compile jobs (`--jobs N` to change it). It never starts the program unless `--run` is
given. A development build keeps `game/`, `user/` and `logs/` at the repository root, as on Windows.

In `UbuntuBuild` the Linux scripts enter `ub-run` by themselves (project `stonekeep`; configuration `dev` for `tools/build.sh`,
`test` for `tools/test.sh`, `release` for the packaging scripts): one run per project and configuration, a private temporary
folder, at most four workers. The sources mirror of the packaging build (`STONEKEEP_WSL_BUILD_DIR` when set) is the work
directory of the run, `/var/lib/ubuntu-build/work/stonekeep/release`; outside `ub-run` it is `~/.cache/stonekeep-recomp-build`.

## Testing

`tools/test.sh` opens no window and plays no sound, and needs no game file ([TESTING.md](TESTING.md)). To run every check, install the test tools once, also as root on
Ubuntu 20.04 (`UbuntuBuild` provisions them on request with `provision-focal.sh --test-deps stonekeep`, which runs this script):

```bash
sudo bash packaging/linux/test-deps.sh
```

It puts Node.js, a Python environment with `capstone`, `unicorn` and `pillow`, and Lavapipe (Mesa's software Vulkan,
built from a pinned source) under `/opt/stonekeep-test`, without replacing any system library. With them
`tools/test.sh` also runs the Worker tests, the emulation suites and the renderer tests on a Vulkan device; without them
those checks are skipped or only compile the shaders.

To compare the two renderers pixel by pixel, run `tools\test.ps1 -SceneParity` on Windows and
`bash tools/test.sh --scene-parity` on Linux in the same checkout, in either order; the second one compares the pictures
in `build/logs/test/scene`.

## Packaging

```bash
bash tools/package-linux.sh            # dist/Stonekeep-Recompiled-v<version>-x86_64.AppImage and .sha256
```

From Windows, `tools/package-release.ps1` builds the Windows ZIP and then the AppImage in the WSL distribution given by
`-WslDistro` (default `UbuntuBuild`), from a copy of the sources in the work directory described above. The pinned
downloads (appimagetool, SoundFont) and the reviewed AppImage runtime are shared with the other projects through
`$UB_DL_CACHE` and `$UB_RUNTIME_STORE`. The AppImage runtime is built from a pinned
type2-runtime commit with one patch (`patches/appimage-runtime`) that makes it extract and run when FUSE is missing;
appimagetool is pinned by version and SHA-256. The package checks refuse game data, saves, settings, logs, debug symbols
(they go to a separate `-symbols` folder), local paths and any library that needs a glibc newer than 2.31.

`packaging/linux/headless-test.sh <AppImage>` starts the program from the command line with a missing game folder, in
every AppImage start mode, and checks where its data goes. It opens no window and starts neither the launcher nor the game.

`packaging/linux/smoke-test.sh <AppImage>` starts the launcher on a virtual display and checks that it stays open and
writes beside the AppImage. It opens a window on that display, so it is run by hand, in a container of the distribution to
check.

## Troubleshooting

- **Nothing happens when the AppImage is started**: start it from a terminal to see its messages. Make sure it is
  executable. If FUSE is missing, it extracts itself; `APPIMAGE_EXTRACT_AND_RUN=1` forces that.
- **The update check or download fails**: install `curl` if it is missing; `logs/launcher_NNN.log` holds the reason.
- **There is no Update now button**: the panel says why. The usual reason is a shared or read-only folder: move the
  AppImage to a folder of your own.
- **The picture uses the SDL renderer**: the log says why Vulkan did not start. Check the driver with `vulkaninfo`, and
  on a hybrid laptop choose the card in Graphics.
- **No folder dialog**: install `zenity` or `kdialog`, or set `STONEKEEP_FILE_CHOOSER=builtin`.
- **The window opens on the wrong monitor**: on Wayland the compositor places windows; use Borderless Fullscreen with the
  monitor setting.
- **No sound**: SDL3 picks PipeWire, PulseAudio or ALSA by itself; `SDL_AUDIO_DRIVER=pulseaudio` (or `alsa`) chooses
  one.
- **The data is not beside the AppImage**: its folder was read-only, so `~/.local/share/stonekeep-recompiled` is used. Move
  the AppImage to a writable folder, or set `STONEKEEP_PORTABLE_DIR`.

When reporting a Linux problem, add the distribution, the GPU and driver, and on a Steam Deck whether Desktop or Gaming
Mode was used.
