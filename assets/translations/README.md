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
| `<language>.book.txt` | the 389 records of the book script: menus, inventory, items, spells, journal, books, scrolls | `BOOKINT.ENC` in `GROUP24` of each release |
| `<language>.fonts.txt` | the glyphs of `MENUFONT.MMP` and `BOOKFONT.MMP` a language draws differently (English lists every one) | likewise |
| `<language>.sprites.txt` | the entries of `COMPASS.MSP` and `BOOK.MSP` that hold words | likewise |
| `fr.video.txt`, `pt-BR.video.txt` | the subtitles of 12 movies with their frames | the frame-timed `*.TXT` of the French and Portuguese releases' `GROUP24` |
| `en.video.txt`, `de.video.txt` | the 12 movies with speech, each timed twice: the English audio (`MOVIE`) and the German dub (`MOVIE@de`) | local speech-to-text of the English and German audio of the movies (`tools/movie_speech.py`, reviewed text in `tools/movie_speech_script.txt`); the English and German releases have no subtitles |
| `<language>.interface.txt` | the launcher, F10 menu and Map & Objectives texts | written for this project (7 Portuguese rows adapted from Trespasser Recompiled) |

The text and fonts are Interplay's. The project owner authorized embedding them; no licence text accompanies the GOG.com
releases they come from, and no other rights holder's terms are known.

## Not translated

Spanish, Italian and Russian have no text here: no release of Stonekeep in those languages is known, and no community
translation was found. They are not offered by Gameplay > Language until a complete translation of the 1369 dialogue
entries and a caption font with their letters (`<language>.subtitles.txt` and `<language>.ccfont.txt`) are added.
A language is offered only when its dialogue and caption font files are present.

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
modifies it) and writes the release files (not `*.interface.txt`, which is written by hand). `l10n_tests` proves that the embedded text covers the 1369 entries in every language, that
every character is in its release's caption font, and (with `STONEKEEP_L10N_PREPARED`) that a release's own files give
back exactly these files.
