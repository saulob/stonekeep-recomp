// The correction of the German book text: on a script and fonts made here, and with --release on the German release itself
// (read only, a folder of STONEKEEP_EDITIONS), where the result must be byte for byte the one tests/test_german_text.py
// proved against the original executables. Every file it writes is in a temporary folder it removes.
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

#include "core/game_text.h"
#include "core/game_version.h"
#include "core/german_text.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/text_language.h"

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
constexpr char kGermanExeSha256[] = "dc729e4fea0b7177d65b4a3ac604e6d8f29b4b25ca30f3049c38d5b45b772416";
const Files kCorrectedSha256 = {
    {"BOOKINT.ENC", "7ba583b27a64b0dbe9aa7861607e9a51a86e7b890507433fbd441a969c4a9c99"},
    {"MENUFONT.MMP", "d85da0e18449fd93d0a021fd9133d41114ac78fd4f92785a5d6944e962f228f3"},
    {"BOOKFONT.MMP", "b4a500faf590bb29cb2c51d6e0e3672e1e42718a1929a342dc29cfa3658e73bf"},
};

fs::path TempBase() {
    std::error_code ec;
    return fs::weakly_canonical(fs::temp_directory_path(), ec);
}

class TempRoot {
public:
    TempRoot() {
        root_ = TempBase() / ("stonekeep_german_" + std::to_string(static_cast<unsigned long long>(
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
    CHECK(sk::BookFromUtf8("de", utf8, &raw, &error));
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
    Files files = Sample({{"a", {text, "\xC3\xA4"}}});
    sk::GermanTextResult result;
    std::string error;
    CHECK(sk::CorrectGermanFiles(&files, &result, &error));
    const std::vector<sk::BookRecord> records = Parsed(files.at("BOOKINT.ENC"));
    CHECK(records.size() == 1 && records[0].pieces.size() == 2 && records[0].pieces[1] == "'");
    return records[0].pieces[0];
}

void TestEveryCharacter() {
    CHECK(Corrected("y") == "z" && Corrected("z") == "y" && Corrected("Y") == "Z" && Corrected("Z") == "Y");
    CHECK(Corrected("\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x9F") == "';`-");
    CHECK(Corrected("\xC3\x84\xC3\x96\xC3\x9C") == "\\:{");
    CHECK(Corrected("-:;'") == "/><|");
    // each character is converted once, whatever the slot it lands on means as a character
    CHECK(Corrected("yz-\xC3\x9F:\xC3\x96;\xC3\xB6'\xC3\xA4") == "zy/->:<;|'");
    const std::string plain = "abcdefghijklmnopqrstuvwxABCDEFGHIJKLMNOPQRSTUVWX0123456789 .,!?%~_()&+=*$";
    CHECK(Corrected(plain) == plain);
    // the words of the issue, in capitals too
    CHECK(Corrected("zu nutze Bezahlung f\xC3\xBCr gef\xC3\xA4hrlich") == "yu nutye Beyahlung f`r gef'hrlich");
    CHECK(Corrected("ZUR\xC3\x9C" "CK") == "YUR{CK");
}

void TestCommands() {
    // pictures, positions and windows are not text
    for (const char* command : {"[CURSORAT 160 78]", "[SHOWGRAPHIC curlyq.msp]", "[SHOWGRAPHIC xyz-1.msp]", "[SETWINDOW 27 15 150]",
                                "[STICKONBOOK]", "[FUNCTION 17]", "[FUNCTION 33 yz-a:b;c 2]", "[FUNCTION 14 105 40]"})
        CHECK(Corrected(command) == command);
    CHECK(Corrected("[FUNCTION 32 1 Zur\xC3\xBC" "ck 25]") == "[FUNCTION 32 1 Yur`ck 25]");
    CHECK(Corrected("[FUNCTION 34 6 Maus-Sensit. 22]") == "[FUNCTION 34 6 Maus/Sensit. 22]");
    // a member's name is a key, the words after it are read by the player
    CHECK(Corrected("[FUNCTION 27 KARZAK etwas_m\xC3\xA4" "chtig ein_bi\xC3\x9F" "chen_stark]") == "[FUNCTION 27 KARZAK etwas_m'chtig ein_bi-chen_stark]");
    CHECK(Corrected("[FUNCTION 29 SKUZ zerbrechlich]z") == "[FUNCTION 29 SKUZ yerbrechlich]y");
    CHECK(Corrected("[FUNCTION 35 SKUZ Gel\xC3\xA4hmt Bewu\xC3\x9Ftlos]") == "[FUNCTION 35 SKUZ Gel'hmt Bewu-tlos]");
    CHECK(Corrected("[FUNCTION 36 DRAKE Spruchaufl\xC3\xB6sung R\xC3\xBCstung Erw\xC3\xA4rmung]") == "[FUNCTION 36 DRAKE Spruchaufl;sung R`stung Erw'rmung]");

    // a command that spans strings keeps its place
    Files files = Sample({{"a", {"z[FUNCTION 30 KARZAK \xC3\xBC", "z exyellent", " z]z [SHOWGRAPHIC ", "zy.msp]z"}}});
    sk::GermanTextResult result;
    std::string error;
    CHECK(sk::CorrectGermanFiles(&files, &result, &error));
    const std::vector<std::string> expected = {"y[FUNCTION 30 KARZAK `", "y exyellent", " y]y [SHOWGRAPHIC ", "zy.msp]y"};
    CHECK(Parsed(files.at("BOOKINT.ENC"))[0].pieces == expected);
    CHECK(result.words == 1 && result.records == 1);
}

void TestWords() {
    const std::string agility = "sehr_ungeschickt ungeschickt etwas_ungeschickt etwas_agil agil sehr_agil ";
    std::vector<sk::BookRecord> records = {
        {"mm_root", {"[CURSORAT 160 78][FUNCTION 32 1 Yur\xC3\xBC" "ck 25]"}},
        {"karzak_stats", {"[FUNCTION 28 KARZAK " + agility + "bemerkenswe ", "flink sehr_flink]"}},
        {"dombur_stats", {"[FUNCTION 28 DOMBUR  " + agility + "bemerkenswert_agil], und"}},
        {"skuz_stats", {"[FUNCTION 28 SKUZ " + agility + "bemerkenswert_agil etwas_flink flink sehr_flink]"}},
        {"sparkle_stats", {"[FUNCTION 31 SPARKLE untrainiert unerfahren erfahren eine_Meisterin]"}},
        {"english", {"[FUNCTION 31 SKUZ untrained unskilled skilled ranked a_master]"}},
        {"scroll", {"Yur\xC3\xBC" "ck, Yoth exyellent bemerkenswe"}},
    };
    CHECK(sk::CorrectGermanWords(&records) == 4);
    const std::string complete = agility + "bemerkenswert_agil etwas_flink flink sehr_flink]";
    CHECK(records[0].pieces[0] == "[CURSORAT 160 78][FUNCTION 32 1 Zur\xC3\xBC" "ck 25]");
    CHECK(records[1].pieces[0] + records[1].pieces[1] == "[FUNCTION 28 KARZAK " + complete);
    CHECK(records[2].pieces[0] == "[FUNCTION 28 DOMBUR  " + complete + ", und");
    CHECK(records[3].pieces[0] == "[FUNCTION 28 SKUZ " + complete);
    CHECK(records[4].pieces[0] == "[FUNCTION 31 SPARKLE untrainiert unerfahren erfahren eine_Meisterin eine_Meisterin]");
    CHECK(records[5].pieces[0] == "[FUNCTION 31 SKUZ untrained unskilled skilled ranked a_master]");
    CHECK(records[6].pieces[0] == "Yur\xC3\xBC" "ck, Yoth exyellent bemerkenswe");
    const std::vector<sk::BookRecord> once = records;
    CHECK(sk::CorrectGermanWords(&records) == 0);
    for (size_t i = 0; i < once.size(); ++i) CHECK(records[i].pieces == once[i].pieces);
}

void TestFonts() {
    Files files = Sample({{"a", {"\xC3\xA4"}}});
    const Files before = files;
    sk::GermanTextResult result;
    std::string error;
    CHECK(sk::CorrectGermanFiles(&files, &result, &error) && files.size() == 3);
    const auto index = [](char slot) { return static_cast<int>(std::string(kOrder).find(slot)); };
    sk::GameCells old_menu, menu, old_book, book;
    CHECK(sk::ReadFontCells("F", before.at("MENUFONT.MMP"), &old_menu, &error) && sk::ReadFontCells("F", files.at("MENUFONT.MMP"), &menu, &error));
    CHECK(sk::ReadFontCells("F", before.at("BOOKFONT.MMP"), &old_book, &error) && sk::ReadFontCells("F", files.at("BOOKFONT.MMP"), &book, &error));
    CHECK(menu.size() == 94 && book.size() == 104);
    const std::map<char, int> rows = {{'`', 6}, {'^', 3}, {')', 3}, {'}', 3}, {'[', 6}, {']', 3}, {'\'', 6}, {'<', 3}, {'>', 3}, {'/', 7}, {'?', 16}};
    for (int i = 0; i < 104; ++i) {
        const char slot = i < 94 ? kOrder[i] : '\0';
        const int source = slot == '`' ? index('[') : slot == '\\' ? index('"') : i;
        CHECK(book.at({"F", i}).bytes == old_book.at({"F", source}).bytes);
        if (i >= 94) continue;
        std::string expected = old_menu.at({"F", source}).bytes;
        const auto lowered = rows.find(slot);
        if (lowered != rows.end()) {
            expected[2] = static_cast<char>(expected[2] + lowered->second);
            expected.insert(4, 4 * static_cast<size_t>(lowered->second), '\1');
        }
        CHECK(menu.at({"F", i}).bytes == expected);
    }
}

void TestFailuresChangeNothing() {
    const Files good = Sample({{"a", {"\xC3\xA4 z"}}});
    const auto refused = [&](const Files& files) {
        Files tried = files;
        sk::GermanTextResult result;
        std::string error;
        CHECK(!sk::CorrectGermanFiles(&tried, &result, &error) && !error.empty() && tried == files && result.characters == 0);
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
    files["BOOKINT.ENC"] = Book({{"a", {"z", "kein Umlaut"}}});
    refused(files);
    files["BOOKINT.ENC"] = Book({{"a", {"\xC3\xA4" + std::string(260, 'a')}}});
    refused(files);
    files["BOOKINT.ENC"] = Book({{"a", {"caf\xC3\xA9"}}});
    refused(files);

    // what is corrected already is not corrected again, and unrelated files are left alone
    files = good;
    files["COMPASS.MSP"] = "sprites";
    sk::GermanTextResult result;
    std::string error;
    CHECK(sk::CorrectGermanFiles(&files, &result, &error) && files.at("COMPASS.MSP") == "sprites");
    CHECK(result.records == 1 && result.characters == 2);
    refused(files);
}

// An edition an earlier version imported: no file of it changes, and each start makes the same text.
void TestInstalledEdition() {
    TempRoot root;
    const fs::path game = root.path() / "game" / "prepared" / "gog-de";
    const Files contents = Sample({{"mm_root", {"[FUNCTION 32 1 Yur\xC3\xBC" "ck 25]"}}, {"scroll", {"nutze"}}});
    Write(game / "CD" / "DATA" / "GROUP24", Group(contents));
    Write(game / "PATCH" / "DOMBUR.S10", "script");
    Write(game / "savegame" / "game01" / "gameinfo.sav", "save");
    Write(root.path() / "user" / "saves" / "gog-de" / "savegame" / "game02" / "gameinfo.sav", "save of another session");
    const Files before = Tree(root.path());
    CHECK(before.size() == 4);

    Files first, second;
    sk::GermanTextResult result;
    std::string error;
    CHECK(sk::ReadCorrectedGermanText(game, &first, &result, &error) && first.size() == 3 && result.records == 2 && result.words == 1);
    CHECK(sk::ReadCorrectedGermanText(game, &second, &result, &error) && second == first);
    CHECK(Tree(root.path()) == before);
    const std::vector<sk::BookRecord> records = Parsed(first.at("BOOKINT.ENC"));
    CHECK(records[0].pieces[0] == "[FUNCTION 32 1 Yur`ck 25]" && records[1].pieces[0] == "nutye");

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

    // a file the player put in PATCH wins; a damaged or missing group gives nothing
    Files untouched = {{"marker", "kept"}};
    Write(game / "PATCH" / "menufont.mmp", "the player's font");
    CHECK(!sk::ReadCorrectedGermanText(game, &untouched, &result, &error) && error.find("PATCH") != std::string::npos);
    std::error_code ec;
    fs::remove(game / "PATCH" / "menufont.mmp", ec);
    const std::string group = Read(game / "CD" / "DATA" / "GROUP24");
    for (const size_t size_kept : {size_t{0}, size_t{30}, size_t{100}, group.size() - 40}) {
        Write(game / "CD" / "DATA" / "GROUP24", group.substr(0, size_kept));
        CHECK(!sk::ReadCorrectedGermanText(game, &untouched, &result, &error));
    }
    fs::remove(game / "CD" / "DATA" / "GROUP24", ec);
    CHECK(!sk::ReadCorrectedGermanText(game, &untouched, &result, &error));
    CHECK(untouched.size() == 1 && untouched.at("marker") == "kept");
    Write(game / "CD" / "DATA" / "GROUP24", group);
    CHECK(sk::ReadCorrectedGermanText(game, &second, &result, &error) && second == first);
    CHECK(Tree(root.path()) == before);
}

// The text the program carries, which German over another edition shows and the HD menus read.
void TestEmbeddedText() {
    sk::EmbeddedGameText text;
    std::string error;
    CHECK(sk::LoadEmbeddedGameText("de", &text, &error));
    const auto find = [&](const std::string& what) {
        int count = 0;
        for (const sk::BookRecord& record : text.book)
            for (const std::string& piece : record.pieces) count += piece.find(what) != std::string::npos;
        return count;
    };
    CHECK(find("Yur\xC3\xBC" "ck") == 2);
    CHECK(sk::CorrectGermanWords(&text.book) == 18);
    CHECK(find("Yur\xC3\xBC" "ck") == 0 && find("32 1 Zur\xC3\xBC" "ck 25]") == 1 && find("32 1 Zur\xC3\xBC" "ck 26]") == 1 && find("exyellent") == 0);

    // the correction is German's alone: no other language's text has anything for it to change
    for (const char* language : {"en", "fr", "pt-BR"}) {
        std::string data;
        std::vector<sk::BookRecord> records, same;
        CHECK(sk::EmbeddedTranslation(std::string(language) + ".book.txt", &data) && sk::ParseBookPack(data, &records, &error));
        same = records;
        CHECK(sk::CorrectGermanWords(&same) == 0);
        for (size_t i = 0; i < records.size(); ++i) CHECK(same[i].pieces == records[i].pieces);
    }
}

int TestRelease() {
    const char* env = std::getenv("STONEKEEP_EDITIONS");
    std::error_code ec;
    if (!env || !*env || !fs::is_directory(sk::PathFromUtf8(env), ec)) {
        std::printf("BLOCKED: STONEKEEP_EDITIONS names no folder\n");
        return 1;
    }
    std::vector<fs::path> folders = {sk::PathFromUtf8(env)};
    for (const auto& entry : fs::directory_iterator(folders[0], ec))
        if (entry.is_directory(ec)) folders.push_back(entry.path());
    for (const fs::path& folder : folders) {
        std::string digest;
        if (!sk::Sha256File(sk::ResolveNoCase(folder, "CD/DATA/SK.EXE"), &digest) || digest != kGermanExeSha256) continue;
        const fs::path group = sk::ResolveNoCase(folder, "CD/DATA/GROUP24");
        std::string before, after, error;
        CHECK(sk::Sha256File(group, &before));
        Files files;
        sk::GermanTextResult result;
        CHECK(sk::ReadCorrectedGermanText(folder, &files, &result, &error));
        CHECK(files.size() == kCorrectedSha256.size());
        for (const auto& [name, expected] : kCorrectedSha256)
            CHECK(sk::Sha256Hex(reinterpret_cast<const uint8_t*>(files.at(name).data()), files.at(name).size()) == expected);
        CHECK(result.records == 270 && result.characters == 767 && result.words == 18);

        // German over another edition ends in the same book and fonts
        sk::EmbeddedGameText text;
        CHECK(sk::LoadEmbeddedGameText("de", &text, &error));
        Files installed, composed;
        for (const char* name : {"BOOKINT.ENC", "MENUFONT.MMP", "BOOKFONT.MMP", "COMPASS.MSP", "BOOK.MSP"})
            CHECK(sk::ReadGroupResource(group, name, &installed[name], nullptr, &error));
        sk::GameTextResult composition;
        CHECK(sk::ComposeGameFiles("de", text, installed, &composed, &composition, &error));
        CHECK(sk::CorrectGermanFiles(&composed, &result, &error));
        for (const auto& [name, bytes] : files) CHECK(composed.at(name) == bytes);

        CHECK(sk::Sha256File(group, &after) && after == before);
        std::printf("german text: the release's %d records, %d characters and %d words\n", result.records, result.characters, result.words);
        return 0;
    }
    std::printf("BLOCKED: no folder of STONEKEEP_EDITIONS holds the German release\n");
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--release")) {
        const int code = TestRelease();
        if (!code) std::printf("german text release: %d checks passed\n", g_checks);
        return code;
    }
    TestEveryCharacter();
    TestCommands();
    TestWords();
    TestFonts();
    TestFailuresChangeNothing();
    TestInstalledEdition();
    TestEmbeddedText();
    std::printf("german text: %d checks passed\n", g_checks);
    return 0;
}
