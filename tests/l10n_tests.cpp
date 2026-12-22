// The text languages: the language table, the caption font encodings, the subtitles file, the VOICES and caption font
// composition, the text packs and the language choice. Headless: every file is made in a temporary folder this test
// creates and removes after checking it is inside the temporary root. STONEKEEP_L10N_PREPARED (a game\prepared folder)
// adds a read-only check of the real releases' text.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "common/sk_l10n.h"
#include "core/game_text.h"
#include "core/game_version.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/save_vfs.h"
#include "core/settings.h"
#include "core/sha256.h"
#include "core/text_language.h"
#include "core/ui_text.h"
#include "core/video_text.h"
#include "caption_lettering.h"
#include "support/french_release.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;

#define CHECK(condition)                                                                       \
    do {                                                                                       \
        ++g_checks;                                                                            \
        if (!(condition)) {                                                                    \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);          \
            std::exit(1);                                                                      \
        }                                                                                      \
    } while (0)

fs::path TempBase() {
    std::error_code ec;
    return fs::weakly_canonical(fs::temp_directory_path(), ec);
}

class TempRoot {
public:
    TempRoot() {
        static int counter = 0;
        root_ = TempBase() / ("stonekeep_l10n_" + std::to_string(++counter) + "_" +
                              std::to_string(static_cast<unsigned long long>(
                                  std::chrono::steady_clock::now().time_since_epoch().count())));
        std::error_code ec;
        CHECK(!fs::exists(root_, ec));
        fs::create_directories(root_, ec);
        CHECK(fs::is_directory(root_, ec));
    }
    ~TempRoot() {
        std::error_code ec;
        if (sk::IsSafeRemovalTarget(root_, TempBase())) fs::remove_all(root_, ec);
    }
    const fs::path& path() const { return root_; }

private:
    fs::path root_;
};

void Write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

void Put32(std::string* s, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) (*s)[at + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
}

uint32_t Get32(const std::string& s, size_t at) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(s[at + i]);
    return v;
}

struct FakeEntry {
    std::string name;
    std::vector<std::string> pages;  // in the encoding
    std::string lips;
    std::string pcm;
};

// A VOICES file laid out like the releases': index, then per entry header, text, lip-sync data and PCM. `order` is
// the file order of the entries (the index order is the vector's).
std::string MakeVoices(const std::vector<FakeEntry>& entries, const std::vector<size_t>& order) {
    const uint32_t count = static_cast<uint32_t>(entries.size());
    std::string file(0x8000 + 4 * count, '\0');
    Put32(&file, 0, count);
    Put32(&file, 4, 12);
    Put32(&file, 8, 0x8000);
    for (uint32_t i = 0; i < count; ++i) std::memcpy(&file[12 + 8 * i], entries[i].name.data(), entries[i].name.size());
    for (size_t i : order) {
        const FakeEntry& e = entries[i];
        std::string text;
        for (const std::string& page : e.pages) text += page + '\0';
        const uint32_t at = static_cast<uint32_t>(file.size());
        std::string head(24, '\0');
        Put32(&head, 0, static_cast<uint32_t>(at + 24 + text.size() + e.lips.size()));
        Put32(&head, 4, static_cast<uint32_t>(e.pcm.size()));
        Put32(&head, 8, 2);
        Put32(&head, 12, static_cast<uint32_t>(e.lips.size() / 4));
        Put32(&head, 16, static_cast<uint32_t>(text.size()));
        Put32(&head, 20, static_cast<uint32_t>(e.pages.size()));
        Put32(&file, 0x8000 + 4 * i, at);
        file += head + text + e.lips + e.pcm;
    }
    return file;
}

std::string MakeGroup(const std::vector<std::pair<std::string, std::string>>& resources) {
    std::string out(2 + 22 * resources.size(), '\0');
    out[0] = static_cast<char>(resources.size());
    for (size_t i = 0; i < resources.size(); ++i) {
        std::memcpy(&out[2 + 22 * i], resources[i].first.c_str(), resources[i].first.size());
        Put32(&out, 2 + 22 * i + 14, static_cast<uint32_t>(out.size()));
        Put32(&out, 2 + 22 * i + 18, static_cast<uint32_t>(resources[i].second.size()));
        out += resources[i].second;
    }
    return out;
}

std::string ReadComposed(const sk::ComposedFile& composed) {
    std::ifstream base(composed.base, std::ios::binary);
    std::string out(static_cast<size_t>(composed.size), '\0');
    size_t done = 0;
    while (done < out.size()) {
        const size_t n = composed.Read(base, done, &out[done], std::min<size_t>(777, out.size() - done));
        CHECK(n > 0);
        done += n;
    }
    char extra;
    CHECK(composed.Read(base, composed.size, &extra, 1) == 0);
    return out;
}

std::string ToUtf8(const char* code, const std::string& bytes) {
    std::string out(bytes.size() * 3 + 1, '\0');
    const size_t n = sk_l10n_to_utf8(code, bytes.data(), bytes.size(), out.data(), out.size());
    if (n == size_t(-1)) return "<invalid>";
    out.resize(n);
    return out;
}

std::string FromUtf8(const char* code, const std::string& text) {
    std::string out(text.size() + 1, '\0');
    const size_t n = sk_l10n_from_utf8(code, text.c_str(), out.data(), out.size());
    if (n == size_t(-1)) return "<invalid>";
    out.resize(n);
    return out;
}

void TestLanguageTable() {
    const char* codes[] = {"en", "pt-BR", "fr", "de", "ru", "es", "it"};
    const char* natives[] = {"English", "Portugu\xC3\xAAs (Brasil)", "Fran\xC3\xA7\x61is", "Deutsch",
                             "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9", "Espa\xC3\xB1ol", "Italiano"};
    for (int i = 0; i < SK_L10N_LANGUAGE_COUNT; ++i) {
        CHECK(std::strcmp(sk_l10n_languages[i].code, codes[i]) == 0);
        CHECK(std::strcmp(sk_l10n_languages[i].native, natives[i]) == 0);
        CHECK(sk_utf8_valid(sk_l10n_languages[i].native, std::strlen(sk_l10n_languages[i].native)));
        CHECK(sk_l10n_language(codes[i]) == &sk_l10n_languages[i]);
    }
    CHECK(sk_l10n_language("pt") == nullptr && sk_l10n_language(nullptr) == nullptr);
    CHECK(std::strcmp(sk_l10n_code_for_tag("en-US"), "en") == 0);
    CHECK(std::strcmp(sk_l10n_code_for_tag("fr-FR"), "fr") == 0);
    CHECK(std::strcmp(sk_l10n_code_for_tag("de-DE"), "de") == 0);
    CHECK(std::strcmp(sk_l10n_code_for_tag("pt-BR"), "pt-BR") == 0);
    CHECK(sk_l10n_code_for_tag("") == nullptr && sk_l10n_code_for_tag("xx-YY") == nullptr);
    CHECK(sk_l10n_code_for_tag("english") == nullptr);

    CHECK(sk::EditionLanguage("gog-en") == "en" && sk::EditionLanguage("retail-en") == "en");
    CHECK(sk::EditionLanguage("gog-fr") == "fr" && sk::EditionLanguage("gog-de") == "de");
    CHECK(sk::EditionLanguage("gog-ptbr") == "pt-BR" && sk::EditionLanguage("unknown") == "en");
    CHECK(sk::EditionLanguage("repack-ru") == "en");
}

void TestCaptionFontEncodings() {
    for (const char* code : {"en", "fr", "de", "pt-BR"}) CHECK(sk_l10n_has_codec(code));
    const char* const unsupported[] = {"ru", "es", "it", "pt", nullptr};
    for (const char* code : unsupported) CHECK(!sk_l10n_has_codec(code));

    CHECK(sk_l10n_decode("fr", 0x82) == 0xE9 && sk_l10n_decode("fr", 0x8B) == 0xEF);
    CHECK(sk_l10n_decode("de", 0x9B) == 0xDF && sk_l10n_decode("de", 0x9C) == 0xA3);
    CHECK(sk_l10n_decode("pt-BR", 0x84) == 0xE3 && sk_l10n_decode("pt-BR", 0x81) == 0xE1);
    CHECK(sk_l10n_decode("pt-BR", 0x8E) == 0xC3 && sk_l10n_decode("pt-BR", 0x9A) == 0xC1);
    CHECK(sk_l10n_decode("en", 0x82) == 0 && sk_l10n_decode("fr", 0xFF) == 0);
    CHECK(sk_l10n_decode("en", 0x01) == 0 && sk_l10n_decode("en", '\n') == '\n');

    CHECK(sk_l10n_encode("pt-BR", 0xE3) == 0x84 && sk_l10n_encode("pt-BR", 0xF5) == 0x94);
    const int sharp_s = sk_l10n_encode("de", 0xDF);
    CHECK(sharp_s == 0x9B || sharp_s == 0xE1);
    CHECK(sk_l10n_encode("en", 0xE9) == -1 && sk_l10n_encode("fr", 0xE3) == -1 && sk_l10n_encode("de", 0x0416) == -1);

    CHECK(ToUtf8("pt-BR", "N\x84o h\x81 cora\x87\x84o") == "N\xC3\xA3o h\xC3\xA1 cora\xC3\xA7\xC3\xA3o");
    CHECK(FromUtf8("pt-BR", "N\xC3\xA3o h\xC3\xA1 cora\xC3\xA7\xC3\xA3o") == "N\x84o h\x81 cora\x87\x84o");
    CHECK(ToUtf8("de", "Gr\x94\x9B" "e") == "Gr\xC3\xB6\xC3\x9F" "e");
    CHECK(ToUtf8("en", "Line\none\\1GELDOR:") == "Line\none\\1GELDOR:");
    CHECK(ToUtf8("en", "caf\x82") == "<invalid>");
    CHECK(ToUtf8("fr", std::string("a\x01", 2)) == "<invalid>");
    // Nothing is approximated: a character the font lacks fails the whole text.
    CHECK(FromUtf8("en", "caf\xC3\xA9") == "<invalid>");
    CHECK(FromUtf8("fr", "\xD0\x9F\xD1\x80\xD0\xB8") == "<invalid>");
    CHECK(FromUtf8("fr", "\xC3") == "<invalid>");
    CHECK(!sk_utf8_valid("\xC3\x28", 2) && !sk_utf8_valid("\xED\xA0\x80", 3) && sk_utf8_valid("\xE2\x82\xAC", 3));
    char tiny[3];
    CHECK(sk_l10n_from_utf8("en", "abcd", tiny, sizeof tiny) == size_t(-1));
    CHECK(sk_l10n_to_utf8("pt-BR", "\x84\x84", 2, tiny, sizeof tiny) == size_t(-1));
}

void TestSubtitlesFile() {
    sk::TextPack pack;
    pack.language = "pt-BR";
    pack.pages["8-4-28"] = {"\\1GELDOR:\nOl\xC3\xA1, viajante.", "Tab\there \\ and \r"};
    pack.pages["EMPTY"] = {};
    pack.pages["1-1-1"] = {"S\tP\tnot a line start"};
    const std::string text = sk::FormatSubtitles(pack);
    CHECK(text.rfind(SK_L10N_SUBTITLES_HEADER "\n", 0) == 0);
    CHECK(text.find("P\t\\\\1GELDOR:\\nOl\xC3\xA1, viajante.\n") != std::string::npos);
    sk::TextPack back;
    std::string error;
    CHECK(sk::ParseSubtitles(text, "pt-BR", &back, &error));
    CHECK(back.pages == pack.pages && back.language == "pt-BR");

    std::string crlf = text;
    for (size_t at = 0; (at = crlf.find('\n', at)) != std::string::npos; at += 2) crlf.insert(at, "\r");
    CHECK(sk::ParseSubtitles(crlf, "pt-BR", &back, &error) && back.pages == pack.pages);

    const std::string header = SK_L10N_SUBTITLES_HEADER "\n";
    CHECK(!sk::ParseSubtitles("S\tA\nP\tx\n", "en", &back, &error));
    CHECK(!sk::ParseSubtitles(header + "P\tbefore any entry\n", "en", &back, &error));
    CHECK(!sk::ParseSubtitles(header + "S\tNINECHARS\nP\tx\n", "en", &back, &error));
    CHECK(!sk::ParseSubtitles(header + "S\t\n", "en", &back, &error));
    CHECK(!sk::ParseSubtitles(header + "S\tA\nP\t\xC3\x28\n", "en", &back, &error));
    CHECK(!sk::ParseSubtitles(header + "S\tA\nX\tunknown\n", "en", &back, &error));
    std::string many = header + "S\tA\n";
    for (int i = 0; i <= SK_L10N_MAX_PAGES; ++i) many += "P\tpage\n";
    CHECK(!sk::ParseSubtitles(many, "en", &back, &error));
    CHECK(sk::ParseSubtitles(header + "\nS\tA\n\nP\tx\n", "en", &back, &error) && back.pages["A"].size() == 1);
}

std::vector<FakeEntry> EnglishEntries() {
    return {
        {"1-1-1", {"\\1GELDOR:\nWelcome.", "Go now."}, std::string(8, '\x11'), std::string(301, '\x21')},
        {"8-4-28", {"Short."}, std::string(4, '\x12'), std::string(77, '\x22')},
        {"SILENT", {}, std::string(), std::string(10, '\x23')},
        {"9-9-9", {"Kept in English."}, std::string(12, '\x14'), std::string(5, '\x24')},
    };
}

void TestVoicesComposition() {
    TempRoot root;
    const std::vector<FakeEntry> english = EnglishEntries();
    const fs::path voices = root.path() / "CD" / "DATA" / "VOICES";
    Write(voices, MakeVoices(english, {2, 0, 3, 1}));
    const std::string installed = Read(voices);

    sk::VoicesFile file;
    std::string error;
    CHECK(sk::ReadVoices(voices, &file, &error));
    CHECK(file.entries.size() == 4 && file.entries[0].name == "1-1-1" && file.entries[2].name == "SILENT");
    CHECK(file.first_entry == 0x8000 + 16);
    CHECK(sk::VoicesPages(file.entries[0].text) == english[0].pages);
    CHECK(sk::VoicesPages(file.entries[2].text).empty());

    sk::TextPack pack;
    pack.language = "pt-BR";
    pack.pages["1-1-1"] = {"\\1GELDOR:\nBem-vindo, cora\xC3\xA7\xC3\xA3o.", "V\xC3\xA1 agora.", "Terceira p\xC3\xA1gina."};
    pack.pages["8-4-28"] = {"Uma frase bem mais longa que a original."};
    pack.pages["9-9-9"] = {"\xD0\x9F\xD1\x80\xD0\xB8"};  // not in the font: the installed text stays
    pack.pages["NOSUCH"] = {"ignored"};
    sk::ComposedFile composed;
    sk::VoicesTextResult result;
    CHECK(sk::ComposeVoices(voices, file, pack, &composed, &result, &error));
    CHECK(result.replaced == 2 && result.kept == 2);
    CHECK(result.unencodable == std::vector<std::string>{"9-9-9"});

    const fs::path out = root.path() / "composed" / "VOICES";
    Write(out, ReadComposed(composed));
    sk::VoicesFile again;
    CHECK(sk::ReadVoices(out, &again, &error));
    CHECK(again.entries.size() == 4);
    const std::string bytes = Read(out);
    const std::vector<std::vector<std::string>> expected = {
        {"\\1GELDOR:\nBem-vindo, cora\x87\x84o.", "V\x81 agora.", "Terceira p\x81gina."},
        {"Uma frase bem mais longa que a original."},
        {},
        {"Kept in English."},
    };
    for (size_t i = 0; i < english.size(); ++i) {
        const sk::VoicesEntry& e = again.entries[i];
        CHECK(e.name == english[i].name);
        CHECK(sk::VoicesPages(e.text) == expected[i]);
        CHECK(e.header[1] == english[i].pcm.size() && e.header[2] == 2 && e.header[3] == english[i].lips.size() / 4);
        CHECK(bytes.substr(e.header[0], e.header[1]) == english[i].pcm);
        CHECK(bytes.substr(e.offset + 24 + e.header[4], english[i].lips.size()) == english[i].lips);
    }
    CHECK(Read(voices) == installed);

    // The release's own text composes the installed file byte for byte.
    sk::TextPack same;
    same.language = "en";
    for (size_t i = 0; i < english.size(); ++i) same.pages[english[i].name] = english[i].pages;
    CHECK(sk::ComposeVoices(voices, file, same, &composed, &result, &error));
    CHECK(ReadComposed(composed) == installed);
}

void TestVoicesRejectsDamage() {
    TempRoot root;
    std::string error;
    sk::VoicesFile file;
    const std::string good = MakeVoices(EnglishEntries(), {0, 1, 2, 3});
    const fs::path path = root.path() / "VOICES";

    CHECK(!sk::ReadVoices(root.path() / "missing", &file, &error));
    Write(path, good.substr(0, 8));
    CHECK(!sk::ReadVoices(path, &file, &error));
    std::string bad = good;
    Put32(&bad, 8, 0x4000);
    Write(path, bad);
    CHECK(!sk::ReadVoices(path, &file, &error));
    bad = good;
    Put32(&bad, 0x8000 + 4, Get32(bad, 0x8000));
    Write(path, bad);
    CHECK(!sk::ReadVoices(path, &file, &error));
    bad = good;
    Put32(&bad, Get32(bad, 0x8000) + 20, 3);  // a page count that is not the strings' count
    Write(path, bad);
    CHECK(!sk::ReadVoices(path, &file, &error));
    bad = good;
    Put32(&bad, Get32(bad, 0x8000) + 16, 100000);
    Write(path, bad);
    CHECK(!sk::ReadVoices(path, &file, &error));
    Write(path, good);
    CHECK(sk::ReadVoices(path, &file, &error));
}

void TestCaptionFont() {
    TempRoot root;
    std::string font(64778, '\0');
    std::memcpy(font.data(), "RIX3", 4);
    for (size_t i = 10; i < font.size(); ++i) font[i] = static_cast<char>(i * 7);
    std::string other = font;
    for (size_t i = 900; i < 2000; ++i) other[i] = static_cast<char>(~other[i]);
    const fs::path group = root.path() / "CD" / "DATA" / "GROUP24";
    Write(group, MakeGroup({{"MENU.SCX", "menu bytes"}, {"ccfont.scx", font}, {"LAST.TXT", "tail"}}));
    const std::string installed = Read(group);

    std::string found, error;
    uint64_t offset = 0;
    CHECK(sk::ReadGroupResource(group, "CCFONT.SCX", &found, &offset, &error) && found == font);
    CHECK(installed.compare(static_cast<size_t>(offset), font.size(), font) == 0);
    CHECK(sk::ReadGroupResource(group, "LAST.TXT", &found, nullptr, &error) && found == "tail");
    CHECK(!sk::ReadGroupResource(group, "NOSUCH.SCX", &found, nullptr, &error));

    sk::ComposedFile composed;
    CHECK(sk::ComposeFont(group, font, other, &composed, &error));
    std::string expected = installed;
    expected.replace(static_cast<size_t>(offset), font.size(), other);
    CHECK(ReadComposed(composed) == expected && Read(group) == installed);

    // The hard disk's group of another format holds the same font bytes: found by content, not by directory.
    const fs::path hd = root.path() / "DATA" / "GROUP24";
    Write(hd, std::string("HDGROUP") + font + std::string(33, 'x'));
    CHECK(sk::ComposeFont(hd, font, other, &composed, &error));
    CHECK(ReadComposed(composed) == std::string("HDGROUP") + other + std::string(33, 'x'));

    CHECK(!sk::ComposeFont(hd, font, other.substr(1), &composed, &error));
    CHECK(!sk::ComposeFont(hd, other, font, &composed, &error));
    Write(hd, font + font);
    CHECK(!sk::ComposeFont(hd, font, other, &composed, &error));
}

std::string SyntheticFont(unsigned seed) {
    std::string font(778 + 320 * 200, '\0');
    std::memcpy(font.data(), "RIX3", 4);
    for (size_t i = 10; i < 778; ++i) font[i] = static_cast<char>(i * 3);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) font[778 + y * 320 + x] = static_cast<char>((x * 7 + y * 3 + seed) % 3);
    return font;
}

void TestGlyphCells() {
    const std::string font = SyntheticFont(0);
    sk::GlyphCells cells;
    std::string error;
    CHECK(sk::ReadGlyphCells(font, &cells, &error) && cells.size() == 256);
    for (const auto& [cell, pixels] : cells) CHECK(pixels.size() == 64);
    CHECK(cells[0x81][9] == static_cast<char>('0' + font[778 + 65 * 320 + 9]));

    sk::GlyphCells delta = {{0x81, std::string(64, '2')}, {0xE1, std::string(64, '1')}};
    std::string changed;
    CHECK(sk::ApplyGlyphCells(font, delta, &changed, &error) && changed.size() == font.size());
    CHECK(changed.compare(0, 778, font, 0, 778) == 0);
    sk::GlyphCells after;
    CHECK(sk::ReadGlyphCells(changed, &after, &error));
    for (const auto& [cell, pixels] : cells) CHECK(after[cell] == (delta.count(cell) ? delta[cell] : pixels));

    sk::GlyphCells parsed;
    CHECK(sk::ParseGlyphCells(sk::FormatGlyphCells(delta), &parsed, &error) && parsed == delta);
    const std::string text = sk::FormatGlyphCells(delta);
    std::string crlf = text;
    for (size_t at = 0; (at = crlf.find('\n', at)) != std::string::npos; at += 2) crlf.insert(at, "\r");
    CHECK(sk::ParseGlyphCells(crlf, &parsed, &error) && parsed == delta);

    const std::string header = text.substr(0, text.find('\n') + 1);
    CHECK(!sk::ParseGlyphCells("G\t81\t" + std::string(64, '1') + "\n", &parsed, &error));
    CHECK(!sk::ParseGlyphCells(header + "G\t8\t" + std::string(64, '1') + "\n", &parsed, &error));
    CHECK(!sk::ParseGlyphCells(header + "G\t81\t" + std::string(63, '1') + "\n", &parsed, &error));
    CHECK(!sk::ParseGlyphCells(header + "G\t81\t" + std::string(63, '1') + "x\n", &parsed, &error));
    CHECK(!sk::ParseGlyphCells(header + "G\tZZ\t" + std::string(64, '1') + "\n", &parsed, &error));
    CHECK(!sk::ParseGlyphCells(header + "G\t81\t" + std::string(64, '1') + "\nG\t81\t" + std::string(64, '2') + "\n", &parsed, &error));
    CHECK(!sk::ApplyGlyphCells(font.substr(1), delta, &changed, &error));
    CHECK(!sk::ApplyGlyphCells(font, {{300, std::string(64, '1')}}, &changed, &error));
    CHECK(!sk::ApplyGlyphCells(font, {{1, "short"}}, &changed, &error));
    std::string bad = font;
    bad[778 + 5] = 10;
    CHECK(!sk::ReadGlyphCells(bad, &cells, &error));
}

std::vector<uint32_t> Utf8Codes(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        uint32_t cp = extra == 0 ? c : c & (0x3F >> extra);
        for (int k = 1; k <= extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back(cp);
        i += 1 + extra;
    }
    return out;
}

std::string SpeakerCodes(const std::vector<std::string>& pages) {
    std::string codes;
    for (const std::string& page : pages)
        for (size_t i = 0; i + 1 < page.size(); ++i)
            if (page[i] == '\\' && page[i + 1] >= '0' && page[i + 1] <= '9') codes += page.substr(i, 2);
    std::sort(codes.begin(), codes.end());
    return codes;
}

void TestEmbeddedText() {
    const char* languages[] = {"en", "pt-BR", "fr", "de"};
    std::map<std::string, sk::EmbeddedText> loaded;
    for (const char* language : languages) {
        std::string error;
        CHECK(sk::HasEmbeddedText(language));
        CHECK(sk::LoadEmbeddedText(language, &loaded[language], &error));
    }
    CHECK(loaded["en"].pack.pages.size() == 1369);
    const size_t pages[] = {1751, 1765, 1718, 1834};
    for (size_t i = 0; i < 4; ++i) {
        const sk::EmbeddedText& text = loaded[languages[i]];
        const char* language = languages[i];
        size_t total = 0;
        CHECK(text.pack.language == language && text.pack.pages.size() == 1369);
        for (const auto& [name, list] : text.pack.pages) {
            CHECK(loaded["en"].pack.pages.count(name) == 1);
            CHECK(!list.empty() && list.size() <= SK_L10N_MAX_PAGES);
            total += list.size();
            for (const std::string& page : list) {
                CHECK(!page.empty() && page.find('\0') == std::string::npos && sk_utf8_valid(page.data(), page.size()));
                std::string encoded(page.size() + 1, '\0');
                CHECK(sk_l10n_from_utf8(language, page.c_str(), encoded.data(), encoded.size()) != size_t(-1));
                for (uint32_t cp : Utf8Codes(page)) {
                    if (cp < 0x80) continue;
                    const int byte = sk_l10n_encode(language, cp);
                    CHECK(byte >= 0);
                    const auto glyph = text.glyphs.find(byte);
                    CHECK(glyph != text.glyphs.end() && glyph->second.find('2') != std::string::npos);
                }
            }
        }
        CHECK(total == pages[i]);
        CHECK(text.glyphs.size() == 22);
        for (const auto& [cell, pixels] : text.glyphs) CHECK(cell >= 0 && cell < 256 && pixels.size() == 64);
    }
    // The canonical English defines every entry and its speaker codes; a translation keeps them but for the entries the
    // releases themselves changed.
    const std::map<std::string, std::vector<std::string>> changed_codes = {
        {"fr", {"10-44-1", "10-44-3"}}, {"de", {"0-25-7", "0-25-8", "8-4-41"}}, {"pt-BR", {}}};
    for (const auto& [language, expected] : changed_codes) {
        std::vector<std::string> differing;
        for (const auto& [name, list] : loaded["en"].pack.pages)
            if (SpeakerCodes(list) != SpeakerCodes(loaded[language].pack.pages.at(name))) differing.push_back(name);
        std::sort(differing.begin(), differing.end());
        CHECK(differing == expected);
    }
    for (const char* language : {"ru", "es", "it"}) {
        sk::EmbeddedText none;
        std::string error;
        CHECK(!sk::HasEmbeddedText(language) && !sk::LoadEmbeddedText(language, &none, &error));
    }
}

void TestLanguageChoice() {
    CHECK((sk::LanguageChoices() == std::vector<std::string>{"original", "en", "pt-BR", "fr", "de"}));
    for (const char* edition : {"gog-en", "gog-fr", "gog-de", "gog-ptbr", "retail-en", "repack-ru"})
        for (const std::string& choice : sk::LanguageChoices()) {
            const bool portuguese = choice == "pt-BR" || (choice == "original" && std::string(edition) == "gog-ptbr");
            const std::string text = sk::ResolveLanguage(choice, sk::EditionLanguage(edition));
            CHECK(sk::InterfaceLanguageFor(text) == (portuguese ? "pt-BR" : "en"));
        }
    CHECK(sk::InterfaceLanguageFor("ru") == "en" && sk::InterfaceLanguageFor("") == "en");
    CHECK(sk::LanguageLabel("original") == "Original" && sk::LanguageLabel("en") == "English");
    CHECK(sk::LanguageLabel("pt-BR") == "Portugu\xC3\xAAs (Brasil)" && sk::LanguageLabel("fr") == "Fran\xC3\xA7" "ais");
    CHECK(sk::LanguageLabel("de") == "Deutsch");
    CHECK(sk::IsNativeLanguageName("English") && sk::IsNativeLanguageName("Deutsch") && sk::IsNativeLanguageName(sk::LanguageLabel("pt-BR")));
    CHECK(!sk::IsNativeLanguageName("Original") && !sk::IsNativeLanguageName("Language") && !sk::IsNativeLanguageName(""));
    sk::SetUiLanguage("pt-BR");
    CHECK(std::string(sk::Tr("English")) == "ingl\xC3\xAAs");
    sk::SetUiLanguage("en");
    for (const std::string& choice : sk::LanguageChoices()) CHECK(!sk::LanguageLabel(choice).empty() && sk_utf8_valid(sk::LanguageLabel(choice).data(), sk::LanguageLabel(choice).size()));

    CHECK(sk::ResolveLanguage("", "fr") == "fr" && sk::ResolveLanguage("original", "de") == "de");
    CHECK(sk::ResolveLanguage("pt-BR", "fr") == "pt-BR" && sk::ResolveLanguage("fr", "fr") == "fr");
    CHECK(sk::ResolveLanguage("ru", "fr") == "fr" && sk::ResolveLanguage("es", "en") == "en" && sk::ResolveLanguage("it", "de") == "de");
    CHECK(sk::ResolveLanguage("PT-BR", "en") == "en" && sk::ResolveLanguage("klingon", "pt-BR") == "pt-BR");
    // The choice is independent of the release: every release can show every embedded language.
    for (const char* edition : {"en", "pt-BR", "fr", "de"})
        for (const std::string& choice : sk::LanguageChoices())
            CHECK(sk::ResolveLanguage(choice, edition) == (choice == "original" ? edition : choice));
}

void TestLanguageSettingPersists() {
    TempRoot root;
    const fs::path path = root.path() / "stonekeep.ini";
    sk::IniFile file;
    CHECK(file.Load(path) || !fs::exists(path));
    CHECK(file.Get("gameplay", "language").empty());
    file.Set("gameplay", "language", "pt-BR");
    file.Set("gameplay", "interface_language", "fr");
    std::string error;
    CHECK(file.Save(path, &error));
    sk::IniFile again;
    CHECK(again.Load(path, &error) && again.Get("gameplay", "language") == "pt-BR");
    CHECK(again.Get("gameplay", "interface_language") == "fr");
    CHECK(std::string(sk::settings::kLanguage) == "gameplay.language");
    CHECK(sk::InterfaceLanguageFor(sk::ResolveLanguage(again.Get("gameplay", "language"), "fr")) == "pt-BR");
    CHECK(sk::ResolveLanguage(again.Get("gameplay", "language"), "de") == "pt-BR");
    again.Set("gameplay", "language", sk::kOriginalLanguage);
    CHECK(again.Save(path, &error) && sk::ResolveLanguage(again.Get("gameplay", "language"), "de") == "de");
    CHECK(sk::InterfaceLanguageFor(sk::ResolveLanguage(again.Get("gameplay", "language"), "de")) == "en");
}

struct Parts {
    std::string lips;
    std::string pcm;
};

std::map<std::string, Parts> PartsOf(const std::string& file) {
    std::map<std::string, Parts> out;
    const uint32_t count = Get32(file, 0);
    for (uint32_t i = 0; i < count; ++i) {
        const std::string name(file.c_str() + 12 + 8 * i, strnlen(file.c_str() + 12 + 8 * i, 8));
        const uint32_t at = Get32(file, 0x8000 + 4 * i);
        const uint32_t pcm_at = Get32(file, at), pcm_size = Get32(file, at + 4);
        const uint32_t text_end = at + 24 + Get32(file, at + 16);
        CHECK(pcm_at >= text_end && static_cast<uint64_t>(pcm_at) + pcm_size <= file.size());
        out[name] = {file.substr(text_end, pcm_at - text_end), file.substr(pcm_at, pcm_size)};
    }
    return out;
}

void TestPcmPastTheEntryEnd() {
    TempRoot root;
    std::vector<FakeEntry> english = EnglishEntries();
    english[1].pcm = std::string(300, '\x5A');
    const fs::path voices = root.path() / "VOICES";
    std::string original = MakeVoices(english, {0, 1, 2, 3});
    const uint32_t second = Get32(original, 0x8000 + 4);
    const uint32_t declared = Get32(original, second + 4);
    Put32(&original, second + 4, declared + 41);  // the entry's PCM runs 41 bytes into the next entry
    Write(voices, original);

    sk::VoicesFile file;
    std::string error;
    CHECK(sk::ReadVoices(voices, &file, &error));
    CHECK(file.entries[1].header[0] + file.entries[1].header[1] > file.entries[1].end);
    const auto before = PartsOf(original);

    sk::TextPack pack;
    pack.language = "pt-BR";
    pack.pages["1-1-1"] = {"Uma p\xC3\xA1gina bem mais longa do que a original, para mudar todos os offsets seguintes."};
    pack.pages["8-4-28"] = {"Curta."};
    pack.pages["SILENT"] = {"N\xC3\xA3o havia texto."};
    pack.pages["9-9-9"] = {"\xC3\xA1\xC3\xA9\xC3\xAD\xC3\xB3\xC3\xBA e mais um pouco de texto para a \xC3\xBAltima entrada."};
    sk::ComposedFile composed;
    sk::VoicesTextResult result;
    CHECK(sk::ComposeVoices(voices, file, pack, &composed, &result, &error) && result.replaced == 4);
    const std::string after_bytes = ReadComposed(composed);
    const auto after = PartsOf(after_bytes);
    CHECK(after.size() == before.size());
    for (const auto& [name, parts] : before) {
        CHECK(after.at(name).pcm == parts.pcm);
        CHECK(after.at(name).lips == parts.lips);
    }
    CHECK(before.at("8-4-28").pcm.size() == 300 + 41);
    CHECK(before.at("8-4-28").pcm.substr(300) == original.substr(Get32(original, second) + 300, 41));

    const fs::path out = root.path() / "composed" / "VOICES";
    Write(out, after_bytes);
    sk::VoicesFile again;
    CHECK(sk::ReadVoices(out, &again, &error) && again.entries.size() == 4);
    for (size_t i = 0; i < again.entries.size(); ++i)
        CHECK(again.entries[i].header[0] + again.entries[i].header[1] <= again.entries[i].end);
}

void TestVirtualFiles() {
    TempRoot root;
    const fs::path base = root.path() / "base.bin";
    std::string content(5000, '\0');
    for (size_t i = 0; i < content.size(); ++i) content[i] = static_cast<char>(i * 31 + 7);
    Write(base, content);

    sk::ComposedFile composed;
    composed.base = base;
    composed.AddRange(0, 1000);
    composed.AddBytes(std::string(77, '\xAB'));
    composed.AddRange(2000, 3000);
    const std::string expected = content.substr(0, 1000) + std::string(77, '\xAB') + content.substr(2000);
    CHECK(composed.size == expected.size());

    sk::VirtualFileTable table;
    const std::string path = sk::PathToUtf8(root.path()) + "\\Game\\CD\\DATA\\VOICES";
    table.Add(path, composed);
    CHECK(table.Count() == 1);
    uint64_t size = 0;
    CHECK(table.Size(sk::PathToUtf8(root.path()) + "/game/cd/data//voices", &size) && size == expected.size());
    CHECK(!table.Size(path + "2", &size) && !table.Size("", &size));

    uint64_t opened = 0;
    sk::VirtualFileTable::Handle* a = table.Open(path, &opened);
    CHECK(a && opened == expected.size());
    CHECK(table.Open(path + "X", &opened) == nullptr);

    std::string whole(expected.size(), '\0');
    CHECK(sk::VirtualFileTable::Read(a, 0, whole.data(), static_cast<uint32_t>(whole.size())) == static_cast<long>(whole.size()));
    CHECK(whole == expected);
    // parts, across the piece boundaries, and the same bytes twice
    for (const uint32_t chunk : {1u, 7u, 999u, 1000u, 1077u, 4096u}) {
        std::string rebuilt;
        for (uint64_t at = 0; at < expected.size();) {
            std::string part(chunk, '\0');
            const long got = sk::VirtualFileTable::Read(a, at, part.data(), chunk);
            CHECK(got > 0 && static_cast<uint64_t>(got) == std::min<uint64_t>(chunk, expected.size() - at));
            rebuilt.append(part.data(), static_cast<size_t>(got));
            at += static_cast<uint64_t>(got);
        }
        CHECK(rebuilt == expected);
    }
    // end of file and beyond: nothing is read, nothing is written
    char guard[16];
    std::memset(guard, 0x5C, sizeof guard);
    CHECK(sk::VirtualFileTable::Read(a, expected.size(), guard, 16) == 0);
    CHECK(sk::VirtualFileTable::Read(a, expected.size() + 1, guard, 16) == 0);
    CHECK(sk::VirtualFileTable::Read(a, UINT64_MAX, guard, 16) == 0);
    CHECK(sk::VirtualFileTable::Read(a, 0, guard, 0) == 0);
    CHECK(guard[0] == 0x5C && guard[15] == 0x5C);
    char tail[16];
    CHECK(sk::VirtualFileTable::Read(a, expected.size() - 4, tail, 16) == 4 && std::memcmp(tail, expected.data() + expected.size() - 4, 4) == 0);
    CHECK(sk::VirtualFileTable::Read(a, expected.size() - 1, tail, UINT32_MAX) == 1);

    // a second handle and a reopen are independent of the first
    sk::VirtualFileTable::Handle* b = table.Open(path, &opened);
    CHECK(b && b != a);
    char one_a[3], one_b[3];
    CHECK(sk::VirtualFileTable::Read(a, 1200, one_a, 3) == 3 && sk::VirtualFileTable::Read(b, 10, one_b, 3) == 3);
    CHECK(std::memcmp(one_a, expected.data() + 1200, 3) == 0 && std::memcmp(one_b, expected.data() + 10, 3) == 0);
    CHECK(sk::VirtualFileTable::Read(a, 10, one_a, 3) == 3 && std::memcmp(one_a, one_b, 3) == 0);
    sk::VirtualFileTable::Close(a);
    CHECK(sk::VirtualFileTable::Read(b, 1000, one_b, 3) == 3 && std::memcmp(one_b, std::string(3, '\xAB').data(), 3) == 0);
    sk::VirtualFileTable::Close(b);
    sk::VirtualFileTable::Handle* c = table.Open(path, &opened);
    CHECK(c && sk::VirtualFileTable::Read(c, 0, one_a, 3) == 3 && std::memcmp(one_a, expected.data(), 3) == 0);
    sk::VirtualFileTable::Close(c);

    // the base file is never written
    CHECK(Read(base) == content);

    // a base file shorter than the pieces claim fails the read; it does not return invented bytes
    const fs::path shorter = root.path() / "short.bin";
    Write(shorter, content.substr(0, 1500));
    sk::ComposedFile broken;
    broken.base = shorter;
    broken.AddRange(0, 3000);
    sk::VirtualFileTable broken_table;
    broken_table.Add("short", broken);
    sk::VirtualFileTable::Handle* d = broken_table.Open("short", &opened);
    CHECK(d && opened == 3000);
    std::string buffer(3000, '\0');
    CHECK(sk::VirtualFileTable::Read(d, 0, buffer.data(), 1000) == 1000);
    CHECK(sk::VirtualFileTable::Read(d, 1000, buffer.data(), 1000) == -1);
    sk::VirtualFileTable::Close(d);
    sk::ComposedFile missing;
    missing.base = root.path() / "missing.bin";
    missing.AddRange(0, 10);
    sk::VirtualFileTable missing_table;
    missing_table.Add("missing", missing);
    CHECK(missing_table.Open("missing", &opened) == nullptr);
}

std::string GlyphBlock(int width, int height, char fill) {
    std::string block(4 + static_cast<size_t>(width) * height, fill);
    block[0] = static_cast<char>(width);
    block[1] = 0;
    block[2] = static_cast<char>(height);
    block[3] = 0;
    return block;
}

std::string FontFile(const std::vector<std::string>& blocks) {
    std::string out(4 * blocks.size(), '\0');
    uint32_t at = static_cast<uint32_t>(4 * blocks.size());
    for (size_t i = 0; i < blocks.size(); ++i) {
        Put32(&out, 4 * i, at);
        at += static_cast<uint32_t>(blocks[i].size());
    }
    for (const std::string& block : blocks) out += block;
    return out;
}

// An empty string is an empty entry.
std::string SpriteFile(const std::vector<std::string>& entries) {
    const size_t count = entries.size();
    std::string out(2 + 6 * count, '\0');
    out[0] = static_cast<char>((count | 0x8000) & 0xFF);
    out[1] = static_cast<char>((count | 0x8000) >> 8);
    uint32_t at = static_cast<uint32_t>(2 + 6 * count);
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].empty()) continue;
        Put32(&out, 2 + 6 * i, at);
        out[2 + 6 * i + 4] = static_cast<char>(entries[i].size() & 0xFF);
        out[2 + 6 * i + 5] = static_cast<char>(entries[i].size() >> 8);
        at += static_cast<uint32_t>(entries[i].size());
    }
    for (const std::string& entry : entries) out += entry;
    return out;
}

void TestBookScript() {
    const std::string x = "Hello [CURSORAT 1 2]";
    CHECK(sk::BookCipher(sk::BookCipher(x)) == x);
    CHECK(sk::BookCipher("AB")[0] == static_cast<char>('A' ^ 0xFF) && sk::BookCipher("AB")[1] == static_cast<char>('B' ^ 0xFE));
    std::string many(600, 'z');
    CHECK(sk::BookCipher(many)[256] == static_cast<char>('z' ^ 0xFF) && sk::BookCipher(many)[255] == static_cast<char>('z' ^ 0x00));

    const std::string plain =
        "; a comment\r\nmm_a {\r\n   \"Hello\"\r\n   ; inside\r\n   \"[CURSORAT 1\"\r\n   \" 2]x\"\r\n}\r\n\r\n"
        "level01_y02_x03a {\r\n   \"Gr\"\r\n   unquoted tail\"\r\n}\r\nmm_a {\r\n}\r\nEOT\r\nmm_junk {";
    std::vector<sk::BookRecord> records;
    std::string error;
    CHECK(sk::ParseBookScript(plain, &records, &error));
    CHECK(records.size() == 3 && records[0].label == "mm_a" && records[1].label == "level01_y02_x03a" && records[2].label == "mm_a");
    CHECK(records[0].pieces.size() == 3 && records[0].pieces[1] == "[CURSORAT 1" && records[0].pieces[2] == " 2]x");
    CHECK(records[1].pieces.size() == 1 && records[1].pieces[0] == "Gr unquoted tail" && records[2].pieces.empty());
    std::vector<sk::BookRecord> again;
    CHECK(sk::ParseBookScript(sk::FormatBookScript(records), &again, &error) && again.size() == 3);
    for (size_t i = 0; i < records.size(); ++i) CHECK(again[i].label == records[i].label && again[i].pieces == records[i].pieces);
    CHECK(sk::FormatBookScript(records).compare(sk::FormatBookScript(records).size() - 5, 5, "EOT\r\n") == 0);

    CHECK(!sk::ParseBookScript("EOT\r\n", &records, &error) && records.empty());
    CHECK(!sk::ParseBookScript("a \"x\"", &records, &error));
    CHECK(!sk::ParseBookScript("a { \"x\"", &records, &error));
    CHECK(!sk::ParseBookScript("a { \"x }", &records, &error));
    CHECK(!sk::ParseBookScript("a { loose\" }", &records, &error));
    CHECK(!sk::ParseBookScript("! { }", &records, &error));
}

void TestBookEncodings() {
    std::vector<sk::BookRecord> raw, text;
    std::string error;
    CHECK(sk::HasBookEncoding("en") && sk::HasBookEncoding("fr") && sk::HasBookEncoding("de") && sk::HasBookEncoding("pt-BR"));
    CHECK(!sk::HasBookEncoding("ru") && !sk::HasBookEncoding("es") && !sk::HasBookEncoding(""));
    CHECK(!sk::BookFromUtf8("ru", {{"a", {"b"}}}, &raw, &error));

    CHECK(sk::BookFromUtf8("en", {{"a", {"Plain 5 [FUNCTION 7] text"}}}, &raw, &error) && raw[0].pieces[0] == "Plain 5 [FUNCTION 7] text");
    CHECK(!sk::BookFromUtf8("en", {{"a", {"caf\xC3\xA9"}}}, &raw, &error));
    CHECK(!sk::BookFromUtf8("en", {{"a", {"say \"hi\""}}}, &raw, &error));
    CHECK(!sk::BookFromUtf8("en", {{"a", {"\xC3\x28"}}}, &raw, &error));
    CHECK(!sk::BookToUtf8("en", {{"a", {"caf\x82"}}}, &text, &error));

    // French: digits in the text are drawn from the cells 0xE0..0xE9; in a bracket token or after a capital they stay ASCII
    CHECK(sk::BookFromUtf8("fr", {{"a", {"5 [CURSORAT 12 3] R2 7"}}}, &raw, &error));
    CHECK(raw[0].pieces[0] == "\xE5 [CURSORAT 12 3] R2 \xE7");
    CHECK(sk::BookFromUtf8("fr", {{"a", {"[CURSORAT 4", " 5] 6"}}}, &raw, &error) && raw[0].pieces[0] == "[CURSORAT 4" && raw[0].pieces[1] == " 5] \xE6");
    CHECK(sk::BookToUtf8("fr", {{"a", {"\xE5 [CURSORAT 12 3] R2 \xE7"}}}, &text, &error) && text[0].pieces[0] == "5 [CURSORAT 12 3] R2 7");
    const std::string accents = "\xC3\xA9t\xC3\xA9 \xC3\xA0 l'\xC3\xAEle \xC3\x87" "a";
    CHECK(sk::BookFromUtf8("fr", {{"a", {accents}}}, &raw, &error));
    CHECK(sk::BookToUtf8("fr", raw, &text, &error) && text[0].pieces[0] == accents);

    // German: the sharp s of the book font is the cell 0xE1
    CHECK(sk::BookFromUtf8("de", {{"a", {"Gr\xC3\xB6\xC3\x9F" "e"}}}, &raw, &error));
    CHECK(raw[0].pieces[0].size() == 5 && raw[0].pieces[0][3] == '\xE1');
    CHECK(sk::BookToUtf8("de", raw, &text, &error) && text[0].pieces[0] == "Gr\xC3\xB6\xC3\x9F" "e");

    // Portuguese: the accented letters sit in the cells of punctuation, which the text itself cannot then use
    CHECK(sk::BookFromUtf8("pt-BR", {{"a", {"N\xC3\xA3o \xC3\x89 co\xC3\xA7\xC3\xA3o \xC3\xBC"}}}, &raw, &error));
    CHECK(raw[0].pieces[0] == "N&o @ co+&o \x81");
    CHECK(sk::BookToUtf8("pt-BR", raw, &text, &error) && text[0].pieces[0] == "N\xC3\xA3o \xC3\x89 co\xC3\xA7\xC3\xA3o \xC3\xBC");
    CHECK(!sk::BookFromUtf8("pt-BR", {{"a", {"a&b"}}}, &raw, &error));
    CHECK(!sk::BookFromUtf8("pt-BR", {{"a", {"\xC3\xAB"}}}, &raw, &error));

    // the pack file
    std::vector<sk::BookRecord> pack = {{"mm_a", {"line\none", "tab\tback\\slash"}}, {"mm_b", {}}, {"mm_a", {"\xC3\xA9"}}};
    const std::string data = sk::FormatBookPack(pack);
    CHECK(data.rfind(sk::kBookHeader, 0) == 0 && data.find("P\tline\\none\n") != std::string::npos);
    std::vector<sk::BookRecord> back;
    CHECK(sk::ParseBookPack(data, &back, &error) && back.size() == 3);
    for (size_t i = 0; i < pack.size(); ++i) CHECK(back[i].label == pack[i].label && back[i].pieces == pack[i].pieces);
    std::string crlf;
    for (char c : data) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    CHECK(sk::ParseBookPack(crlf, &back, &error) && back.size() == 3 && back[0].pieces == pack[0].pieces);
    const std::string header = std::string(sk::kBookHeader) + "\n";
    CHECK(!sk::ParseBookPack("", &back, &error) && !sk::ParseBookPack("L\tx\n", &back, &error));
    CHECK(!sk::ParseBookPack(header, &back, &error));
    CHECK(!sk::ParseBookPack(header + "P\tbefore a label\n", &back, &error));
    CHECK(!sk::ParseBookPack(header + "L\ta\nP\t\xC3\x28\n", &back, &error));
    CHECK(!sk::ParseBookPack(header + "L\ta\nX\tother\n", &back, &error));
    CHECK(!sk::ParseBookPack(header + "L\t\n", &back, &error));
}

void TestGameCells() {
    const std::string font = FontFile({GlyphBlock(2, 3, 'a'), GlyphBlock(4, 1, 'b'), GlyphBlock(1, 1, 'c')});
    sk::GameCells cells;
    std::string error, out;
    CHECK(sk::ReadFontCells("BOOKFONT", font, &cells, &error) && cells.size() == 3);
    CHECK(cells.at({"BOOKFONT", 1}).bytes == GlyphBlock(4, 1, 'b'));

    sk::GameCells change;
    change[{"BOOKFONT", 1}] = sk::GameCell{true, GlyphBlock(3, 3, 'q')};
    change[{"MENUFONT", 0}] = sk::GameCell{true, GlyphBlock(9, 9, 'z')};
    CHECK(sk::ApplyFontCells("BOOKFONT", font, change, &out, &error));
    CHECK(out == FontFile({GlyphBlock(2, 3, 'a'), GlyphBlock(3, 3, 'q'), GlyphBlock(1, 1, 'c')}));
    CHECK(sk::ApplyFontCells("BOOKFONT", font, sk::GameCells{}, &out, &error) && out == font);
    change[{"BOOKFONT", 7}] = sk::GameCell{true, GlyphBlock(1, 1, 'x')};
    CHECK(!sk::ApplyFontCells("BOOKFONT", font, change, &out, &error));
    change.erase({"BOOKFONT", 7});
    change[{"BOOKFONT", 0}] = sk::GameCell{true, std::string("\x02\x00\x03\x00xx", 6)};
    CHECK(!sk::ApplyFontCells("BOOKFONT", font, change, &out, &error));

    CHECK(!sk::ReadFontCells("X", "", &cells, &error) && !sk::ReadFontCells("X", font.substr(0, font.size() - 1), &cells, &error));
    std::string stray = font;
    Put32(&stray, 0, 20);
    CHECK(!sk::ReadFontCells("X", stray, &cells, &error));

    sk::GameCells font_cells;
    CHECK(sk::ReadFontCells("BOOKFONT", font, &font_cells, &error));
    const std::string font_text = sk::FormatFontCells(font_cells);
    CHECK(font_text.rfind(sk::kFontHeader, 0) == 0 && font_text.find("G\tBOOKFONT\t1\t4\t1\t62626262\n") != std::string::npos);
    sk::GameCells font_back;
    CHECK(sk::ParseFontCells(font_text, &font_back, &error) && font_back.size() == 3);
    for (const auto& [key, cell] : font_cells) CHECK(!(font_back.at(key) != cell));
    const std::string header = std::string(sk::kFontHeader) + "\n";
    CHECK(!sk::ParseFontCells("", &font_back, &error) && !sk::ParseFontCells(header + "G\tA\t0\t2\t2\t00\n", &font_back, &error));
    CHECK(!sk::ParseFontCells(header + "G\tA\t0\t1\t1\tzz\n", &font_back, &error) && !sk::ParseFontCells(header + "G\tA\t0\t1\t1\t000\n", &font_back, &error));
    CHECK(!sk::ParseFontCells(header + "G\tA\t0\t1\t1\t00\nG\tA\t0\t1\t1\t00\n", &font_back, &error));
    CHECK(!sk::ParseFontCells(header + "G\tA\tx\t1\t1\t00\n", &font_back, &error) && !sk::ParseFontCells(header + "X\tA\t0\t1\t1\t00\n", &font_back, &error));

    const std::string sprites = SpriteFile({"one", "", "three33", "four"});
    sk::GameCells entries;
    CHECK(sk::ReadSpriteCells("BOOK", sprites, &entries, &error) && entries.size() == 4);
    CHECK(entries.at({"BOOK", 0}).bytes == "one" && !entries.at({"BOOK", 1}).present && entries.at({"BOOK", 2}).bytes == "three33");
    sk::GameCells edit;
    edit[{"BOOK", 1}] = sk::GameCell{true, "filled"};
    edit[{"BOOK", 2}] = sk::GameCell{false, ""};
    edit[{"BOOK", 3}] = sk::GameCell{true, "4"};
    CHECK(sk::ApplySpriteCells("BOOK", sprites, edit, &out, &error));
    CHECK(out == SpriteFile({"one", "filled", "", "4"}));
    CHECK(sk::ApplySpriteCells("BOOK", sprites, sk::GameCells{}, &out, &error) && out == sprites);
    CHECK(sk::ApplySpriteCells("COMPASS", sprites, edit, &out, &error) && out == sprites);
    edit[{"BOOK", 9}] = sk::GameCell{true, "x"};
    CHECK(!sk::ApplySpriteCells("BOOK", sprites, edit, &out, &error));
    CHECK(!sk::ReadSpriteCells("BOOK", "", &entries, &error) && !sk::ReadSpriteCells("BOOK", std::string("\x00\x80", 2), &entries, &error));
    std::string outside = sprites;
    Put32(&outside, 2, 9999);
    CHECK(!sk::ReadSpriteCells("BOOK", outside, &entries, &error));

    sk::GameCells sprite_cells;
    CHECK(sk::ReadSpriteCells("BOOK", sprites, &sprite_cells, &error));
    const std::string sprite_text = sk::FormatSpriteCells(sprite_cells);
    CHECK(sprite_text.rfind(sk::kSpriteHeader, 0) == 0 && sprite_text.find("S\tBOOK\t1\t\n") != std::string::npos);
    sk::GameCells sprite_back;
    CHECK(sk::ParseSpriteCells(sprite_text, &sprite_back, &error) && sprite_back.size() == 4);
    for (const auto& [key, cell] : sprite_cells) CHECK(!(sprite_back.at(key) != cell));
    const std::string sprite_header = std::string(sk::kSpriteHeader) + "\n";
    CHECK(!sk::ParseSpriteCells("", &sprite_back, &error) && !sk::ParseSpriteCells(sprite_header + "S\tA\t0\tabc\n", &sprite_back, &error));
    CHECK(!sk::ParseSpriteCells(sprite_header + "S\tA\t0\t00\nS\tA\t0\t00\n", &sprite_back, &error));
}

void TestComposeGameFiles() {
    const std::vector<sk::BookRecord> installed_records = {{"mm_a", {"one"}}, {"mm_b", {"two"}}, {"mm_a", {"three"}}, {"mm_c", {"four"}}};
    const std::string installed = sk::BookCipher(sk::FormatBookScript(installed_records));
    const std::vector<sk::BookRecord> text = {{"mm_b", {"Co\xC3\xA7" "o"}}, {"mm_a", {"N\xC3\xA3o"}}, {"mm_a", {"\xC3\x89"}}};
    std::string out, error;
    sk::GameTextResult result;
    CHECK(sk::ComposeBook(installed, "pt-BR", text, &out, &result, &error) && result.replaced == 3 && result.kept == 1);
    std::vector<sk::BookRecord> parsed;
    CHECK(sk::ParseBookScript(sk::BookCipher(out), &parsed, &error) && parsed.size() == 4);
    CHECK(parsed[0].pieces[0] == "N&o" && parsed[1].pieces[0] == "Co+o" && parsed[2].pieces[0] == "@" && parsed[3].pieces[0] == "four");
    CHECK(sk::ComposeBook(installed, "en", {{"mm_a", {"caf\xC3\xA9"}}}, &out, &result, &error) == false);
    CHECK(!sk::ComposeBook("not a script", "en", text, &out, &result, &error));
    CHECK(sk::ComposeBook(installed, "en", {}, &out, &result, &error) && result.replaced == 0 && result.kept == 4);

    sk::EmbeddedGameText embedded;
    embedded.book = text;
    embedded.fonts[{"BOOKFONT", 1}] = sk::GameCell{true, GlyphBlock(2, 2, 'f')};
    embedded.fonts[{"MENUFONT", 0}] = sk::GameCell{true, GlyphBlock(1, 1, 'm')};
    embedded.sprites[{"COMPASS", 0}] = sk::GameCell{true, "NEW"};
    embedded.sprites[{"BOOK", 1}] = sk::GameCell{false, ""};
    std::map<std::string, std::string> files = {
        {"BOOKINT.ENC", installed},
        {"BOOKFONT.MMP", FontFile({GlyphBlock(1, 1, 'a'), GlyphBlock(1, 1, 'b')})},
        {"MENUFONT.MMP", FontFile({GlyphBlock(2, 2, 'c'), GlyphBlock(1, 1, 'd')})},
        {"COMPASS.MSP", SpriteFile({"old", "keep"})},
        {"BOOK.MSP", SpriteFile({"x", "gone"})},
    };
    std::map<std::string, std::string> composed;
    CHECK(sk::ComposeGameFiles("pt-BR", embedded, files, &composed, &result, &error) && composed.size() == 5);
    CHECK(composed.at("BOOKFONT.MMP") == FontFile({GlyphBlock(1, 1, 'a'), GlyphBlock(2, 2, 'f')}));
    CHECK(composed.at("MENUFONT.MMP") == FontFile({GlyphBlock(1, 1, 'm'), GlyphBlock(1, 1, 'd')}));
    CHECK(composed.at("COMPASS.MSP") == SpriteFile({"NEW", "keep"}) && composed.at("BOOK.MSP") == SpriteFile({"x", ""}));
    CHECK(files.at("BOOKFONT.MMP") == FontFile({GlyphBlock(1, 1, 'a'), GlyphBlock(1, 1, 'b')}));
    for (const char* missing : {"BOOKINT.ENC", "BOOKFONT.MMP", "MENUFONT.MMP", "COMPASS.MSP", "BOOK.MSP"}) {
        std::map<std::string, std::string> fewer = files;
        fewer.erase(missing);
        CHECK(!sk::ComposeGameFiles("pt-BR", embedded, fewer, &composed, &result, &error));
    }
    embedded.book_fallback = {{"mm_c", {"orb"}}};
    CHECK(sk::ComposeGameFiles("pt-BR", embedded, files, &composed, &result, &error) && result.replaced == 4 && result.kept == 0);
    CHECK(sk::ParseBookScript(sk::BookCipher(composed.at("BOOKINT.ENC")), &parsed, &error) && parsed[3].pieces[0] == "orb");
}

void TestVirtualDirectory() {
    sk::VirtualFileTable table;
    const std::string dir = "C:\\Game\\Stonekeep";
    for (const char* name : {"BookInt.enc", "COMPASS.MSP"}) {
        sk::ComposedFile file;
        file.AddBytes(std::string(name) == "COMPASS.MSP" ? "abc" : "0123456789");
        table.Add(dir + "\\PATCH\\" + name, file);
    }
    sk::ComposedFile deeper;
    deeper.AddBytes("x");
    table.Add(dir + "\\PATCH\\SUB\\DEEP.BIN", deeper);
    table.Add(dir + "\\PATCHES\\OTHER.BIN", deeper);

    std::string name;
    uint64_t size = 0;
    std::map<std::string, uint64_t> listed;
    for (size_t i = 0; table.List(dir + "\\patch", i, &name, &size); ++i) listed[name] = size;
    CHECK(listed.size() == 2 && listed.at("BOOKINT.ENC") == 10 && listed.at("COMPASS.MSP") == 3);
    CHECK(!table.List(dir + "\\PATCH\\", 2, &name, &size) && !table.List(dir + "\\NONE", 0, &name, &size));
    CHECK(table.List(dir + "\\PATCH\\SUB", 0, &name, &size) && name == "DEEP.BIN" && size == 1);

    // a file made of bytes only has no base to open
    uint64_t opened = 0;
    sk::VirtualFileTable::Handle* handle = table.Open(dir + "\\Patch\\bookint.enc", &opened);
    CHECK(handle && opened == 10);
    char got[4];
    CHECK(sk::VirtualFileTable::Read(handle, 3, got, 4) == 4 && std::memcmp(got, "3456", 4) == 0);
    CHECK(sk::VirtualFileTable::Read(handle, 10, got, 4) == 0);
    sk::VirtualFileTable::Close(handle);
}

// Every embedded language carries the same labels in the same order, text the book fonts can draw, and cells that
// compose into a script, fonts and sprites of the sizes the game expects.
void TestEmbeddedGameText() {
    sk::EmbeddedGameText english;
    std::string error;
    CHECK(sk::HasEmbeddedGameText("en") && sk::LoadEmbeddedGameText("en", &english, &error));
    CHECK(!sk::HasEmbeddedGameText("ru") && !sk::HasEmbeddedGameText("es") && !sk::HasEmbeddedGameText(sk::kOriginalLanguage));
    sk::EmbeddedGameText none;
    CHECK(!sk::LoadEmbeddedGameText("ru", &none, &error));
    CHECK(english.book.size() == 389 && english.fonts.size() == 108 && english.sprites.size() == 55);

    const std::string installed = sk::BookCipher(sk::FormatBookScript([&] {
        std::vector<sk::BookRecord> raw;
        CHECK(sk::BookFromUtf8("en", english.book, &raw, &error));
        return raw;
    }()));
    for (const char* language : {"en", "fr", "de", "pt-BR"}) {
        sk::EmbeddedGameText text;
        CHECK(sk::HasEmbeddedGameText(language) && sk::LoadEmbeddedGameText(language, &text, &error));
        // The French and German releases have no description for the orb, which takes the original English.
        const bool lacks_orb = std::string(language) == "fr" || std::string(language) == "de";
        std::vector<sk::BookRecord> expected = english.book;
        if (lacks_orb)
            expected.erase(std::remove_if(expected.begin(), expected.end(), [](const sk::BookRecord& r) { return r.label == "item_shad_orb"; }),
                           expected.end());
        CHECK(text.book.size() == expected.size() && expected.size() == (lacks_orb ? 388u : 389u));
        CHECK(text.book_fallback.size() == (lacks_orb ? 1u : 0u));
        for (const sk::BookRecord& record : text.book_fallback)
            CHECK(record.label == "item_shad_orb" && record.pieces == std::vector<std::string>{"Khull Khuum's orb."});
        for (size_t i = 0; i < text.book.size() && i < expected.size(); ++i) {
            CHECK(text.book[i].label == expected[i].label);
            CHECK(!text.book[i].pieces.empty() || expected[i].pieces.empty());
            for (const std::string& piece : text.book[i].pieces) {
                CHECK(!piece.empty() && sk_utf8_valid(piece.data(), piece.size()));
            }
        }
        std::vector<sk::BookRecord> raw;
        CHECK(sk::BookFromUtf8(language, text.book, &raw, &error));
        std::vector<sk::BookRecord> back;
        CHECK(sk::BookToUtf8(language, raw, &back, &error) && back.size() == text.book.size());
        for (size_t i = 0; i < back.size(); ++i) CHECK(back[i].pieces == text.book[i].pieces);

        CHECK(text.fonts.size() == english.fonts.size() && text.sprites.size() == english.sprites.size());
        for (const auto& [key, cell] : text.fonts) {
            CHECK(english.fonts.count(key) && cell.present && cell.bytes.size() >= 4);
            const size_t width = static_cast<unsigned char>(cell.bytes[0]) | static_cast<size_t>(static_cast<unsigned char>(cell.bytes[1])) << 8;
            const size_t height = static_cast<unsigned char>(cell.bytes[2]) | static_cast<size_t>(static_cast<unsigned char>(cell.bytes[3])) << 8;
            CHECK(cell.bytes.size() == 4 + width * height);
        }
        for (const auto& [key, cell] : text.sprites) CHECK(english.sprites.count(key) && (cell.present == !cell.bytes.empty()));

        std::string script;
        sk::GameTextResult result;
        CHECK(sk::ComposeBook(installed, language, text.book, &script, &result, &error));
        CHECK(result.replaced == static_cast<int>(text.book.size()) && result.replaced + result.kept == 389);
        std::vector<sk::BookRecord> composed_raw, composed_text;
        CHECK(sk::ParseBookScript(sk::BookCipher(script), &composed_raw, &error));
        CHECK(sk::BookToUtf8(language, composed_raw, &composed_text, &error) && composed_text.size() == 389);
        for (size_t i = 0, at = 0; i < composed_text.size() && i < english.book.size(); ++i) {
            const bool own = at < text.book.size() && text.book[at].label == composed_text[i].label;
            CHECK(composed_text[i].pieces == (own ? text.book[at++].pieces : english.book[i].pieces));
        }
    }

    // the languages that draw accents and their own words differ from English; English draws the base
    sk::EmbeddedGameText french, german, portuguese;
    CHECK(sk::LoadEmbeddedGameText("fr", &french, &error) && sk::LoadEmbeddedGameText("de", &german, &error) &&
          sk::LoadEmbeddedGameText("pt-BR", &portuguese, &error));
    size_t different_fonts = 0, different_sprites = 0;
    for (const auto& [key, cell] : portuguese.fonts) different_fonts += english.fonts.at(key) != cell;
    for (const auto& [key, cell] : german.sprites) different_sprites += english.sprites.at(key) != cell;
    CHECK(different_fonts > 0 && different_sprites > 0);
    for (const sk::EmbeddedGameText* releases_own : {&french, &german})
        for (const sk::BookRecord& record : releases_own->book) CHECK(record.label != "item_shad_orb");
}

void CheckInterfacePhraseRoundTrip(const sk::InterfaceText& text) {
    const auto revision = std::find_if(text.phrases.begin(), text.phrases.end(), [](const sk::InterfaceRow& phrase) {
        return phrase.english == " is a revision this program does not know (SHA-256 ";
    });
    CHECK(revision != text.phrases.end() && !revision->text.empty());
    CHECK(revision->text.front() == ' ' && revision->text.back() == ' ');

    sk::InterfaceText back;
    std::string error;
    CHECK(sk::ParseInterfaceText(sk::FormatInterfaceText(text), &back, &error) && back.phrases.size() == text.phrases.size());
    for (size_t i = 0; i < text.phrases.size(); ++i) {
        CHECK(back.phrases[i].english == text.phrases[i].english && back.phrases[i].text == text.phrases[i].text);
    }
}

void TestInterfaceText() {
    sk::InterfaceText text;
    std::string error;
    text.rows = {{"Plain", "Simple"}, {"Line\none\ttab\\slash", "Ligne\nun\ttab\\barre"}, {"%d of %s", "%s de %d"}};
    text.phrases = {{"cannot read ", "impossible de lire "}, {"cannot", "impossible"}};
    const std::string data = sk::FormatInterfaceText(text);
    CHECK(data.rfind(sk::kInterfaceHeader, 0) == 0 && data.find("Phrase::cannot read \timpossible de lire \n") != std::string::npos);
    sk::InterfaceText back;
    CHECK(sk::ParseInterfaceText(data, &back, &error) && back.rows.size() == 3 && back.phrases.size() == 2);
    for (size_t i = 0; i < text.rows.size(); ++i) CHECK(back.rows[i].english == text.rows[i].english && back.rows[i].text == text.rows[i].text);
    CHECK(back.phrases[0].english == "cannot read " && back.phrases[0].text == "impossible de lire ");
    const std::string header = std::string(sk::kInterfaceHeader) + "\n";
    CHECK(!sk::ParseInterfaceText("", &back, &error) && !sk::ParseInterfaceText("A\tB\n", &back, &error));
    CHECK(!sk::ParseInterfaceText(header, &back, &error) && !sk::ParseInterfaceText(header + "NoTab\n", &back, &error));
    CHECK(!sk::ParseInterfaceText(header + "\tNoKey\n", &back, &error) && !sk::ParseInterfaceText(header + "NoText\t\n", &back, &error));
    CHECK(!sk::ParseInterfaceText(header + "A\tB\nA\tC\n", &back, &error) && !sk::ParseInterfaceText(header + "A\t\xC3\x28\n", &back, &error));
    CHECK(sk::ParseInterfaceText(header + "A\tB\nPhrase::A\tC\n", &back, &error) && back.rows.size() == 1 && back.phrases.size() == 1);
    CHECK(sk::ParseInterfaceText(header + "A\tB\r\n\r\nC\tD\r\n", &back, &error) && back.rows.size() == 2 && back.rows[1].text == "D");
    const std::string escaped_phrase = "Phrase::A\\s\tB\\s\n";
    CHECK(!sk::ParseInterfaceText(header + escaped_phrase, &back, &error) && error == "the interface text is empty");
    CHECK(sk::ParseInterfaceText(header + "Plain\tSimple\n" + escaped_phrase, &back, &error));
    CHECK(back.rows.size() == 1 && back.phrases.size() == 1);
    CHECK(back.phrases[0].english == "A " && back.phrases[0].text == "B ");
    const std::string messages = std::string(sk::kMessagesHeader) + "\nA\tB\n";
    CHECK(sk::ParseInterfaceText(messages, &back, &error, sk::kMessagesHeader) && back.rows.size() == 1);
    CHECK(!sk::ParseInterfaceText(messages, &back, &error));

    CHECK(sk::FormatConversions("%d of %s") == "d,s," && sk::FormatConversions("100%% %.1f") == ".1f,");
    CHECK(sk::FormatConversions("none") == "" && sk::FormatConversions("%lld bytes %-5s") == "lld,-5s,");

    // the translation answers every English row, keeps its arguments and carries the same phrases
    sk::InterfaceText english;
    CHECK(sk::HasEmbeddedInterface("en") && sk::LoadEmbeddedInterface("en", &english, &error));
    CHECK(!sk::HasEmbeddedInterface("ru") && !sk::HasEmbeddedInterface("es") && !sk::HasEmbeddedInterface(sk::kOriginalLanguage));
    CHECK(english.rows.size() > 250 && english.phrases.size() > 40);
    for (const sk::InterfaceRow& row : english.rows) CHECK(row.english == row.text);
    CheckInterfacePhraseRoundTrip(english);
    CHECK(!sk::HasEmbeddedInterface("fr") && !sk::HasEmbeddedInterface("de"));
    for (const char* language : {"pt-BR"}) {
        sk::InterfaceText other;
        CHECK(sk::HasEmbeddedInterface(language) && sk::LoadEmbeddedInterface(language, &other, &error));
        CHECK(other.rows.size() == english.rows.size() && other.phrases.size() == english.phrases.size());
        CheckInterfacePhraseRoundTrip(other);
        size_t translated = 0;
        for (size_t i = 0; i < english.rows.size(); ++i) {
            CHECK(other.rows[i].english == english.rows[i].english);
            CHECK(sk::FormatConversions(other.rows[i].text) == sk::FormatConversions(english.rows[i].english));
            CHECK(!other.rows[i].text.empty() && sk_utf8_valid(other.rows[i].text.data(), other.rows[i].text.size()));
            if (other.rows[i].text != english.rows[i].english) ++translated;
        }
        CHECK(translated * 10 > english.rows.size() * 7);
        for (size_t i = 0; i < english.phrases.size(); ++i) {
            CHECK(other.phrases[i].english == english.phrases[i].english && !other.phrases[i].text.empty());
            CHECK(other.phrases[i].text.empty() || (other.phrases[i].text.front() == ' ') == (english.phrases[i].english.front() == ' ') ||
                  english.phrases[i].english.front() == '.' || english.phrases[i].english.front() == ',' || english.phrases[i].english.front() == ':');
        }
    }

    sk::SetUiLanguage("pt-BR");
    CHECK(sk::UiLanguage() == "pt-BR");
    CHECK(std::string(sk::Tr("Display mode")) == "Modo de tela" && std::string(sk::Tr("Language")) == "Idioma");
    CHECK(std::string(sk::Tr("Unlisted text")) == "Unlisted text" && sk::Tr(static_cast<const char*>(nullptr)) == nullptr);
    CHECK(sk::Tr(std::string("Quit")) == "Sair");
    CHECK(sk::TrFormat("The game exited with code %d.", 3) == "O jogo foi encerrado com o c\xC3\xB3" "digo 3.");
    CHECK(sk::TrFormat("Display %d (primary)", 2) == "Monitor 2 (principal)");
    CHECK(sk::TrMessage("cannot read C:\\game\\x: cannot copy y") ==
          "n\xC3\xA3o foi poss\xC3\xADvel ler C:\\game\\x: n\xC3\xA3o foi poss\xC3\xADvel copiar y");
    CHECK(sk::TrMessage("Xcannot read y") == "Xcannot read y" && sk::TrMessage("").empty());
    CHECK(sk::TrMessage("Found 3 outside a PATCH folder inside the selection. Select the folder that holds PATCH, DATA and CD.") !=
          "Found 3 outside a PATCH folder inside the selection. Select the folder that holds PATCH, DATA and CD.");
    CHECK(std::string(sk::Tr("Compass::E")) == "L" && std::string(sk::Tr("Compass::N")) == "N");
    const char* english_text = "Quit";
    for (const char* language : {"en", "fr", "de", "ru"}) {
        sk::SetUiLanguage(language);
        CHECK(sk::UiLanguage() == language && sk::Tr(english_text) == english_text);
        CHECK(sk::TrMessage("cannot read x") == "cannot read x");
    }
    sk::SetUiLanguage("en");
}

// Empty when the embedded pack is the canonical text of its cues; otherwise the language, file and first difference.
std::string VideoPackDifference(const std::string& language, const sk::VideoSubtitles& pack) {
    std::string embedded;
    const std::string file = language + ".video.txt";
    if (!sk::EmbeddedTranslation(file, &embedded)) return file + " is not embedded";
    const std::string canonical = sk::FormatVideoPack(pack);
    if (embedded == canonical) return {};
    size_t at = 0;
    while (at < embedded.size() && at < canonical.size() && embedded[at] == canonical[at]) ++at;
    const auto around = [at](const std::string& text) {
        std::string shown;
        for (size_t i = at; i < std::min(text.size(), at + 24); ++i)
            shown += text[i] == '\r' ? "\\r" : text[i] == '\n' ? "\\n" : std::string(1, text[i]);
        return shown;
    };
    return language + " " + file + " differs at byte " + std::to_string(at) + " (embedded " + std::to_string(embedded.size()) + " bytes \"" +
           around(embedded) + "\", canonical " + std::to_string(canonical.size()) + " bytes \"" + around(canonical) + "\")";
}

void CheckVideoPackIsCanonical(const std::string& language, const sk::VideoSubtitles& pack) {
    const std::string difference = VideoPackDifference(language, pack);
    if (!difference.empty()) std::fprintf(stderr, "%s\n", difference.c_str());
    CHECK(difference.empty());
}

// The English and German packs are transcribed from the English audio and the German dub; `@de` and `@ru` are the dubs'
// timing, used when the release's voices are German or Russian.
void TestSpokenVideo(const std::string& language) {
    static const struct {
        const char* movie;
        uint32_t frames;
    } kMovies[] = {{"END1", 534},      {"END2", 534},      {"SKINTRO", 1915},  {"FQUEEN1", 280},  {"FQUEEN3", 41},   {"FQUEEN4", 56},
                   {"FQUEEN5", 22},    {"FQUEEN6", 15},    {"FQUEEN7", 842},   {"FQUEEN8", 635},  {"FQUEEN11", 453}, {"FQUEEN14", 1130}};
    const bool english = language == "en";
    sk::VideoSubtitles pack;
    std::string error;
    CHECK(sk::HasEmbeddedVideo(language) && sk::LoadEmbeddedVideo(language, &pack, &error));
    CHECK(pack.size() == 36);
    for (const auto& movie : kMovies) {
        for (const char* audio : {"", "@de", "@ru"}) {
            const auto found = pack.find(std::string(movie.movie) + audio);
            CHECK(found != pack.end());
            if (found == pack.end()) continue;
            const sk::VideoCues& cues = found->second;
            CHECK(cues.size() >= 2 && !cues.front().text.empty() && cues.back().text.empty() && cues.back().frame <= movie.frames + 1);
            for (size_t i = 0; i < cues.size(); ++i) {
                CHECK(cues[i].frame >= 1 && (i == 0 || cues[i].frame > cues[i - 1].frame));
                CHECK(i == 0 || !cues[i].text.empty() || !cues[i - 1].text.empty());
                const std::string& text = cues[i].text;
                CHECK(sk_utf8_valid(text.data(), text.size()) && text.find('\r') == std::string::npos && text.find('\t') == std::string::npos);
                CHECK(text.empty() || (text.front() != ' ' && text.front() != '\n' && text.back() != ' ' && text.back() != '\n'));
                size_t lines = 1, width = 0;
                for (const uint32_t cp : Utf8Codes(text)) {
                    CHECK(cp < 0x180 && (!english || cp < 0x80));
                    if (cp == '\n') ++lines, width = 0;
                    else CHECK(++width <= 52);
                }
                CHECK(lines <= 2);
            }
        }
    }
    for (const char* silent : {"ETTIN", "CRACK", "OLDCRACK", "DRAGKILL", "DRAGLVE", "FAIL", "IPLOGO", "SKULWALK", "TRAPKING"}) CHECK(!pack.count(silent));

    const sk::VideoCues& intro = pack["SKINTRO"];
    CHECK(intro.front().frame >= 190 && intro.front().frame <= 200);
    CHECK(intro.front().text == (english ? "Thanks, my lady." : "Danke, meine Damen."));
    CHECK(intro[intro.size() - 2].text == (english ? "forever." : "F\xC3\xBCr immer."));
    CHECK(pack["FQUEEN6"].front().text == (english ? "I cannot accept that." : "Ich kann das nicht annehmen."));
    for (const char* dub : {"@de", "@ru"}) {
        bool timed_apart = false;
        for (const auto& movie : kMovies) {
            const auto& english_audio = pack[movie.movie];
            const auto& dubbed = pack[std::string(movie.movie) + dub];
            for (size_t i = 0; i < std::min(english_audio.size(), dubbed.size()); ++i) timed_apart |= english_audio[i].frame != dubbed[i].frame;
        }
        CHECK(timed_apart);
    }
    // No English or German audio speaks the narrator line of the intro's title card, so it has no subtitle.
    for (const char* audio : {"SKINTRO", "SKINTRO@de", "SKINTRO@ru"})
        for (const sk::VideoCue& cue : pack[audio])
            CHECK(cue.text.find(english ? "Ten years later" : "Zehn Jahre sp") == std::string::npos);
    CHECK(sk::FindVideoCues(pack, "MOVIES\\SKINTROL.MVE", "ru") == &pack["SKINTRO@ru"]);

    CHECK(sk::FindVideoCues(pack, "MOVIES\\FQUEEN7.MVE", "de") == &pack["FQUEEN7@de"]);
    CHECK(sk::FindVideoCues(pack, "MOVIES\\FQUEEN7.MVE", "") == &pack["FQUEEN7"] && sk::FindVideoCues(pack, "MOVIES\\FQUEEN7.MVE") == &pack["FQUEEN7"]);
    CHECK(sk::FindVideoCues(pack, "MOVIES\\END1L.MVE", "de") == &pack["END1@de"] && sk::FindVideoCues(pack, "MOVIES\\SKINTROH.MVE", "de") == &pack["SKINTRO@de"]);
    CHECK(sk::FindVideoCues(pack, "MOVIES\\ETTIN.MVE", "de") == nullptr);

    CheckVideoPackIsCanonical(language, pack);
}

sk::VideoSubtitles BaseVideoSections(sk::VideoSubtitles pack) {
    for (auto it = pack.begin(); it != pack.end();) it = it->first.find('@') == std::string::npos ? std::next(it) : pack.erase(it);
    return pack;
}

// The French and Brazilian Portuguese packs are the releases' own and stay byte for byte as they were extracted; the
// `@de`/`@ru` sections added after them are the same cues moved onto the dubs' timing.
void TestOriginalVideoPacks() {
    static const struct {
        const char* language;
        const char* sha256;
    } kPacks[] = {{"fr", "1cf14e579a352e634ecb0416c85e83980c6bf1fc4438018f30f0213b56625dd1"},
                  {"pt-BR", "cff8cc3578376c49487ae72d02c1e7a177995f32a32d5a1b896461abee1099bf"}};
    for (const auto& pack : kPacks) {
        std::string raw;
        sk::VideoSubtitles loaded;
        std::string error;
        CHECK(sk::LoadEmbeddedVideo(pack.language, &loaded, &error));
        raw = sk::FormatVideoPack(BaseVideoSections(loaded));
        CHECK(sk::Sha256Hex(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) == pack.sha256);
    }
}

// A pack checked out with CRLF line ends reads as the same cues, and the canonical text always uses LF.
void TestVideoPackLineEnds() {
    const std::string lf = std::string("# Stonekeep Recompiled video subtitles 1\n[A]\n5\tOne\\ntwo\n9\t\n[A@de]\n6\tEins\n");
    std::string crlf;
    for (const char c : lf) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    sk::VideoSubtitles from_lf, from_crlf;
    std::string error;
    CHECK(sk::ParseVideoPack(lf, &from_lf, &error) && sk::ParseVideoPack(crlf, &from_crlf, &error));
    CHECK(sk::FormatVideoPack(from_lf) == sk::FormatVideoPack(from_crlf) && from_lf["A"].size() == 2 && from_lf["A"][0].text == "One\ntwo" && from_lf["A"][1].text.empty());
    CHECK(sk::FormatVideoPack(from_crlf) == lf && sk::FormatVideoPack(from_crlf).find('\r') == std::string::npos);
    CHECK(VideoPackDifference("en", from_crlf).find("differs at byte") != std::string::npos);
    for (const char* language : {"en", "de", "fr", "pt-BR"}) {
        std::string embedded;
        CHECK(sk::EmbeddedTranslation(std::string(language) + ".video.txt", &embedded) && embedded.find('\r') == std::string::npos);
    }
}

// The real releases (read only, STONEKEEP_L10N_PREPARED = a folder of prepared editions named by their ids): what the
// embedded text says is what each release's own files say, and every embedded language composes into every release
// with the release's audio and lip-sync intact.
void TestVideoSubtitles() {
    std::string error;
    sk::VideoCues cues;
    const std::string french =
        "[91]\r\n\"_$Bien fait mon h0ros, tu as lib0r0\"\r\n\"les dieux.\"\r\n\r\n[147]\r\n\"_AMes f\x82" "es\"\r\n\"\"\r\n\x03trailing";
    CHECK(sk::DecodeNativeSubtitles("fr", french, &cues, &error) && cues.size() == 2);
    CHECK(cues[0].frame == 91 && cues[0].text == "Bien fait mon h\xC3\xA9ros, tu as lib\xC3\xA9r\xC3\xA9\nles dieux.");
    CHECK(cues[1].frame == 147 && cues[1].text == "Mes f\xC3\xA9" "es");
    CHECK(sk::DecodeNativeSubtitles("pt-BR", "[1]\r\n\"_A\x85 cidade. 3 outra\"\r\n\"N\x84o vo" "c4 1\"\x03", &cues, &error) &&
          cues.size() == 1 && cues[0].text == "\xC3\x80 cidade. \xC3\x89 outra\nN\xC3\xA3o voc\xC3\xAA \xC3\x80");
    CHECK(!sk::DecodeNativeSubtitles("pt-BR", "[1]\r\n\"Sen9\"\x03", &cues, &error) && error.find("unknown subtitle byte") != std::string::npos);
    CHECK(!sk::DecodeNativeSubtitles("fr", "[1]\r\n\"\xFF\"\x03", &cues, &error));
    CHECK(!sk::DecodeNativeSubtitles("fr", "\"no marker\"\x03", &cues, &error) && !sk::DecodeNativeSubtitles("fr", "[x]\r\n\x03", &cues, &error));
    CHECK(!sk::DecodeNativeSubtitles("fr", "\x03", &cues, &error) && !sk::DecodeNativeSubtitles("en", "[1]\r\n\"a\"\x03", &cues, &error));
    CHECK(sk::HasVideoEncoding("fr") && sk::HasVideoEncoding("pt-BR") && !sk::HasVideoEncoding("de") && !sk::HasVideoEncoding("en"));

    CHECK(sk::VideoMovieName("MOVIES\\END1H.MVE") == "END1" && sk::VideoMovieName("movies/end2l.mve") == "END2");
    CHECK(sk::VideoMovieName("SKINTROH.MVE") == "SKINTRO" && sk::VideoMovieName("SKINTROL.MVE") == "SKINTRO");
    CHECK(sk::VideoMovieName("SKINTH.TXT") == "SKINTRO" && sk::VideoMovieName("SKINTL.TXT") == "SKINTRO");
    CHECK(sk::VideoMovieName("FQUEEN11.MVE") == "FQUEEN11" && sk::VideoMovieName("FQUEEN1.TXT") == "FQUEEN1");
    CHECK(sk::VideoMovieName("DRAGKILL.MVE") == "DRAGKILL" && sk::VideoMovieName("IPLOGOL.MVE") == "IPLOGOL");

    sk::VideoSubtitles subtitles;
    subtitles["END1"] = {{91, "one\ntwo"}, {147, ""}, {185, "three\tx\\"}};
    const std::string data = sk::FormatVideoPack(subtitles);
    sk::VideoSubtitles back;
    CHECK(data.rfind(sk::kVideoHeader, 0) == 0 && sk::ParseVideoPack(data, &back, &error) && back.size() == 1);
    CHECK(back["END1"].size() == 3 && back["END1"][0].text == "one\ntwo" && back["END1"][1].text.empty() && back["END1"][2].text == "three\tx\\");
    const std::string header = std::string(sk::kVideoHeader) + "\n";
    CHECK(!sk::ParseVideoPack("", &back, &error) && !sk::ParseVideoPack("[A]\n1\tx\n", &back, &error) && !sk::ParseVideoPack(header + "1\tx\n", &back, &error));
    CHECK(!sk::ParseVideoPack(header + "[A]\nx\ty\n", &back, &error) && !sk::ParseVideoPack(header + "[A]\n5\ta\n4\tb\n", &back, &error));
    CHECK(!sk::ParseVideoPack(header + "[A]\n1\ta\\q\n", &back, &error) && sk::ParseVideoPack(header, &back, &error) && back.empty());

    const sk::VideoCues& end = subtitles["END1"];
    CHECK(sk::VideoCueAt(end, 0).empty() && sk::VideoCueAt(end, 90).empty() && sk::VideoCueAt(end, 91) == "one\ntwo");
    CHECK(sk::VideoCueAt(end, 146) == "one\ntwo" && sk::VideoCueAt(end, 147).empty() && sk::VideoCueAt(end, 99999) == "three\tx\\");
    CHECK(sk::FindVideoCues(subtitles, "MOVIES\\END1L.MVE") == &end && sk::FindVideoCues(subtitles, "MOVIES\\ETTIN.MVE") == nullptr);

    sk::VideoSubtitles french_pack;
    CHECK(sk::LoadEmbeddedVideo("fr", &french_pack, &error) && french_pack.size() == 36);
    sk::VideoSubtitles reference = BaseVideoSections(french_pack);
    size_t cue_total = 0;
    for (const auto& [movie, cues] : reference) cue_total += cues.size();
    CHECK(reference.size() == 12 && cue_total == 154);
    TestVideoPackLineEnds();
    TestOriginalVideoPacks();
    TestSpokenVideo("en");
    TestSpokenVideo("de");
    CHECK(sk::VideoAudioVariant("German") == "de" && sk::VideoAudioVariant("English").empty() && sk::VideoAudioVariant("French").empty());
    CHECK(sk::VideoAudioVariant("Russian") == "ru");
    CHECK(sk::FindVideoCues(reference, "MOVIES\\FQUEEN7.MVE", "de") == &reference["FQUEEN7"]);
    CHECK(sk::FindVideoCues(french_pack, "MOVIES\\FQUEEN7.MVE", "ru") == &french_pack["FQUEEN7@ru"]);
    for (const char* language : {"fr", "pt-BR"}) {
        sk::VideoSubtitles pack;
        CHECK(sk::HasEmbeddedVideo(language) && sk::LoadEmbeddedVideo(language, &pack, &error));
        CHECK(pack.size() == 36 && BaseVideoSections(pack).size() == 12);
        for (const auto& [movie, cues] : pack) {
            const size_t at = movie.find('@');
            if (at == std::string::npos) continue;
            const sk::VideoCues& base = pack[movie.substr(0, at)];
            CHECK(cues.size() == base.size() && (movie.substr(at) == "@de" || movie.substr(at) == "@ru"));
            for (size_t i = 0; i < cues.size() && i < base.size(); ++i) {
                CHECK(cues[i].text == base[i].text && cues[i].frame >= 1 && (i == 0 || cues[i].frame > cues[i - 1].frame));
            }
        }
        size_t texts = 0, clears = 0;
        for (const auto& [movie, cues] : BaseVideoSections(pack)) {
            CHECK(reference.count(movie) && cues.size() == reference[movie].size());
            for (size_t i = 0; i < cues.size() && reference.count(movie) && i < reference[movie].size(); ++i) {
                CHECK(cues[i].frame == reference[movie][i].frame || (std::string(language) == "pt-BR" && cues[i].frame >= reference[movie][i].frame));
                CHECK(cues[i].text.empty() == reference[movie][i].text.empty());
                (cues[i].text.empty() ? clears : texts) += 1;
            }
        }
        CHECK(texts + clears == 154 && clears > 0);
        for (const char* movie : {"END1", "END2", "SKINTRO", "FQUEEN1", "FQUEEN3", "FQUEEN4", "FQUEEN5", "FQUEEN6", "FQUEEN7", "FQUEEN8", "FQUEEN11", "FQUEEN14"}) {
            CHECK(pack.count(movie) && !pack[movie].empty());
            for (const sk::VideoCue& cue : pack[movie]) {
                CHECK(cue.text.size() < 200 && sk_utf8_valid(cue.text.data(), cue.text.size()));
                for (const uint32_t cp : Utf8Codes(cue.text)) CHECK(cp < 0x180 || cp == 0x2019 || cp == 0x2026);
                for (const char c : cue.text) CHECK(c != '\r' && c != '\t');
            }
        }
        CheckVideoPackIsCanonical(language, pack);
    }
    CHECK(!sk::HasEmbeddedVideo("es") && !sk::LoadEmbeddedVideo("es", &back, &error));
}

// One release's CD folder: its own files say what the embedded text says, and every language composes into it.
void CheckRelease(const std::string& id, const fs::path& cd) {
    const std::string own = sk::EditionLanguage(id);
    const fs::path voices = sk::ResolveNoCase(cd, "DATA/VOICES");
    sk::VoicesFile file;
    std::string subtitles, installed_font, font, error;
    CHECK(sk::ReadVoices(voices, &file, &error) && file.entries.size() == 1369);
    CHECK(sk::ExtractTextPack(cd, own, &subtitles, &installed_font, &error));
    sk::EmbeddedText embedded;
    CHECK(sk::LoadEmbeddedText(own, &embedded, &error));
    sk::TextPack extracted;
    CHECK(sk::ParseSubtitles(subtitles, own, &extracted, &error) && extracted.pages == embedded.pack.pages);
    sk::GlyphCells installed_cells, own_cells;
    CHECK(sk::ApplyGlyphCells(installed_font, embedded.glyphs, &font, &error));
    CHECK(sk::ReadGlyphCells(installed_font, &installed_cells, &error) && sk::ReadGlyphCells(font, &own_cells, &error));
    sk::AddGlyphSupplements(own, &installed_cells);
    CHECK(own_cells == installed_cells);

    sk::ExtractedGameText game;
    sk::EmbeddedGameText own_text;
    CHECK(sk::ExtractGameText(cd, own, &game, &error));
    CHECK(sk::LoadEmbeddedGameText(own, &own_text, &error));
    CHECK(game.book.size() == own_text.book.size());
    for (size_t i = 0; i < game.book.size(); ++i) CHECK(game.book[i].label == own_text.book[i].label && game.book[i].pieces == own_text.book[i].pieces);
    for (const auto& [key, cell] : own_text.fonts) CHECK(!(game.fonts.at(key) != cell));
    for (const auto& [key, cell] : own_text.sprites) CHECK(!(game.sprites.at(key) != cell));
    sk::VideoSubtitles video, own_video;
    CHECK(sk::ExtractVideoSubtitles(cd, own, &video, &error));
    CHECK(sk::HasEmbeddedVideo(own));
    if (!video.empty()) {
        CHECK(sk::LoadEmbeddedVideo(own, &own_video, &error));
        CHECK(sk::FormatVideoPack(video) == sk::FormatVideoPack(BaseVideoSections(own_video)));
    }
    std::map<std::string, std::string> files;
    const fs::path group = sk::ResolveNoCase(cd, "DATA/GROUP24");
    for (const char* name : {"BOOKINT.ENC", "BOOKFONT.MMP", "MENUFONT.MMP", "COMPASS.MSP", "BOOK.MSP"})
        CHECK(sk::ReadGroupResource(group, name, &files[name], nullptr, &error));
    for (const std::string& choice : sk::LanguageChoices()) {
        if (choice == sk::kOriginalLanguage) continue;
        sk::EmbeddedGameText target;
        std::map<std::string, std::string> composed;
        sk::GameTextResult result;
        CHECK(sk::LoadEmbeddedGameText(choice, &target, &error));
        CHECK(sk::ComposeGameFiles(choice, target, files, &composed, &result, &error));
        CHECK(result.replaced > 0 && result.replaced + result.kept == (own == "fr" || own == "de" ? 388 : 389));
        CHECK(composed.at("BOOKFONT.MMP").size() > 0 && composed.at("MENUFONT.MMP").size() > 0);
        CHECK(composed.at("BOOKFONT.MMP").size() <= 13000 && composed.at("MENUFONT.MMP").size() <= 13000);
        CHECK(composed.at("BOOKINT.ENC").size() >= 1000);
        std::vector<sk::BookRecord> raw, text;
        CHECK(sk::ParseBookScript(sk::BookCipher(composed.at("BOOKINT.ENC")), &raw, &error));
        CHECK(sk::BookToUtf8(choice, raw, &text, &error) && text.size() == raw.size());
        for (size_t i = 0, at = 0; i < text.size(); ++i) {
            const auto fallback = std::find_if(target.book_fallback.begin(), target.book_fallback.end(),
                                               [&](const sk::BookRecord& r) { return r.label == text[i].label; });
            if (fallback != target.book_fallback.end()) {
                CHECK(text[i].pieces == fallback->pieces);
                continue;
            }
            while (at < target.book.size() && target.book[at].label != text[i].label) ++at;
            CHECK(at < target.book.size());
            CHECK(text[i].pieces == target.book[at].pieces);
            ++at;
        }
        if (choice == own) {
            CHECK(result.kept == 0);
            for (const char* name : {"BOOKFONT.MMP", "MENUFONT.MMP"}) {
                sk::GameCells before, after;
                CHECK(sk::ReadFontCells("F", files.at(name), &before, &error) && sk::ReadFontCells("F", composed.at(name), &after, &error));
                CHECK(before.size() == after.size());
                for (const auto& [key, cell] : before) CHECK(!(after.at(key) != cell));
            }
            for (const char* name : {"COMPASS.MSP", "BOOK.MSP"}) {
                sk::GameCells before, after;
                CHECK(sk::ReadSpriteCells("S", files.at(name), &before, &error) && sk::ReadSpriteCells("S", composed.at(name), &after, &error));
                CHECK(before.size() == after.size());
                for (const auto& [key, cell] : before) CHECK(!(after.at(key) != cell));
            }
        }
    }

    for (const std::string& choice : sk::LanguageChoices()) {
        if (choice == sk::kOriginalLanguage) continue;
        sk::EmbeddedText text;
        sk::ComposedFile composed;
        sk::VoicesTextResult result;
        std::string target_font;
        CHECK(sk::LoadEmbeddedText(choice, &text, &error));
        CHECK(sk::ComposeVoices(voices, file, text.pack, &composed, &result, &error));
        CHECK(result.replaced == 1369 && result.kept == 0 && result.unencodable.empty());
        CHECK(sk::ApplyGlyphCells(installed_font, text.glyphs, &target_font, &error) && target_font.size() == installed_font.size());
        const uint64_t grown = id == "gog-fr" ? 7607 : 0;
        std::ifstream base(voices, std::ios::binary);
        std::string index(file.first_entry, '\0');
        CHECK(composed.Read(base, 0, index.data(), index.size()) == index.size());
        CHECK(Get32(index, 0) == 1369);
        if (choice == own) CHECK(composed.size == file.size + grown);
        std::ifstream original(voices, std::ios::binary);
        for (size_t i = 0; i < file.entries.size(); ++i) {
            const sk::VoicesEntry& old = file.entries[i];
            const uint32_t at = Get32(index, 0x8000 + 4 * static_cast<uint32_t>(i));
            std::string header(24, '\0');
            CHECK(composed.Read(base, at, header.data(), 24) == 24);
            CHECK(Get32(header, 4) == old.header[1] && Get32(header, 8) == old.header[2] && Get32(header, 12) == old.header[3]);
            const uint32_t text_bytes = Get32(header, 16), pcm_at = Get32(header, 0);
            std::string lips(static_cast<size_t>(pcm_at - at - 24 - text_bytes), '\0');
            std::string old_lips(lips.size(), '\0');
            CHECK(lips.size() == old.header[0] - old.offset - 24 - old.header[4]);
            CHECK(composed.Read(base, at + 24 + text_bytes, lips.data(), lips.size()) == lips.size());
            original.seekg(old.offset + 24 + old.header[4]);
            original.read(old_lips.data(), static_cast<std::streamsize>(old_lips.size()));
            CHECK(lips == old_lips);
            for (const uint64_t from : {uint64_t(0), uint64_t(old.header[1] > 4096 ? old.header[1] - 4096 : 0)}) {
                const size_t n = static_cast<size_t>(std::min<uint64_t>(4096, old.header[1] - from));
                std::string now(n, '\0'), then(n, '\0');
                CHECK(composed.Read(base, pcm_at + from, now.data(), n) == n);
                original.clear();
                original.seekg(old.header[0] + from);
                original.read(then.data(), static_cast<std::streamsize>(n));
                CHECK(now == then);
            }
        }
    }
}

void TestRealReleases() {
    const char* env = std::getenv("STONEKEEP_L10N_PREPARED");
    if (!env || !*env) {
        std::printf("l10n: STONEKEEP_L10N_PREPARED not set, real releases skipped\n");
        return;
    }
    const fs::path prepared = sk::PathFromUtf8(env);
    int editions = 0;
    for (const char* id : {"gog-en", "gog-fr", "gog-de", "gog-ptbr", "retail-en", "repack-ru"}) {
        const fs::path edition = prepared / sk::EditionFolder(id);
        std::error_code ec;
        if (!fs::is_directory(edition, ec)) continue;
        ++editions;
        CheckRelease(id, sk::ResolveNoCase(edition, "CD"));
    }
    CHECK(editions > 0);
    std::printf("l10n: %d real releases checked against the embedded text\n", editions);
}

void TestVoicesIndexIsPerLanguage() {
    TempRoot root;
    sk::SaveRoots roots{root.path() / "game" / "prepared" / "gog-en", root.path() / "user" / "config" / "gog-en",
                        root.path() / "user" / "saves" / "gog-en", root.path() / "user" / "cache" / "gog-en", {}};
    Write(roots.game / "savegame" / "voiceshd", "english index from the install");
    const std::string host = sk::PathToUtf8(roots.game) + "\\SAVEGAME\\VOICESHD";
    std::string out, error;

    CHECK(sk::StorageFor(roots, "savegame\\voiceshd") == roots.session_dir / "savegame" / "voiceshd");
    CHECK(!sk::MapGamePath(roots, host, sk::PathOp::kRead, &out, &error));

    roots.voices_index = "voiceshd.pt-BR";
    const fs::path cache = roots.session_dir / "savegame" / "voiceshd.pt-BR";
    CHECK(sk::StorageFor(roots, "/savegame/voiceshd") == cache);
    CHECK(sk::MapGamePath(roots, host, sk::PathOp::kRead, &out, &error) && out == sk::PathToUtf8(cache));
    CHECK(sk::MapGamePath(roots, host, sk::PathOp::kFind, &out, &error) && out == sk::PathToUtf8(cache));
    CHECK(sk::MapGamePath(roots, host, sk::PathOp::kWrite, &out, &error) && out == sk::PathToUtf8(cache));
    CHECK(!fs::exists(cache));
    CHECK(sk::MapGamePath(roots, host, sk::PathOp::kCreate, &out, &error) && out == sk::PathToUtf8(cache));
    CHECK(Read(roots.game / "savegame" / "voiceshd") == "english index from the install");
    CHECK(sk::StorageFor(roots, "savegame\\game01\\gameinfo.sav") == roots.saves_dir / "savegame" / "game01" / "gameinfo.sav");
    CHECK(sk::StorageFor(roots, "savegame\\voiceshd2") == roots.session_dir / "savegame" / "voiceshd2");
}

}  // namespace

// The French CD's own text, movie subtitles and glyphs, against what the player's original CD showed.
int TestFrenchCd() {
    const fs::path cd = french_release::Cd(sk::PathFromUtf8(STONEKEEP_SOURCE_DIR));
    if (cd.empty()) {
        std::printf("BLOCKED: neither STONEKEEP_EDITIONS nor game/prepared holds the French release\n");
        return 1;
    }
    CheckRelease("gog-fr", cd);

    std::string error;
    sk::VideoSubtitles pack;
    CHECK(sk::LoadEmbeddedVideo("fr", &pack, &error) && pack.size() == french_release::kSubtitleMovies);
    size_t cues = 0;
    for (const auto& [movie, list] : pack) cues += list.size();
    CHECK(cues == french_release::kSubtitleCues);
    CHECK(fs::is_regular_file(sk::ResolveNoCase(cd, "MOVIES/SKINTROH.MVE")));
    const sk::VideoCues* intro = sk::FindVideoCues(pack, "MOVIES\\SKINTROH.MVE");
    CHECK(intro && intro->size() == french_release::kIntroCues);
    for (const sk::VideoCue& cue : *intro) {
        if (cue.text.empty()) continue;
        CHECK(cue.frame == french_release::kIntroFirstFrame && cue.text == french_release::kIntroFirstLine);
        break;
    }

    // Every letter of every dialogue has a picture in the caption font as the program serves it and in the HD captions.
    sk::VoicesFile voices;
    std::string subtitles, font;
    sk::GlyphCells cells;
    CHECK(sk::ReadVoices(sk::ResolveNoCase(cd, "DATA/VOICES"), &voices, &error));
    CHECK(sk::ExtractTextPack(cd, "fr", &subtitles, &font, &error) && sk::ReadGlyphCells(font, &cells, &error));
    std::set<unsigned char> used;
    for (const sk::VoicesEntry& entry : voices.entries)
        for (size_t i = 0; i < entry.text.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(entry.text[i]);
            if (c == '\\') ++i;  // a colour code
            else if (c > ' ') used.insert(c);
        }
    sk::AddGlyphSupplements("fr", &cells);
    std::string blank;
    for (const unsigned char byte : used) {
        if (cells[byte].find('2') == std::string::npos) blank += std::to_string(byte) + " ";
        const uint32_t letter = sk_l10n_decode("fr", byte);
        const char* const body = caption_letter(letter).body;
        CHECK(letter && body && *body);
    }
    if (!blank.empty()) std::fprintf(stderr, "bytes without a picture in the release's caption font: %s\n", blank.c_str());
    CHECK(blank.empty());
    std::printf("french cd: %d checks passed, %zu characters in its dialogues\n", g_checks, used.size());
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--french")) return TestFrenchCd();
    TestLanguageTable();
    TestCaptionFontEncodings();
    TestSubtitlesFile();
    TestGlyphCells();
    TestEmbeddedText();
    TestLanguageChoice();
    TestLanguageSettingPersists();
    TestVoicesComposition();
    TestPcmPastTheEntryEnd();
    TestVoicesRejectsDamage();
    TestCaptionFont();
    TestVirtualFiles();
    TestInterfaceText();
    TestVirtualDirectory();
    TestBookScript();
    TestBookEncodings();
    TestGameCells();
    TestComposeGameFiles();
    TestEmbeddedGameText();
    TestVideoSubtitles();
    TestVoicesIndexIsPerLanguage();
    TestRealReleases();
    std::printf("l10n: %d checks passed\n", g_checks);
    return 0;
}
