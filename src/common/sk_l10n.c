#include "sk_l10n.h"

#include <stdlib.h>
#include <string.h>

const sk_l10n_language_t sk_l10n_languages[SK_L10N_LANGUAGE_COUNT] = {
    { "en", "English", "English" },
    { "pt-BR", "Brazilian Portuguese", "Portugu\xC3\xAAs (Brasil)" },
    { "fr", "French", "Fran\xC3\xA7" "ais" },
    { "de", "German", "Deutsch" },
    { "ru", "Russian", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9" },
    { "es", "Spanish", "Espa\xC3\xB1ol" },
    { "it", "Italian", "Italiano" },
};

const sk_l10n_language_t* sk_l10n_language(const char* code) {
    for (int i = 0; code && i < SK_L10N_LANGUAGE_COUNT; i++)
        if (!strcmp(sk_l10n_languages[i].code, code)) return &sk_l10n_languages[i];
    return NULL;
}

const char* sk_l10n_code_for_tag(const char* tag) {
    if (!tag || !*tag) return NULL;
    if (!strncmp(tag, "pt", 2)) return "pt-BR";
    for (int i = 0; i < SK_L10N_LANGUAGE_COUNT; i++) {
        const char* code = sk_l10n_languages[i].code;
        const size_t n = strlen(code);
        if (!strncmp(tag, code, n) && (tag[n] == 0 || tag[n] == '-' || tag[n] == '_')) return code;
    }
    return NULL;
}

/* ---- the caption font encodings: the cells of each release's CCFONT.SCX above 7Fh */

typedef struct {
    unsigned char byte;
    uint16_t c;
} cell_t;

/* Code page 437's letters as the French font draws them (8Bh, ï, is empty in the release's own font; the program draws it, see AddGlyphSupplements). */
static const cell_t k_french[] = {
    { 0x80, 0x00C7 }, { 0x81, 0x00FC }, { 0x82, 0x00E9 }, { 0x83, 0x00E2 }, { 0x84, 0x00E4 }, { 0x85, 0x00E0 },
    { 0x87, 0x00E7 }, { 0x88, 0x00EA }, { 0x8A, 0x00E8 }, { 0x8B, 0x00EF }, { 0x8C, 0x00EE },
    { 0x8E, 0x00C4 }, { 0x93, 0x00F4 }, { 0x94, 0x00F6 }, { 0x96, 0x00FB }, { 0x97, 0x00F9 },
    { 0x99, 0x00D6 }, { 0x9A, 0x00DC }, { 0x9C, 0x00A3 }, { 0xE1, 0x00DF },
};

static const cell_t k_german[] = {
    { 0x80, 0x00C7 }, { 0x81, 0x00FC }, { 0x82, 0x00E9 }, { 0x83, 0x00E2 }, { 0x84, 0x00E4 }, { 0x85, 0x00E0 },
    { 0x87, 0x00E7 }, { 0x88, 0x00EA }, { 0x8A, 0x00E8 }, { 0x8E, 0x00C4 }, { 0x94, 0x00F6 }, { 0x99, 0x00D6 },
    { 0x9A, 0x00DC }, { 0x9B, 0x00DF }, { 0x9C, 0x00A3 }, { 0xE1, 0x00DF },
};

static const cell_t k_portuguese[] = {
    { 0x80, 0x00C7 }, { 0x81, 0x00E1 }, { 0x82, 0x00E9 }, { 0x83, 0x00E2 }, { 0x84, 0x00E3 }, { 0x85, 0x00E0 },
    { 0x87, 0x00E7 }, { 0x88, 0x00EA }, { 0x8A, 0x00E8 }, { 0x8C, 0x00ED }, { 0x8E, 0x00C3 }, { 0x93, 0x00F4 },
    { 0x94, 0x00F5 }, { 0x96, 0x00F3 }, { 0x97, 0x00FA }, { 0x99, 0x00D5 }, { 0x9A, 0x00C1 }, { 0x9C, 0x00A3 },
};

typedef struct {
    const char* code;
    const cell_t* cells;
    int count;
} codec_t;

static const codec_t k_codecs[] = {
    { "en", NULL, 0 },
    { "fr", k_french, (int)(sizeof k_french / sizeof k_french[0]) },
    { "de", k_german, (int)(sizeof k_german / sizeof k_german[0]) },
    { "pt-BR", k_portuguese, (int)(sizeof k_portuguese / sizeof k_portuguese[0]) },
};

static const codec_t* codec(const char* code) {
    for (size_t i = 0; code && i < sizeof k_codecs / sizeof k_codecs[0]; i++)
        if (!strcmp(k_codecs[i].code, code)) return &k_codecs[i];
    return NULL;
}

int sk_l10n_has_codec(const char* code) { return codec(code) != NULL; }

static int plain(unsigned b) { return b == '\n' || (b >= 0x20 && b < 0x7F); }

uint32_t sk_l10n_decode(const char* code, unsigned char byte) {
    const codec_t* k = codec(code);
    if (!k) return 0;
    if (byte < 0x80) return plain(byte) ? byte : 0;
    for (int i = 0; i < k->count; i++)
        if (k->cells[i].byte == byte) return k->cells[i].c;
    return 0;
}

int sk_l10n_encode(const char* code, uint32_t c) {
    const codec_t* k = codec(code);
    if (!k) return -1;
    if (c < 0x80) return plain(c) ? (int)c : -1;
    for (int i = 0; i < k->count; i++)
        if (k->cells[i].c == c) return k->cells[i].byte;
    return -1;
}

static size_t utf8_put(uint32_t c, char* out) {
    if (c < 0x80) return out[0] = (char)c, 1;
    if (c < 0x800) return out[0] = (char)(0xC0 | (c >> 6)), out[1] = (char)(0x80 | (c & 0x3F)), 2;
    if (c < 0x10000) {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18));
    out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

/* One code point from s (n bytes left); 0 bytes used when the sequence is not UTF-8. */
static size_t utf8_get(const unsigned char* s, size_t n, uint32_t* c) {
    size_t len;
    uint32_t v;
    if (!n) return 0;
    if (s[0] < 0x80) return *c = s[0], 1;
    if ((s[0] & 0xE0) == 0xC0) len = 2, v = s[0] & 0x1Fu;
    else if ((s[0] & 0xF0) == 0xE0) len = 3, v = s[0] & 0x0Fu;
    else if ((s[0] & 0xF8) == 0xF0) len = 4, v = s[0] & 0x07u;
    else return 0;
    if (len > n) return 0;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        v = (v << 6) | (s[i] & 0x3Fu);
    }
    if ((len == 2 && v < 0x80) || (len == 3 && v < 0x800) || (len == 4 && (v < 0x10000 || v > 0x10FFFF)) ||
        (v >= 0xD800 && v <= 0xDFFF))
        return 0;
    *c = v;
    return len;
}

int sk_utf8_valid(const char* s, size_t n) {
    uint32_t c;
    for (size_t i = 0, k; i < n; i += k)
        if (!(k = utf8_get((const unsigned char*)s + i, n - i, &c))) return 0;
    return 1;
}

size_t sk_l10n_to_utf8(const char* code, const char* in, size_t n, char* out, size_t cap) {
    size_t o = 0;
    char buf[4];
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = sk_l10n_decode(code, (unsigned char)in[i]);
        if (!c) return (size_t)-1;
        const size_t k = utf8_put(c, buf);
        if (o + k >= cap) return (size_t)-1;
        memcpy(out + o, buf, k);
        o += k;
    }
    if (!cap) return (size_t)-1;
    out[o] = 0;
    return o;
}

size_t sk_l10n_from_utf8(const char* code, const char* in, char* out, size_t cap) {
    const unsigned char* s = (const unsigned char*)in;
    const size_t n = strlen(in);
    size_t o = 0;
    uint32_t c;
    for (size_t i = 0, k; i < n; i += k) {
        int b;
        if (!(k = utf8_get(s + i, n - i, &c)) || (b = sk_l10n_encode(code, c)) < 0 || o + 1 >= cap) return (size_t)-1;
        out[o++] = (char)b;
    }
    if (!cap) return (size_t)-1;
    out[o] = 0;
    return o;
}

/* ---- the subtitles file */

size_t sk_l10n_escape(const char* text, char* out, size_t cap) {
    size_t o = 0;
    for (; *text; text++) {
        const char* e = *text == '\\' ? "\\\\" : *text == '\n' ? "\\n" : *text == '\r' ? "\\r" : *text == '\t' ? "\\t" : NULL;
        const size_t k = e ? 2 : 1;
        if (o + k >= cap) return (size_t)-1;
        if (e) memcpy(out + o, e, 2);
        else out[o] = *text;
        o += k;
    }
    if (!cap) return (size_t)-1;
    out[o] = 0;
    return o;
}

static void unescape(char* s) {
    char* o = s;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *o++ = *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s == 't' ? '\t' : *s;
        } else {
            *o++ = *s;
        }
    }
    *o = 0;
}

/* The next line of data without its line break, copied into a malloc'd buffer; NULL at the end. */
static char* next_line(const char** p, const char* end) {
    const char *line = *p, *eol;
    size_t len;
    char* copy;
    if (*p >= end) return NULL;
    eol = (const char*)memchr(line, '\n', (size_t)(end - line));
    len = (size_t)((eol ? eol : end) - line);
    *p = eol ? eol + 1 : end;
    if (len && line[len - 1] == '\r') len--;
    copy = (char*)malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, line, len);
    copy[len] = 0;
    return copy;
}

typedef struct {
    char name[SK_L10N_ENTRY_NAME_MAX];
    int count;
    char* pages[SK_L10N_MAX_PAGES];
} pending_t;

static void flush(pending_t* e, sk_l10n_entry_fn fn, void* ctx, int* entries) {
    if (e->name[0]) {
        fn(ctx, e->name, e->count, (const char* const*)e->pages);
        ++*entries;
    }
    for (int i = 0; i < e->count; i++) free(e->pages[i]);
    memset(e, 0, sizeof *e);
}

int sk_l10n_read_subtitles(const char* data, size_t n, sk_l10n_entry_fn fn, void* ctx) {
    const char *p = data, *end = data + n;
    pending_t e;
    char* line = next_line(&p, end);
    int entries = 0, bad = !line || strcmp(line, SK_L10N_SUBTITLES_HEADER) != 0;
    free(line);
    memset(&e, 0, sizeof e);
    while (!bad && (line = next_line(&p, end)) != NULL) {
        if (!line[0]) {
        } else if (line[0] == 'S' && line[1] == '\t') {
            flush(&e, fn, ctx, &entries);
            bad = !line[2] || strlen(line + 2) >= SK_L10N_ENTRY_NAME_MAX;
            if (!bad) strcpy(e.name, line + 2);
        } else if (line[0] == 'P' && line[1] == '\t' && e.name[0] && e.count < SK_L10N_MAX_PAGES) {
            unescape(line + 2);
            bad = !sk_utf8_valid(line + 2, strlen(line + 2));
            if (!bad) {
                e.pages[e.count] = (char*)malloc(strlen(line + 2) + 1);
                bad = !e.pages[e.count];
                if (!bad) strcpy(e.pages[e.count++], line + 2);
            }
        } else {
            bad = 1;
        }
        free(line);
    }
    if (bad) {
        for (int i = 0; i < e.count; i++) free(e.pages[i]);
        return -1;
    }
    flush(&e, fn, ctx, &entries);
    return entries;
}
