#include "core/text_language.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>

#include "common/sk_l10n.h"
#include "core/game_version.h"
#include "core/paths.h"
#include "launcher/embedded_file.h"

namespace sk {

extern const EmbeddedFile kTranslationFiles[];

namespace {

constexpr uint32_t kIndexAt = 0x8000;
constexpr uint32_t kMaxEntries = 4096;
constexpr size_t kHeaderBytes = 24;

uint32_t Rd32(const unsigned char* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void Wr32(char* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<char>((v >> (8 * i)) & 0xFF);
}

bool ReadAt(std::istream& in, uint64_t offset, void* out, size_t n) {
    in.clear();
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(static_cast<char*>(out), static_cast<std::streamsize>(n));
    return in && static_cast<size_t>(in.gcount()) == n;
}

bool ReadWhole(const std::filesystem::path& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

std::string Escaped(const std::string& text) {
    std::string out(text.size() * 2 + 1, '\0');
    const size_t n = sk_l10n_escape(text.c_str(), out.data(), out.size());
    out.resize(n == size_t(-1) ? 0 : n);
    return out;
}

}  // namespace

bool ReadVoices(const std::filesystem::path& path, VoicesFile* out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    *out = {};
    if (!in) return (*error = "cannot open " + PathToUtf8(path)), false;
    in.seekg(0, std::ios::end);
    out->size = static_cast<uint64_t>(in.tellg());
    unsigned char head[12];
    if (!ReadAt(in, 0, head, sizeof head)) return (*error = "VOICES is too short"), false;
    const uint32_t count = Rd32(head);
    if (count == 0 || count > kMaxEntries || Rd32(head + 4) != 12 || Rd32(head + 8) != kIndexAt ||
        12 + 8ull * count > kIndexAt || kIndexAt + 4ull * count > out->size)
        return (*error = "not a VOICES file"), false;
    std::vector<unsigned char> names(8ull * count), offsets(4ull * count);
    if (!ReadAt(in, 12, names.data(), names.size()) || !ReadAt(in, kIndexAt, offsets.data(), offsets.size()))
        return (*error = "cannot read the VOICES index"), false;
    out->entries.resize(count);
    std::vector<uint32_t> sorted(count);
    for (uint32_t i = 0; i < count; ++i) {
        const char* name = reinterpret_cast<const char*>(names.data() + 8 * i);
        out->entries[i].name.assign(name, strnlen(name, 8));
        out->entries[i].offset = sorted[i] = Rd32(offsets.data() + 4 * i);
    }
    std::sort(sorted.begin(), sorted.end());
    if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end() || sorted.front() < kIndexAt + 4ull * count)
        return (*error = "the VOICES index is not one entry per offset"), false;
    out->first_entry = sorted.front();
    for (VoicesEntry& entry : out->entries) {
        const auto next = std::upper_bound(sorted.begin(), sorted.end(), entry.offset);
        entry.end = next == sorted.end() ? static_cast<uint32_t>(out->size) : *next;
        unsigned char header[kHeaderBytes];
        if (entry.end - entry.offset < kHeaderBytes || !ReadAt(in, entry.offset, header, sizeof header))
            return (*error = "VOICES entry " + entry.name + " is cut short"), false;
        for (int k = 0; k < 6; ++k) entry.header[k] = Rd32(header + 4 * k);
        const uint32_t text_bytes = entry.header[4];
        if (text_bytes > entry.end - entry.offset - kHeaderBytes || entry.header[5] > SK_L10N_MAX_PAGES)
            return (*error = "VOICES entry " + entry.name + " has a text larger than itself"), false;
        entry.text.resize(text_bytes);
        if (text_bytes && !ReadAt(in, entry.offset + kHeaderBytes, entry.text.data(), text_bytes))
            return (*error = "cannot read the text of VOICES entry " + entry.name), false;
        if (static_cast<uint32_t>(std::count(entry.text.begin(), entry.text.end(), '\0')) != entry.header[5] ||
            (text_bytes && entry.text.back() != '\0'))
            return (*error = "VOICES entry " + entry.name + " does not have one string per page"), false;
    }
    return true;
}

std::vector<std::filesystem::path> InstalledVoices(const std::filesystem::path& game_dir) {
    std::vector<std::filesystem::path> found;
    for (const char* candidate : {"CD/DATA/VOICES", "DATA/VOICES", "CD/VOICES"}) {
        const std::filesystem::path voices = ResolveNoCase(game_dir, candidate);
        std::error_code ec;
        if (std::filesystem::is_regular_file(voices, ec)) found.push_back(voices);
    }
    return found;
}

std::vector<std::string> VoicesPages(const std::string& text) {
    std::vector<std::string> pages;
    size_t begin = 0;
    for (size_t nul; (nul = text.find('\0', begin)) != std::string::npos; begin = nul + 1)
        pages.push_back(text.substr(begin, nul - begin));
    return pages;
}

bool ReadGroupResource(const std::filesystem::path& group, const std::string& name, std::string* bytes, uint64_t* offset,
                       std::string* error) {
    std::ifstream in(group, std::ios::binary);
    if (!in) return (*error = "cannot open " + PathToUtf8(group)), false;
    in.seekg(0, std::ios::end);
    const uint64_t size = static_cast<uint64_t>(in.tellg());
    unsigned char count_bytes[2];
    if (!ReadAt(in, 0, count_bytes, 2)) return (*error = "empty group file"), false;
    const uint32_t count = count_bytes[0] | count_bytes[1] << 8;
    std::vector<unsigned char> directory(22ull * count);
    if (2 + directory.size() > size || !ReadAt(in, 2, directory.data(), directory.size()))
        return (*error = PathToUtf8(group.filename()) + " has no directory"), false;
    std::vector<uint64_t> starts;
    uint64_t found = UINT64_MAX;
    for (uint32_t i = 0; i < count; ++i) {
        const char* entry = reinterpret_cast<const char*>(directory.data() + 22 * i);
        const uint64_t at = Rd32(directory.data() + 22 * i + 14);
        starts.push_back(at);
        std::string entry_name(entry, strnlen(entry, 13));
        std::transform(entry_name.begin(), entry_name.end(), entry_name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        if (entry_name == name) found = at;
    }
    if (found == UINT64_MAX || found >= size) return (*error = name + " is not in " + PathToUtf8(group.filename())), false;
    uint64_t end = size;
    for (const uint64_t at : starts)
        if (at > found && at < end) end = at;
    bytes->resize(static_cast<size_t>(end - found));
    if (!ReadAt(in, found, bytes->data(), bytes->size())) return (*error = "cannot read " + name), false;
    if (offset) *offset = found;
    return true;
}

std::string EditionLanguage(const std::string& version_id) {
    const GameVersion* version = FindVersion(version_id);
    const char* code = version ? sk_l10n_code_for_tag(version->language.c_str()) : nullptr;
    return code ? code : SK_L10N_ENGLISH;
}

bool ExtractTextPack(const std::filesystem::path& cd_dir, const std::string& language, std::string* subtitles,
                     std::string* font, std::string* error) {
    if (!sk_l10n_has_codec(language.c_str())) return (*error = "no caption font encoding for " + language), false;
    VoicesFile voices;
    if (!ReadVoices(ResolveNoCase(cd_dir, "DATA/VOICES"), &voices, error)) return false;
    if (!ReadGroupResource(ResolveNoCase(cd_dir, "DATA/GROUP24"), "CCFONT.SCX", font, nullptr, error)) return false;
    TextPack pack;
    pack.language = language;
    for (const VoicesEntry& entry : voices.entries) {
        std::vector<std::string>& pages = pack.pages[entry.name];
        for (const std::string& page : VoicesPages(entry.text)) {
            std::string utf8(page.size() * 3 + 1, '\0');
            const size_t n = sk_l10n_to_utf8(language.c_str(), page.data(), page.size(), utf8.data(), utf8.size());
            if (n == size_t(-1)) return (*error = "entry " + entry.name + " has a byte the " + language + " font lacks"), false;
            utf8.resize(n);
            pages.push_back(std::move(utf8));
        }
    }
    *subtitles = FormatSubtitles(pack);
    return true;
}

std::string FormatSubtitles(const TextPack& pack) {
    std::string out = std::string(SK_L10N_SUBTITLES_HEADER) + "\n";
    for (const auto& [name, pages] : pack.pages) {
        out += "S\t" + name + "\n";
        for (const std::string& page : pages) out += "P\t" + Escaped(page) + "\n";
    }
    return out;
}

bool ParseSubtitles(const std::string& data, const std::string& language, TextPack* out, std::string* error) {
    out->language = language;
    out->pages.clear();
    const int entries = sk_l10n_read_subtitles(
        data.data(), data.size(),
        [](void* ctx, const char* entry, int count, const char* const* pages) {
            auto& map = *static_cast<std::map<std::string, std::vector<std::string>>*>(ctx);
            map[entry].assign(pages, pages + count);
        },
        &out->pages);
    if (entries < 0) return (*error = "the " + language + " subtitles file is not valid"), false;
    return true;
}

namespace {

constexpr size_t kFontPaletteEnd = 778;
constexpr int kFontWidth = 320;
constexpr int kFontHeight = 200;
constexpr int kCellSide = 8;
constexpr int kCellsPerRow = 16;
constexpr int kCells = 256;
constexpr char kGlyphsHeader[] = "# Stonekeep Recompiled caption font 1";

size_t CellPixelOffset(int cell, int row, int column) {
    const int x = (cell % kCellsPerRow) * kCellSide + column;
    const int y = (cell / kCellsPerRow) * kCellSide + row;
    return kFontPaletteEnd + static_cast<size_t>(y) * kFontWidth + x;
}

bool IsFont(const std::string& font) {
    return font.size() == kFontPaletteEnd + static_cast<size_t>(kFontWidth) * kFontHeight &&
           font.compare(0, 4, "RIX3") == 0;
}

const EmbeddedFile* FindEmbedded(const std::string& name) {
    for (const EmbeddedFile* file = kTranslationFiles; file->name; ++file)
        if (name == file->name) return file;
    return nullptr;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

std::string EmbeddedName(const std::string& language, const char* kind) { return language + "." + kind + ".txt"; }

}  // namespace

void AddGlyphSupplements(const std::string& language, GlyphCells* cells) {
    if (language != "fr") return;
    static const char kDiaeresisI[] = "11212111" "10000001" "10220001" "10020001" "10020001" "10022001" "10000001" "11111111";
    const auto found = cells->find(0x8B);
    if (found != cells->end() && found->second.find('2') == std::string::npos) found->second = kDiaeresisI;
}

bool ReadGlyphCells(const std::string& font, GlyphCells* cells, std::string* error) {
    cells->clear();
    if (!IsFont(font)) return (*error = "not a caption font"), false;
    for (int cell = 0; cell < kCells; ++cell) {
        std::string pixels;
        for (int row = 0; row < kCellSide; ++row) {
            for (int column = 0; column < kCellSide; ++column) {
                const unsigned char value = static_cast<unsigned char>(font[CellPixelOffset(cell, row, column)]);
                if (value > 9) return (*error = "the caption font has a pixel above 9"), false;
                pixels.push_back(static_cast<char>('0' + value));
            }
        }
        (*cells)[cell] = std::move(pixels);
    }
    return true;
}

std::string FormatGlyphCells(const GlyphCells& cells) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string out = std::string(kGlyphsHeader) + "\n";
    for (const auto& [cell, pixels] : cells)
        out += std::string("G\t") + kDigits[cell >> 4] + kDigits[cell & 15] + "\t" + pixels + "\n";
    return out;
}

bool ParseGlyphCells(const std::string& data, GlyphCells* cells, std::string* error) {
    cells->clear();
    size_t at = data.find('\n');
    const size_t header_end = at != std::string::npos && at > 0 && data[at - 1] == '\r' ? at - 1 : at;
    if (at == std::string::npos || data.compare(0, header_end, kGlyphsHeader) != 0) return (*error = "not a glyph file"), false;
    while (++at < data.size()) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(at, end - at);
        at = end;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const bool hex = line.size() == 5 + kGlyphCellPixels && line.compare(0, 2, "G\t") == 0 && line[4] == '\t';
        const int high = hex ? HexDigit(line[2]) : -1;
        const int low = hex ? HexDigit(line[3]) : -1;
        if (!hex || high < 0 || low < 0) return (*error = "a glyph line is malformed"), false;
        const std::string pixels = line.substr(5);
        for (char c : pixels)
            if (c < '0' || c > '9') return (*error = "a glyph has a pixel that is not a digit"), false;
        if (!cells->emplace(high * 16 + low, pixels).second) return (*error = "a glyph is listed twice"), false;
    }
    return true;
}

bool ApplyGlyphCells(const std::string& font, const GlyphCells& cells, std::string* out, std::string* error) {
    if (!IsFont(font)) return (*error = "not a caption font"), false;
    *out = font;
    for (const auto& [cell, pixels] : cells) {
        if (cell < 0 || cell >= kCells || pixels.size() != kGlyphCellPixels) return (*error = "a glyph is invalid"), false;
        for (int row = 0; row < kCellSide; ++row)
            for (int column = 0; column < kCellSide; ++column)
                (*out)[CellPixelOffset(cell, row, column)] = static_cast<char>(pixels[row * kCellSide + column] - '0');
    }
    return true;
}

bool EmbeddedTranslation(const std::string& name, std::string* data) {
    const EmbeddedFile* file = FindEmbedded(name);
    if (!file) return false;
    data->assign(reinterpret_cast<const char*>(file->data), file->size);
    return true;
}

bool HasEmbeddedText(const std::string& language) {
    return FindEmbedded(EmbeddedName(language, SK_L10N_SUBTITLES_KIND)) &&
           FindEmbedded(EmbeddedName(language, SK_L10N_FONT_KIND)) && FindEmbedded(EmbeddedName(SK_L10N_ENGLISH, SK_L10N_FONT_KIND));
}

bool LoadEmbeddedText(const std::string& language, EmbeddedText* out, std::string* error) {
    *out = {};
    if (!HasEmbeddedText(language)) return (*error = "no " + language + " text is part of the program"), false;
    const auto text_of = [](const std::string& code, const char* kind) {
        const EmbeddedFile* file = FindEmbedded(EmbeddedName(code, kind));
        return std::string(reinterpret_cast<const char*>(file->data), file->size);
    };
    if (!ParseSubtitles(text_of(language, SK_L10N_SUBTITLES_KIND), language, &out->pack, error)) return false;
    GlyphCells delta;
    if (!ParseGlyphCells(text_of(SK_L10N_ENGLISH, SK_L10N_FONT_KIND), &out->glyphs, error) ||
        !ParseGlyphCells(text_of(language, SK_L10N_FONT_KIND), &delta, error))
        return false;
    for (const auto& [cell, pixels] : delta) {
        const auto base = out->glyphs.find(cell);
        if (base == out->glyphs.end()) return (*error = "a " + language + " glyph has no English base"), false;
        base->second = pixels;
    }
    return true;
}

std::vector<std::string> LanguageChoices() {
    std::vector<std::string> out = {kOriginalLanguage};
    for (const sk_l10n_language_t& language : sk_l10n_languages)
        if (HasEmbeddedText(language.code)) out.push_back(language.code);
    return out;
}

std::string LanguageLabel(const std::string& choice) {
    if (choice == kOriginalLanguage) return "Original";
    const sk_l10n_language_t* language = sk_l10n_language(choice.c_str());
    return language ? language->native : choice;
}

bool IsNativeLanguageName(const std::string& text) {
    for (const sk_l10n_language_t& language : sk_l10n_languages)
        if (text == language.native) return true;
    return false;
}

std::string ResolveLanguage(const std::string& setting, const std::string& edition_language) {
    if (setting != kOriginalLanguage && sk_l10n_language(setting.c_str()) && HasEmbeddedText(setting)) return setting;
    return edition_language;
}

std::string VirtualFileTable::Key(const std::string& host_path) {
    std::string out;
    for (char c : host_path) {
        if (c == '/') c = '\\';
        if (c == '\\' && !out.empty() && out.back() == '\\') continue;
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

struct VirtualFileTable::Handle {
    const ComposedFile* file;
    std::ifstream base;
};

void VirtualFileTable::Add(const std::string& host_path, ComposedFile file) { files_[Key(host_path)] = std::move(file); }

bool VirtualFileTable::Size(const std::string& host_path, uint64_t* size) const {
    const auto found = files_.find(Key(host_path));
    if (found == files_.end()) return false;
    *size = found->second.size;
    return true;
}

bool VirtualFileTable::List(const std::string& host_dir, size_t index, std::string* name, uint64_t* size) const {
    std::string dir = Key(host_dir);
    if (!dir.empty() && dir.back() != '\\') dir.push_back('\\');
    size_t seen = 0;
    for (const auto& [key, file] : files_) {
        if (key.compare(0, dir.size(), dir) != 0 || key.find('\\', dir.size()) != std::string::npos) continue;
        if (seen++ != index) continue;
        name->assign(key, dir.size(), std::string::npos);
        for (char& c : *name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        *size = file.size;
        return true;
    }
    return false;
}

VirtualFileTable::Handle* VirtualFileTable::Open(const std::string& host_path, uint64_t* size) const {
    const auto found = files_.find(Key(host_path));
    if (found == files_.end()) return nullptr;
    auto handle = std::make_unique<Handle>(Handle{&found->second, std::ifstream()});
    if (!found->second.base.empty()) {
        handle->base.open(found->second.base, std::ios::binary);
        if (!handle->base) return nullptr;
    }
    *size = found->second.size;
    return handle.release();
}

long VirtualFileTable::Read(Handle* handle, uint64_t offset, void* out, uint32_t n) {
    const uint64_t size = handle->file->size;
    if (offset >= size || n == 0) return 0;
    const size_t wanted = static_cast<size_t>(std::min<uint64_t>(n, size - offset));
    const size_t got = handle->file->Read(handle->base, offset, out, wanted);
    return got == wanted ? static_cast<long>(got) : -1;
}

void VirtualFileTable::Close(Handle* handle) { delete handle; }

void ComposedFile::AddRange(uint64_t source, uint64_t bytes) {
    if (!bytes) return;
    Piece piece;
    piece.at = size;
    piece.size = bytes;
    piece.source = source;
    pieces.push_back(std::move(piece));
    size += bytes;
}

void ComposedFile::AddBytes(std::string bytes) {
    if (bytes.empty()) return;
    Piece piece;
    piece.at = size;
    piece.size = bytes.size();
    piece.bytes = std::move(bytes);
    size += piece.size;
    pieces.push_back(std::move(piece));
}

size_t ComposedFile::Read(std::istream& base_file, uint64_t offset, void* out, size_t n) const {
    size_t done = 0;
    auto it = std::upper_bound(pieces.begin(), pieces.end(), offset, [](uint64_t at, const Piece& p) { return at < p.at; });
    if (it != pieces.begin()) --it;
    for (; it != pieces.end() && done < n && offset + done < size; ++it) {
        const uint64_t at = offset + done;
        if (at < it->at || at >= it->at + it->size) continue;
        const uint64_t within = at - it->at;
        const size_t take = static_cast<size_t>(std::min<uint64_t>(it->size - within, n - done));
        char* dst = static_cast<char*>(out) + done;
        if (!it->bytes.empty()) std::memcpy(dst, it->bytes.data() + within, take);
        else if (!ReadAt(base_file, it->source + within, dst, take)) break;
        done += take;
    }
    return done;
}

bool ComposeVoices(const std::filesystem::path& voices, const VoicesFile& file, const TextPack& pack, ComposedFile* out,
                   VoicesTextResult* result, std::string* error) {
    *out = {};
    *result = {};
    out->base = voices;
    std::ifstream in(voices, std::ios::binary);
    std::string index(file.first_entry, '\0');
    if (!in || !ReadAt(in, 0, index.data(), index.size())) return (*error = "cannot read " + PathToUtf8(voices)), false;
    std::vector<const VoicesEntry*> order;
    for (const VoicesEntry& entry : file.entries) order.push_back(&entry);
    std::sort(order.begin(), order.end(), [](const VoicesEntry* a, const VoicesEntry* b) { return a->offset < b->offset; });

    std::map<const VoicesEntry*, uint32_t> moved;
    ComposedFile body;
    for (const VoicesEntry* entry : order) {
        std::string text = entry->text;
        uint32_t pages = entry->header[5];
        const auto found = pack.pages.find(entry->name);
        if (found != pack.pages.end() && !found->second.empty() && found->second.size() <= SK_L10N_MAX_PAGES) {
            std::string encoded;
            bool ok = true;
            for (const std::string& page : found->second) {
                std::string bytes(page.size() + 1, '\0');
                const size_t n = sk_l10n_from_utf8(pack.language.c_str(), page.c_str(), bytes.data(), bytes.size());
                if (n == size_t(-1) || std::memchr(bytes.data(), 0, n)) {
                    ok = false;
                    break;
                }
                encoded.append(bytes.data(), n);
                encoded.push_back('\0');
            }
            if (ok) {
                text = std::move(encoded);
                pages = static_cast<uint32_t>(found->second.size());
                ++result->replaced;
            } else {
                result->unencodable.push_back(entry->name);
                ++result->kept;
            }
        } else {
            ++result->kept;
        }
        const uint64_t new_offset = file.first_entry + body.size;
        if (new_offset + kHeaderBytes + text.size() > UINT32_MAX) return (*error = "the VOICES file would exceed 4 GiB"), false;
        const uint32_t old_text_end = entry->offset + static_cast<uint32_t>(kHeaderBytes) + entry->header[4];
        const uint32_t new_text_end = static_cast<uint32_t>(new_offset + kHeaderBytes + text.size());
        std::string head(kHeaderBytes + text.size(), '\0');
        for (int k = 0; k < 6; ++k) Wr32(head.data() + 4 * k, entry->header[k]);
        if (entry->header[0] >= old_text_end) Wr32(head.data(), entry->header[0] - old_text_end + new_text_end);
        Wr32(head.data() + 16, static_cast<uint32_t>(text.size()));
        Wr32(head.data() + 20, pages);
        std::memcpy(head.data() + kHeaderBytes, text.data(), text.size());
        moved[entry] = static_cast<uint32_t>(new_offset);
        body.AddBytes(std::move(head));
        // A declared PCM can run past the entry into the next one (8-4-28 of the French release): the entry keeps
        // those original bytes, so its audio is read intact whatever text the next entry gets.
        const uint64_t pcm_end = static_cast<uint64_t>(entry->header[0]) + entry->header[1];
        const uint64_t kept_end = std::max<uint64_t>(entry->end, std::min<uint64_t>(pcm_end, file.size));
        body.AddRange(old_text_end, kept_end - old_text_end);
    }
    for (size_t i = 0; i < file.entries.size(); ++i)
        Wr32(index.data() + kIndexAt + 4 * i, moved[&file.entries[i]]);
    out->AddBytes(std::move(index));
    for (ComposedFile::Piece& piece : body.pieces) {
        if (piece.bytes.empty()) out->AddRange(piece.source, piece.size);
        else out->AddBytes(std::move(piece.bytes));
    }
    return true;
}

bool ComposeFont(const std::filesystem::path& group, const std::string& installed_font, const std::string& font,
                 ComposedFile* out, std::string* error) {
    *out = {};
    out->base = group;
    if (installed_font.empty() || font.size() != installed_font.size())
        return (*error = "the caption fonts differ in size"), false;
    std::string bytes;
    if (!ReadWhole(group, &bytes)) return (*error = "cannot read " + PathToUtf8(group)), false;
    const std::boyer_moore_horspool_searcher searcher(installed_font.begin(), installed_font.end());
    const auto first = std::search(bytes.begin(), bytes.end(), searcher);
    if (first == bytes.end()) return (*error = "the caption font is not in " + PathToUtf8(group.filename())), false;
    if (std::search(first + 1, bytes.end(), searcher) != bytes.end())
        return (*error = "the caption font is in " + PathToUtf8(group.filename()) + " more than once"), false;
    const uint64_t at = static_cast<uint64_t>(first - bytes.begin());
    out->AddRange(0, at);
    out->AddBytes(font);
    out->AddRange(at + font.size(), bytes.size() - at - font.size());
    return true;
}

}  // namespace sk
