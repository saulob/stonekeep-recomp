#include "exit_text.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "dos32.h"
#include "guest_format.h"
#include "recomp_types.h"

enum { FORMAT_KEY_BYTES = 128, FORMAT_CACHE_SIZE = 64, FORMAT_BYTES = 256, FORMAT_POOL_BYTES = 16384, GUEST_BYTES = 0x06000000 };

static const uint32_t k_ending_lines[SK_EXIT_LINE_COUNT] = {0x4E13D0u, 0x4E1403u, 0x4E1446u, 0x4E1486u, 0x4E14C4u};

static sk_exit_text_translate_fn g_console;
static sk_exit_text_translate_fn g_dialog;
static atomic_int g_message_up;
static char g_message_texts[2][FORMAT_BYTES];
static _Atomic(const char*) g_message_text;
static char g_message_logged[FORMAT_BYTES];
static void (*g_message_log)(const char* line);

int sk_message_up(void) { return atomic_load(&g_message_up); }

const char* sk_message_text(void) { return atomic_load(&g_message_text); }

void sk_message_set_log(void (*log)(const char* line)) {
    g_message_log = log;
    g_message_logged[0] = 0;
}

typedef struct {
    char english[FORMAT_KEY_BYTES];
    uint32_t guest; /* 0: the format has no translation */
} format_entry_t;

static format_entry_t g_formats[FORMAT_CACHE_SIZE];
static size_t g_format_count;
static uint32_t g_pool, g_pool_used;

void sk_exit_text_set_translators(sk_exit_text_translate_fn console, sk_exit_text_translate_fn dialog) {
    g_console = console;
    g_dialog = dialog;
    memset(g_formats, 0, sizeof g_formats);
    g_format_count = 0;
    g_pool_used = 0;
}

static int is_blank(char c) { return c == '\n' || c == ' '; }

size_t sk_exit_text_line(sk_exit_text_translate_fn translate, const char* line, char* out, size_t capacity) {
    if (!translate || !line || !out || !capacity) return 0;
    const size_t size = strlen(line);
    size_t head = 0, tail = size;
    while (head < size && is_blank(line[head])) ++head;
    while (tail > head && is_blank(line[tail - 1])) --tail;
    const size_t core = tail - head;
    if (!core || core >= FORMAT_BYTES) return 0;
    char english[FORMAT_BYTES];
    memcpy(english, line + head, core);
    english[core] = 0;
    const size_t suffix = size - tail;
    if (head + suffix + 1 >= capacity) return 0;
    char text[FORMAT_BYTES];
    const size_t n = translate(english, text, sizeof text);
    if (!n || n >= sizeof text || head + n + suffix + 1 > capacity || !strcmp(text, english)) return 0;
    memcpy(out, line, head);
    memcpy(out + head, text, n);
    memcpy(out + head + n, line + tail, suffix);
    out[head + n + suffix] = 0;
    return head + n + suffix;
}

static uint32_t guest_dword(uint32_t va) { return *(const uint32_t*)dos32_mem(va); }
static void set_guest_dword(uint32_t va, uint32_t value) { *(uint32_t*)dos32_mem(va) = value; }

static uint32_t pooled(const char* text, size_t n) {
    if (!g_pool) g_pool = dos32_heap_alloc(FORMAT_POOL_BYTES);
    if (!g_pool || g_pool_used + n + 1u > FORMAT_POOL_BYTES) return 0;
    const uint32_t guest = g_pool + g_pool_used;
    memcpy(dos32_mem(guest), text, n + 1u);
    g_pool_used += (uint32_t)n + 1u;
    return guest;
}

static uint32_t translated_format(const char* english) {
    if (!g_dialog || strlen(english) >= FORMAT_KEY_BYTES) return 0;
    for (size_t i = 0; i < g_format_count; ++i)
        if (!strcmp(g_formats[i].english, english)) return g_formats[i].guest;
    if (g_format_count >= FORMAT_CACHE_SIZE) return 0;
    char text[FORMAT_BYTES];
    const size_t n = g_dialog(english, text, sizeof text);
    const uint32_t guest = n && n < sizeof text && strcmp(text, english) ? pooled(text, n) : 0;
    format_entry_t* entry = &g_formats[g_format_count++];
    strcpy(entry->english, english);
    entry->guest = guest;
    return guest;
}

static uint8_t guest_byte(uint32_t va) { return va < GUEST_BYTES ? *dos32_mem(va) : 0; }

/* The retry prompt comes back after every wrong key, so the same text in a row is logged once. */
static void note_message(uint32_t format, uint32_t args) {
    static unsigned turn;
    char* text = g_message_texts[turn++ & 1u];
    sk_guest_format(text, FORMAT_BYTES, format, args, guest_byte);
    atomic_store(&g_message_text, text);
    if (!g_message_log || !strcmp(text, g_message_logged)) return;
    strcpy(g_message_logged, text);
    char line[FORMAT_BYTES + 16];
    snprintf(line, sizeof line, "game message: %s", text);
    g_message_log(line);
}

static void run_with_translated_format(void (*lifted)(void), uint32_t argument_offset) {
    const uint32_t slot = g_esp + argument_offset;
    const uint32_t original = guest_dword(slot);
    atomic_fetch_add(&g_message_up, 1);
    note_message(original, slot + 4u);
    const uint32_t guest = translated_format((const char*)dos32_mem(original));
    if (!guest) {
        lifted();
    } else {
        set_guest_dword(slot, guest);
        lifted();
        set_guest_dword(slot, original);
    }
    atomic_store(&g_message_text, NULL);
    atomic_fetch_sub(&g_message_up, 1);
}

void sk_message_error(void (*lifted)(void)) { run_with_translated_format(lifted, SK_EXIT_FORMAT_ERROR_ARG); }

void sk_message_prompt(void (*lifted)(void)) { run_with_translated_format(lifted, SK_EXIT_FORMAT_PROMPT_ARG); }

void sk_exit_text_death(void) {
    if (!g_console || *dos32_mem(SK_EXIT_ENDING_FLAG_VA)) return;
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) {
        char* slot = (char*)dos32_mem(g_esp + (uint32_t)i * SK_EXIT_LINE_BYTES);
        char text[SK_EXIT_LINE_BYTES];
        if (!memchr(slot, 0, SK_EXIT_LINE_BYTES)) continue;
        const size_t n = sk_exit_text_line(g_console, slot, text, sizeof text);
        if (n) {
            memset(slot, 0, SK_EXIT_LINE_BYTES);
            memcpy(slot, text, n + 1u);
        }
    }
}

void sk_exit_text_ending(void) {
    if (!g_console) return;
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) {
        if (g_eax != k_ending_lines[i]) continue;
        char text[FORMAT_BYTES];
        const size_t n = sk_exit_text_line(g_console, (const char*)dos32_mem(g_eax), text, sizeof text);
        const uint32_t guest = n ? pooled(text, n) : 0;
        if (guest) g_eax = guest;
        return;
    }
}
