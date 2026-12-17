# Packaging

A distribution (a zip, an installer, an AppImage) holds the executables (on Windows also the update helper
`trg-updater.exe`), their runtime libraries, `assets/`, `config/`, the licenses and the icons. It never holds anything the player or the developer produced:

| Never packaged | Where it lives |
| --- | --- |
| The original game's files, prepared by the installer | `game/` |
| Saves, the port's settings, the game's own CONFIG, caches | `user/` |
| Numbered logs, crash reports, minidumps (`*.dmp`), Alt+F8 captures (`stonekeep_NNN/scene_capture_N`), diagnostics | `logs/` (`build/logs` in development) |
| Staging and other temporary folders | `user/cache/staging` |
| Build output and build logs | `build/` |
| Developer paths (`.git`, `.claude`, `research-venv`, `__pycache__`) | the working tree |

The same list is in `.gitignore`. A packaging script must start from an explicit list of what goes in and then check the
result against the table above; none of those paths may appear in the archive. `tests/test_launcher_contract.py` checks
that `.gitignore` keeps them out of the repository.

The portable layout is created by the program itself on first run next to the executable (`game/prepared`, `user`,
`logs`); a package ships none of these folders. On Linux an AppImage keeps them beside the `.AppImage` file when that folder
is writable and under `$XDG_DATA_HOME/stonekeep-recompiled` otherwise.

| Script | Output |
| --- | --- |
| `tools/package.ps1` | `dist/Stonekeep-Recompiled-v<version>-windows-x64.zip` and `.sha256` from `build/stage-release` |
| `tools/package-linux.sh` | `dist/Stonekeep-Recompiled-v<version>-x86_64.AppImage` and `.sha256` (Ubuntu 20.04, glibc 2.31) |
| `tools/package-release.ps1` | both, the AppImage through the WSL distribution `UbuntuBuild` (`tools/package-release-linux.sh`) |

Both scripts check what they wrote against the table above (names, file types and the developer's paths) before the
checksum is written; the AppImage check also rejects any ELF that needs a glibc newer than 2.31 and any bundled glibc part.
Debug information goes to `dist/<name>-symbols`, which is never packaged. `packaging/linux/` holds the AppImage's `AppRun`,
desktop entry, the Ubuntu 20.04 build environment of a separate machine (`ci-deps.sh`; `UbuntuBuild` is provisioned centrally) and a manual smoke test; `patches/appimage-runtime/` pins
the AppImage runtime (type2-runtime with the extract-and-run fallback when FUSE is missing). Names come from
`config/release.json`, the version from `VERSION`. With `-SkipBuild` (`--skip-build`) the scripts ask Ninja for the Release build's
pending work and refuse to package when there is any; on Windows the staged program must also be the Release build's. Nothing is uploaded or published by any of them; see docs/LINUX.md.
