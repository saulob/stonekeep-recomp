// The correction of the French book text: on a script and fonts made here, and with --release on the French release itself
// (read only, a folder of STONEKEEP_EDITIONS or game/prepared), where the result must be byte for byte the one
// tests/test_french_text.py proved against the original executables. Every file it writes is in a temporary folder it removes.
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
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/french_text.h"
#include "core/game_text.h"
#include "core/game_version.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/text_language.h"
#include "support/french_release.h"
#include "text_setup.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        ++g_checks;                                                                   \
        if (!(condition)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            std::exit(1);                                                             \
        }                                                                             \
    } while (0)

using Files = std::map<std::string, std::string>;

constexpr char kOrder[] = "1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ~`!@#$%^&*()_+|-=\\{}[]:;\"'<>,./?";
const Files kCorrectedSha256 = {
    {"BOOKINT.ENC", "f56a7ec191d9794628ea0b72fa092f3edf7500fbc84b9931e067dbe543def407"},
    {"MENUFONT.MMP", "efc6efba42ffd260f5b1a20dfa8dd0a5f858392af5c36afa7f222effafb3f304"},
    {"BOOKFONT.MMP", "459c1d4974306345aad433d2ee0417c23e8e5ac2e027afca350025957215b89b"},
};

fs::path TempBase() {
    std::error_code ec;
    return fs::weakly_canonical(fs::temp_directory_path(), ec);
}

class TempRoot {
public:
    TempRoot() {
        root_ = TempBase() / ("stonekeep_french_" + std::to_string(static_cast<unsigned long long>(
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

Files Tree(const fs::path& root) {
    Files found;
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) found[sk::PathToUtf8(entry.path().lexically_relative(root))] = Read(entry.path());
    return found;
}

void Put32(std::string* s, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) (*s)[at + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
}

// One glyph per slot, each with its own pixel value, so a moved or copied cell is recognised.
std::string Cell(int index, int width, int height) {
    std::string cell(4 + static_cast<size_t>(width) * height, static_cast<char>(100 + index));
    cell[0] = static_cast<char>(width);
    cell[2] = static_cast<char>(height);
    cell[1] = cell[3] = 0;
    return cell;
}

std::string Font(int glyphs, int width, int height) {
    std::string out(4 * static_cast<size_t>(glyphs), '\0'), body;
    for (int i = 0; i < glyphs; ++i) {
        Put32(&out, 4 * static_cast<size_t>(i), static_cast<uint32_t>(out.size() + body.size()));
        body += Cell(i, width, height);
    }
    return out + body;
}

std::string Group(const Files& resources) {
    std::string out(2 + 22 * resources.size(), '\0');
    out[0] = static_cast<char>(resources.size());
    size_t i = 0;
    for (const auto& [name, bytes] : resources) {
        std::memcpy(&out[2 + 22 * i], name.c_str(), name.size());
        Put32(&out, 2 + 22 * i + 14, static_cast<uint32_t>(out.size()));
        ++i;
        out += bytes;
    }
    return out;
}

std::string Book(const std::vector<sk::BookRecord>& utf8) {
    std::vector<sk::BookRecord> raw;
    std::string error;
    CHECK(sk::BookFromUtf8("fr", utf8, &raw, &error));
    return sk::BookCipher(sk::FormatBookScript(raw));
}

std::vector<sk::BookRecord> Parsed(const std::string& book) {
    std::vector<sk::BookRecord> records;
    std::string error;
    CHECK(sk::ParseBookScript(sk::BookCipher(book), &records, &error));
    return records;
}

Files Sample(const std::vector<sk::BookRecord>& utf8) {
    return {{"BOOKINT.ENC", Book(utf8)}, {"MENUFONT.MMP", Font(94, 4, 5)}, {"BOOKFONT.MMP", Font(104, 5, 6)}};
}

std::string Corrected(const std::string& text) {
    Files files = Sample({{"a", {text, "\xC3\xA9"}}});
    sk::FrenchTextResult result;
    std::string error;
    CHECK(sk::CorrectFrenchFiles(&files, &result, &error));
    const std::vector<sk::BookRecord> records = Parsed(files.at("BOOKINT.ENC"));
    CHECK(records.size() == 1 && records[0].pieces.size() == 2 && records[0].pieces[1] == "{");
    return records[0].pieces[0];
}

void TestEveryCharacter() {
    CHECK(Corrected("\xC3\xA9\xC3\xA8\xC3\xAA\xC3\xA0\xC3\xA2\xC3\xA7\xC3\x87") == "{}^\\|##");
    CHECK(Corrected("\xC3\xAE\xC3\xB4\xC3\xB9\xC3\xBB\xC3\xAF") == "<$@>i");
    // letters, digits and punctuation keep their own slots: the fonts change instead
    const std::string plain = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,!?;:%'-_()&*/";
    CHECK(Corrected(plain) == plain);
    CHECK(Corrected("Le go\xC3\xBBt de l'\xC3\xA2me, \xC3\xA0 c\xC3\xB4t\xC3\xA9") == "Le go>t de l'|me, \\ c$t{");
}

void TestCommands() {
    for (const char* command : {"[CURSORAT 160 78]", "[SHOWGRAPHIC curlyq.msp]", "[SETWINDOW 27 15 150]", "[STICKONBOOK]", "[FUNCTION 17]", "[FUNCTION 14 105 40]"})
        CHECK(Corrected(command) == command);
    CHECK(Corrected("[FUNCTION 32 1 Pr\xC3\xA9" "c\xC3\xA9" "dent 25]") == "[FUNCTION 32 1 Pr{c{dent 25]");
    CHECK(Corrected("[FUNCTION 27 KARZAK tr\xC3\xA8s_fort assez_fort]\xC3\xA9") == "[FUNCTION 27 KARZAK tr}s_fort assez_fort]{");

    Files files = Sample({{"a", {"\xC3\xA9[FUNCTION 30 KARZAK \xC3\xA9", "tourdi faible", " na\xC3\xAF" "f]\xC3\xA0 [SHOWGRAPHIC ", "zy.msp]a"}}});
    sk::FrenchTextResult result;
    std::string error;
    CHECK(sk::CorrectFrenchFiles(&files, &result, &error));
    const std::vector<std::string> expected = {"{[FUNCTION 30 KARZAK {", "tourdi faible", " naif]\\ [SHOWGRAPHIC ", "zy.msp]a"};
    CHECK(Parsed(files.at("BOOKINT.ENC"))[0].pieces == expected);
    CHECK(result.words == 0 && result.records == 1 && result.characters == 4);
}

void TestWords() {
    std::vector<sk::BookRecord> records = {
        {"sparkle_stats", {"[FUNCTION 31 SPARKLE novice moyen expert]"}},
        {"whole", {"[FUNCTION 31 SKUZ untrained unskilled skilled ranked a_master]"}},
        {"state", {"[FUNCTION 35 SKUZ Paralys\xC3\xA9 Ivre Inconscient]"}},
        {"scroll", {"Ivre, Inconscient"}},
    };
    CHECK(sk::CorrectFrenchWords(&records) == 3);
    CHECK(records[0].pieces[0] == "[FUNCTION 31 SPARKLE novice moyen expert expert expert]");
    CHECK(records[1].pieces[0] == "[FUNCTION 31 SKUZ untrained unskilled skilled ranked a_master]");
    CHECK(records[2].pieces[0] == "[FUNCTION 35 SKUZ Paralys\xC3\xA9 Inconscient Ivre]");
    CHECK(records[3].pieces[0] == "Ivre, Inconscient");
}

// Every character draws the glyph the release kept for it, and an accent the one of its French key.
void TestFonts() {
    Files files = Sample({{"a", {"\xC3\xA9"}}});
    const Files before = files;
    sk::FrenchTextResult result;
    std::string error;
    CHECK(sk::CorrectFrenchFiles(&files, &result, &error) && files.size() == 3);
    std::string slots = "1234567890aqwzmAQWZM!%&*()-:;\"',./?{}\\|#<$@^>_", menu_sources = "!@#$%^&*()qazw;QAZW:/\"1\\5-6.,34m<>M270}9?{'eu8";
    CHECK(slots.size() == menu_sources.size());
    for (const char* name : {"MENUFONT.MMP", "BOOKFONT.MMP"}) {
        const bool menu = name[0] == 'M';
        std::string sources = menu_sources;
        if (!menu) sources.replace(sources.size() - 3, 3, "[]_");
        sk::GameCells old_cells, cells;
        CHECK(sk::ReadFontCells("F", before.at(name), &old_cells, &error) && sk::ReadFontCells("F", files.at(name), &cells, &error));
        CHECK(cells.size() == old_cells.size());
        for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
            const size_t at = i < 94 ? slots.find(kOrder[i]) : std::string::npos;
            const int source = at == std::string::npos ? i : static_cast<int>(std::string(kOrder).find(sources[at]));
            CHECK(cells.at({"F", i}).bytes == old_cells.at({"F", source}).bytes);
        }
    }
}

void TestFailuresChangeNothing() {
    const Files good = Sample({{"a", {"\xC3\xA9 a"}}});
    const auto refused = [&](const Files& files) {
        Files tried = files;
        sk::FrenchTextResult result;
        std::string error;
        CHECK(!sk::CorrectFrenchFiles(&tried, &result, &error) && !error.empty() && tried == files && result.characters == 0);
    };
    for (const auto& [name, bytes] : good) {
        Files files = good;
        files.erase(name);
        refused(files);
        for (const size_t size : {size_t{0}, size_t{3}, bytes.size() / 2, bytes.size() - 10}) {
            files = good;
            files[name] = bytes.substr(0, size);
            refused(files);
        }
    }
    Files files = good;
    files["MENUFONT.MMP"] = Font(80, 4, 5);
    refused(files);
    files = good;
    files["BOOKFONT.MMP"] = Font(104, 12, 12);
    refused(files);
    files = good;
    files["BOOKINT.ENC"] = Book({{"a", {"sans accent"}}});
    refused(files);
    files["BOOKINT.ENC"] = Book({{"a", {"\xC3\xA9" + std::string(260, 'a')}}});
    refused(files);
    files["BOOKINT.ENC"] = Book({{"a", {"f\xC3\xBCr"}}});
    refused(files);

    files = good;
    files["COMPASS.MSP"] = "sprites";
    sk::FrenchTextResult result;
    std::string error;
    CHECK(sk::CorrectFrenchFiles(&files, &result, &error) && files.at("COMPASS.MSP") == "sprites");
    refused(files);
}

std::string Served(const dos32_virtual_files* files, const fs::path& path) {
    uint64_t size = 0;
    void* const file = files ? files->open(sk::PathToUtf8(path).c_str(), &size) : nullptr;
    if (!file) return {};
    std::string bytes(static_cast<size_t>(size), '\0');
    const long read = files->read(file, 0, bytes.data(), static_cast<uint32_t>(size));
    files->close(file);
    return read == static_cast<long>(size) ? bytes : std::string();
}

// What the program prepares as it starts: the release's own text corrected, also when the chosen language cannot be used.
void TestStartText(const fs::path& game, const Files& corrected) {
    for (const std::string chosen : {"", "original", "fr", "de", "xx"}) {
        const sk::TextSetup setup = sk::SetUpText("gog-fr", chosen, game);
        CHECK(setup.edition_language == "fr" && setup.language == "fr" && setup.voices_index.empty() && setup.composed_book.empty());
        CHECK(!setup.menu_labels.empty());
        for (const auto& [name, bytes] : corrected) CHECK(Served(setup.files, game / "PATCH" / name) == bytes);
    }
    Write(game / "PATCH" / "menufont.mmp", "the player's font");
    CHECK(!sk::SetUpText("gog-fr", "", game).files);
    std::error_code ec;
    fs::remove(game / "PATCH" / "menufont.mmp", ec);
    CHECK(!sk::SetUpText("gog-en", "", game).files);
}

// An edition an earlier version imported: no file of it changes, and each start makes the same text.
void TestInstalledEdition() {
    TempRoot root;
    const fs::path game = root.path() / "game" / "prepared" / "gog-fr";
    const Files contents = Sample({{"mm_root", {"[FUNCTION 32 1 Reprise 25]"}}, {"scroll", {"\xC3\xA9p\xC3\xA9" "e"}}});
    Write(game / "CD" / "DATA" / "GROUP24", Group(contents));
    Write(game / "PATCH" / "DOMBUR.S10", "script");
    Write(game / "savegame" / "game01" / "gameinfo.sav", "save");
    Write(root.path() / "user" / "saves" / "gog-fr" / "savegame" / "game02" / "gameinfo.sav", "save of another session");
    const Files before = Tree(root.path());
    CHECK(before.size() == 4);

    Files first, second;
    sk::FrenchTextResult result;
    std::string error;
    CHECK(sk::ReadCorrectedFrenchText(game, &first, &result, &error) && first.size() == 3 && result.records == 1 && result.words == 0 && result.characters == 2);
    CHECK(sk::ReadCorrectedFrenchText(game, &second, &result, &error) && second == first);
    CHECK(Tree(root.path()) == before);
    const std::vector<sk::BookRecord> records = Parsed(first.at("BOOKINT.ENC"));
    CHECK(records[0].pieces[0] == "[FUNCTION 32 1 Reprise 25]" && records[1].pieces[0] == "{p{e");

    // the game opens PATCH\<name> and gets the corrected bytes
    sk::VirtualFileTable table;
    for (const auto& [name, bytes] : first) {
        sk::ComposedFile file;
        file.AddBytes(bytes);
        table.Add(sk::PathToUtf8(game / "PATCH" / name), std::move(file));
    }
    uint64_t size = 0;
    sk::VirtualFileTable::Handle* handle = table.Open(sk::PathToUtf8(game) + "\\patch\\bookint.enc", &size);
    CHECK(handle && size == first.at("BOOKINT.ENC").size());
    std::string served(static_cast<size_t>(size), '\0');
    CHECK(sk::VirtualFileTable::Read(handle, 0, served.data(), static_cast<uint32_t>(size)) == static_cast<long>(size));
    sk::VirtualFileTable::Close(handle);
    CHECK(served == first.at("BOOKINT.ENC") && Tree(root.path()) == before);
    TestStartText(game, first);
    CHECK(Tree(root.path()) == before);

    // a file the player put in PATCH wins; a damaged or missing group gives nothing
    Files untouched = {{"marker", "kept"}};
    Write(game / "PATCH" / "menufont.mmp", "the player's font");
    CHECK(!sk::ReadCorrectedFrenchText(game, &untouched, &result, &error) && error.find("PATCH") != std::string::npos);
    std::error_code ec;
    fs::remove(game / "PATCH" / "menufont.mmp", ec);
    const std::string group = Read(game / "CD" / "DATA" / "GROUP24");
    for (const size_t size_kept : {size_t{0}, size_t{30}, size_t{100}, group.size() - 40}) {
        Write(game / "CD" / "DATA" / "GROUP24", group.substr(0, size_kept));
        CHECK(!sk::ReadCorrectedFrenchText(game, &untouched, &result, &error));
    }
    fs::remove(game / "CD" / "DATA" / "GROUP24", ec);
    CHECK(!sk::ReadCorrectedFrenchText(game, &untouched, &result, &error));
    CHECK(untouched.size() == 1 && untouched.at("marker") == "kept");
    Write(game / "CD" / "DATA" / "GROUP24", group);
    CHECK(sk::ReadCorrectedFrenchText(game, &second, &result, &error) && second == first);
    CHECK(Tree(root.path()) == before);
}

// The text the program carries, which French over another edition shows and the HD menus read.
void TestEmbeddedText() {
    std::string data, error;
    std::vector<sk::BookRecord> records;
    CHECK(sk::EmbeddedTranslation("fr.book.txt", &data) && sk::ParseBookPack(data, &records, &error));
    CHECK(sk::CorrectFrenchWords(&records) > 0);
    int short_lists = 0;
    for (const sk::BookRecord& record : records)
        for (const std::string& piece : record.pieces) {
            const size_t at = piece.find("[FUNCTION 31 ");
            const size_t end = at == std::string::npos ? at : piece.find(']', at);
            if (end != std::string::npos) short_lists += std::count(piece.begin() + static_cast<long>(at), piece.begin() + static_cast<long>(end), ' ') != 7;
        }
    CHECK(short_lists == 0);

    for (const char* language : {"en", "de"}) {
        std::vector<sk::BookRecord> other, same;
        CHECK(sk::EmbeddedTranslation(std::string(language) + ".book.txt", &data) && sk::ParseBookPack(data, &other, &error));
        same = other;
        CHECK(sk::CorrectFrenchWords(&same) == 0);
        for (size_t i = 0; i < other.size(); ++i) CHECK(same[i].pieces == other[i].pieces);
    }
}

int TestRelease() {
    const fs::path cd = french_release::Cd(sk::PathFromUtf8(STONEKEEP_SOURCE_DIR));
    const fs::path group = sk::ResolveNoCase(cd, "DATA/GROUP24");
    if (cd.empty()) {
        std::printf("BLOCKED: neither STONEKEEP_EDITIONS nor game/prepared holds the French release\n");
        return 1;
    }
    TempRoot root;
    Write(root.path() / "CD" / "DATA" / "GROUP24", Read(group));
    std::string before, after, error;
    CHECK(sk::Sha256File(group, &before));
    Files files;
    sk::FrenchTextResult result;
    CHECK(sk::ReadCorrectedFrenchText(root.path(), &files, &result, &error));
    CHECK(files.size() == kCorrectedSha256.size());
    for (const auto& [name, expected] : kCorrectedSha256)
        CHECK(sk::Sha256Hex(reinterpret_cast<const uint8_t*>(files.at(name).data()), files.at(name).size()) == expected);

    // French over another edition ends in the same book and fonts
    sk::EmbeddedGameText text;
    CHECK(sk::LoadEmbeddedGameText("fr", &text, &error));
    Files installed, composed;
    for (const char* name : {"BOOKINT.ENC", "MENUFONT.MMP", "BOOKFONT.MMP", "COMPASS.MSP", "BOOK.MSP"})
        CHECK(sk::ReadGroupResource(group, name, &installed[name], nullptr, &error));
    sk::GameTextResult composition;
    sk::FrenchTextResult over;
    CHECK(sk::ComposeGameFiles("fr", text, installed, &composed, &composition, &error));
    CHECK(sk::CorrectFrenchFiles(&composed, &over, &error));
    for (const auto& [name, bytes] : files) CHECK(composed.at(name) == bytes);

    CHECK(sk::Sha256File(group, &after) && after == before);
    std::printf("french text: the release's %d records, %d characters and %d words\n", result.records, result.characters, result.words);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--release")) {
        const int code = TestRelease();
        if (!code) std::printf("french text release: %d checks passed\n", g_checks);
        return code;
    }
    TestEveryCharacter();
    TestCommands();
    TestWords();
    TestFonts();
    TestFailuresChangeNothing();
    TestInstalledEdition();
    TestEmbeddedText();
    std::printf("french text: %d checks passed\n", g_checks);
    return 0;
}
