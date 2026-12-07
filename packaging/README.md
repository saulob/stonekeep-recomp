# Packaging

A distribution (a zip, an installer, an AppImage) holds the executables, their runtime libraries, `assets/`, `config/`, the
licenses and the icons. It never holds anything the player or the developer produced:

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
is writable and under `$XDG_DATA_HOME/stonekeep-recompiled` otherwise (path resolution only; the Linux renderer is not
implemented and nothing here has been run on Linux).
