# Linux and Steam Deck (experimental)

Stonekeep Recompiled builds as a native Linux x86_64 program from the same recompiled C as the Windows build. It does not
use Wine, Proton, DOSBox or an emulator. It ships as one AppImage, `Stonekeep-Recompiled-v<version>-x86_64.AppImage`,
and runs on glibc 2.31 or newer (Ubuntu 20.04 and later, SteamOS 3).

**State:** the port builds without warnings on Ubuntu 20.04 (glibc 2.31) and its headless test suites pass, including the
import of every supported edition (GOG English, French, German, Brazilian Portuguese and the retail CD), which is
byte-identical to the Windows import. It has not yet been run on a desktop, on GPU hardware or on a Steam Deck.
What has been checked, and how, is listed feature by feature in [LINUX_PARITY.md](LINUX_PARITY.md), which is generated from
`tests/feature_contract.json`. Treat Linux and the Steam Deck as experimental until those rows are RUNTIME VERIFIED.

## What is the same as on Windows

- The game: the same supported releases (GOG English, French, German, Brazilian Portuguese and the retail CD with patch
  1.2), the same import into `game/prepared/<edition>`, and the original installation is never modified.
- Launcher pages, `user/stonekeep.ini` with the same keys, the F10 menu, cheats, Save Editor, campaign GPS, text
  languages (en, pt-BR, fr, de), movie subtitles and the Bug Report page on the same service.
- Sound: SDL3 output (PipeWire, PulseAudio or ALSA) with FluidSynth and the bundled GeneralUser GS SoundFont.
- Picture: the presenter and the Enhanced renderer are the D3D11 shaders ported to Vulkan through SDL3's GPU API, with the
  same filters, scaling, Vivid color, frame limit and video enhancements. Without Vulkan the picture falls back to an
  SDL renderer, as Windows falls back to GDI.
- Controller: any gamepad SDL3 knows, mapped by position (south button = A). **View + Menu** pressed together opens and
  closes the F10 menu, which matters on a Steam Deck without a keyboard.

## What differs

| Area | Linux |
| --- | --- |
| Folders | Beside the AppImage when that folder is writable, else `$XDG_DATA_HOME/stonekeep-recompiled` (`~/.local/share/stonekeep-recompiled`). `STONEKEEP_PORTABLE_DIR` chooses another one ([storage-and-diagnostics.md](storage-and-diagnostics.md)). |
| Folder picker | The system picker (zenity or kdialog) on a desktop. In Gaming Mode (gamescope), or when neither is installed, the launcher shows its own folder browser, usable with the controller. `STONEKEEP_FILE_CHOOSER=builtin` or `native` forces one. |
| Graphics card | The Graphics card setting lists the Vulkan devices and selects one through the Vulkan loader (`MESA_VK_DEVICE_SELECT`, NVIDIA PRIME offload). A selection already made in the environment (`DRI_PRIME`, `MESA_VK_DEVICE_SELECT`, ...) wins. |
| Window position | Wayland does not let a program place its window; the monitor setting applies to Borderless Fullscreen. |
| Crash report | `logs/stonekeep_NNN.crash.txt` and the crash block in the log. There is no minidump, so Attach crash report is not offered. |
| One session | A lock file in `$XDG_RUNTIME_DIR` replaces the Windows named mutex. |
| Fonts | The launcher and F10 menu use DejaVu, Noto or Liberation from the system. |

The Windows-only evidence tools (scene capture comparison, navigation evidence) are not built on Linux; their results do
not depend on the platform.

## Playing

1. `chmod +x Stonekeep-Recompiled-v<version>-x86_64.AppImage` and start it.
2. On the Play page, choose the folder of your Stonekeep installation, or a folder that holds it.
3. Press Play.

Without FUSE the AppImage extracts itself to a temporary folder and runs from there; nothing needs to be installed.

### Steam Deck

Copy the AppImage to a folder on the Deck (for example `~/Games/Stonekeep`), add it to Steam as a non-Steam game and
start it from Gaming Mode. The launcher uses its own folder browser there: move with the d-pad, A opens a folder, and
**Choose this folder** imports it. Removable cards are under `/run/media`. In game, the right stick moves the cursor and
View + Menu opens the F10 menu. None of this has been tried on a Deck yet.

## Building

The release build environment is Ubuntu 20.04, whose glibc is the oldest the AppImage supports. On a fresh Ubuntu 20.04
machine, container or WSL distribution, run once as root (it needs network access and changes system packages):

```bash
sudo bash packaging/linux/ci-deps.sh
```

It installs clang 20, CMake 3.31.8, Ninja, glslang 15.1.0, OpenSSL 3.5.9 and SDL 3.4.16, each from a pinned and verified
source. FluidSynth is fetched by CMake from its pinned commit at the first configure, as on Windows. Python 3 with
`capstone` and `pefile` (`tools/requirements.txt`) is needed to generate the recompiled C from your own `SK.EXE`.

```bash
bash tools/build.sh --game /path/to/Stonekeep   # generate src/recomp/gen when missing, build build/cmake/linux/stonekeep
bash tools/build.sh --skip-lift                 # reuse src/recomp/gen (for example generated by tools/build.ps1)
bash tools/build.sh --release --skip-lift       # build/cmake/linux-release, what the AppImage ships
bash tools/test.sh                              # every headless check
bash tools/test.sh --platform                   # the Linux port's own checks
```

`tools/build.sh` uses at most four compile jobs (`--jobs N` to change it). It never starts the program unless `--run` is
given. A development build keeps `game/`, `user/` and `logs/` at the repository root, as on Windows.

## Testing

`tools/test.sh` opens no window and plays no sound. To run every check, install the test tools once, also as root on
Ubuntu 20.04:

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
`-WslDistro`, from a copy of the sources in that distribution's home. The AppImage runtime is built from a pinned
type2-runtime commit with one patch (`patches/appimage-runtime`) that makes it extract and run when FUSE is missing;
appimagetool is pinned by version and SHA-256. The package checks refuse game data, saves, settings, logs, debug symbols
(they go to a separate `-symbols` folder), local paths and any library that needs a glibc newer than 2.31.

`packaging/linux/headless-test.sh <AppImage>` starts the program from the command line with a missing game folder, in
every AppImage start mode, and checks where its data goes. It opens no window and starts neither the launcher nor the game.

`packaging/linux/smoke-test.sh <AppImage>` starts the launcher on a virtual display and checks that it stays open and
writes beside the AppImage. It opens a window on that display, so it is run by hand, in a container of the distribution to
check.
