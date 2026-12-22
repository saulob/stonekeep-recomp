#include "core/german_text.h"

#include <algorithm>

#include "core/book_slots.h"

namespace sk {

namespace {

constexpr char kTransparent = 1;

struct Slot {
    const char* letter;
    char slot;
};
// ü and Ä are drawn by the slots [ and ", which end a string or start a command in a script: their glyphs are copied to the
// slots ` and \, which the 1.2 menu font table does not shift down.
constexpr Slot kSlots[] = {
    {"y", 'z'},         {"z", 'y'},         {"Y", 'Z'},         {"Z", 'Y'},        {"\xC3\xA4", '\''}, {"\xC3\xB6", ';'},
    {"\xC3\xBC", '`'},  {"\xC3\x84", '\\'}, {"\xC3\x96", ':'},  {"\xC3\x9C", '{'}, {"\xC3\x9F", '-'},  {"-", '/'},
    {":", '>'},         {";", '<'},         {"'", '|'},
};
struct CopiedCell {
    char slot, source;
};
constexpr CopiedCell kCopiedCells[] = {{'`', '['}, {'\\', '"'}};

// The 1.2 menu font table puts these slots higher than the German program's did: empty rows over the glyph bring them down.
struct SlotRows {
    char slot;
    size_t rows;
};
constexpr SlotRows kMenuRows[] = {{'`', 6}, {'^', 3}, {')', 3}, {'}', 3}, {'[', 6}, {']', 3}, {'\'', 6}, {'<', 3}, {'>', 3}, {'/', 7}, {'?', 16}};

struct WordFix {
    const char* from;
    const char* to;
};
constexpr WordFix kWordFixes[] = {
    {"Yur\xC3\xBC" "ck", "Zur\xC3\xBC" "ck"},
    {"exyellent", "exzellent"},
    {"bemerkenswe", "bemerkenswert_agil etwas_flink"},
};

std::string MissingWords(const BookWords& words) {
    if (words.size() == 10 && words[0] == "FUNCTION" && words[1] == "28" && words[2] == "DOMBUR") return " etwas_flink flink sehr_flink";
    // The fighting skill chooses among five words and the German lists have four: the game reads past the last one.
    if (words.size() == 7 && words[0] == "FUNCTION" && words[1] == "31") return " " + words.back();
    return {};
}

std::string ToSlots(const std::string& text, int* moved) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t length = static_cast<unsigned char>(text[at]) < 0x80 ? 1 : 2;
        const std::string letter = text.substr(at, length);
        const auto slot = std::find_if(std::begin(kSlots), std::end(kSlots), [&](const Slot& s) { return letter == s.letter; });
        if (slot != std::end(kSlots)) {
            out += slot->slot;
            ++*moved;
        } else {
            out += letter;
        }
        at += length;
    }
    return out;
}

size_t Word16(const std::string& bytes, size_t at) {
    return static_cast<unsigned char>(bytes[at]) | static_cast<size_t>(static_cast<unsigned char>(bytes[at + 1])) << 8;
}

bool CorrectFont(const std::string& font, bool menu, std::string* out, std::string* error) {
    GameCells cells;
    if (!ReadFontCells("FONT", font, &cells, error)) return false;
    if (cells.size() < kBookGlyphs) return (*error = "the German font lacks glyphs"), false;
    GameCells changed;
    for (const CopiedCell& copy : kCopiedCells) changed[{"FONT", BookGlyphIndex(copy.slot)}] = cells.at({"FONT", BookGlyphIndex(copy.source)});
    for (const SlotRows& row : kMenuRows) {
        if (!menu) break;
        const std::pair<std::string, int> key{"FONT", BookGlyphIndex(row.slot)};
        std::string cell = changed.count(key) ? changed.at(key).bytes : cells.at(key).bytes;
        const size_t width = Word16(cell, 0), height = Word16(cell, 2) + row.rows;
        if (height > 0xFFFF) return (*error = "a German glyph is too tall"), false;
        cell[2] = static_cast<char>(height & 0xFF);
        cell[3] = static_cast<char>(height >> 8);
        cell.insert(4, width * row.rows, kTransparent);
        changed[key] = GameCell{true, std::move(cell)};
    }
    if (!ApplyFontCells("FONT", font, changed, out, error)) return false;
    if (out->size() > kBookFontLimit) return (*error = "the German font is too large for the game"), false;
    return true;
}

}  // namespace

int CorrectGermanWords(std::vector<BookRecord>* records) {
    int corrected = 0;
    for (BookRecord& record : *records) {
        RewriteBookRecord(
            &record, true,
            [&](const std::string& word) -> std::string {
                for (const WordFix& fix : kWordFixes)
                    if (word == fix.from) {
                        ++corrected;
                        return fix.to;
                    }
                return word;
            },
            [&](const BookWords& words) {
                std::string missing = MissingWords(words);
                corrected += !missing.empty();
                return missing;
            });
    }
    return corrected;
}

bool CorrectGermanFiles(std::map<std::string, std::string>* files, GermanTextResult* result, std::string* error) {
    *result = {};
    const auto book = files->find(kBookResource), menu_font = files->find(kFontResources[0]), book_font = files->find(kFontResources[1]);
    if (book == files->end() || menu_font == files->end() || book_font == files->end()) return (*error = "a German text file is missing"), false;
    std::vector<BookRecord> raw, text;
    if (!ParseBookScript(BookCipher(book->second), &raw, error) || !BookToUtf8("de", raw, &text, error)) return false;
    if (!HasHighBytes(raw)) return (*error = "the German book has no accented letter, so it is converted already"), false;

    GermanTextResult made;
    made.words = CorrectGermanWords(&text);
    for (size_t i = 0; i < text.size(); ++i) {
        RewriteBookRecord(
            &text[i], false, [&](const std::string& shown) { return ToSlots(shown, &made.characters); }, [](const BookWords&) { return std::string(); });
        for (const std::string& piece : text[i].pieces) {
            if (!FitsBookLine(piece)) return (*error = "label " + text[i].label + " is too long for the game"), false;
            if (HasHighBytes(piece))
                return (*error = "label " + text[i].label + " has a letter the German fonts lack"), false;
        }
        made.records += text[i].pieces != raw[i].pieces;
    }
    std::string menu_cells, book_cells;
    if (!CorrectFont(menu_font->second, true, &menu_cells, error) || !CorrectFont(book_font->second, false, &book_cells, error))
        return false;
    book->second = BookCipher(FormatBookScript(text));
    menu_font->second = std::move(menu_cells);
    book_font->second = std::move(book_cells);
    *result = made;
    return true;
}

bool ReadCorrectedGermanText(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files,
                             GermanTextResult* result, std::string* error) {
    std::map<std::string, std::string> read;
    if (!ReadBookFiles(game_dir, &read, error)) return false;
    if (!CorrectGermanFiles(&read, result, error)) return false;
    *files = std::move(read);
    return true;
}

}  // namespace sk
