# Finding and importing the original installations

The launcher, `stonekeep_validate`, the importer and `tools/build.ps1` answer "which Stonekeep installations are in this folder?"
with the same rules: `src/core/discovery.cpp` (C++) and `Get-ExeCandidates` / `Get-InstallRoot` / `Get-CdRoot` /
`Test-OriginalInstall` in `tools/build.ps1` (PowerShell port, tested against synthetic installs in `tests/test_original_validation.py`).

## What is searched

The folder the player selects is depth 0. Subfolders are searched down to **five levels**, at most 20,000 folders, in name order.

- Never outside the selected folder: a symlink or junction is followed only when its target is inside it; one that leaves it is
  counted and skipped. A visited set (canonical paths) ends cycles and merges the same install reached twice.
- A folder that cannot be read (access denied) is counted and reported; the search goes on.
- Nothing else is read: no other disk, no registry, no scan of the machine. DOSBox `.conf` files are read as text, only to say
  which CD an installation expects; no executable, BAT, installer or DOSBox is ever started.

## What counts as an installation root

| Found | Root |
|---|---|
| `SK.EXE` (any case) | the folder that holds it |
| `CD\DATA\SK.EXE` (a localized executable of the CD) | the folder above `CD` |
| `PATCH\SK_V12.EXE` | the folder above `PATCH` |
| `SK_V12.EXE` outside a `PATCH` folder | not an installation: reported as a stray executable |
| `SK.BAT`, `STONKEEP.PIF` only | a root without an executable (reported, never imported) |
| `SKDEMO.EXE`, `SKSAMPLE.EXE`, `PREVIEW.EXE/.DAT` | a demo or sample (reported, never imported) |

The CD folder (`DATA`, `MOVIES`, HMI drivers, `VOICES`) is the `CD` beside the executable, or the first `CD` that has a `DATA`
folder in an ancestor, up to the selected folder (the C and CD structure of a pre-installed copy). Executable and data are
always checked as one association: a French executable with German data is not an installation.

## Which edition it is

Never from a name. The four GOG releases share one executable (`PATCH\SK_V12.EXE`, or `SK.EXE` for English). The edition is the
catalog entry (`config/game_versions.ini`) whose key files (CD `MASTER`, `DATA\GROUP24`, the executable) match; when none
matches or several tie, no edition is named and only what every candidate has in common is reported. A prepared install is
validated as the edition it was imported as.

Per candidate: **Ready**, **Incomplete** (supported executable, files missing or different), **Patch missing** (only the official
1.2 patch's files), **Incompatible** (an executable no release uses), **Not supported** (a known release this port does not run),
**No executable**, **Demo**.

## Retail installations, CD images and the official patch

A retail copy (Interplay's 1995 CD plus the hard-disk install DOSBox or the installer leaves) is the GOG.com English release
without the 1.2 patch: the hard-disk groups and the CD are the 1.0 files, and the patch's `SK_V12.EXE`, `WAHOOKA.S02` and
`DOMBUR.S10` are what GOG.com merged into its groups. The catalog entry `retail-en` describes that state (`version = 1.0`,
`prepared_version = 1.2`, `official_patch = 1`) with its own fingerprints; the prepared folder is the 1.2 layout (patch files
loose in `PATCH`, exactly as the localized GOG releases), so it needs no executable beyond the one already supported.

- **CD images.** Besides folders, the search reads `.iso`, `.bin` (2048- or 2352-byte sectors, with or without its `.cue`) and
  `.cue` files as ISO 9660 (`src/core/disc_image.cpp`). Nothing is mounted; the image is read in place and only `DATA` and
  `MOVIES` are copied out. An image that holds no edition's CD is ignored; an ISO and a BIN of the same release are one CD.
- **The patch.** `SK_P12.ZIP` (or the `SK_V12.ZIP` inside it, or a folder with the three files) is read by
  `src/core/zip_reader.cpp` and `inflate.cpp`; every entry is checked against its CRC-32 and the files against the catalog's
  SHA-256. The patch is used only for files an installation lacks (a pre-patched copy keeps its own, byte for byte), only in
  the prepared folder, and never changes the original.
- **Pairing.** Each installation takes the closest image and archive (most folders in common, then those above it). The
  image has to match the installation's edition by fingerprint (CD `MASTER`, groups), so an unrelated image or a demo is
  never paired. The launcher row says what the import adds: "the official 1.2 patch from SK_P12.ZIP is added; the CD is
  read from Stonekeep.cue".
- **Not supported on purpose.** The localized releases' own executables (`CD\DATA\SK.EXE`, version string 1.3) stay refused:
  their code differs from the recompiled 1.2 executable. The same GOG folders play with the supported 1.2 executable over
  their data, which is what is imported.

## Importing

- One ready installation is imported at once; several open a window listing edition, original and prepared version, text and voice language, path and state.
  Only a ready row can be chosen; Enter or a double click imports, Escape or B cancels. Nothing is ever picked for the player and
  several are never imported together.
- The import writes `game/prepared/<edition>/{SK.EXE or PATCH, CONFIG, DATA, CD/DATA, CD/MOVIES}`, whatever the original's shape.
  DOSBox, installers, BATs, shortcuts and the localized `CD\DATA\SK.EXE` are not copied. The original is only read.
- Another edition is imported beside the others; a re-import keeps the edition's `savegame`; saves are separate per edition.
- A prepared install is found by the same search (point `-GamePath`, or the launcher, at `game\prepared`).

## From the command line (read-only)

```powershell
stonekeep_validate --discover "<folder>"                 # lists every installation found and why each is or is not ready
stonekeep_validate --source "<folder>" [--edition <id>] [--root <folder>]  # the one to use; several ready ones need --edition or --root
stonekeep_validate --source "<folder>" --import-to "<temp folder>/<edition>" --staging "<temp folder>/staging"
```

`tests/discovery_tests.cpp` builds synthetic installs in a temp folder. `STONEKEEP_REAL_INSTALLS=<folder>` adds a read-only
pass over real ones (it checks that nothing in the folder changed).

## Why the old import failed

`ValidateSource` and the build script looked for `SK.EXE` or `PATCH\SK_V12.EXE` only directly below the selected folder and assumed
`DATA` and `CD` beside it. A folder one level up ("a folder with several installs", `Stonekeep-Preinstalled\C\STONEK`) reached
the fallback "cannot read ...\SK.EXE".
