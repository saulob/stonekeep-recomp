#include "core/german_text.h"

#include <algorithm>
#include <cstdint>
#include <functional>

#include "core/game_version.h"
#include "core/text_language.h"

namespace sk {

namespace {

// The order of a book font's glyphs.
constexpr char kGlyphOrder[] = "1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ~`!@#$%^&*()_+|-=\\{}[]:;\"'<>,./?";
constexpr size_t kFontLimit = 13000;  // the buffer the game reads a font into
constexpr size_t kLineLimit = 255;    // the longest script line the game reads
constexpr size_t kLineExtra = 7;      // indent, quotes and line end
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

using Words = std::vector<std::string>;
using TextEdit = std::function<std::string(const std::string&)>;
using CommandEnd = std::function<std::string(const Words&)>;

bool IsSeparator(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ']'; }

// Whether the word after `words` in a bracket command is one the player reads: the choices of a party member's state
// ([FUNCTION 27 KARZAK word...]) or a menu label ([FUNCTION 32 1 label 25]). Names, numbers and pictures are not.
bool NextWordIsShown(const Words& words) {
    if (words.size() < 3 || words[0] != "FUNCTION") return false;
    for (const char* function : {"27", "28", "29", "30", "31", "35", "36"})
        if (words[1] == function) return true;
    return words.size() == 3 && (words[1] == "32" || words[1] == "34" || words[1] == "37");
}

// Rewrites a record's shown text: `text` gets what is outside the commands and the shown words inside them, `word_only` says
// that only the latter count, `end` gives what to add before a command closes. A command may span the pieces.
void RewriteRecord(BookRecord* record, bool word_only, const TextEdit& text, const CommandEnd& end) {
    bool inside = false;
    Words words;
    std::string word;
    for (std::string& piece : record->pieces) {
        std::string made, run;
        const auto flush = [&] {
            made += (inside ? NextWordIsShown(words) : !word_only) ? text(run) : run;
            if (inside) word += run;
            run.clear();
        };
        for (const char c : piece) {
            if (!inside && c == '[') {
                flush();
                inside = true;
                words.clear();
                word.clear();
                made += c;
            } else if (inside && IsSeparator(c)) {
                flush();
                if (!word.empty()) words.push_back(std::move(word));
                word.clear();
                if (c == ']') {
                    made += end(words);
                    inside = false;
                }
                made += c;
            } else {
                run += c;
            }
        }
        flush();
        piece = std::move(made);
    }
}

std::string MissingWords(const Words& words) {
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

int GlyphIndex(char slot) { return static_cast<int>(std::string(kGlyphOrder).find(slot)); }

size_t Word16(const std::string& bytes, size_t at) {
    return static_cast<unsigned char>(bytes[at]) | static_cast<size_t>(static_cast<unsigned char>(bytes[at + 1])) << 8;
}

bool CorrectFont(const std::string& font, bool menu, std::string* out, std::string* error) {
    GameCells cells;
    if (!ReadFontCells("FONT", font, &cells, error)) return false;
    if (cells.size() < sizeof kGlyphOrder - 1) return (*error = "the German font lacks glyphs"), false;
    GameCells changed;
    for (const CopiedCell& copy : kCopiedCells) changed[{"FONT", GlyphIndex(copy.slot)}] = cells.at({"FONT", GlyphIndex(copy.source)});
    for (const SlotRows& row : kMenuRows) {
        if (!menu) break;
        const std::pair<std::string, int> key{"FONT", GlyphIndex(row.slot)};
        std::string cell = changed.count(key) ? changed.at(key).bytes : cells.at(key).bytes;
        const size_t width = Word16(cell, 0), height = Word16(cell, 2) + row.rows;
        if (height > 0xFFFF) return (*error = "a German glyph is too tall"), false;
        cell[2] = static_cast<char>(height & 0xFF);
        cell[3] = static_cast<char>(height >> 8);
        cell.insert(4, width * row.rows, kTransparent);
        changed[key] = GameCell{true, std::move(cell)};
    }
    if (!ApplyFontCells("FONT", font, changed, out, error)) return false;
    if (out->size() > kFontLimit) return (*error = "the German font is too large for the game"), false;
    return true;
}

}  // namespace

int CorrectGermanWords(std::vector<BookRecord>* records) {
    int corrected = 0;
    for (BookRecord& record : *records) {
        RewriteRecord(
            &record, true,
            [&](const std::string& word) -> std::string {
                for (const WordFix& fix : kWordFixes)
                    if (word == fix.from) {
                        ++corrected;
                        return fix.to;
                    }
                return word;
            },
            [&](const Words& words) {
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
    const bool unconverted = std::any_of(raw.begin(), raw.end(), [](const BookRecord& record) {
        return std::any_of(record.pieces.begin(), record.pieces.end(), [](const std::string& piece) {
            return std::any_of(piece.begin(), piece.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
        });
    });
    if (!unconverted) return (*error = "the German book has no accented letter, so it is converted already"), false;

    GermanTextResult made;
    made.words = CorrectGermanWords(&text);
    for (size_t i = 0; i < text.size(); ++i) {
        RewriteRecord(
            &text[i], false, [&](const std::string& shown) { return ToSlots(shown, &made.characters); }, [](const Words&) { return std::string(); });
        for (const std::string& piece : text[i].pieces) {
            if (piece.size() + kLineExtra > kLineLimit) return (*error = "label " + text[i].label + " is too long for the game"), false;
            if (std::any_of(piece.begin(), piece.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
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
    const std::filesystem::path group = ResolveNoCase(game_dir, "CD/DATA/GROUP24");
    std::map<std::string, std::string> read;
    for (const char* name : {kBookResource, kFontResources[0], kFontResources[1]}) {
        std::error_code ec;
        if (std::filesystem::exists(ResolveNoCase(game_dir, std::string("PATCH/") + name), ec))
            return (*error = std::string("PATCH has its own ") + name), false;
        if (!ReadGroupResource(group, name, &read[name], nullptr, error)) return false;
    }
    if (!CorrectGermanFiles(&read, result, error)) return false;
    *files = std::move(read);
    return true;
}

}  // namespace sk
