#include "core/french_text.h"

#include <algorithm>

#include "core/book_slots.h"

namespace sk {

namespace {

struct Slot {
    const char* letter;
    char slot;
};
// Slots of characters the French text does not use and a script takes as text.
constexpr Slot kSlots[] = {
    {"\xC3\xA9", '{'}, {"\xC3\xA8", '}'}, {"\xC3\xAA", '^'}, {"\xC3\xA0", '\\'}, {"\xC3\xA2", '|'}, {"\xC3\xA7", '#'}, {"\xC3\x87", '#'},
    {"\xC3\xAE", '<'}, {"\xC3\xB4", '$'}, {"\xC3\xB9", '@'}, {"\xC3\xBB", '>'}, {"\xC3\xAF", 'i'},
};

struct MovedCell {
    char slot, source;
};
// Where the release keeps the glyph of each character that is not in its own slot; the others stay.
constexpr MovedCell kMovedCells[] = {
    {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'},  {'5', '%'}, {'6', '^'}, {'7', '&'}, {'8', '*'}, {'9', '('}, {'0', ')'}, {'a', 'q'},
    {'q', 'a'}, {'w', 'z'}, {'z', 'w'}, {'m', ';'},  {'A', 'Q'}, {'Q', 'A'}, {'W', 'Z'}, {'Z', 'W'}, {'M', ':'}, {'!', '/'}, {'%', '"'},
    {'&', '1'}, {'*', '\\'}, {'(', '5'}, {')', '-'}, {'-', '6'}, {':', '.'}, {';', ','}, {'"', '3'}, {'\'', '4'}, {',', 'm'}, {'.', '<'},
    {'/', '>'}, {'?', 'M'}, {'{', '2'}, {'}', '7'},  {'\\', '0'}, {'|', '}'}, {'#', '9'}, {'<', '?'}, {'$', '{'}, {'@', '\''},
};
// Only the book font has ê and û; its underscore draws an ellipsis, which the menus' own does not.
constexpr MovedCell kBookCells[] = {{'^', '['}, {'>', ']'}};
constexpr MovedCell kMenuCells[] = {{'^', 'e'}, {'>', 'u'}, {'_', '8'}};

struct WordFix {
    const char* from;
    const char* to;
};
constexpr WordFix kWordFixes[] = {{"Ivre", "Inconscient"}, {"Inconscient", "Ivre"}};

// The fighting skill chooses among five words and the French lists have three: the game reads past the last one.
std::string MissingWords(const BookWords& words) {
    if (words.size() == 6 && words[0] == "FUNCTION" && words[1] == "31") return " " + words.back() + " " + words.back();
    return {};
}

std::string ToSlots(const std::string& text, int* moved) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t length = static_cast<unsigned char>(text[at]) < 0x80 ? 1 : 2;
        const std::string letter = text.substr(at, length);
        const auto slot = std::find_if(std::begin(kSlots), std::end(kSlots), [&](const Slot& s) { return letter == s.letter; });
        const bool found = slot != std::end(kSlots);
        out += found ? std::string(1, slot->slot) : letter;
        *moved += found;
        at += length;
    }
    return out;
}

bool CorrectFont(const std::string& font, bool menu, std::string* out, std::string* error) {
    GameCells cells, changed;
    if (!ReadFontCells("FONT", font, &cells, error)) return false;
    if (cells.size() < kBookGlyphs) return (*error = "the French font lacks glyphs"), false;
    const auto move = [&](const MovedCell& cell) { changed[{"FONT", BookGlyphIndex(cell.slot)}] = cells.at({"FONT", BookGlyphIndex(cell.source)}); };
    std::for_each(std::begin(kMovedCells), std::end(kMovedCells), move);
    if (menu) std::for_each(std::begin(kMenuCells), std::end(kMenuCells), move);
    else std::for_each(std::begin(kBookCells), std::end(kBookCells), move);
    if (!ApplyFontCells("FONT", font, changed, out, error)) return false;
    if (out->size() > kBookFontLimit) return (*error = "the French font is too large for the game"), false;
    return true;
}

}  // namespace

int CorrectFrenchWords(std::vector<BookRecord>* records) {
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

bool CorrectFrenchFiles(std::map<std::string, std::string>* files, FrenchTextResult* result, std::string* error) {
    *result = {};
    const auto book = files->find(kBookResource), menu_font = files->find(kFontResources[0]), book_font = files->find(kFontResources[1]);
    if (book == files->end() || menu_font == files->end() || book_font == files->end()) return (*error = "a French text file is missing"), false;
    std::vector<BookRecord> raw, text;
    if (!ParseBookScript(BookCipher(book->second), &raw, error) || !BookToUtf8("fr", raw, &text, error)) return false;
    if (!HasHighBytes(raw)) return (*error = "the French book has no accented letter, so it is converted already"), false;

    FrenchTextResult made;
    made.words = CorrectFrenchWords(&text);
    for (size_t i = 0; i < text.size(); ++i) {
        RewriteBookRecord(
            &text[i], false, [&](const std::string& shown) { return ToSlots(shown, &made.characters); }, [](const BookWords&) { return std::string(); });
        for (const std::string& piece : text[i].pieces) {
            if (!FitsBookLine(piece)) return (*error = "label " + text[i].label + " is too long for the game"), false;
            if (HasHighBytes(piece)) return (*error = "label " + text[i].label + " has a letter the French fonts lack"), false;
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

bool ReadCorrectedFrenchText(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files,
                             FrenchTextResult* result, std::string* error) {
    std::map<std::string, std::string> read;
    if (!ReadBookFiles(game_dir, &read, error) || !CorrectFrenchFiles(&read, result, error)) return false;
    *files = std::move(read);
    return true;
}

}  // namespace sk
