// The game's text in another language than its release's: the dialogue text of the VOICES resource and the caption font
// of GROUP24, taken from the player's own localized releases and given to the game in place of the installed ones.
//
// VOICES: u32 count, u32 12, u32 0x8000, 8-byte entry names from offset 12, u32 entry offsets from 0x8000. An entry is a
// 24-byte header {u32 offset of its PCM, u32 PCM bytes, u32, u32 lip-sync words, u32 text bytes, u32 pages}, its text
// (one NUL-terminated string per page), its lip-sync data and its PCM. Every release has the same 1369 entries in the same
// order; the French and Brazilian Portuguese releases differ from the English one only in the text (GOG.com runs them with
// the English 1.2 executable), so a text replaces another and everything else of the installed entry stays.
#pragma once

#include <cstdint>
#include <istream>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sk {

struct VoicesEntry {
    std::string name;
    uint32_t offset = 0;  // of its header
    uint32_t end = 0;     // where the next entry, or the file, begins
    uint32_t header[6] = {};
    std::string text;     // the pages, each NUL-terminated, in the release's caption font encoding
};

struct VoicesFile {
    uint64_t size = 0;
    uint32_t first_entry = 0;           // every byte before it is the index
    std::vector<VoicesEntry> entries;   // in index order
};

bool ReadVoices(const std::filesystem::path& path, VoicesFile* out, std::string* error);
std::vector<std::string> VoicesPages(const std::string& text);
// The VOICES files of an installed game, in the order they are tried.
std::vector<std::filesystem::path> InstalledVoices(const std::filesystem::path& game_dir);

// A GROUPnn resource of a CD\DATA group (u16 count, 22-byte entries {char name[13]; u8; u32 offset; u32}).
bool ReadGroupResource(const std::filesystem::path& group, const std::string& name, std::string* bytes, uint64_t* offset,
                       std::string* error);

// One language's dialogue text, UTF-8, by VOICES entry name.
struct TextPack {
    std::string language;
    std::map<std::string, std::vector<std::string>> pages;
};

// The release's own language: sk_l10n code of its catalog tag, "en" when it has none.
std::string EditionLanguage(const std::string& version_id);

// The text of a release's CD folder (DATA\VOICES decoded from its caption font encoding) and its caption font
// (DATA\GROUP24). Fails when a byte is not part of the encoding, so nothing is guessed.
bool ExtractTextPack(const std::filesystem::path& cd_dir, const std::string& language, std::string* subtitles,
                     std::string* font, std::string* error);
std::string FormatSubtitles(const TextPack& pack);
bool ParseSubtitles(const std::string& data, const std::string& language, TextPack* out, std::string* error);

// The caption font's 8x8 cells by index (pixel values '0'..'9', row by row). A language's font is the English one with
// the cells it draws differently: every release's palette and every other cell are identical.
using GlyphCells = std::map<int, std::string>;
constexpr int kGlyphCellPixels = 64;
bool ReadGlyphCells(const std::string& font, GlyphCells* cells, std::string* error);
std::string FormatGlyphCells(const GlyphCells& cells);
bool ParseGlyphCells(const std::string& data, GlyphCells* cells, std::string* error);
// The French text spells ï with 8Bh, a cell the release's font leaves empty: drawn here in the font's own style.
void AddGlyphSupplements(const std::string& language, GlyphCells* cells);
// `font` with the given cells replaced; the same size.
bool ApplyGlyphCells(const std::string& font, const GlyphCells& cells, std::string* out, std::string* error);

// The text and glyph cells compiled into the executable (assets/translations).
struct EmbeddedText {
    TextPack pack;
    GlyphCells glyphs;  // every cell any embedded language draws differently, in this language's form
};
bool LoadEmbeddedText(const std::string& language, EmbeddedText* out, std::string* error);
bool HasEmbeddedText(const std::string& language);
// A file of assets/translations compiled into the program, by name ("fr.book.txt"); false when there is none.
bool EmbeddedTranslation(const std::string& name, std::string* data);

// What Gameplay > Language offers: Original first, then every language with text, in the launcher's order.
constexpr char kOriginalLanguage[] = "original";
std::vector<std::string> LanguageChoices();
std::string LanguageLabel(const std::string& choice);
// A language's own name: shown as it is, whatever the interface language.
bool IsNativeLanguageName(const std::string& text);
// The language the game shows: the release's own for Original, an empty or unknown setting.
std::string ResolveLanguage(const std::string& setting, const std::string& edition_language);

// A read-only file made of the bytes of a file on disk and pieces held in memory.
class ComposedFile {
public:
    struct Piece {
        uint64_t at = 0;        // where it begins in the composed file
        uint64_t size = 0;
        uint64_t source = 0;    // its offset in the base file, when `bytes` is empty
        std::string bytes;
    };
    std::filesystem::path base;  // empty for a file made of bytes only
    uint64_t size = 0;
    std::vector<Piece> pieces;

    void AddRange(uint64_t source, uint64_t size);
    void AddBytes(std::string bytes);
    // Reads up to n bytes at offset through `base_file` (the base file opened for reading); returns the count read.
    size_t Read(std::istream& base_file, uint64_t offset, void* out, size_t n) const;
};

// The files the game reads in another language, by host path, served to dos32 (dos32_virtual). Built once before the game
// runs and only read afterwards.
class VirtualFileTable {
public:
    struct Handle;
    static std::string Key(const std::string& host_path);
    void Add(const std::string& host_path, ComposedFile file);
    bool Size(const std::string& host_path, uint64_t* size) const;
    // The index-th file of a directory (host path), by upper-case file name: what a directory search of the game lists.
    bool List(const std::string& host_dir, size_t index, std::string* name, uint64_t* size) const;
    // nullptr when the path is not in the table or its base file cannot be opened.
    Handle* Open(const std::string& host_path, uint64_t* size) const;
    // Bytes read at offset, 0 at or past the end; -1 when the base file fails before the end.
    static long Read(Handle* handle, uint64_t offset, void* out, uint32_t n);
    static void Close(Handle* handle);
    size_t Count() const { return files_.size(); }

private:
    std::map<std::string, ComposedFile> files_;
};


struct VoicesTextResult {
    int replaced = 0;     // entries given the pack's text
    int kept = 0;         // entries the pack lacks or cannot encode: the installed text stays
    std::vector<std::string> unencodable;
};

// The installed VOICES with each entry's text replaced by the pack's, encoded for the pack language's caption font.
bool ComposeVoices(const std::filesystem::path& voices, const VoicesFile& file, const TextPack& pack, ComposedFile* out,
                   VoicesTextResult* result, std::string* error);
// The group file with the caption font replaced, the installed font found by its exact bytes (same size in every release).
bool ComposeFont(const std::filesystem::path& group, const std::string& installed_font, const std::string& font,
                 ComposedFile* out, std::string* error);

}
