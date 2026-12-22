// The in-game text that is not dialogue, in another language than its release's: the book script (menus, items, diary,
// scrolls, spells, status words), the two book fonts and the sprites that hold words (compass, book labels). A release keeps
// them in GROUP24; the game finds a loose PATCH\<name> file before a group's resource of that name (as the official 1.2
// patch ships its fixes), so each language's version is served as that file through the virtual file layer.
//
// BOOKINT.ENC: every byte XOR 0xFF - (offset & 0xFF); the plain text is `label { "piece" ... }` records, `;` comments and
// a final EOT. A bracket token ([CURSORAT x y], [FUNCTION n ...]) may span pieces. BOOKFONT.MMP / MENUFONT.MMP: u32 offset
// table, then glyphs {u16 width, u16 height, pixels}, in the order of the characters 1234567890a..zA..Z~`!@#...,./? (the
// accented letters of a release sit in the slots of its punctuation). BOOK.MSP / COMPASS.MSP: u16 (count | 0x8000), count
// {u32 offset, u16 size} (0 for an empty entry), then the sprites.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sk {

constexpr char kBookHeader[] = "# Stonekeep Recompiled book text 1";
constexpr char kFontHeader[] = "# Stonekeep Recompiled book font 1";
constexpr char kSpriteHeader[] = "# Stonekeep Recompiled sprite entries 1";

// The resources of GROUP24 a language replaces, by the name the game opens them with.
constexpr const char* kBookResource = "BOOKINT.ENC";
constexpr const char* kFontResources[] = {"MENUFONT.MMP", "BOOKFONT.MMP"};
constexpr const char* kSpriteResources[] = {"COMPASS.MSP", "BOOK.MSP"};

struct BookRecord {
    std::string label;
    std::vector<std::string> pieces;  // the quoted strings, in the script's bytes or in UTF-8 as the context says
};

// The cipher is its own inverse.
std::string BookCipher(const std::string& bytes);
// The records of the plain script; a piece the script left unquoted before its closing quote is joined to the one before.
bool ParseBookScript(const std::string& plain, std::vector<BookRecord>* out, std::string* error);
std::string FormatBookScript(const std::vector<BookRecord>& records);

// Script bytes <-> UTF-8 in a language's book encoding. A bracket token's digits stay ASCII; nothing is approximated.
bool BookToUtf8(const std::string& language, const std::vector<BookRecord>& raw, std::vector<BookRecord>* out, std::string* error);
bool BookFromUtf8(const std::string& language, const std::vector<BookRecord>& text, std::vector<BookRecord>* out, std::string* error);
bool HasBookEncoding(const std::string& language);
// The item names of a BOOKINT.ENC (item_<code> { "A dwarf sword." }) by lowercase code, UTF-8, without their notes.
bool ReadBookItemNames(const std::string& book, const std::string& language, std::unordered_map<std::string, std::string>* names,
                       std::string* error);

std::string FormatBookPack(const std::vector<BookRecord>& records);
bool ParseBookPack(const std::string& data, std::vector<BookRecord>* out, std::string* error);

// Glyphs and sprites by (resource name without extension, index): a glyph holds its whole block {w, h, pixels}; a sprite
// entry holds its bytes, `present` false for an empty one.
struct GameCell {
    bool present = true;
    std::string bytes;
    bool operator!=(const GameCell& other) const { return present != other.present || bytes != other.bytes; }
};
using GameCells = std::map<std::pair<std::string, int>, GameCell>;

bool ReadFontCells(const std::string& name, const std::string& font, GameCells* cells, std::string* error);
bool ReadSpriteCells(const std::string& name, const std::string& sprites, GameCells* cells, std::string* error);
// `file` with the cells of `name` replaced; the other entries and the table follow.
bool ApplyFontCells(const std::string& name, const std::string& font, const GameCells& cells, std::string* out, std::string* error);
bool ApplySpriteCells(const std::string& name, const std::string& sprites, const GameCells& cells, std::string* out,
                      std::string* error);
std::string FormatFontCells(const GameCells& cells);
std::string FormatSpriteCells(const GameCells& cells);
bool ParseFontCells(const std::string& data, GameCells* cells, std::string* error);
bool ParseSpriteCells(const std::string& data, GameCells* cells, std::string* error);

// What the program carries for a language (assets/translations): the book text, and the cells that language draws
// differently from English's, completed with English's for every cell any language changes.
struct EmbeddedGameText {
    std::vector<BookRecord> book;
    std::vector<BookRecord> book_fallback;  // original English for the labels this language's release has no record for
    GameCells fonts;
    GameCells sprites;
};
bool HasEmbeddedGameText(const std::string& language);
bool LoadEmbeddedGameText(const std::string& language, EmbeddedGameText* out, std::string* error);

struct GameTextResult {
    int replaced = 0;  // records given the language's text
    int kept = 0;      // installed records the language lacks: they keep the installed text
};

// The installed BOOKINT.ENC with each record's pieces replaced by the language's, in the same cipher.
bool ComposeBook(const std::string& installed, const std::string& language, const std::vector<BookRecord>& text,
                 std::string* out, GameTextResult* result, std::string* error);

// What a release's own CD folder holds: its book script (UTF-8, in the language's book encoding), every glyph of its book
// fonts and every sprite entry of its word sprites.
struct ExtractedGameText {
    std::vector<BookRecord> book;
    GameCells fonts;
    GameCells sprites;
};
bool ExtractGameText(const std::filesystem::path& cd_dir, const std::string& language, ExtractedGameText* out, std::string* error);

// The files a language needs, by resource name, composed from the installed resources (same names).
bool ComposeGameFiles(const std::string& language, const EmbeddedGameText& text,
                      const std::map<std::string, std::string>& installed, std::map<std::string, std::string>* out,
                      GameTextResult* result, std::string* error);

}  // namespace sk
