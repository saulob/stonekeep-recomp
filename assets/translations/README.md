# Translated text

The text of every language, compiled into `stonekeep.exe` (CMake embeds every `*.txt` here). Only text, glyph cells and the
small pieces of pictures that hold words: no audio, lip-sync, movie, full picture or program of the game.

## Releases (converted, not edited by hand)

| File | Content | Source |
|---|---|---|
| `en.subtitles.txt` | the dialogue text of the 1369 voiced entries | `CD\DATA\VOICES` of GOG.com Stonekeep 1.2 (English) |
| `fr.subtitles.txt` | likewise | GOG.com Stonekeep 1.2 (French) |
| `de.subtitles.txt` | likewise | GOG.com Stonekeep 1.2 (German) |
| `pt-BR.subtitles.txt` | likewise | GOG.com Stonekeep 1.2 (Brazilian Portuguese) |
| `en.ccfont.txt` | the caption font's cells that differ between releases, English form (the base) | `CCFONT.SCX` of the same releases |
| `fr`, `de`, `pt-BR` `.ccfont.txt` | the cells that differ from the English form | likewise |
| `<language>.book.txt` | the records of the book script: menus, inventory, items, spells, journal, books, scrolls (389; 388 in French and German, which have no `item_shad_orb`) | `BOOKINT.ENC` in `GROUP24` of each release |
| `<language>.fonts.txt` | the glyphs of `MENUFONT.MMP` and `BOOKFONT.MMP` a language draws differently (English lists every one) | likewise |
| `<language>.sprites.txt` | the entries of `COMPASS.MSP` and `BOOK.MSP` that hold words | likewise |
| `fr.video.txt`, `pt-BR.video.txt` | the subtitles of 12 movies with their frames; the sections `MOVIE@de` and `MOVIE@ru` are the same cues moved onto the German and Russian dubs (`tools/movie_speech.py build`) | the frame-timed `*.TXT` of the French and Portuguese releases' `GROUP24` |
| `en.video.txt`, `de.video.txt` | the 12 movies with speech, each timed three times: the English audio (`MOVIE`), the German dub (`MOVIE@de`) and the Russian dub (`MOVIE@ru`) | local speech-to-text of the English, German and Russian audio of the movies (`tools/movie_speech.py`, reviewed text in `tools/movie_speech_script.txt`); the English and German releases have no subtitles |
| `en.interface.txt`, `pt-BR.interface.txt` | the launcher, F10 menu and Map & Objectives texts | written for this project (7 Portuguese rows adapted from Trespasser Recompiled) |
| `fr`, `de`, `pt-BR` `.messages.txt` | the 38 messages of the game's executable: farewell, ending, error and retry texts | each release's own `SK.EXE` (`tools/original_messages.py`); English where it has none |

## Interface and game text

Gameplay > Language offers game text only when both dialogue and caption font files are present. The Russian edition
shows English text; no Russian, Spanish or Italian pack exists. The program's interface is Brazilian Portuguese when the
game text is, and English otherwise. Changing the language keeps the voices and movies of the imported edition.

## Format

UTF-8, `\n` line ends.

`*.subtitles.txt`: the header line `# Stonekeep Recompiled subtitles 1`, then per VOICES entry `S<TAB>name` and one
`P<TAB>text` line per dialogue page, `\\ \n \r \t` escaped. Names are the entry names of VOICES and are the stable IDs; a
page's `\n` is a line break of the game's text, and speaker codes such as `\1GELDOR:` are part of the text.

`*.ccfont.txt`: the header line `# Stonekeep Recompiled caption font 1`, then `G<TAB>cell<TAB>64 digits`: the 8x8 cell
(two hex digits) of the 128x128 glyph area of `CCFONT.SCX`, its pixels row by row. The English file lists every cell any
language draws differently; the others list the cells that differ from it. The palette and the other cells are the same in
every release, so a language's font is the installed font with those cells replaced.

`*.book.txt`: the header `# Stonekeep Recompiled book text 1`, then `L<TAB>label` and one `P<TAB>text` line per piece of
the record (UTF-8; the bracket tokens such as `[CURSORAT 160 49]` stay as written). `*.fonts.txt`: `# Stonekeep Recompiled
book font 1`, then `G<TAB>font<TAB>index<TAB>width<TAB>height<TAB>pixels` (hex of the pixel bytes). `*.sprites.txt`: `# Stonekeep
Recompiled sprite entries 1`, then `S<TAB>pack<TAB>index<TAB>bytes in hex`. `*.video.txt`: `# Stonekeep Recompiled video
subtitles 1`, then `[MOVIE]` and `frame<TAB>text` lines (`\n` between the lines, empty text clears). `*.interface.txt`:
`# Stonekeep Recompiled interface text 1`, then `English<TAB>translation` (`\n \t \\` escaped); `Phrase::English` rows are
fragments of messages built at run time and `Compass::N` ... the compass letters.

## Regenerating and checking

`stonekeep_translation_pack <folder> --out assets\translations` reads every installation found in the folder (never
modifies it) and writes the release files (not `*.interface.txt`, which is written by hand but for the executable
messages: `python tools/original_messages.py write --editions <folder>`). `l10n_tests` proves that the embedded text covers the 1369 entries in every language, that
every character is in its release's caption font, and (with `STONEKEEP_L10N_PREPARED`) that a release's own files give
back exactly these files.
