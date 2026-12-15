#include "core/video_text.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "core/game_version.h"
#include "core/text_language.h"

namespace sk {

namespace {

struct ByteLetter {
    unsigned char code;
    const char* utf8;
};

// The high bytes and the digit stand-ins each release's subtitles use.
constexpr ByteLetter kFrenchBytes[] = {{0x82, "\xC3\xA9"}, {0x85, "\xC3\xA0"}, {0x87, "\xC3\xA7"}, {0x88, "\xC3\xAA"},
                                       {0x8A, "\xC3\xA8"}, {0x8C, "\xC3\xAE"}, {0x93, "\xC3\xB4"}, {0x96, "\xC3\xBB"}};
constexpr ByteLetter kFrenchDigits[] = {{'0', "\xC3\xA9"}, {'1', "\xC3\xA8"}, {'2', "\xC3\xAA"}, {'3', "\xC3\xA0"}};
constexpr ByteLetter kPortugueseBytes[] = {{0x81, "\xC3\xA1"}, {0x82, "\xC3\xA9"}, {0x83, "\xC3\xA2"}, {0x84, "\xC3\xA3"},
                                           {0x85, "\xC3\x80"}, {0x87, "\xC3\xA7"}, {0x88, "\xC3\xAA"}, {0x8C, "\xC3\xAD"},
                                           {0x94, "\xC3\xB5"}, {0x96, "\xC3\xB3"}, {0x97, "\xC3\xBA"}};
constexpr ByteLetter kPortugueseDigits[] = {{'0', "\xC3\xA1"}, {'1', "\xC3\x80"}, {'2', "\xC3\xA3"}, {'3', "\xC3\xA9"},
                                            {'4', "\xC3\xAA"}, {'5', "\xC3\xAD"}, {'6', "\xC3\xB3"}, {'7', "\xC3\xA7"}};

struct Encoding {
    const ByteLetter* bytes;
    size_t byte_count;
    const ByteLetter* digits;
    size_t digit_count;
};

bool FindEncoding(const std::string& language, Encoding* out) {
    if (language == "fr") *out = {kFrenchBytes, std::size(kFrenchBytes), kFrenchDigits, std::size(kFrenchDigits)};
    else if (language == "pt-BR") *out = {kPortugueseBytes, std::size(kPortugueseBytes), kPortugueseDigits, std::size(kPortugueseDigits)};
    else return false;
    return true;
}

const char* Lookup(const ByteLetter* table, size_t count, unsigned char code) {
    for (size_t i = 0; i < count; ++i)
        if (table[i].code == code) return table[i].utf8;
    return nullptr;
}

// The capital of a lowercase accented letter (two UTF-8 bytes, U+00E0..U+00FE); the same letter when it has none.
std::string Capital(const std::string& letter) {
    if (letter.size() == 2 && static_cast<unsigned char>(letter[0]) == 0xC3) {
        const unsigned char second = static_cast<unsigned char>(letter[1]);
        if (second >= 0xA0 && second <= 0xBE && second != 0xB7) return std::string{letter[0], static_cast<char>(second - 0x20)};
    }
    return letter;
}

// One quoted line of a native file, in UTF-8.
bool DecodeLine(const Encoding& enc, const std::string& raw, bool* sentence_start, std::string* out, std::string* error) {
    size_t at = 0;
    if (raw.size() >= 2 && raw[0] == '_') at = 2;
    bool pending = false;
    for (; at < raw.size(); ++at) {
        const unsigned char c = static_cast<unsigned char>(raw[at]);
        const char* mapped = nullptr;
        if (c >= 0x80) mapped = Lookup(enc.bytes, enc.byte_count, c);
        else if (c >= '0' && c <= '9') mapped = Lookup(enc.digits, enc.digit_count, c);
        if (c >= 0x80 || (c >= '0' && c <= '9')) {
            if (!mapped) {
                *error = std::string("unknown subtitle byte 0x") + "0123456789ABCDEF"[c >> 4] + "0123456789ABCDEF"[c & 15] +
                         " in \"" + raw + "\"";
                return false;
            }
            *out += *sentence_start ? Capital(mapped) : std::string(mapped);
            *sentence_start = false;
            pending = false;
            continue;
        }
        if (c < 0x20) {
            *error = "control byte in a subtitle line";
            return false;
        }
        if (std::isalpha(c)) *sentence_start = pending = false;
        else if (c == '.' || c == '!' || c == '?') pending = true;
        else if (c == ' ' && pending) *sentence_start = true, pending = false;
        out->push_back(static_cast<char>(c));
    }
    if (pending) *sentence_start = true;
    return true;
}

std::string Escaped(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

bool Unescaped(const std::string& text, std::string* out, std::string* error) {
    out->clear();
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            out->push_back(text[i]);
            continue;
        }
        if (++i >= text.size() || (text[i] != '\\' && text[i] != 'n' && text[i] != 't')) {
            *error = "bad escape in a subtitle line";
            return false;
        }
        out->push_back(text[i] == 'n' ? '\n' : text[i] == 't' ? '\t' : '\\');
    }
    return true;
}

std::string UpperName(const std::string& path) {
    size_t from = path.find_last_of("\\/");
    from = from == std::string::npos ? 0 : from + 1;
    size_t to = path.find_last_of('.');
    if (to == std::string::npos || to < from) to = path.size();
    std::string name = path.substr(from, to - from);
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return name;
}

const char* const kNativeFiles[][2] = {{"END1H.TXT", "END1"},     {"END2H.TXT", "END2"},     {"SKINTH.TXT", "SKINTRO"},
                                       {"FQUEEN1.TXT", "FQUEEN1"}, {"FQUEEN3.TXT", "FQUEEN3"}, {"FQUEEN4.TXT", "FQUEEN4"},
                                       {"FQUEEN5.TXT", "FQUEEN5"}, {"FQUEEN6.TXT", "FQUEEN6"}, {"FQUEEN7.TXT", "FQUEEN7"},
                                       {"FQUEEN8.TXT", "FQUEEN8"}, {"FQUEEN11.TXT", "FQUEEN11"}, {"FQUEEN14.TXT", "FQUEEN14"}};

}  // namespace

bool HasVideoEncoding(const std::string& language) {
    Encoding enc;
    return FindEncoding(language, &enc);
}

bool DecodeNativeSubtitles(const std::string& language, const std::string& bytes, VideoCues* out, std::string* error) {
    Encoding enc;
    if (!FindEncoding(language, &enc)) {
        *error = "no subtitle encoding for " + language;
        return false;
    }
    out->clear();
    const size_t end = bytes.find('\x03');
    const std::string body = bytes.substr(0, end);
    size_t pos = 0;
    bool open = false, start = true;
    while (pos < body.size()) {
        size_t eol = body.find('\n', pos);
        if (eol == std::string::npos) eol = body.size();
        std::string line = body.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '[') {
            char* stop = nullptr;
            const unsigned long frame = std::strtoul(line.c_str() + 1, &stop, 10);
            if (!stop || *stop != ']' || stop == line.c_str() + 1) {
                *error = "bad subtitle marker: " + line;
                return false;
            }
            out->push_back({static_cast<uint32_t>(frame), std::string()});
            open = true;
            start = true;
            continue;
        }
        if (line[0] != '"' || !open) {
            *error = "unexpected subtitle line: " + line;
            return false;
        }
        line.erase(0, 1);
        if (!line.empty() && line.back() == '"') line.pop_back();
        std::string text;
        if (!DecodeLine(enc, line, &start, &text, error)) return false;
        std::string& cue = out->back().text;
        if (!text.empty() && !cue.empty()) cue.push_back('\n');
        cue += text;
    }
    if (out->empty()) {
        *error = "a subtitle file without cues";
        return false;
    }
    return true;
}

std::string VideoMovieName(const std::string& file) {
    std::string name = UpperName(file);
    for (const auto& pair : kNativeFiles)
        if (name + ".TXT" == pair[0]) return pair[1];
    if (name == "SKINTROL" || name == "SKINTROH") return "SKINTRO";
    if (name == "SKINTL" || name == "SKINTH") return "SKINTRO";
    if (name.size() > 1 && (name.back() == 'H' || name.back() == 'L') && std::isdigit(static_cast<unsigned char>(name[name.size() - 2])))
        name.pop_back();
    return name;
}

bool ExtractVideoSubtitles(const std::filesystem::path& cd_dir, const std::string& language, VideoSubtitles* out, std::string* error) {
    out->clear();
    if (!HasVideoEncoding(language)) return true;
    const std::filesystem::path group = ResolveNoCase(cd_dir, "DATA/GROUP24");
    for (const auto& pair : kNativeFiles) {
        std::string bytes;
        if (!ReadGroupResource(group, pair[0], &bytes, nullptr, error)) return false;
        VideoCues cues;
        if (!DecodeNativeSubtitles(language, bytes, &cues, error)) {
            *error = std::string(pair[0]) + ": " + *error;
            return false;
        }
        (*out)[pair[1]] = std::move(cues);
    }
    return true;
}

std::string FormatVideoPack(const VideoSubtitles& subtitles) {
    std::string out = std::string(kVideoHeader) + "\n";
    for (const auto& [movie, cues] : subtitles) {
        out += "[" + movie + "]\n";
        for (const VideoCue& cue : cues) out += std::to_string(cue.frame) + "\t" + Escaped(cue.text) + "\n";
    }
    return out;
}

bool ParseVideoPack(const std::string& data, VideoSubtitles* out, std::string* error) {
    out->clear();
    size_t pos = 0;
    bool first = true;
    VideoCues* current = nullptr;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = data.substr(pos, eol - pos);
        pos = eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line != kVideoHeader) {
                *error = "not a video subtitle pack";
                return false;
            }
            continue;
        }
        if (line.empty()) continue;
        if (line[0] == '[' && line.back() == ']') {
            current = &(*out)[line.substr(1, line.size() - 2)];
            continue;
        }
        const size_t tab = line.find('\t');
        char* stop = nullptr;
        const unsigned long frame = std::strtoul(line.c_str(), &stop, 10);
        if (!current || tab == std::string::npos || stop != line.c_str() + tab || tab == 0) {
            *error = "bad video subtitle line: " + line;
            return false;
        }
        VideoCue cue;
        cue.frame = static_cast<uint32_t>(frame);
        if (!Unescaped(line.substr(tab + 1), &cue.text, error)) return false;
        if (!current->empty() && current->back().frame > cue.frame) {
            *error = "video subtitle frames out of order: " + line;
            return false;
        }
        current->push_back(std::move(cue));
    }
    if (first) {
        *error = "an empty video subtitle pack";
        return false;
    }
    return true;
}

bool HasEmbeddedVideo(const std::string& language) {
    std::string unused;
    return EmbeddedTranslation(language + ".video.txt", &unused);
}

bool LoadEmbeddedVideo(const std::string& language, VideoSubtitles* out, std::string* error) {
    std::string data;
    if (!EmbeddedTranslation(language + ".video.txt", &data)) {
        *error = "no embedded video subtitles for " + language;
        return false;
    }
    return ParseVideoPack(data, out, error);
}

const std::string& VideoCueAt(const VideoCues& cues, uint64_t frame) {
    static const std::string none;
    const std::string* shown = &none;
    for (const VideoCue& cue : cues) {
        if (cue.frame > frame) break;
        shown = &cue.text;
    }
    return *shown;
}

const std::string& VideoSubtitleSession::Text(uint32_t serial, const VideoCues* cues, uint32_t frame) {
    static const std::string none;
    if (!active_ || serial != serial_) {
        active_ = true;
        wrapped_ = false;
        serial_ = serial;
        last_frame_ = 0;
    }
    if (frame < last_frame_) wrapped_ = true;
    last_frame_ = frame;
    return wrapped_ || !cues || frame == 0 ? none : VideoCueAt(*cues, frame);
}

void VideoSubtitleSession::End() { active_ = false; }

bool VideoSubtitleTrack::Open(bool enabled, const VideoSubtitles& subtitles, const std::string& path, const std::string& audio) {
    Close();
    if (!enabled || path.empty()) return false;
    open_ = true;
    cues_ = FindVideoCues(subtitles, path, audio);
    return cues_ != nullptr && !cues_->empty();
}

const std::string& VideoSubtitleTrack::Frame(uint32_t serial, uint32_t frame) {
    static const std::string none;
    return cues_ ? session_.Text(serial, cues_, frame) : none;
}

void VideoSubtitleTrack::Close() {
    open_ = false;
    cues_ = nullptr;
    session_.End();
}

const VideoCues* FindVideoCues(const VideoSubtitles& subtitles, const std::string& path, const std::string& audio) {
    const std::string movie = VideoMovieName(path);
    auto found = audio.empty() ? subtitles.end() : subtitles.find(movie + "@" + audio);
    if (found == subtitles.end()) found = subtitles.find(movie);
    return found == subtitles.end() ? nullptr : &found->second;
}

std::string VideoAudioVariant(const std::string& voice_language) {
    if (voice_language == "German") return "de";
    return voice_language == "Russian" ? "ru" : std::string();
}

}  // namespace sk
