// The book text of a release as the game's script reader and book fonts take it: shared by the corrections of the German and
// French texts for the 1.2 executable.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/game_text.h"

namespace sk {

constexpr size_t kBookGlyphs = 94;         // the characters a book font draws
constexpr size_t kBookFontLimit = 13000;   // the buffer the game reads a font into

using BookWords = std::vector<std::string>;
using BookTextEdit = std::function<std::string(const std::string&)>;
using BookCommandEnd = std::function<std::string(const BookWords&)>;

// Rewrites a record's shown text: `text` gets what is outside the commands and the shown words inside them, `word_only` says
// that only the latter count, `end` gives what to add before a command closes. A command may span the pieces.
void RewriteBookRecord(BookRecord* record, bool word_only, const BookTextEdit& text, const BookCommandEnd& end);

// The place of a character's glyph in a book font, -1 for none.
int BookGlyphIndex(char slot);

bool HasHighBytes(const std::string& text);
bool HasHighBytes(const std::vector<BookRecord>& records);

// Whether a string fits the longest script line the game reads.
bool FitsBookLine(const std::string& piece);

// BOOKINT.ENC, MENUFONT.MMP and BOOKFONT.MMP of an installed edition's CD/DATA/GROUP24. It fails when PATCH holds one of
// them: the game prefers that file, and so does this program.
bool ReadBookFiles(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files, std::string* error);

}  // namespace sk
