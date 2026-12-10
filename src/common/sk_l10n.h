/* The text languages: the language choice, the caption font encodings of the localized releases and the subtitles file
 * the port keeps a release's dialogue text in (Trespasser Recompiled's jpt_l10n, adapted to Stonekeep's VOICES text).
 * Shared by the game, the launcher, the tools and the tests. */
#ifndef SK_L10N_H
#define SK_L10N_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SK_L10N_ENGLISH "en"
#define SK_L10N_CODE_MAX 8

typedef struct {
    const char* code;   /* the `gameplay.language` setting and the file names */
    const char* name;   /* English */
    const char* native; /* how the launcher lists it */
} sk_l10n_language_t;

#define SK_L10N_LANGUAGE_COUNT 7
/* English, Brazilian Portuguese, French, German, Russian, Spanish, Italian: the order the launcher lists them in. */
extern const sk_l10n_language_t sk_l10n_languages[SK_L10N_LANGUAGE_COUNT];
/* NULL for a code that is not a language of the table. */
const sk_l10n_language_t* sk_l10n_language(const char* code);
/* The language of a release's tag (game_versions.ini `language`: en-US, fr-FR, de-DE, pt-BR); NULL when unknown. */
const char* sk_l10n_code_for_tag(const char* tag);

/* ---- the caption font encodings
 * Every release draws its subtitles with its own CCFONT.SCX: English has ASCII only, French and German put their accented
 * letters where code page 437 has them (German has ß at 9Bh), Brazilian Portuguese reuses some of those cells for its own
 * letters. A language's text is kept in UTF-8 and drawn with the font of the release it came from, in that encoding. */

/* 1 when the language has a caption font encoding (a release in that language exists). */
int sk_l10n_has_codec(const char* code);
/* The character a byte of the encoding stands for; 0 for a byte the encoding does not have. */
uint32_t sk_l10n_decode(const char* code, unsigned char byte);
/* The byte of the encoding for a character; -1 when it has none. */
int sk_l10n_encode(const char* code, uint32_t c);

int sk_utf8_valid(const char* s, size_t n);
/* n bytes of the encoding to UTF-8, NUL-terminated. Returns the length, or (size_t)-1 when a byte is not part of the
 * encoding or out is too small. */
size_t sk_l10n_to_utf8(const char* code, const char* in, size_t n, char* out, size_t cap);
/* UTF-8 to the encoding, NUL-terminated. Returns the length, or (size_t)-1 when the text is not UTF-8, holds a character
 * the encoding lacks (nothing is replaced by an approximation) or out is too small. */
size_t sk_l10n_from_utf8(const char* code, const char* in, char* out, size_t cap);

/* ---- the subtitles file (UTF-8, `\n` line ends): a header line, then per VOICES entry `S<TAB>name` followed by one
 * `P<TAB>text` line per page, with `\\ \n \r \t` escaped. */

#define SK_L10N_SUBTITLES_HEADER "# Stonekeep Recompiled subtitles 1"
#define SK_L10N_SUBTITLES_KIND "subtitles"
#define SK_L10N_FONT_KIND "ccfont"
#define SK_L10N_MAX_PAGES 64
#define SK_L10N_ENTRY_NAME_MAX 9

/* Escapes text for one line. Returns the length, or (size_t)-1 when out is too small. */
size_t sk_l10n_escape(const char* text, char* out, size_t cap);

typedef void (*sk_l10n_entry_fn)(void* ctx, const char* entry, int page_count, const char* const* pages);
/* Calls fn once per entry. Returns the entry count, -1 when the header is missing or a line is malformed (not UTF-8, a
 * page before any entry, an entry name longer than 8 characters, more than SK_L10N_MAX_PAGES pages). */
int sk_l10n_read_subtitles(const char* data, size_t n, sk_l10n_entry_fn fn, void* ctx);

#ifdef __cplusplus
}
#endif

#endif
