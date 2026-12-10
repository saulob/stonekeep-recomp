// Development tool (Trespasser Recompiled's translation_pack, for Stonekeep's VOICES text): reads every installation found
// in a folder, reports the coverage of its dialogue text and caption font, and with --out writes assets/translations:
// each release's dialogue text, the glyph cells of its caption font, its book script, and the cells of its book fonts and
// word sprites that differ from English. Only reads the installations.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#include "common/sk_l10n.h"
#include "core/discovery.h"
#include "core/game_text.h"
#include "core/video_text.h"
#include "core/paths.h"
#include "core/text_language.h"

namespace {

std::vector<std::string> Arguments(int argc, char** argv) {
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    if (!wide) return out;
    for (int i = 0; i < count; ++i) {
        int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string value(size > 1 ? static_cast<size_t>(size - 1) : 0, '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, value.data(), size, nullptr, nullptr);
        out.push_back(std::move(value));
    }
    LocalFree(wide);
    return out;
#else
    std::vector<std::string> out;
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
#endif
}

uint32_t NextCodePoint(const std::string& s, size_t* i) {
    const unsigned char c = static_cast<unsigned char>(s[*i]);
    const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    uint32_t cp = extra == 0 ? c : c & (0x3F >> extra);
    for (int k = 1; k <= extra && *i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[*i + k]) & 0x3F);
    *i += 1 + extra;
    return cp;
}

void Report(const std::string& language, const sk::TextPack& pack) {
    size_t pages = 0, max_pages = 0, chars = 0;
    std::map<uint32_t, size_t> letters;
    for (const auto& [name, list] : pack.pages) {
        pages += list.size();
        if (list.size() > max_pages) max_pages = list.size();
        for (const std::string& page : list) {
            for (size_t i = 0; i < page.size();) {
                const uint32_t cp = NextCodePoint(page, &i);
                ++chars;
                if (cp >= 0x80) ++letters[cp];
            }
        }
    }
    std::printf("  %s: %zu entries, %zu pages (at most %zu in one), %zu characters\n", language.c_str(),
                pack.pages.size(), pages, max_pages, chars);
    for (const auto& [cp, count] : letters) {
        std::printf("    U+%04X x%zu -> %s\n", cp, count,
                    sk_l10n_encode(language.c_str(), cp) >= 0 ? "caption font" : "NOT IN THE FONT");
    }
}

bool WriteFile(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

struct Release {
    std::string subtitles;
    sk::GlyphCells glyphs;
    sk::ExtractedGameText game;
    sk::VideoSubtitles video;
};

// English lists every cell any language draws differently; the others only the cells that differ from it.
std::map<std::string, sk::GameCells> CellFiles(const std::map<std::string, Release>& releases,
                                               sk::GameCells sk::ExtractedGameText::*member) {
    std::map<std::string, sk::GameCells> files;
    const auto english = releases.find(SK_L10N_ENGLISH);
    if (english == releases.end()) return files;
    const sk::GameCells& base = english->second.game.*member;
    std::set<std::pair<std::string, int>> varying;
    for (const auto& [language, release] : releases)
        for (const auto& [key, cell] : release.game.*member) {
            const auto found = base.find(key);
            if (found == base.end() || found->second != cell) varying.insert(key);
        }
    for (const auto& [language, release] : releases) {
        const sk::GameCells& cells = release.game.*member;
        for (const auto& key : varying) {
            const auto mine = cells.find(key);
            if (mine == cells.end()) continue;
            const auto theirs = base.find(key);
            if (language == SK_L10N_ENGLISH || theirs == base.end() || theirs->second != mine->second) files[language][key] = mine->second;
        }
        files[language];
    }
    return files;
}

// English lists every cell any language draws differently; the others only the cells that differ from it.
std::map<std::string, sk::GlyphCells> GlyphFiles(const std::map<std::string, Release>& releases) {
    std::map<std::string, sk::GlyphCells> files;
    const auto english = releases.find(SK_L10N_ENGLISH);
    if (english == releases.end()) return files;
    std::set<int> varying;
    for (const auto& [language, release] : releases)
        for (const auto& [cell, pixels] : release.glyphs)
            if (english->second.glyphs.at(cell) != pixels) varying.insert(cell);
    for (const auto& [language, release] : releases) {
        for (const int cell : varying) {
            const bool is_english = language == SK_L10N_ENGLISH;
            if (is_english || release.glyphs.at(cell) != english->second.glyphs.at(cell))
                files[language][cell] = release.glyphs.at(cell);
        }
        files[language];
    }
    return files;
}

}

int main(int argc, char** argv) {
    const std::vector<std::string> args = Arguments(argc, argv);
    std::filesystem::path source, out;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--out" && i + 1 < args.size()) out = sk::PathFromUtf8(args[++i]);
        else if (source.empty()) source = sk::PathFromUtf8(args[i]);
    }
    if (source.empty()) {
        std::fprintf(stderr, "usage: stonekeep_translation_pack <folder> [--out <assets\\translations>]\n");
        return 2;
    }
    const sk::DiscoveryResult found = sk::DiscoverInstallations(source);
    std::map<std::string, Release> releases;
    int failures = 0;
    for (const sk::Candidate* candidate : sk::ReadyCandidates(found)) {
        const std::string language = sk::EditionLanguage(candidate->check.version_id);
        std::printf("%s (%s): %s\n", sk::PathToUtf8(candidate->root).c_str(), candidate->check.version_id.c_str(),
                    language.c_str());
        if (candidate->cd_root.empty() || !candidate->disc.empty()) {
            std::printf("  skipped: the CD's files are in a disc image; prepare the release first\n");
            continue;
        }
        std::string subtitles, font, error;
        sk::TextPack pack;
        Release release;
        if (!sk::ExtractTextPack(candidate->cd_root, language, &subtitles, &font, &error) ||
            !sk::ParseSubtitles(subtitles, language, &pack, &error) || !sk::ReadGlyphCells(font, &release.glyphs, &error) ||
            !sk::ExtractGameText(candidate->cd_root, language, &release.game, &error) ||
            !sk::ExtractVideoSubtitles(candidate->cd_root, language, &release.video, &error)) {
            std::printf("  error: %s\n", error.c_str());
            ++failures;
            continue;
        }
        sk::AddGlyphSupplements(language, &release.glyphs);
        Report(language, pack);
        std::printf("  game text: %zu book records, %zu font glyphs, %zu sprite entries\n", release.game.book.size(),
                    release.game.fonts.size(), release.game.sprites.size());
        if (!release.video.empty()) std::printf("  video subtitles: %zu movies\n", release.video.size());
        release.subtitles = subtitles;
        if (!releases.count(language)) releases[language] = std::move(release);
    }
    if (out.empty()) return failures ? 1 : 0;
    if (!releases.count(SK_L10N_ENGLISH)) {
        std::printf("error: the English release is needed as the glyph base\n");
        return 1;
    }
    std::string error;
    if (!sk::EnsureDirectory(out, &error)) {
        std::printf("error: %s\n", error.c_str());
        return 1;
    }
    const std::map<std::string, sk::GameCells> font_files = CellFiles(releases, &sk::ExtractedGameText::fonts);
    const std::map<std::string, sk::GameCells> sprite_files = CellFiles(releases, &sk::ExtractedGameText::sprites);
    const std::vector<sk::BookRecord>& english_book = releases.at(SK_L10N_ENGLISH).game.book;
    for (const auto& [language, glyphs] : GlyphFiles(releases)) {
        const std::filesystem::path subtitles = out / sk::PathFromUtf8(language + ".subtitles.txt");
        const std::filesystem::path font = out / sk::PathFromUtf8(language + ".ccfont.txt");
        const std::filesystem::path book_file = out / sk::PathFromUtf8(language + ".book.txt");
        const std::filesystem::path fonts_file = out / sk::PathFromUtf8(language + ".fonts.txt");
        const std::filesystem::path sprites_file = out / sk::PathFromUtf8(language + ".sprites.txt");
        const std::filesystem::path video_file = out / sk::PathFromUtf8(language + ".video.txt");
        std::vector<sk::BookRecord> book = releases.at(language).game.book;
        sk::AddBookSupplements(language, english_book, &book);
        if (!WriteFile(subtitles, releases.at(language).subtitles) || !WriteFile(font, sk::FormatGlyphCells(glyphs)) ||
            !WriteFile(book_file, sk::FormatBookPack(book)) || !WriteFile(fonts_file, sk::FormatFontCells(font_files.at(language))) ||
            !WriteFile(sprites_file, sk::FormatSpriteCells(sprite_files.at(language)))) {
            std::printf("error: cannot write %s\n", sk::PathToUtf8(subtitles).c_str());
            ++failures;
            continue;
        }
        const sk::VideoSubtitles& video = releases.at(language).video;
        if (!video.empty() && !WriteFile(video_file, sk::FormatVideoPack(video))) {
            std::printf("error: cannot write %s\n", sk::PathToUtf8(video_file).c_str());
            ++failures;
            continue;
        }
        std::printf("written: %s, %s (%zu cells), %s (%zu records), %s (%zu glyphs), %s (%zu sprites)\n",
                    sk::PathToUtf8(subtitles).c_str(), sk::PathToUtf8(font).c_str(), glyphs.size(), sk::PathToUtf8(book_file).c_str(),
                    book.size(), sk::PathToUtf8(fonts_file).c_str(), font_files.at(language).size(),
                    sk::PathToUtf8(sprites_file).c_str(), sprite_files.at(language).size());
    }
    return failures ? 1 : 0;
}
