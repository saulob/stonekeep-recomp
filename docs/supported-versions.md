# Supported versions of Stonekeep

Every supported release plays the same recompiled code, that of Interplay's 1.2 executable, over its own data, its own
text and its own voices. The launcher recognises the release by its own files, prepares it beside the program and never
changes the original. No release needs Interplay's patch archive (`SK_P12.ZIP`) or the `PATCH` folder of the GOG.com
releases. The catalog is `config/game_versions.ini`; how a folder is searched is in [install-discovery.md](install-discovery.md).

## Releases

| Release | Language (text / voices) | Its own executable | Size | SHA-256 | It says | Import |
| --- | --- | --- | --- | --- | --- | --- |
| GOG.com English | English / English | `SK.EXE` | 1,203,449 | `5517ddeb...cdbdddd2` | 1.2 | supported |
| Retail CD-ROM, English (1995) | English / English | `DATA\SK.EXE` on the CD | 1,203,009 | `a9ef6071...eba1d63a` | 1.05 | supported: installed copy plus its CD, or the CD alone |
| GOG.com French | French / English | `CD\DATA\SK.EXE` | 1,216,333 | `61fb6be3...483dcb09` | README 1.05, executable 1.3 | supported |
| French CD-ROM (1995) | French / English | `DATA\SK.EXE` on the CD | 1,216,333 | `61fb6be3...483dcb09` | as GOG.com French | supported: the CD alone ([details](#the-french-cd-rom)) |
| GOG.com German | German / German | `CD\DATA\SK.EXE` | 1,201,945 | `dc729e4f...5b772416` | README 1.1, executable 1.3 | supported |
| GOG.com Brazilian Portuguese | Brazilian Portuguese / English | `CD\DATA\SK.EXE` | 1,214,833 | `e9def6e1...c1a79acd` | README 1.05, executable 1.3 | supported |
| Russian v1.05, an unofficial third-party compilation ([details](#russian)) | English / Russian | `CD\DATA\SK.EXE` of its CD | 1,203,009 | `a9ef6071...eba1d63a` | 1.05 | supported: its ISO |
| Interplay's official patch 1.2 (`SK_P12.ZIP`, 5 January 1996) | - | `PATCH\SK_V12.EXE` | 1,203,449 | `5517ddeb...cdbdddd2` | 1.2 | optional |

The full hashes are in the catalog. GOG.com English's `SK.EXE` is byte for byte the patch's `SK_V12.EXE`. The four GOG.com
folders also hold the patch's three files in `PATCH`, which their menu's "1.2" option starts; the port no longer needs that
folder, and a folder prepared by an earlier version, which kept it, stays valid.

Not available to this project, so nothing is claimed about them: a retail CD in another language, the 1.0 and 1.1 executables of the
patch notes as separate releases, and any other commercial edition. Of the files at hand, the English
CD's executable calls itself 1.05, the German release's README says 1.1 while its executable marks saves 1.3 like the
French and Brazilian Portuguese ones, and no executable identifies itself as 1.0 or 1.1. The demos and the interactive
preview are recognised as demos and never imported.

## An edition that is not in the table

An executable, CD or installer that matches no row is never accepted because it has the same language or size as one.
The launcher refuses it and writes what it found into the session's log: every Stonekeep executable and every catalog
file with relative path, origin (installation, CD folder, disc image, patch archive), exact size and SHA-256, the
executable's DOS header, version strings and message-language marker, what is missing or different, and the closest known
editions. What was read from the files, what is only inferred and what cannot be known are listed apart. The
**Bug Report** page sends it, with the player's confirmation ([BUG_REPORTS.md](BUG_REPORTS.md)). A new row needs, from
that report, the executable's SHA-256 and size, the `MASTER`, `GROUP01`, `GROUP02`, `GROUP24`, `HMIDRV.386`, `HMIMDRV.386`,
`VOICES` and identifying movie fingerprints, the states of `WAHOOKA.S02` and `DOMBUR.S10`, and evidence of the text and
voice languages; then a check that the 1.2 code plays the edition's data. Nothing is added from a name, a language or a
size alone.

## The French CD-ROM

The CD that GOG.com's French release ships is the French CD, and the original of a player
([issue #6](https://github.com/saulob/stonekeep-recomp/issues/6)) matched its fingerprints: `SK.EXE`, `MASTER`, both HMI
drivers, `IPLOGOH.MVE`, `GROUP01` and `GROUP24` by SHA-256, `VOICES` by size, and the whole import by its 200 files and
606,256,998 bytes. Both therefore use the same catalog entry, `gog-fr`, with the same folder and saves. The launcher calls it
**French CD-ROM** when the CD was imported alone and **GOG.com French** when GOG.com's own files are there; a `CD` folder
copied out of a GOG.com installation cannot be told from the original CD.

Not verified, for lack of a copy of the CD: the SHA-256 of its `VOICES`, of the other groups and movies, of `INSTALL.EXE`
and of `README`. The automated checks play the CD folder of the GOG.com release; `STONEKEEP_EDITIONS` can name the drive
of an original CD to run the same checks on it ([TESTING.md](TESTING.md)).

## Russian

The Windows 7 disc is a third-party compilation with a Russian installer and Russian dubbing. Its publisher is not
known; it is not an Interplay release. The launcher shows it as **Russian v1.05** and prepares it separately, with its
own saves, under the id `repack-ru`. No installer, autorun, DOS wrapper or bundled save installer runs. Only the game
CD in `SETUP/Data1.cab` is extracted. The edition's own game text is English: it is shown with the
Russian voices, and **Language** offers the same languages as for every edition.

| File | SHA-256 |
| --- | --- |
| Outer ISO (437,956,608 bytes) | `59a9edf22ace1583da25aeae6b8e1c4accbbce89b6a1446a00663f7a3f4b2688` |
| Data1.cab | `ee317215c2e41915e4545819d78eb381acc02ceaa894b57f7766c2ddc952de84` |
| DATA.RES (ISO 9660, 562,812,928 bytes) | `76777576d8be8b48f006cb5fe7e90c106b1947184f1b8176306628ecbd251539` |
| CD DATA/SK.EXE | `a9ef6071f405d4713666b365768e3fe687dbc9b5f2063b6b7325cc66eba1d63a` |
| PATCH/SK_V12.EXE | `5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2` |
| VOICES | `70342415f2a0f1f76f969fde1aa5bc14560ce841fc223db2f14945eb7543e843` |
| MOVIES/FQUEEN6.MVE | `6023488ca12e644f63b7a3a87584c53bc7c20b50a84001af0fed91ffec814155` |

The CD executable is Retail English 1.05. The package's configuration selects the official 1.2 binary. The matching
code and data groups allow the shared 1.2 runtime and the same two script corrections as Retail. The maps, fonts,
resource groups, VOICES index and all 1,751 dialogue pages match English. Audio differs in 1,364 of 1,369 voice
records and 15 MVE files. The video data matches. The import keeps these recordings. The replacement soundtrack's
timing still needs checking against the subtitles.

The nine initial save files match Retail. The separate save MSI contains 15 party files of 116,141 bytes and 153
level saves with revision 1.05. Their headers and party layout agree with the existing Save Editor. This was a static
comparison. Import an unpacked slot through **Import Save** to use the normal validation and backup process.
The editor does not open MSI files. Loading and resaving these slots in the game has not been verified.

## How the releases differ

- **Data.** The English retail CD and GOG.com English hold the same data except for a few directory stamp bytes in the
  groups, the CD's `MASTER` file (same size) and two scripts. The localized releases have their own text and `MASTER`,
  and German its own voices.
- **Scripts.** The patch's `WAHOOKA.S02` (in `GROUP02`, 3,828 bytes, two bytes changed) and `DOMBUR.S10` (in `GROUP24`,
  5,065 bytes grown to 5,088) are the data side of the patch. All four GOG.com releases already have the 1.2 versions in
  their groups; the retail CD has the older ones.
- **Code.** Compared instruction by instruction, the retail 1.05 executable differs from 1.2 in 216 of about 9,800
  functions. The French and Brazilian Portuguese executables differ from 1.2 in 255 and 237 functions, and from each other;
  the German one was built with different compiler settings and differs almost everywhere. Their own
  executables are not recompiled: they are not proven equivalent to the 1.2 code, and the cheats, hooks and the Save
  Editor are proven on the 1.2 code only.

## The official fixes

The patch notes (`README_PATCH.TXT`) list thirteen 1.1 changes and one 1.2 change. Two are data, and the import makes
them for the retail CD from the CD's own scripts:

- 1.1 #7, Dombur now accepts the last piece of the stone shooter: `DOMBUR.S10`.
- 1.1 #8, no lock-up when Wahooka is first met at x=25 y=8 on level 2 coming from the sewer level: `WAHOOKA.S02`.

The others (older VGA cards, the Throggi statue door, the file check, NPC body regions, Drake seen while invisible, the
health and hit points fix, Enigma and the Faerie Realm, the Ice Realm and Palace of the Shadows lock-ups, `OTHER_OS`,
DPMI memory error 2, the Purgatory warning) are in the executable's code, which every release plays.

The script fixes are byte edits in the catalog (`[script.*]`), a few bytes each, never a copy of a script. Each is applied
only to the exact script it was made for (size and SHA-256), the result must be the 1.2 script (size and SHA-256), and it
is written only to the prepared folder as `PATCH\<name>`, which the 1.2 code reads before the copy in its group. A script
of a revision the catalog does not know is not guessed: the launcher says so, and then, and only then, `SK_P12.ZIP` in
the selected folder can supply the 1.2 file. A loose `PATCH` script on disk that is not the 1.2 one refuses the
installation, because the game would read it first.

## What the installer does

Interplay's `INSTALL.EXE` copies groups from the CD's `DATA` to the hard disk (all 81 for a full install, eight for the
minimal one) and `SETUP.EXE` writes `CONFIG`. A hard-disk `DATA\GROUPnn` is the CD's group without its directory (the
first 2 + 22 x count bytes): this holds for every group of the 1995 installation against its ISO and of the four GOG.com
releases against their own `CD` folder. The 1.2 code reads a group's directory from the CD and its data from the hard
disk when the file is there. At start it reads `CONFIG`'s first line for the CD drive and its third for a full install;
the remaining lines are the sound, video and option settings `SETUP.EXE` writes.

An import from the CD alone does the same without running anything: the groups are copied without their directory, and
`CONFIG` is the full-install file `SETUP.EXE` writes with the CD on drive D, the drive the port gives the CD (byte for
byte GOG.com English's). German's `CONFIG` has the captions line commented out (`#caption_on_`), and so does the one made
for it. Nothing is downloaded, and neither DOSBox nor the installer is started.

## How a release is prepared

The import copies `CONFIG`, `DATA`, the CD's `DATA` and `MOVIES` (from a folder, an ISO or a BIN/CUE image) and the
release's own executable, which only identifies it, and adds the 1.2 scripts its groups lack. It is deterministic: the
same installation gives the same files with or without `SK_P12.ZIP`. It works in a staging folder, validates the result
and only then replaces the prepared folder, keeping the saves; a failure leaves the previous one as it was.

## Saves

A save (`gameinfo.sav`, `levelNN.SAV`) holds its version after its type word: `1.05` from the 1.05 and 1.2 executables,
`1.3` from the French, German and Brazilian Portuguese ones. The 1.2 code reads `1.05` only. The routines that write and
read both files were compared across the five executables: the same fields, sizes and order, and the other files of a
slot carry no version. So a 1.3 save converts to 1.05 by changing those five bytes, and nothing else.

The Save Editor shows each slot's version. **Convert to 1.05** converts a slot in place, and **Import Save** copies a slot
from an original installation into this port, converting it on the way; both refuse a slot that mixes versions or holds a
file that is not a save of a known version, back up the slot they replace and read the result back. The original
installation's saves are never written. No real 1.3 save was available, so the conversion is proven on the code and on
synthetic saves only, and loading a converted save, or a retail CD save, has not been tested in the running game.

## What a player and a developer need

The released program holds the recompiled 1.2 code, so no edition needs a 1.2 executable to play. Building the program
does: `SK.EXE` of GOG.com English (or the same file in its `CD\DATA`), or `PATCH\SK_V12.EXE`.

## What is proven

The script fixes, the identification, the import with and without the patch, the import of the CD alone (ISO, BIN/CUE and
folder), the installer's `CONFIG`, the import of a folder an earlier version prepared, the refusal of unknown script
revisions, and the save conversion and import are covered by synthetic tests (`tests/retail_tests.cpp`,
`tests/discovery_tests.cpp`, `tests/core_tests.cpp`, `tests/save_editor_tests.cpp`, `tests/test_original_validation.py`).
These tests generate their own files and say nothing about a real release. The real installations and CDs, each CD alone
included, are rows of the optional edition matrix, run only on request by
`tools/test.ps1 -EditionsRoot <folder>` and `tools/test.sh --editions <folder>` ([TESTING.md](TESTING.md)); the recorded results are in
[LINUX_PARITY.md](LINUX_PARITY.md). Playing the retail data and the localized data on the 1.2 code is the same thing the
official patch and GOG.com's "1.2" option do, but it has not been played through by the project.
