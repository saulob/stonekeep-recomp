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
| `CD\DATA\SK.EXE` (the executable of the retail CD or of a localized release) | the folder above `CD` |
| `DATA\SK.EXE` beside `DATA\MASTER`, in a folder not named `CD` | a copy of a CD on its own |
| an `.iso`, `.bin` or `.cue` image holding `DATA\SK.EXE` that no ready installation uses | the CD alone |
| `PATCH\SK_V12.EXE` | the folder above `PATCH` |
| `SK_V12.EXE` outside a `PATCH` folder | not an installation: reported as a stray executable |
| `SK.BAT`, `STONKEEP.PIF` only | a root without an executable (reported, never imported) |
| `SKDEMO.EXE`, `SKSAMPLE.EXE`, `PREVIEW.EXE/.DAT` | a demo or sample (reported, never imported) |

When two of these are nested, an executable wins over an install's own files, which win over a folder holding only the
CD's executable: a copied CD above a hard-disk install (`CD\` beside `C\STONEK\`) belongs to that install. A folder that
holds only the CD (no `CONFIG`, no `DATA` of its own) is the CD alone. `stonekeep_validate --cd-alone` also offers the `CD`
folder of an installation, and an image an installation uses, as a CD alone.

The CD folder (`DATA`, `MOVIES`, HMI drivers, `VOICES`) is the `CD` beside the executable, or the first `CD` that has a `DATA`
folder in an ancestor, up to the selected folder (the C and CD structure of a pre-installed copy). Executable and data are
always checked as one association: a French executable with German data is not an installation.

## Which edition it is

Never from a name. Each release has its own executable (`SK.EXE` for GOG.com English, `CD\DATA\SK.EXE` for the retail CD and
the localized GOG releases); a folder that keeps the official `PATCH\SK_V12.EXE` (the GOG releases, a pre-patched retail
copy, a folder an earlier version prepared) is also recognised by it, and releases that share it are told apart by their
data. The edition is the catalog entry (`config/game_versions.ini`) whose key files (CD `MASTER`, `DATA\GROUP24`, the
executable) match; when none matches or several tie, no edition is named and only what every candidate has in common is
reported. An executable found only in a disc image or the patch archive counts only when the install's own files agree.
A prepared install is validated as the edition it was imported as. The versions themselves are described in
[supported-versions.md](supported-versions.md).

Per candidate: **Ready**, **Incomplete** (supported executable, files missing or different), **Patch missing** (a 1.2 script
that neither the release's groups nor its own older script give, or a `PATCH` script on disk that is not the 1.2 one),
**Incompatible** (an executable no release uses), **Not supported** (a known release this port does not run),
**No executable**, **Demo**.

## Retail installations, CD images and the official patch

A retail copy (Interplay's 1995 CD, 1.05, plus the hard-disk install DOSBox or the installer leaves) is the GOG.com English
release without the 1.2 patch: the CD's `DATA\SK.EXE` is the 1.05 executable and its groups hold the older `WAHOOKA.S02` and
`DOMBUR.S10`. The catalog entry `retail-en` (`version = 1.05`, `prepared_version = 1.2`) is identified by that executable and
its own fingerprints. The 1.2 scripts are made from the CD's own (`[script.*]` byte edits, checked before and after) and
written loose to the prepared folder's `PATCH`; the recompiled 1.2 code plays the rest, so no 1.2 executable is needed.

- **CD images.** Besides folders, the search reads `.iso`, `.bin` (2048- or 2352-byte sectors, with or without its `.cue`) and
  `.cue` files as ISO 9660 (`src/core/disc_image.cpp`). Nothing is mounted; the image is read in place and only `DATA` and
  `MOVIES` are copied out. An image that holds no edition's CD is ignored; an ISO and a BIN of the same release are one CD.
- **The patch is optional.** `SK_P12.ZIP` (or the `SK_V12.ZIP` inside it, or a folder with the three files) is read by
  `src/core/zip_reader.cpp` and `inflate.cpp`; every entry is checked against its CRC-32 and the scripts against the catalog's
  SHA-256. It is used only when a script can be neither found nor made (a revision the catalog does not know), only in the
  prepared folder, and never changes the original. `stonekeep_validate --no-official-patch` leaves it aside.
- **Pairing.** Each installation takes the closest image and archive (most folders in common, then those above it). The
  image has to match the installation's edition by fingerprint (CD `MASTER`, groups), so an unrelated image or a demo is
  never paired. The launcher row says what the import adds: "the 1.2 script fixes are made from its own files; the CD is
  read from Stonekeep.cue".
- **The CD alone.** With no installation, the import makes the hard-disk part as Interplay's installer does for a full
  install: every `DATA\GROUPnn` of the CD is copied without its directory (2 + 22 x count bytes), and `CONFIG` is the
  one `SETUP.EXE` writes, with the CD on drive D (`src/core/cd_install.cpp`). A group whose directory does not fit the
  file stops the import before anything is written. The launcher row says "the hard-disk files are made from the CD, as
  its installer makes them", and `install.ini` records `hd_from_cd = 1`. The GOG.com releases' `CD` folders are
  imported the same way; GOG.com English is identified by the 1.2 executable its `CD\DATA` holds.
- **Localized releases.** Their own executables (`CD\DATA\SK.EXE`, which call themselves 1.3) identify them but are not
  recompiled: the same 1.2 code plays their data, as their GOG menu's "1.2" option does. Their groups already hold the 1.2
  scripts, so their `PATCH` folder is not needed.

## Importing

- One ready installation is imported at once; several open a window listing edition, original and prepared version, text and voice language, path and state.
  Only a ready row can be chosen; Enter or a double click imports, Escape or B cancels. Nothing is ever picked for the player and
  several are never imported together.
- The import writes `game/prepared/<edition>/{the identifying executable, CONFIG, DATA, CD/DATA, CD/MOVIES}`, plus the 1.2
  scripts in `PATCH` when the release's groups lack them, whatever the original's shape. DOSBox, installers, BATs and
  shortcuts are not copied. The original is only read, and the same installation gives the same files with or without the
  patch archive.
- Another edition is imported beside the others; a re-import keeps the edition's `savegame`; saves are separate per edition.
- A prepared install is found by the same search (point `-GamePath`, or the launcher, at `game\prepared`).

## From the command line (read-only)

```powershell
stonekeep_validate --discover "<folder>"                 # lists every installation found and why each is or is not ready
stonekeep_validate --source "<folder>" [--edition <id>] [--root <folder>]  # the one to use; several ready ones need --edition or --root
stonekeep_validate --source "<folder>" --import-to "<temp folder>/<edition>" --staging "<temp folder>/staging"
stonekeep_validate --discover "<folder>" --no-official-patch   # as above, without any patch archive in the selection
```

`tests/discovery_tests.cpp` builds synthetic installs in a temp folder. `STONEKEEP_REAL_INSTALLS=<folder>` adds a read-only
pass over real ones (it checks that nothing in the folder changed).

## Why the old import failed

`ValidateSource` and the build script looked for `SK.EXE` or `PATCH\SK_V12.EXE` only directly below the selected folder and assumed
`DATA` and `CD` beside it. A folder one level up ("a folder with several installs", `Stonekeep-Preinstalled\C\STONEK`) reached
the fallback "cannot read ...\SK.EXE".
