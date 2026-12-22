#include "core/game_text.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>

#include "common/sk_l10n.h"
#include "core/game_version.h"
#include "core/text_language.h"

namespace sk {

namespace {

constexpr size_t kMaxCells = 4096;

uint32_t Rd32(const std::string& s, size_t at) {
    return uint32_t(uint8_t(s[at])) | uint32_t(uint8_t(s[at + 1])) << 8 | uint32_t(uint8_t(s[at + 2])) << 16 |
           uint32_t(uint8_t(s[at + 3])) << 24;
}

uint32_t Rd16(const std::string& s, size_t at) { return uint32_t(uint8_t(s[at])) | uint32_t(uint8_t(s[at + 1])) << 8; }

void Wr16(std::string* s, uint32_t v) {
    s->push_back(static_cast<char>(v & 0xFF));
    s->push_back(static_cast<char>((v >> 8) & 0xFF));
}

void Wr32(std::string* s, uint32_t v) {
    for (int i = 0; i < 4; ++i) s->push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string Escaped(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

std::string Unescaped(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char c = text[++i];
            out.push_back(c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c);
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::vector<std::string> Lines(const std::string& data) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < data.size()) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        at = end + 1;
    }
    return out;
}

std::vector<std::string> Split(const std::string& line, char separator, size_t parts) {
    std::vector<std::string> out;
    size_t at = 0;
    while (out.size() + 1 < parts) {
        const size_t end = line.find(separator, at);
        if (end == std::string::npos) break;
        out.push_back(line.substr(at, end - at));
        at = end + 1;
    }
    out.push_back(line.substr(at));
    return out;
}

std::string Hex(const std::string& bytes) {
    static const char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out.push_back(kDigits[c >> 4]);
        out.push_back(kDigits[c & 15]);
    }
    return out;
}

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool FromHex(const std::string& text, std::string* out) {
    out->clear();
    if (text.size() % 2) return false;
    for (size_t i = 0; i < text.size(); i += 2) {
        const int high = HexValue(text[i]), low = HexValue(text[i + 1]);
        if (high < 0 || low < 0) return false;
        out->push_back(static_cast<char>(high * 16 + low));
    }
    return true;
}

bool ParseNumber(const std::string& text, int* out) {
    if (text.empty() || text.size() > 6) return false;
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    *out = value;
    return true;
}

std::string ResourceKey(const std::string& resource) { return resource.substr(0, resource.find('.')); }

void AppendUtf8(std::string* out, uint32_t cp) {
    if (cp < 0x80) {
        out->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// The next character of valid UTF-8 (checked by the caller).
uint32_t NextCodePoint(const std::string& s, size_t* i) {
    const unsigned char c = static_cast<unsigned char>(s[*i]);
    const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    uint32_t cp = extra == 0 ? c : c & (0x3F >> extra);
    for (int k = 1; k <= extra && *i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[*i + k]) & 0x3F);
    *i += 1 + extra;
    return cp;
}

// Brazilian Portuguese draws its accented letters from the slots of ASCII punctuation (BOOKFONT.MMP and MENUFONT.MMP).
struct PortugueseSlot {
    char slot;
    uint32_t letter;
};
constexpr PortugueseSlot kPortugueseSlots[] = {
    {'@', 0xC9}, {'#', 0xE0}, {'$', 0xE1}, {'^', 0xE2}, {'&', 0xE3}, {'*', 0xE9},
    {'|', 0xEA}, {'=', 0xED}, {'+', 0xE7}, {'<', 0xF5}, {'>', 0xFA}, {'/', 0xF3},
};
constexpr unsigned char kUmlautByte = 0x81;
constexpr unsigned char kFrenchDigitBase = 0xE0;
constexpr unsigned char kGermanSharpS = 0xE1;

bool DecodeByte(const std::string& language, unsigned char c, uint32_t* cp) {
    if (language == "pt-BR") {
        for (const PortugueseSlot& slot : kPortugueseSlots)
            if (static_cast<unsigned char>(slot.slot) == c) return (*cp = slot.letter), true;
        if (c == kUmlautByte) return (*cp = 0xFC), true;
        return c < 0x80 ? ((*cp = c), true) : false;
    }
    if (c < 0x80) return (*cp = c), true;
    if (language == "fr" && c >= kFrenchDigitBase && c < kFrenchDigitBase + 10) return (*cp = '0' + (c - kFrenchDigitBase)), true;
    if (language == "en") return false;
    const uint32_t letter = sk_l10n_decode(language.c_str(), c);
    return letter ? ((*cp = letter), true) : false;
}

// `digits_in_cells`: a French text draws its digits from the cells 0xE0..0xE9.
int EncodeCodePoint(const std::string& language, uint32_t cp, bool digits_in_cells) {
    if (language == "pt-BR") {
        for (const PortugueseSlot& slot : kPortugueseSlots)
            if (slot.letter == cp) return static_cast<unsigned char>(slot.slot);
        if (cp == 0xFC) return kUmlautByte;
        if (cp >= 0x80) return -1;
        for (const PortugueseSlot& slot : kPortugueseSlots)
            if (static_cast<uint32_t>(static_cast<unsigned char>(slot.slot)) == cp) return -1;
        return static_cast<int>(cp);
    }
    if (language == "fr" && digits_in_cells && cp >= '0' && cp <= '9') return kFrenchDigitBase + static_cast<int>(cp - '0');
    if (cp < 0x80) return static_cast<int>(cp);
    if (language == "en") return -1;
    if (language == "de" && cp == 0xDF) return kGermanSharpS;
    return sk_l10n_encode(language.c_str(), cp);
}

bool ParseGlyphBlocks(const std::string& font, std::vector<std::string>* blocks, std::string* error) {
    blocks->clear();
    if (font.size() < 8) return (*error = "the font is too short"), false;
    const uint32_t first = Rd32(font, 0);
    if (first < 4 || first % 4 || first > font.size() || first / 4 > kMaxCells) return (*error = "the font has no glyph table"), false;
    const size_t count = first / 4;
    std::vector<uint32_t> offsets;
    for (size_t i = 0; i < count; ++i) offsets.push_back(Rd32(font, 4 * i));
    if (offsets[0] != first) return (*error = "the font has stray bytes before its first glyph"), false;
    offsets.push_back(static_cast<uint32_t>(font.size()));
    for (size_t i = 0; i < count; ++i) {
        if (offsets[i + 1] < offsets[i] + 4 || offsets[i + 1] > font.size()) return (*error = "a glyph is out of the font"), false;
        std::string block = font.substr(offsets[i], offsets[i + 1] - offsets[i]);
        if (block.size() != 4 + size_t(Rd16(block, 0)) * Rd16(block, 2)) return (*error = "a glyph's size does not match its pixels"), false;
        blocks->push_back(std::move(block));
    }
    return true;
}

struct SpriteTable {
    uint32_t flag = 0;
    std::vector<GameCell> entries;
};

bool ParseSpriteTable(const std::string& data, SpriteTable* out, std::string* error) {
    *out = {};
    if (data.size() < 2) return (*error = "the sprite file is too short"), false;
    out->flag = Rd16(data, 0);
    const size_t count = out->flag & 0x7FFF;
    const size_t table_end = 2 + 6 * count;
    if (count == 0 || count > kMaxCells || table_end > data.size()) return (*error = "the sprite file has no table"), false;
    std::vector<uint32_t> offsets;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t offset = Rd32(data, 2 + 6 * i);
        if (offset && (offset < table_end || offset >= data.size())) return (*error = "a sprite is out of the file"), false;
        offsets.push_back(offset);
    }
    std::vector<uint32_t> starts;
    for (uint32_t offset : offsets)
        if (offset) starts.push_back(offset);
    starts.push_back(static_cast<uint32_t>(data.size()));
    std::sort(starts.begin(), starts.end());
    for (size_t i = 0; i < count; ++i) {
        GameCell cell;
        if (!offsets[i]) {
            cell.present = false;
        } else {
            const auto next = std::upper_bound(starts.begin(), starts.end(), offsets[i]);
            cell.bytes = data.substr(offsets[i], *next - offsets[i]);
        }
        out->entries.push_back(std::move(cell));
    }
    return true;
}

}  // namespace

std::string BookCipher(const std::string& bytes) {
    std::string out = bytes;
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<char>(static_cast<unsigned char>(out[i]) ^ (0xFF - (i & 0xFF)));
    return out;
}

bool ParseBookScript(const std::string& plain, std::vector<BookRecord>* out, std::string* error) {
    out->clear();
    size_t i = 0;
    const size_t n = plain.size();
    while (true) {
        while (i < n && IsSpace(plain[i])) ++i;
        if (i >= n) break;
        if (plain[i] == ';') {
            while (i < n && plain[i] != '\n') ++i;
            continue;
        }
        const size_t label_at = i;
        while (i < n && (std::isalnum(static_cast<unsigned char>(plain[i])) || plain[i] == '_')) ++i;
        if (i == label_at) return (*error = "the book script has a character that starts no label"), false;
        BookRecord record;
        record.label = plain.substr(label_at, i - label_at);
        if (record.label == "EOT") break;
        while (i < n && IsSpace(plain[i])) ++i;
        if (i >= n || plain[i] != '{') return (*error = "label " + record.label + " has no brace"), false;
        ++i;
        while (true) {
            while (i < n && IsSpace(plain[i])) ++i;
            if (i >= n) return (*error = "label " + record.label + " is not closed"), false;
            if (plain[i] == '}') {
                ++i;
                break;
            }
            if (plain[i] == ';') {
                while (i < n && plain[i] != '\n') ++i;
                continue;
            }
            if (plain[i] != '"') {
                // Text whose opening quote is missing (one German string): it continues the string before it.
                const size_t close = plain.find('"', i);
                if (record.pieces.empty() || close == std::string::npos) return (*error = "label " + record.label + " has unquoted text"), false;
                std::string& last = record.pieces.back();
                while (!last.empty() && IsSpace(last.back())) last.pop_back();
                last += ' ';
                last += plain.substr(i, close - i);
                i = close + 1;
                continue;
            }
            const size_t close = plain.find('"', i + 1);
            if (close == std::string::npos) return (*error = "label " + record.label + " has an unclosed string"), false;
            record.pieces.push_back(plain.substr(i + 1, close - i - 1));
            i = close + 1;
        }
        out->push_back(std::move(record));
    }
    if (out->empty()) return (*error = "the book script has no records"), false;
    return true;
}

std::string FormatBookScript(const std::vector<BookRecord>& records) {
    std::string out;
    for (const BookRecord& record : records) {
        out += record.label + " {\r\n";
        for (const std::string& piece : record.pieces) out += "   \"" + piece + "\"\r\n";
        out += "}\r\n\r\n";
    }
    out += "EOT\r\n";
    return out;
}

bool ReadBookItemNames(const std::string& book, const std::string& language, std::unordered_map<std::string, std::string>* names,
                       std::string* error) {
    std::vector<BookRecord> raw, text;
    if (!ParseBookScript(BookCipher(book), &raw, error)) return false;
    const bool utf8 = HasBookEncoding(language) && BookToUtf8(language, raw, &text, error);
    for (const BookRecord& record : utf8 ? text : raw) {
        if (record.label.size() <= 5 || record.label.compare(0, 5, "item_") != 0) continue;
        std::string joined, name;
        for (const std::string& piece : record.pieces) joined += piece;
        int depth = 0;
        for (const char c : joined) {
            if (c == '[') ++depth;
            else if (c == ']' && depth > 0) --depth;
            else if (!depth) name += c;
        }
        while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
        name.erase(0, name.find_first_not_of(' '));
        if (name.empty() || (!utf8 && std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))) continue;
        std::string code = record.label.substr(5);
        for (char& c : code) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        (*names)[code] = name;
    }
    return true;
}

bool HasBookEncoding(const std::string& language) {
    return language == "en" || language == "fr" || language == "de" || language == "pt-BR";
}

bool BookToUtf8(const std::string& language, const std::vector<BookRecord>& raw, std::vector<BookRecord>* out, std::string* error) {
    out->clear();
    if (!HasBookEncoding(language)) return (*error = "no book encoding for " + language), false;
    for (const BookRecord& record : raw) {
        BookRecord converted;
        converted.label = record.label;
        for (const std::string& piece : record.pieces) {
            std::string text;
            for (unsigned char c : piece) {
                uint32_t cp = 0;
                if (!DecodeByte(language, c, &cp)) return (*error = "label " + record.label + " has a byte the " + language + " book font lacks"), false;
                AppendUtf8(&text, cp);
            }
            converted.pieces.push_back(std::move(text));
        }
        out->push_back(std::move(converted));
    }
    return true;
}

bool BookFromUtf8(const std::string& language, const std::vector<BookRecord>& text, std::vector<BookRecord>* out, std::string* error) {
    out->clear();
    if (!HasBookEncoding(language)) return (*error = "no book encoding for " + language), false;
    for (const BookRecord& record : text) {
        BookRecord converted;
        converted.label = record.label;
        bool in_bracket = false;
        uint32_t previous = ' ';
        for (const std::string& piece : record.pieces) {
            if (!sk_utf8_valid(piece.data(), piece.size())) return (*error = "label " + record.label + " is not UTF-8"), false;
            std::string bytes;
            for (size_t at = 0; at < piece.size();) {
                const uint32_t cp = NextCodePoint(piece, &at);
                if (cp == '[') in_bracket = true;
                else if (cp == ']') in_bracket = false;
                const bool cells = !in_bracket && !(previous >= 'A' && previous <= 'Z');
                const int byte = cp == '"' ? -1 : EncodeCodePoint(language, cp, cells);
                if (byte < 0) return (*error = "label " + record.label + " has a character the " + language + " book font lacks"), false;
                bytes.push_back(static_cast<char>(byte));
                previous = cp;
            }
            converted.pieces.push_back(std::move(bytes));
        }
        out->push_back(std::move(converted));
    }
    return true;
}

std::string FormatBookPack(const std::vector<BookRecord>& records) {
    std::string out = std::string(kBookHeader) + "\n";
    for (const BookRecord& record : records) {
        out += "L\t" + record.label + "\n";
        for (const std::string& piece : record.pieces) out += "P\t" + Escaped(piece) + "\n";
    }
    return out;
}

bool ParseBookPack(const std::string& data, std::vector<BookRecord>* out, std::string* error) {
    out->clear();
    const std::vector<std::string> lines = Lines(data);
    if (lines.empty() || lines[0] != kBookHeader) return (*error = "not a book text file"), false;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty()) continue;
        if (line.compare(0, 2, "L\t") == 0 && line.size() > 2) {
            out->push_back(BookRecord{line.substr(2), {}});
        } else if (line.compare(0, 2, "P\t") == 0 && !out->empty()) {
            const std::string piece = Unescaped(line.substr(2));
            if (!sk_utf8_valid(piece.data(), piece.size())) return (*error = "a book text line is not UTF-8"), false;
            out->back().pieces.push_back(piece);
        } else {
            return (*error = "a book text line is malformed"), false;
        }
    }
    if (out->empty()) return (*error = "the book text is empty"), false;
    return true;
}

bool ReadFontCells(const std::string& name, const std::string& font, GameCells* cells, std::string* error) {
    cells->clear();
    std::vector<std::string> blocks;
    if (!ParseGlyphBlocks(font, &blocks, error)) return false;
    for (size_t i = 0; i < blocks.size(); ++i) (*cells)[{name, static_cast<int>(i)}] = GameCell{true, blocks[i]};
    return true;
}

bool ReadSpriteCells(const std::string& name, const std::string& sprites, GameCells* cells, std::string* error) {
    cells->clear();
    SpriteTable table;
    if (!ParseSpriteTable(sprites, &table, error)) return false;
    for (size_t i = 0; i < table.entries.size(); ++i) (*cells)[{name, static_cast<int>(i)}] = table.entries[i];
    return true;
}

bool ApplyFontCells(const std::string& name, const std::string& font, const GameCells& cells, std::string* out, std::string* error) {
    std::vector<std::string> blocks;
    if (!ParseGlyphBlocks(font, &blocks, error)) return false;
    for (const auto& [key, cell] : cells) {
        if (key.first != name) continue;
        if (key.second < 0 || static_cast<size_t>(key.second) >= blocks.size() || !cell.present || cell.bytes.size() < 4 ||
            cell.bytes.size() != 4 + size_t(Rd16(cell.bytes, 0)) * Rd16(cell.bytes, 2))
            return (*error = "a " + name + " glyph is invalid"), false;
        blocks[key.second] = cell.bytes;
    }
    out->clear();
    uint32_t at = static_cast<uint32_t>(4 * blocks.size());
    for (const std::string& block : blocks) {
        Wr32(out, at);
        at += static_cast<uint32_t>(block.size());
    }
    for (const std::string& block : blocks) *out += block;
    return true;
}

bool ApplySpriteCells(const std::string& name, const std::string& sprites, const GameCells& cells, std::string* out,
                      std::string* error) {
    SpriteTable table;
    if (!ParseSpriteTable(sprites, &table, error)) return false;
    for (const auto& [key, cell] : cells) {
        if (key.first != name) continue;
        if (key.second < 0 || static_cast<size_t>(key.second) >= table.entries.size()) return (*error = "a " + name + " sprite is invalid"), false;
        table.entries[key.second] = cell;
    }
    out->clear();
    Wr16(out, table.flag);
    uint32_t at = static_cast<uint32_t>(2 + 6 * table.entries.size());
    for (const GameCell& entry : table.entries) {
        if (!entry.present) {
            Wr32(out, 0);
            Wr16(out, 0);
            continue;
        }
        if (entry.bytes.size() > 0xFFFF) return (*error = "a " + name + " sprite is too large"), false;
        Wr32(out, at);
        Wr16(out, static_cast<uint32_t>(entry.bytes.size()));
        at += static_cast<uint32_t>(entry.bytes.size());
    }
    for (const GameCell& entry : table.entries)
        if (entry.present) *out += entry.bytes;
    return true;
}

std::string FormatFontCells(const GameCells& cells) {
    std::string out = std::string(kFontHeader) + "\n";
    for (const auto& [key, cell] : cells)
        out += "G\t" + key.first + "\t" + std::to_string(key.second) + "\t" + std::to_string(Rd16(cell.bytes, 0)) + "\t" +
               std::to_string(Rd16(cell.bytes, 2)) + "\t" + Hex(cell.bytes.substr(4)) + "\n";
    return out;
}

std::string FormatSpriteCells(const GameCells& cells) {
    std::string out = std::string(kSpriteHeader) + "\n";
    for (const auto& [key, cell] : cells)
        out += "S\t" + key.first + "\t" + std::to_string(key.second) + "\t" + (cell.present ? Hex(cell.bytes) : std::string()) + "\n";
    return out;
}

bool ParseFontCells(const std::string& data, GameCells* cells, std::string* error) {
    cells->clear();
    const std::vector<std::string> lines = Lines(data);
    if (lines.empty() || lines[0] != kFontHeader) return (*error = "not a book font file"), false;
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const std::vector<std::string> field = Split(lines[i], '\t', 6);
        int index = 0, width = 0, height = 0;
        std::string pixels;
        if (field.size() != 6 || field[0] != "G" || !ParseNumber(field[2], &index) || !ParseNumber(field[3], &width) ||
            !ParseNumber(field[4], &height) || !FromHex(field[5], &pixels) || pixels.size() != size_t(width) * height ||
            width > 0xFFFF || height > 0xFFFF)
            return (*error = "a book font line is malformed"), false;
        std::string block;
        Wr16(&block, static_cast<uint32_t>(width));
        Wr16(&block, static_cast<uint32_t>(height));
        block += pixels;
        if (!cells->emplace(std::make_pair(field[1], index), GameCell{true, std::move(block)}).second)
            return (*error = "a book font glyph is listed twice"), false;
    }
    return true;
}

bool ParseSpriteCells(const std::string& data, GameCells* cells, std::string* error) {
    cells->clear();
    const std::vector<std::string> lines = Lines(data);
    if (lines.empty() || lines[0] != kSpriteHeader) return (*error = "not a sprite file"), false;
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const std::vector<std::string> field = Split(lines[i], '\t', 4);
        int index = 0;
        std::string bytes;
        if (field.size() != 4 || field[0] != "S" || !ParseNumber(field[2], &index) || !FromHex(field[3], &bytes))
            return (*error = "a sprite line is malformed"), false;
        if (!cells->emplace(std::make_pair(field[1], index), GameCell{!bytes.empty(), std::move(bytes)}).second)
            return (*error = "a sprite is listed twice"), false;
    }
    return true;
}

bool ExtractGameText(const std::filesystem::path& cd_dir, const std::string& language, ExtractedGameText* out, std::string* error) {
    *out = {};
    const std::filesystem::path group = ResolveNoCase(cd_dir, "DATA/GROUP24");
    std::string bytes;
    std::vector<BookRecord> raw;
    if (!ReadGroupResource(group, kBookResource, &bytes, nullptr, error) || !ParseBookScript(BookCipher(bytes), &raw, error) ||
        !BookToUtf8(language, raw, &out->book, error))
        return false;
    for (const char* name : kFontResources) {
        GameCells cells;
        if (!ReadGroupResource(group, name, &bytes, nullptr, error) || !ReadFontCells(ResourceKey(name), bytes, &cells, error)) return false;
        out->fonts.insert(cells.begin(), cells.end());
    }
    for (const char* name : kSpriteResources) {
        GameCells cells;
        if (!ReadGroupResource(group, name, &bytes, nullptr, error) || !ReadSpriteCells(ResourceKey(name), bytes, &cells, error)) return false;
        out->sprites.insert(cells.begin(), cells.end());
    }
    return true;
}

bool HasEmbeddedGameText(const std::string& language) {
    std::string unused;
    for (const char* kind : {"book", "fonts", "sprites"})
        if (!EmbeddedTranslation(language + "." + kind + ".txt", &unused)) return false;
    return EmbeddedTranslation("en.fonts.txt", &unused) && EmbeddedTranslation("en.sprites.txt", &unused);
}

bool LoadEmbeddedGameText(const std::string& language, EmbeddedGameText* out, std::string* error) {
    *out = {};
    if (!HasEmbeddedGameText(language)) return (*error = "no " + language + " game text is part of the program"), false;
    std::string data;
    EmbeddedTranslation(language + ".book.txt", &data);
    if (!ParseBookPack(data, &out->book, error)) return false;
    std::vector<BookRecord> english;
    EmbeddedTranslation(std::string(SK_L10N_ENGLISH) + ".book.txt", &data);
    if (!ParseBookPack(data, &english, error)) return false;
    std::set<std::string> labels;
    for (const BookRecord& record : out->book) labels.insert(record.label);
    for (BookRecord& record : english)
        if (!labels.count(record.label)) out->book_fallback.push_back(std::move(record));
    const auto load = [&](const char* kind, GameCells* cells, bool font) {
        GameCells delta;
        std::string text;
        EmbeddedTranslation(std::string("en.") + kind + ".txt", &text);
        if (!(font ? ParseFontCells(text, cells, error) : ParseSpriteCells(text, cells, error))) return false;
        EmbeddedTranslation(language + "." + kind + ".txt", &text);
        if (!(font ? ParseFontCells(text, &delta, error) : ParseSpriteCells(text, &delta, error))) return false;
        for (const auto& [key, cell] : delta) {
            const auto base = cells->find(key);
            if (base == cells->end()) return (*error = "a " + language + " cell has no English base"), false;
            base->second = cell;
        }
        return true;
    };
    return load("fonts", &out->fonts, true) && load("sprites", &out->sprites, false);
}

bool ComposeBook(const std::string& installed, const std::string& language, const std::vector<BookRecord>& text,
                 std::string* out, GameTextResult* result, std::string* error) {
    *result = {};
    std::vector<BookRecord> records;
    if (!ParseBookScript(BookCipher(installed), &records, error)) return false;
    std::map<std::string, std::vector<const BookRecord*>> by_label;
    for (const BookRecord& record : text) by_label[record.label].push_back(&record);
    std::map<std::string, size_t> used;
    for (BookRecord& record : records) {
        const auto found = by_label.find(record.label);
        const size_t nth = used[record.label]++;
        if (found == by_label.end() || nth >= found->second.size()) {
            ++result->kept;
            continue;
        }
        std::vector<BookRecord> converted;
        if (!BookFromUtf8(language, {*found->second[nth]}, &converted, error)) return false;
        record.pieces = std::move(converted[0].pieces);
        ++result->replaced;
    }
    *out = BookCipher(FormatBookScript(records));
    return true;
}

bool ComposeGameFiles(const std::string& language, const EmbeddedGameText& text,
                      const std::map<std::string, std::string>& installed, std::map<std::string, std::string>* out,
                      GameTextResult* result, std::string* error) {
    out->clear();
    const auto resource = [&](const std::string& name) -> const std::string* {
        const auto found = installed.find(name);
        if (found == installed.end()) {
            *error = name + " is not among the installed files";
            return nullptr;
        }
        return &found->second;
    };
    std::vector<BookRecord> wording = text.book;
    wording.insert(wording.end(), text.book_fallback.begin(), text.book_fallback.end());
    const std::string* book = resource(kBookResource);
    if (!book || !ComposeBook(*book, language, wording, &(*out)[kBookResource], result, error)) return false;
    for (const char* name : kFontResources) {
        const std::string* font = resource(name);
        if (!font || !ApplyFontCells(ResourceKey(name), *font, text.fonts, &(*out)[name], error)) return false;
    }
    for (const char* name : kSpriteResources) {
        const std::string* sprites = resource(name);
        if (!sprites || !ApplySpriteCells(ResourceKey(name), *sprites, text.sprites, &(*out)[name], error)) return false;
    }
    return true;
}

}  // namespace sk
