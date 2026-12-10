# Text languages

Gameplay > Language is the program's one language setting: it shows the game's text (dialogue and subtitles, menus,
items, books, word pictures, movie subtitles) and the program's interface in one language while another release is
played. The first choice, Original, shows the imported release's own text and is the default; the others are part of
`stonekeep.exe`.

Code: `src/common/sk_l10n.c` (language table, caption font encodings, subtitles file; adapted from Trespasser Recompiled's
`jpt_l10n.c`), `src/core/text_language.cpp` (VOICES and GROUP24 reading and composition, embedded text, virtual files),
`assets/translations` embedded through `src/launcher/embed_files.cmake` (the same mechanism as Trespasser's), and the
`dos32_virtual` hook (third_party/pcrecomp/PATCHES.md). Also `src/core/game_text.cpp`, `src/core/ui_text.cpp` and
`src/core/video_text.cpp`; `tools/translation_pack.cpp` regenerates every file.

## Where the game keeps its text

| Text | Where | Swapped by Language |
| --- | --- | --- |
| Dialogue subtitles (every spoken line, its speaker and its pages) | `CD\DATA\VOICES`, per entry | yes |
| Caption font of those subtitles | `CCFONT.SCX` in `CD\DATA\GROUP24` and, as the same bytes, in `DATA\GROUP24` | yes |
| Original menus, inventory, item names and descriptions, spells, journal, books, scrolls, status words | `BOOKINT.ENC` in GROUP24: an obfuscated script of `label { "piece" ... }` records (389 in the 1.2 script) | yes |
| Glyphs of those texts | `MENUFONT.MMP`, `BOOKFONT.MMP` in GROUP24 | yes, the cells a language draws differently |
| Words inside pictures: compass letters, journal and book labels | `COMPASS.MSP`, `BOOK.MSP` in GROUP24 | yes, the entries a language draws differently |
| Launcher, F10 menu, Map & Objectives panel | the program (`assets/translations/<language>.interface.txt`) | yes, at once |
| Campaign GPS objectives | the port's own texts (`src/runtime/objective_policy.c`) | yes, at once |
| Movie subtitles | the French and Brazilian Portuguese releases only: frame-timed `FQUEENn.TXT`, `END1H`/`END2H.TXT`, `SKINTH.TXT` in GROUP24, drawn by those releases' own executables (the 1.2 executable reads none) | yes: embedded for all four languages, drawn by the program over the movie (Gameplay > Video Subtitles); English and German are transcribed from their own audio |
| The executable's messages (farewell, errors, retry prompts) | inside the 1.2 `SK.EXE` that every supported release runs | yes: 38 interface rows through the overrides of `tools/run_lift.py` (see below), after a re-lift |

A binary comparison of the English and French CD groups shows different content only in VOICES, `CCFONT.SCX`, the book
script, the two book fonts, the two sprite packs, `ICESHARG.MMS` (see below) and renumbered monster groups; everything
else is identical.

`ICESHARG.MMS` (GROUP12) is map script bytecode without text; the French, German and Portuguese copies are
byte-identical to each other, so it is not a language resource.

VOICES: `u32 count` (1369 in every release), `u32 12`, `u32 0x8000`, 8-byte entry names from offset 12, `u32` entry
offsets from 0x8000. An entry is a 24-byte header `{PCM offset, PCM bytes, flags, lip-sync words, text bytes, pages}`,
its text (one NUL-terminated string per page, `\n` line breaks, speaker codes such as `\1GELDOR:` kept as written), its
lip-sync data and its PCM. The French and Brazilian Portuguese VOICES differ from the English one only in the text; the
German one has its own voices and lip-sync.

## How a language is applied

At start the game composes, in memory, a VOICES whose entries keep the installed header fields, lip-sync and PCM and carry
the chosen language's text (offsets recomputed), and GROUP24 files whose caption font cells are the chosen language's, plus the `PATCH\` versions of the book script, the
two book fonts and the two sprite packs (below).
`dos32` serves them for read-only opens, seeks and directory searches; nothing on disk is changed. The game caches the
VOICES index in `savegame\voiceshd`, so while another language is shown that cache is kept as `voiceshd.<language>` in
the edition's session folder. Speech is played by the host from the installed VOICES, so the voices, their timing,
lip-sync, subtitle pacing, Skip Dialogue and the limiter are unchanged. A save holds no dialogue text and is not affected
by the language.

A change is shown from the next start (the game reads its text index once). If the chosen language is not embedded or
does not fit the installed release, the release's own text is shown and the log says why. A saved language that is not
available is shown as Original, never as a code.

### An entry whose audio runs past its end

In the French release the declared PCM of entry `8-4-28` ends 7607 bytes after the entry does (it overlaps the next
entry); the other 1368 entries of the four releases end exactly at their PCM. Composition keeps those original bytes
inside the entry, so its audio is read intact whatever text the next entry gets, and the entry's PCM, lip-sync and
declared sizes are never altered. `l10n_tests` checks every entry's PCM and lip-sync before and after composition.

## Caption font

Each release draws subtitles with its own `CCFONT.SCX` (RIX3 320x200, 16x16 cells of 8x8, ink value 2). The palette and
all cells but 21 are identical in the four releases. English has only ASCII glyphs; French and German use the code page
437 positions of their letters (German has ß at 9Bh); Brazilian Portuguese reuses cells for its own letters. A language's
text is kept in UTF-8 and drawn with the cells of its own release, so every character it uses has a glyph; only the 21
cells that differ, and the ï cell below, are embedded. A character a font lacks is never replaced by an approximation: that entry keeps the
installed text and the log names it. The French text uses 8Bh (ï) once, a cell the release's font draws empty; the program adds a drawn ï to the French cells
(`AddGlyphSupplements`, 22 cells in the English file), so the text shows it in every release.

## Menus, items, books, fonts and word pictures

`src/core/game_text.cpp`. The 1.2 game reads `BOOKINT.ENC`, `MENUFONT.MMP`, `BOOKFONT.MMP`, `COMPASS.MSP` and `BOOK.MSP`
from GROUP24 and, like the official patch's fixes, looks for a loose `PATCH\<name>` file first. A language's version of
each is composed in memory and served as that file through the same virtual layer as VOICES (`dos32_virtual` and its
directory-search hook); nothing on disk is changed.

- `BOOKINT.ENC`: every byte XOR `0xFF - (offset & 0xFF)`; plain text of `label { "piece" ... }` records, `;` comments and a
  final EOT. A bracket token (`[CURSORAT x y]`, `[FUNCTION n ...]`) is part of the text and may span pieces; labels,
  tokens, placeholders, control characters and the order of pieces are kept. The four releases have the same 389 labels in
  the same order; a record is replaced only when the language's text has it, otherwise the installed record is kept.
  Each release writes its accents in its own way (French digits as cells 0xE0-0xE9 outside brackets, German ß = 0xE1,
  Brazilian Portuguese letters in punctuation slots), converted to UTF-8 and back by `BookToUtf8` / `BookFromUtf8`.
- `MENUFONT.MMP`, `BOOKFONT.MMP`: u32 offset table, glyphs `{u16 width, u16 height, pixels}`. Only the glyphs a language
  draws differently from English are embedded.
- `COMPASS.MSP`, `BOOK.MSP`: `u16 (count | 0x8000)`, `count` entries `{u32 offset, u16 size}`, then the sprites. Only the
  entries a language draws differently are embedded (the words of the compass and the journal's and books' labels).
  Across the four releases 37 entries of `BOOK.MSP` and 18 of `COMPASS.MSP` differ; a language keeps the original
  pictures it does not change.

The composition is checked structurally (counts, offsets, sizes) and refuses a resource it cannot read: the installed
file is then used as it is and the log says why. Whether the 1.2 executable reads each `PATCH\` override has to be
confirmed in the running game.

## Interface text

`src/core/ui_text.cpp`, `assets/translations/<language>.interface.txt`. The launcher, the F10 menu and the Map &
Objectives panel keep their English literals; `Tr` maps an exact English text to the language of the setting, `TrFormat`
a printf format with the same conversions, and `TrMessage` the messages built at run time (`Phrase::` rows are
fragments around a path or a number). The vendored trg-launcher translates every label, help and status text that
reaches it (`trg::SetTranslator`); the runtime's panels, which do not link the core library, receive the same function
through `sm_set_translate` and `op_set_translate`. A text without a row is shown in English, never hidden. The language
of the interface is the one of the Language setting (Original: the release's own), chosen in the launcher; the F10 menu has no language row. The compass
letters are `Compass::N` ... rows. The overlay merges the system's Segoe UI behind its font so accented letters have glyphs.

The campaign GPS (40 objectives and their routing texts) already had its four languages and now follows the same setting.

## Movie subtitles

`src/core/video_text.cpp`. The French and Brazilian Portuguese releases ship `FQUEEN1/3/4/5/6/7/8/11/14.TXT`,
`END1H/END1L/END2H/END2L.TXT` and `SKINTH/SKINTL.TXT` in GROUP24 (the English and German releases have none, and the 1.2
executable has no subtitle code). Each file is `[frame]` followed by one or two quoted lines, `""` to clear, a speaker
code `_X` and a final 0x03. Their accents are cp437-like bytes plus, in some lines, digits that stand for letters; each
language has its own table (`DecodeNativeSubtitles`) and an unknown byte or digit is an error. A frame is a movie frame:
all movies set the player timer to 12512 us x 8 = 100096 us (`kVideoFrameMicros`). The H and L variants have the same
markers and almost the same text (the French `SKINTH`/`SKINTL` differ by one final period), so the pack has one entry per
movie (`END1`, `END2`, `SKINTRO`, `FQUEENn`) and is extracted from the H files; `VideoMovieName` maps both variants.

The opening is the Interplay logo (`IPLOGOH.MVE`, no dialogue) and `SKINTROH.MVE`; the intro is one of the 12 movies, its
44 cues start at frame 196 (`SKINTRO` in the pack). The French and Portuguese native executables select `SKINTH`/`SKINTL`
for movie 0, and their `vidspeed=fast` CONFIG enables the load, so the native intro carries subtitles too. All four
languages have a pack: `fr` and `pt-BR` are the releases' own texts (frames included, 154 cues each); `en` and `de` are
transcribed from the audio of the movies themselves. The French, Brazilian Portuguese and English releases carry the same
English audio (equal PCM in every movie); the German release has a German dub in `END1`, `END2`, `SKINTRO` and `FQUEEN*`
only, with the same pictures, timer and frame counts. No other movie has speech (the logos, the failure and dragon movies,
`CRACK`, `ETTIN`, `SKULWALK` and `TRAPKING` hold music, roars and screams). The `H` and `L` variants carry the same
audio. So each text language has two timings: `MOVIE` follows the English audio and `MOVIE@de` the German dub, and the
runtime picks `@de` when the release's voices are German (`VideoAudioVariant`, `FindVideoCues`); a pack without it
(`fr`, `pt-BR`) uses `MOVIE`. Only the final clear of `END1`/`END2` differs between the French (215) and Portuguese (250)
files; the pack of each language keeps its own.

`en` and `de` were produced by `tools/movie_speech.py`: FFmpeg extracts the audio of the MVE files, faster-whisper
(large-v3, CUDA, `task=transcribe`, temperature 0, word timestamps, no prompt) transcribes whole files and 20 s windows
on raw and filtered audio, the passes and single-slice re-runs are compared by hand, and the reviewed wording of
`tools/movie_speech_script.txt` is aligned to the word timing of its own audio. A cue appears on the frame that contains
the first word and clears one frame after the frame that contains the last (frames are 100096 us and the counter starts
at 1); a cue is held at least 10 frames. The text keeps the game's own spellings of names. The result is an automatic
transcription reviewed by reading, not by listening; the words that stayed uncertain are listed in the development notes
of the change. The tool is development-only: nothing of it, of Whisper or of FFmpeg is part of the program or the build.

The clock is the player's, not a timer. `0x4AEFC0` runs a movie (`MVE` prepare, then step and per-frame callback until a step
or the callback ends it: end of file, a key, Skip Videos). `0x4AE820` returns after each displayed frame and the player
counts them in the dword at `0x69D848`, zeroed when the movie is prepared. `tools/run_lift.py` marks the run
(`sk_movie_run`, an override of `0x4AEFC0`) and reads the counter after each step (`sk_movie_frame`, a call hook at
`0x4AEFEA`), `src/runtime/movie_clock.c`. The overlay shows the cue of the last presented frame (`VideoCueAt`), nothing before
the first frame, and nothing as soon as the run returns, so a skipped or finished movie loses its subtitle at once.
A pause stops the game thread and the counter with it; a frame number lower than one already shown means the player wrapped
and ends the session (`VideoSubtitleSession`); a movie started again, even the same file, is a new session. The game opens
the MVE before it starts the player: `0x46A4A0` builds `D:\MOVIES\<name>` and opens it with int 21h, then `0x4AEFC0` runs
the handle. The open therefore begins the session for the playback that starts next (`VideoSubtitleTrack`), and the run's
serial is only a replay guard; the name must not be tied to the serial the open sees. The picture the subtitles draw over is
the movie's, wherever the renderer puts it; the text is drawn by the program in the interface language. The 1.2 executable
has no reference to any subtitle file (its only `.txt` files are the save text files), so nothing in a picture is drawn
twice for any release; `tests/test_localization.py` checks that and the player's addresses, and `movie_clock_tests` covers
the open-before-run order. Each session is logged with the movie, language, cue count, first presented frame, first drawn
cue, cues drawn and whether it ended normally or was skipped.

## The executable's messages

`src/runtime/exit_text.c`, tied in by `tools/run_lift.py` (OVERRIDES `0x41AF20` and `0x41B000`, INSTRUCTION_HOOKS in the
farewell at `0x434815`). The 38 texts are rows of `<language>.interface.txt` keyed by the English text: the five death
lines (80-byte stack slots chosen by the random draw), the five ending lines (data object `0x4E13D0`), and the 28 message
box formats (the printf format of the error box `0x41AF20` and the retry prompt `0x41B000`, with the same conversions in
the same order). The retry prompts use the letters of the language (`(O/N)`, `(J/N)`, `(S/N)`). The farewell is written
to the console, so it is seen when the game is started from one; the message boxes use the game's caption font and the
language's encoding. A text without a row, or one that does not fit the 80-byte slot, stays English. Under Unicorn on the
installed `SK.EXE` (`tests/test_localization.py`) the original routines were run: the PATCH scan lists loose files and the
open routine uses them before the group for the six resource names, the font loader's limit is 13000 bytes (the composed
fonts are 12915 at most), the farewell slots and the ending lines are where the hooks assume, and every translated format
prints with the same arguments as its English one. `tests/exit_text_tests.cpp` covers the host side. A re-lift
(`py -3 tools/run_lift.py --exe <SK.EXE>`) is needed for the hooks to exist in the generated code.

## Embedded text and its size

Bytes of each file in `assets/translations`:

| Language | Dialogue | Caption font | Book script | Book fonts | Word pictures | Interface | Movie subtitles | Total |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| English | 120189 | 1578 | 40259 | 25236 | 35629 | 31530 | 12825 | 267246 |
| Português (Brasil) | 123046 | 1438 | 40891 | 5445 | 30612 | 33340 | 6608 | 241380 |
| Français | 128414 | 1508 | 41804 | 23217 | 25696 | 34857 | 6989 | 262485 |
| Deutsch | 131808 | 1298 | 42795 | 14209 | 29021 | 34156 | 14173 | 267460 |
| Total | 503457 | 5822 | 165749 | 68107 | 120958 | 133883 | 40595 | 1038571 |

The previous total (dialogue and caption fonts) was 509139 bytes. The embedded set was 997679 bytes before the messages
and the English and German movie subtitles: the 38 message rows and the two Video Subtitles rows added 13894 bytes to the
interface files (3250 English, 3455 Portuguese, 3586 French, 3603 German) and the two new subtitle packs; the transcribed
English and German packs (12825 and 14173 bytes, with the two timings of each movie) bring the total to 1038571 bytes,
529432 more than the dialogue and caption fonts alone. The executable was 102102528 bytes before this work; the files
are embedded as they are, so it grows by about 1.0 MB (1%), to be measured in the next build. The word-picture and font files hold pixels as hexadecimal text, so they would
compress well, but with the total under 1 MB no compression is used. Menus, inventory, items, spells, journal, books and
scrolls are the book script's 389 records; messages built by the program are in the interface file. Compared with the
releases' VOICES (329 to 336 MB each) this is the 100002 to 109878 bytes of dialogue text of each. Trespasser's 24
translation files take 599066 bytes.

## Languages

| Language | Source | Offered |
| --- | --- | --- |
| English | GOG.com English | yes |
| Português (Brasil) | GOG.com Brazilian Portuguese | yes |
| Français | GOG.com French | yes |
| Deutsch | GOG.com German | yes |
| Español, Italiano, Русский | no release or community translation known | no |

A language is offered only when its dialogue file and its glyph file are both embedded. Future languages need the same
files (`<language>.subtitles.txt`, `.ccfont.txt`, `.book.txt`, `.fonts.txt`, `.sprites.txt`, `.interface.txt`) and, for
Russian, glyph cells with Cyrillic letters; the file formats carry text as UTF-8 and cells by index, so no code changes
are needed to add one except its book encoding (`HasBookEncoding`) and the caption font encoding in `sk_l10n.c`. They are
not part of this work.

## Limits

- The executable's farewell goes to the console, which a GUI program has only when started from one; the error and retry
  boxes are the ones the game's own message box draws. They exist only after `tools/run_lift.py` is run again; the
  generated code was not regenerated here.
- The English and German movie subtitle wording is new (the releases have none) and the German speech timing is the
  English one, so a cue can sit a fraction of a second away from a German line; neither has been checked against a native
  speaker or the running game.
- Nothing here was run in the game by the author of this change: every statement about the running game above is a
  design, not a verified result, until it is checked by playing.

## Rights

The dialogue text and caption fonts are Interplay's, from the GOG.com releases; the project owner authorized embedding
them and no licence text accompanies the releases (assets/translations/README.md). The conversion code is the author's,
adapted from Trespasser Recompiled.
