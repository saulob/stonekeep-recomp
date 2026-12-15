// The subtitles of the movies: the French and Portuguese releases carry them as text files in GROUP24 (FQUEENn.TXT,
// END1H/END2H.TXT, SKINTH.TXT) that their own executables draw; the executable every release runs here (1.2) reads none, and
// the English and German releases have none. Each language is embedded as assets/translations/<language>.video.txt, so any
// release shows the game text language's subtitles. fr and pt-BR are the releases' own texts; en and de are transcribed from
// the English audio and the German dub. Only the German release's movies have other speech, so a pack may hold a second
// timing under `<movie>@de` that is used when the release's voices are German.
//
// A native file is `[frame]` followed by one or two quoted lines (a leading `_X` names the speaker's colour), an empty
// `""` clears, and a final 0x03. A frame is one frame the movie player presents (runtime/movie_clock.h).
// The text bytes are the release's own: accents sit in high bytes and, in some lines, in the digits that replace them.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sk {

constexpr char kVideoHeader[] = "# Stonekeep Recompiled video subtitles 1";

struct VideoCue {
    uint32_t frame = 0;
    std::string text;  // UTF-8, lines joined by \n; empty clears the subtitle
};
using VideoCues = std::vector<VideoCue>;
using VideoSubtitles = std::map<std::string, VideoCues>;  // by movie name: END1, END2, SKINTRO, FQUEEN1, ...

bool HasVideoEncoding(const std::string& language);
// One native file's text. A byte or digit the language's table does not know is an error, never a guess.
bool DecodeNativeSubtitles(const std::string& language, const std::string& bytes, VideoCues* out, std::string* error);
// The timing variant of a release's voices: "de" for German, "ru" for Russian, empty for the English audio of the others.
std::string VideoAudioVariant(const std::string& voice_language);
// The movie name a native file or a MOVIES file belongs to: END1H.TXT and END1L.MVE are END1, SKINTH.TXT is SKINTRO.
std::string VideoMovieName(const std::string& file);

bool ExtractVideoSubtitles(const std::filesystem::path& cd_dir, const std::string& language, VideoSubtitles* out, std::string* error);
std::string FormatVideoPack(const VideoSubtitles& subtitles);
bool ParseVideoPack(const std::string& data, VideoSubtitles* out, std::string* error);
bool HasEmbeddedVideo(const std::string& language);
bool LoadEmbeddedVideo(const std::string& language, VideoSubtitles* out, std::string* error);

// The text showing at `frame` (empty for none).
const std::string& VideoCueAt(const VideoCues& cues, uint64_t frame);

// One movie's subtitles as the player presents it: `serial` names the movie (a new one starts over) and `frame` is the
// last frame the player presented. A frame lower than one already shown means the player wrapped after the last frame:
// nothing shows until the next movie. End() is the movie ending or being skipped, or the option being Off.
class VideoSubtitleSession {
public:
    const std::string& Text(uint32_t serial, const VideoCues* cues, uint32_t frame);
    void End();

private:
    bool active_ = false, wrapped_ = false;
    uint32_t serial_ = 0, last_frame_ = 0;
};

// The movie the player opened and the cues it shows: the game opens its MVE before it starts the player, so the open,
// not the first presented frame, begins the movie's session. Open() replaces the previous movie even when it has no cues.
class VideoSubtitleTrack {
public:
    bool Open(bool enabled, const VideoSubtitles& subtitles, const std::string& path, const std::string& audio = std::string());
    const std::string& Frame(uint32_t serial, uint32_t frame);
    void Close();

    const VideoCues* cues() const { return cues_; }
    bool open() const { return open_; }

private:
    bool open_ = false;
    const VideoCues* cues_ = nullptr;
    VideoSubtitleSession session_;
};
// The movie's cues for a path the game opens ("MOVIES\END1H.MVE"), the `audio` variant first; nullptr when it has none.
const VideoCues* FindVideoCues(const VideoSubtitles& subtitles, const std::string& path, const std::string& audio = std::string());

}  // namespace sk
