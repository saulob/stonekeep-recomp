#include "core/book_slots.h"

#include <algorithm>

#include "core/game_version.h"
#include "core/text_language.h"

namespace sk {

namespace {

constexpr char kGlyphOrder[] = "1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ~`!@#$%^&*()_+|-=\\{}[]:;\"'<>,./?";
static_assert(sizeof kGlyphOrder - 1 == kBookGlyphs);
constexpr size_t kLineLimit = 255;
constexpr size_t kLineExtra = 7;  // indent, quotes and line end

bool IsSeparator(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ']'; }

// Whether the word after `words` in a bracket command is one the player reads: the choices of a party member's state
// ([FUNCTION 27 KARZAK word...]) or a menu label ([FUNCTION 32 1 label 25]). Names, numbers and pictures are not.
bool NextWordIsShown(const BookWords& words) {
    if (words.size() < 3 || words[0] != "FUNCTION") return false;
    for (const char* function : {"27", "28", "29", "30", "31", "35", "36"})
        if (words[1] == function) return true;
    return words.size() == 3 && (words[1] == "32" || words[1] == "34" || words[1] == "37");
}

}  // namespace

void RewriteBookRecord(BookRecord* record, bool word_only, const BookTextEdit& text, const BookCommandEnd& end) {
    bool inside = false;
    BookWords words;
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

int BookGlyphIndex(char slot) {
    const size_t at = std::string(kGlyphOrder).find(slot);
    return at == std::string::npos ? -1 : static_cast<int>(at);
}

bool HasHighBytes(const std::string& text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
}

bool HasHighBytes(const std::vector<BookRecord>& records) {
    return std::any_of(records.begin(), records.end(), [](const BookRecord& record) {
        return std::any_of(record.pieces.begin(), record.pieces.end(), [](const std::string& piece) { return HasHighBytes(piece); });
    });
}

bool FitsBookLine(const std::string& piece) { return piece.size() + kLineExtra <= kLineLimit; }

bool ReadBookFiles(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files, std::string* error) {
    const std::filesystem::path group = ResolveNoCase(game_dir, "CD/DATA/GROUP24");
    std::map<std::string, std::string> read;
    for (const char* name : {kBookResource, kFontResources[0], kFontResources[1]}) {
        std::error_code ec;
        if (std::filesystem::exists(ResolveNoCase(game_dir, std::string("PATCH/") + name), ec))
            return (*error = std::string("PATCH has its own ") + name), false;
        if (!ReadGroupResource(group, name, &read[name], nullptr, error)) return false;
    }
    *files = std::move(read);
    return true;
}

}  // namespace sk
