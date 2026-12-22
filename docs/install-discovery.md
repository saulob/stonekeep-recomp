# Finding and importing the original installations

The launcher, `stonekeep_validate`, the importer and `tools/build.ps1` answer "which Stonekeep installations are in this folder?"
with the same rules: `src/core/discovery.cpp` (C++) and `Get-ExeCandidates` / `Get-InstallRoot` / `Get-CdRoot` /
`Test-OriginalInstall` in `tools/build.ps1` (PowerShell port, tested against synthetic installs in `tests/test_original_validation.py`).

## Direct files

**Import Game File** and the validator's `--source` also accept a single ISO, BIN, CUE, ZIP or GOG.com installer (EXE). A BIN must have a
recognizable ISO 9660 data track (2048-byte sectors or 2352-byte sectors with a 16- or 24-byte prefix). The CUE
reader resolves companion names beside the sheet, ignoring case. It refuses absolute paths and traversal.

ZIP files use stored or Deflate entries with CRC checks. The limits are 1 GiB for the archive or any one file,
2 GiB expanded and 20,000 entries. Unsafe paths, links, duplicate names, encryption, split archives and ZIP64
are refused. A private temporary copy feeds the same discovery and import transaction as a selected folder.
An archive may contain an installation, a CD folder, an ISO or a BIN/CUE pair. A patch ZIP alone is insufficient.
The [Russian edition](supported-versions.md#russian) has an additional cabinet and inner image
fingerprint check. The launcher keeps only the selected source path in settings.

## GOG.com installers

`src/core/inno_setup.cpp` reads Inno Setup 5.5 and 5.6 Unicode installers, the format of GOG.com's offline
installers, without starting them. It parses the setup header and file list, decodes the LZMA1, LZMA2 or stored
chunks, undoes the x86 call filter, joins GOG Galaxy's zlib parts and checks every file's SHA-1. Only files bound for
the application folder are kept; DOSBox, temporary and helper files are skipped. The data files (`setup-1.bin`,
or `SETUP_ST.BIN` on a CD) must sit beside the EXE, matched without regard to case. Password-protected installers,
other Inno Setup versions, unsafe or duplicate paths, damaged data, a missing data file and archives over 8 GiB
expanded are refused. The files are unpacked into a private temporary folder, searched like a selected folder (the
result may be an installation, a CD folder or a CD image) and imported through the same transaction; the temporary
folder is removed afterwards and the player sees only the original file's name.

An installer is searched for when a selected folder, ZIP or image holds no ready installation: every other EXE in the
folder, and every EXE on an image that has no `DATA\SK.EXE`. GOG.com's CD-ROM compilation therefore offers its four
editions, and an image that holds a single installer imports the CD that installer carries.

## What is searched

The folder the player selects is depth 0. Subfolders are searched down to **five levels**, at most 20,000 folders, in name order.

- Never outside the selected folder: a symlink or junction is followed only when its target is inside it; one that leaves it is
  counted and skipped. A visited set (canonical paths) ends cycles and merges the same install reached twice.
- Game files are never read or imported through a link, wherever it points: the import stops with "Cannot import a linked game
  file." Replace the link with the real file or folder.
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

Selecting the CD's own `INSTALL.EXE`, or any other program that is no Inno Setup installer and has `DATA\SK.EXE` and
`DATA\MASTER` beside it, is the same as selecting its folder. The program is never run. An edition whose CD is also sold by
GOG.com (French) is named as the CD when only the CD was imported (`cd_name` in the catalog, `original_cd` in `install.ini`);
its id, folder and saves do not change.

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

## An unknown executable, wherever it is

The executable is looked for at every place the catalog names (`SK.EXE`, `CD\DATA\SK.EXE`, `PATCH\SK_V12.EXE`), on disk,
inside the CD's disc image (ISO, BIN/CUE, also inside a ZIP or a GOG.com installer) or in the official patch archive, and
a file that is none of the known executables (size and SHA-256) makes the candidate **Incompatible**, with its hash in the
reason. Earlier the fallback skipped the CD paths and required the file on disk, so an unknown `CD\DATA\SK.EXE` in a
disc image was reported as "no Stonekeep executable". A known executable whose game data matches no release says so
instead. Neither is ever accepted: the import needs a catalogued release.

With `DiscoveryOptions::diagnostics` (the launcher always sets it; `stonekeep_validate --diagnose` does too) a search
that leaves candidates that cannot be imported describes each of them (`src/core/edition_diagnostics.cpp`): the hashes
computed while validating are reused, the rest are streamed once (files over 1 GiB are not hashed), progress is reported
in bytes and the search's cancel stops it. The launcher logs the result between `edition diagnostics begin: attempt N` and
`edition diagnostics end: attempt N`, keeps that session's log, and the Bug Report page offers it
([BUG_REPORTS.md](BUG_REPORTS.md)). Only file names are written, never folders, and nothing is executed, copied or sent.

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
stonekeep_validate --discover "<file or folder>" --diagnose    # also prints the diagnostics of what cannot be imported
```

`tests/discovery_tests.cpp` builds synthetic installs in a temp folder. `STONEKEEP_REAL_INSTALLS=<folder>` adds a read-only
pass over real ones (it checks that nothing in the folder changed).

## Why the old import failed

`ValidateSource` and the build script looked for `SK.EXE` or `PATCH\SK_V12.EXE` only directly below the selected folder and assumed
`DATA` and `CD` beside it. A folder one level up ("a folder with several installs", `Stonekeep-Preinstalled\C\STONEK`) reached
the fallback "cannot read ...\SK.EXE".

## Replacing an installed edition

The import writes the new files to `user/cache/staging`, validates them, then swaps folders in two renames: the installed
edition becomes `<edition>.old`, the staged folder becomes `<edition>`. Saves, `CONFIG` and `.sav`/`.dat` files of the old
folder are copied into the staged one first. If the second rename fails the first is undone and the old edition stays.

Windows refuses to rename a folder while any program has a file inside it open, answering "Access is denied" (or a
sharing violation). A virus scanner or indexer does that for a moment after files are written, so both renames are retried
for up to ten seconds, and only for those errors. A failure names the step (`backup`, `commit`, `recover`, `cleanup`),
the operation, the native error code, the two paths, the attempts, the rollback result and the state of the previous
edition in the session log (`import transaction failed: ...`); the player sees the reason and that the installation was kept.

One import runs at a time in a prepared folder, whichever edition and however many launchers are open. It takes an
exclusive lock on `game/prepared/import.lock` before it recovers, stages, swaps or removes anything, and keeps it until the
swap, any rollback and the cleanup are done. A second import is refused at once, before it touches a file, with "Another
import or reinstallation is running"; so is an import while a game session is running. The lock is the system's own
(a handle opened without sharing and deleted on close on Windows, `flock` on a file only its holder unlinks on Linux), so it
is released when the process ends, even by a crash, and a lock file left behind by a crash holds nothing. A lock that cannot
be taken (a read-only folder) refuses the import too.

An import that stopped between the renames leaves the edition in `<edition>.old` with no `<edition>`: the next import, once it
holds the lock, puts it back before doing anything else. A `.old` beside an existing edition is a backup whose removal failed;
it is removed by the next import only after the installed edition validates, and kept, with the import refused, when it does
not. A staging folder left by a process that died stays in `user/cache/staging` until it is deleted by hand.

A ZIP (or folder) whose DOSBox configuration mounts `CD\Stonekeep.iso` but whose `CD` folder holds only a placeholder is
refused as incomplete, and the message names the missing image.
