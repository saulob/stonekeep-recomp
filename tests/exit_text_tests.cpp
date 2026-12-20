// The texts the original executable shows itself (src/runtime/exit_text.h) against a stand-in for the guest's memory: the
// farewell lines on the stack and in the data object, and the printf formats handed to the message boxes. The lifted
// routines' layouts (80-byte lines, the format argument slots) are what tests/test_localization.py proves under Unicorn.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "common/sk_l10n.h"
#include "core/ui_text.h"

extern "C" {
#include "recomp_types.h"
#include "runtime/exit_text.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_cur_func;
std::vector<uint8_t> g_guest(0x800000);
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
uint32_t dos32_heap_alloc(uint32_t bytes) {
    static uint32_t next = 0x600000;
    const uint32_t at = next;
    next += (bytes + 15u) & ~15u;
    return at;
}
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

#define CHECK(condition) Check((condition), #condition)

const char* const kFarewell[] = {
    "Thera will try and keep the Shadows at bay until you return.",
    "The Shadowking awaits your next attempt...",
    "Even the bravest of heroes must rest sometime.",
    "Your soul is chilled at the thought of facing more creatures of Shadow.",
    "If you don't return to Stonekeep, Thera will never be freed!",
};

const char* const kEnding[] = {
    "And thus ends this part of the Stonekeep legend.",
    "The Shadowking has been banished, and the restoration of Stonekeep",
    "begins.  It will not be an easy road, and there are still other",
    "stories to be told.  The Stonekeep tale is not yet done...",
    "Thank you for playing!",
};

constexpr uint32_t kEndingLines[] = {0x4E13D0u, 0x4E1403u, 0x4E1446u, 0x4E1486u, 0x4E14C4u};
constexpr uint32_t kStack = 0x700000;

const char* const kMessages[] = {
    "ERROR:  Cannot find CONFIG file.  Please run SETUP.",
    "Error in writing %s",
    "Error in reading %s",
    "Cannot locate %s on the CD.  Retry? (Y/N)",
    "Error writing %s.  Retry? (Y/N)",
    "Error reading %s.  Retry? (Y/N)",
    "Too many open files.",
    "Can't determine CDROM location.",
    "ERROR:  Could not read font file",
    "ERROR:  Cannot open file %s.  Retry? (Y/N)",
    "ERROR:  Cannot read from file.  Retry? (Y/N)",
    "Unable to save game.",
    "ERROR:  Cannot write to file.  Retry? (Y/N)",
    "Error during digital audio initialization.",
    "Stonekeep DPMI memory error %d.",
    "Stonekeep requires a VGA or Super VGA card.",
    "Stonekeep internal error.",
    "Stonekeep requires an additional %ld bytes of hard disk space.",
    "OUT OF MEMORY allocating: %s (%d bytes)",
    "Error in movie allocation",
    "Movie %s unavailable",
    "Error in soundcard initialization.  Aborting...",
    "Stonekeep requires a mouse.",
    "Sound heap initialization failure",
    "HMI midi system failure",
    "Unable to load instrument data for FM music.",
    "Unable to load drum data for FM music.",
    "Internal error allocating low memory",
};

const char* const kLanguages[] = {"fr", "de", "pt-BR"};

// The messages a release's own executable does not have in its language (tools/original_messages.json).
bool KeepsEnglish(const std::string& language, const char* english) {
    static const struct {
        const char* language;
        const char* english;
    } kKept[] = {{"fr", "Unable to save game."},
                 {"fr", "Error during digital audio initialization."},
                 {"fr", "Internal error allocating low memory"},
                 {"de", "Stonekeep requires a VGA or Super VGA card."},
                 {"pt-BR", "Unable to load drum data for FM music."}};
    for (const auto& kept : kKept)
        if (language == kept.language && !std::strcmp(english, kept.english)) return true;
    return false;
}

std::string g_language;

size_t Utf8Text(const char* english, char* out, size_t capacity) {
    bool found = false;
    const std::string text = sk::GameMessage(g_language, english, &found);
    if (!found || text.size() + 1 > capacity) return 0;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return text.size();
}

size_t CaptionText(const char* english, char* out, size_t capacity) {
    bool found = false;
    const std::string text = sk::GameMessage(g_language, english, &found);
    if (!found) return 0;
    const size_t n = sk_l10n_from_utf8(g_language.c_str(), text.c_str(), out, capacity);
    return n == static_cast<size_t>(-1) ? 0 : n;
}

std::string Line(const std::string& text, bool first) { return (first ? "\n" : "") + text + (first ? "\n" : ""); }

void WriteString(uint32_t va, const std::string& text) { std::memcpy(g_guest.data() + va, text.c_str(), text.size() + 1); }

std::string ReadString(uint32_t va) { return reinterpret_cast<const char*>(g_guest.data() + va); }

void TestLineSplit() {
    char out[80];
    auto upper = [](const char* english, char* text, size_t capacity) -> size_t {
        const std::string translated = std::string("<") + english + ">";
        if (translated.size() + 1 > capacity) return 0;
        std::memcpy(text, translated.c_str(), translated.size() + 1);
        return translated.size();
    };
    CHECK(sk_exit_text_line(upper, "\nHello there.\n", out, sizeof out) == 16 && std::string(out) == "\n<Hello there.>\n");
    CHECK(sk_exit_text_line(upper, "done... \n\n", out, sizeof out) == 12 && std::string(out) == "<done...> \n\n");
    CHECK(sk_exit_text_line(upper, "Thank you for playing!\n\n\n\n\n\n", out, sizeof out) == 30 &&
          std::string(out) == "<Thank you for playing!>\n\n\n\n\n\n");
    CHECK(sk_exit_text_line(upper, "\n\n", out, sizeof out) == 0 && sk_exit_text_line(upper, "", out, sizeof out) == 0);
    CHECK(sk_exit_text_line(upper, "A line", out, 8) == 0);
    CHECK(sk_exit_text_line(upper, "A line", out, 9) == 8 && std::string(out) == "<A line>");
    CHECK(sk_exit_text_line(nullptr, "A line", out, sizeof out) == 0);
    auto same = [](const char* english, char* text, size_t) -> size_t {
        std::strcpy(text, english);
        return std::strlen(english);
    };
    CHECK(sk_exit_text_line(same, "A line", out, sizeof out) == 0);
    auto none = [](const char*, char*, size_t) -> size_t { return 0; };
    CHECK(sk_exit_text_line(none, "A line", out, sizeof out) == 0);
}

void TestDeathLines() {
    for (const char* language : kLanguages) {
        g_language = language;
        sk_exit_text_set_translators(Utf8Text, CaptionText);
        std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
        g_esp = kStack;
        for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) WriteString(kStack + i * SK_EXIT_LINE_BYTES, Line(kFarewell[i], true));
        g_guest[SK_EXIT_ENDING_FLAG_VA] = 0;
        sk_exit_text_death();
        for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) {
            const std::string line = ReadString(kStack + i * SK_EXIT_LINE_BYTES);
            bool found = false;
            const std::string expected = sk::GameMessage(language, kFarewell[i], &found);
            CHECK(found && line == "\n" + expected + "\n");
            CHECK(line.size() < SK_EXIT_LINE_BYTES);
            for (int tail = static_cast<int>(line.size()) + 1; tail < SK_EXIT_LINE_BYTES; ++tail)
                CHECK(g_guest[kStack + i * SK_EXIT_LINE_BYTES + tail] == 0);
        }
    }

    g_language = "fr";
    sk_exit_text_set_translators(Utf8Text, CaptionText);
    std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
    g_esp = kStack;
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) WriteString(kStack + i * SK_EXIT_LINE_BYTES, Line(kFarewell[i], true));
    g_guest[SK_EXIT_ENDING_FLAG_VA] = 1;
    sk_exit_text_death();
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) CHECK(ReadString(kStack + i * SK_EXIT_LINE_BYTES) == Line(kFarewell[i], true));

    g_guest[SK_EXIT_ENDING_FLAG_VA] = 0;
    g_language = "en";
    sk_exit_text_death();
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) CHECK(ReadString(kStack + i * SK_EXIT_LINE_BYTES) == Line(kFarewell[i], true));

    sk_exit_text_set_translators(nullptr, nullptr);
    g_language = "de";
    sk_exit_text_death();
    for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) CHECK(ReadString(kStack + i * SK_EXIT_LINE_BYTES) == Line(kFarewell[i], true));
}

void TestEndingLines() {
    for (const char* language : kLanguages) {
        g_language = language;
        sk_exit_text_set_translators(Utf8Text, CaptionText);
        std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
        g_esp = kStack;
        g_guest[SK_EXIT_ENDING_FLAG_VA] = 1;
        const std::string layouts[] = {"\n%s\n", "%s", "%s", "%s \n\n", "%s\n\n\n\n\n\n"};
        for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) {
            std::string text = layouts[i];
            text.replace(text.find("%s"), 2, kEnding[i]);
            WriteString(kEndingLines[i], text);
            g_eax = kEndingLines[i];
            sk_exit_text_ending();
            CHECK(g_eax >= 0x600000 && g_eax != kEndingLines[i]);
            bool found = false;
            std::string expected = layouts[i];
            expected.replace(expected.find("%s"), 2, sk::GameMessage(language, kEnding[i], &found));
            CHECK(found && ReadString(g_eax) == expected);
            CHECK(ReadString(kEndingLines[i]) == text);
        }
        g_eax = 0x1234;
        sk_exit_text_ending();
        CHECK(g_eax == 0x1234);
    }
    g_language = "en";
    sk_exit_text_set_translators(Utf8Text, CaptionText);
    g_eax = kEndingLines[0];
    WriteString(kEndingLines[0], "\nAnd thus ends this part of the Stonekeep legend.\n");
    sk_exit_text_ending();
    CHECK(g_eax == kEndingLines[0]);
}

uint32_t g_seen_format;
std::string g_seen_text;

int g_up_inside;
int g_log_lines;
std::string g_logged, g_shown;

void RecordFormat() {
    g_up_inside = sk_message_up();
    g_seen_format = *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG);
    g_seen_text = ReadString(g_seen_format);
}

void RecordPromptFormat() {
    g_up_inside = sk_message_up();
    g_shown = sk_message_text() ? sk_message_text() : "";
    g_seen_format = *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_PROMPT_ARG);
    g_seen_text = ReadString(g_seen_format);
}

void TestMessageFormats() {
    constexpr uint32_t kFormat = 0x4E07CCu;
    for (const char* language : kLanguages) {
        g_language = language;
        sk_exit_text_set_translators(Utf8Text, CaptionText);
        for (const char* english : kMessages) {
            std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
            WriteString(kFormat, english);
            g_esp = kStack;
            *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp) = 0x401000;
            *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
            const bool kept = KeepsEnglish(language, english);
            sk_message_error(RecordFormat);
            CHECK((g_seen_format == kFormat) == kept && (g_seen_text == english) == kept);
            CHECK(g_up_inside && !sk_message_up());
            CHECK(sk::FormatConversions(g_seen_text) == sk::FormatConversions(english));
            CHECK((kept || g_seen_format >= 0x600000) && g_seen_text.size() < 255);
            CHECK(*reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) == kFormat);
            CHECK(*reinterpret_cast<uint32_t*>(g_guest.data() + g_esp) == 0x401000);

            *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_PROMPT_ARG) = kFormat;
            *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = 0x77777;
            sk_message_prompt(RecordPromptFormat);
            CHECK((g_seen_format == kFormat) == kept && sk::FormatConversions(g_seen_text) == sk::FormatConversions(english));
            CHECK(*reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_PROMPT_ARG) == kFormat);
            CHECK(*reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) == 0x77777);
        }
    }

    g_language = "fr";
    sk_exit_text_set_translators(Utf8Text, CaptionText);
    WriteString(kFormat, "Cannot locate %s on the CD.  Retry? (Y/N)");
    g_esp = kStack;
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    const uint32_t first = g_seen_format;
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    CHECK(g_seen_format == first);
    WriteString(kFormat, "Error reading %s.  Retry? (Y/N)");
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    CHECK(g_seen_format != first && g_seen_text.find("lecture") != std::string::npos);

    WriteString(kFormat, "A format the game builds itself: %s");
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    CHECK(g_seen_format == kFormat && g_seen_text == "A format the game builds itself: %s");

    g_language = "en";
    sk_exit_text_set_translators(Utf8Text, CaptionText);
    WriteString(kFormat, kMessages[1]);
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    CHECK(g_seen_format == kFormat);

    sk_message_set_log([](const char* line) {
        g_logged = line;
        ++g_log_lines;
    });
    g_up_inside = 0;
    WriteString(0x5000, "notes.dat");
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG + 4) = 0x5000;
    sk_exit_text_set_translators(nullptr, nullptr);
    g_language = "fr";
    *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_ERROR_ARG) = kFormat;
    sk_message_error(RecordFormat);
    CHECK(g_seen_format == kFormat);
    CHECK(g_up_inside && !sk_message_up() && g_logged == "game message: Error in writing notes.dat");
    sk_message_set_log(nullptr);
}

// The question that looked like a black journal: asked again after every wrong key, its text is logged once, and the window
// title has it while it waits.
void TestRetryPrompt() {
    constexpr uint32_t kFormat = 0x4E07CCu;
    const auto Ask = [&](const char* format) {
        WriteString(kFormat, format);
        g_esp = kStack;
        *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_PROMPT_ARG) = kFormat;
        *reinterpret_cast<uint32_t*>(g_guest.data() + g_esp + SK_EXIT_FORMAT_PROMPT_ARG + 4) = 0x5000;
        sk_message_prompt(RecordPromptFormat);
    };
    sk_exit_text_set_translators(nullptr, nullptr);
    sk_message_set_log([](const char*) { ++g_log_lines; });
    WriteString(0x5000, "notes.dat");
    g_log_lines = 0;
    CHECK(sk_message_text() == nullptr);
    for (int i = 0; i < 20; ++i) Ask("ERROR:  Cannot read from file.  Retry? (Y/N)");
    CHECK(g_log_lines == 1 && g_shown == "ERROR:  Cannot read from file.  Retry? (Y/N)");
    Ask("ERROR:  Cannot open file %s.  Retry? (Y/N)");
    CHECK(g_log_lines == 2 && g_shown == "ERROR:  Cannot open file notes.dat.  Retry? (Y/N)");
    CHECK(sk_message_text() == nullptr && !sk_message_up());
    sk_message_set_log(nullptr);
    Ask("ERROR:  Cannot read from file.  Retry? (Y/N)");
    CHECK(g_log_lines == 2 && !g_shown.empty());
}

void TestCoverage() {
    std::vector<const char*> keys(std::begin(kFarewell), std::end(kFarewell));
    keys.insert(keys.end(), std::begin(kEnding), std::end(kEnding));
    keys.insert(keys.end(), std::begin(kMessages), std::end(kMessages));
    std::string error;
    for (const char* language : {"en", "pt-BR"}) {
        sk::InterfaceText catalog;
        CHECK(sk::LoadEmbeddedInterface(language, &catalog, &error));
        for (const sk::InterfaceRow& row : catalog.rows)
            CHECK(std::none_of(keys.begin(), keys.end(), [&](const char* key) { return row.english == key; }));
    }
    sk::InterfaceText none;
    CHECK(!sk::LoadEmbeddedMessages("en", &none, &error));
    for (const char* language : kLanguages) {
        sk::InterfaceText messages;
        CHECK(sk::LoadEmbeddedMessages(language, &messages, &error) && messages.rows.size() == keys.size() &&
              messages.phrases.empty());
        for (const char* key : keys) {
            bool found = false;
            const std::string text = sk::GameMessage(language, key, &found);
            CHECK(found && !text.empty() && (text == key) == KeepsEnglish(language, key));
        }
        for (const char* key : kMessages) {
            const std::string text = sk::GameMessage(language, key);
            char out[256];
            const size_t n = sk_l10n_from_utf8(language, text.c_str(), out, sizeof out);
            CHECK(n != static_cast<size_t>(-1) && n < 120);
        }
        for (int i = 0; i < SK_EXIT_LINE_COUNT; ++i) {
            CHECK(sk::GameMessage(language, kFarewell[i]).size() < SK_EXIT_LINE_BYTES - 2);
            CHECK(sk::GameMessage(language, kEnding[i]).size() < 128);
        }
    }
    bool found = true;
    CHECK(sk::GameMessage("en", kMessages[0], &found) == kMessages[0] && !found);
    CHECK(sk::GameMessage("ru", kMessages[0], &found) == kMessages[0] && !found);
    CHECK(sk::GameMessage("es", kMessages[0], &found) == kMessages[0] && !found);
}

}  // namespace

int main() {
    TestLineSplit();
    TestDeathLines();
    TestEndingLines();
    TestMessageFormats();
    TestRetryPrompt();
    TestCoverage();
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("exit text tests passed");
    return 0;
}
