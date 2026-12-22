// Which of the game's files are the game's and which are the player's, and where the player's are kept.
//
// SK.EXE opens everything by a DOS path under its root, the prepared edition folder (game\prepared\<edition>). It writes
// only these, and they are redirected out of that folder (dos32_map_path, runtime/main.cpp):
//   CONFIG                      the game's own configuration: user\config\<edition>\CONFIG
//   savegame\gameNN\*           the twenty save slots (gameinfo.sav, gameinfo.dat, bmap.dat, imptext.txt, inven.txt,
//                               notes.dat, runes.dat, levelNN.SAV): user\saves\<edition>\savegame\gameNN\*
//   savegame\* (the rest)       the session's work files, written again when a game starts or a floor is entered
//                               (bmap.dat, imptext.txt, inven.txt, notes.dat, runes.dat, *.SAV, voiceshd):
//                               user\cache\<edition>\savegame\*
// Everything else is original and stays where the installer prepared it. Editions never share a folder.
#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>

namespace sk {

enum class FileClass { kOriginal, kConfig, kPersistent, kSession };

struct SaveRoots {
    std::filesystem::path game;        // the prepared edition folder: what dos32 calls drive C:
    std::filesystem::path config_dir;  // holds CONFIG
    std::filesystem::path saves_dir;   // holds savegame\gameNN
    std::filesystem::path session_dir; // holds savegame\*
    // savegame\voiceshd caches VOICES' index; when the game is given another language's VOICES (its offsets differ), the
    // cache is kept under this name instead and never taken from the game folder.
    std::string voices_index;
};

// The same order as dos32_path_op.
enum class PathOp { kRead, kWrite, kCreate, kMkdir, kDelete, kFind, kRenameFrom };

// `relative` is a path under the game folder, either separator, any case, a leading separator allowed.
FileClass ClassifyGameFile(const std::string& relative);

// What the game does in its own folder as it starts, none of which changes a file of the release: it makes DATA and PATCH, and on
// its first run there (0x4214F9) leaves an empty marker named after `program` (SK_V12.EXE) and deletes files that are not there.
bool IsStartWrite(const std::filesystem::path& game, const std::string& program, const std::string& relative, PathOp op);

enum class OwnWrite { kNone, kStartHousekeeping, kFirstRunMarker, kUnexpected };
// What a path dos32 did not redirect means for the game's own folder.
OwnWrite ClassifyOwnWrite(const std::filesystem::path& game, const std::string& program, const std::string& relative, PathOp op);

// The path under the game folder when `host_path` is inside `game`; empty otherwise.
std::string RelativeToGame(const std::filesystem::path& game, const std::string& host_path);

// Where a file of that class is kept: empty for the original ones.
std::filesystem::path StorageFor(const SaveRoots& roots, const std::string& relative);

// What dos32 uses for a path it built. Returns false for the path as it is (an original file, or one the player has not
// written yet and the game folder holds); otherwise `out` is the path to use. Makes the folders a write needs, and
// copies a file the game opens for writing from the game folder when it has no copy of its own yet. A player's file whose
// folder cannot be made still gets its own path, so the game's open fails and `error` says why: it is never written in
// the game folder instead.
bool MapGamePath(const SaveRoots& roots, const std::string& host_path, PathOp op, std::string* out, std::string* error);

// Failures of one session already written to the log: only the first ones of each kind are, the rest would repeat them.
struct RedirectLog {
    static constexpr int kMostReports = 8;
    std::atomic<int> failures{0};
    std::atomic<int> too_long{0};
};

// What dos32 gets back for a mapped path in its buffer of `size` bytes (at least 1). A path that does not fit is never cut:
// a read or a search is left to the game folder (null), and anything that changes a file gets an empty path, which fails.
// `too_long` is set when the path did not fit.
const char* FitDosPath(PathOp op, const std::string& mapped, char* buf, size_t size, bool* too_long);

struct DosPath {
    const char* path = nullptr; // for dos32_map_path: null leaves the path as it is
    bool redirected = false;    // the player's files hold it, whether or not it fitted the buffer
};

// dos32_map_path: `pending_slot` is the slot being saved (-1 for none), whose files go beside it until the save is whole.
// Failures of the redirect are written to the log, up to RedirectLog::kMostReports of each kind.
DosPath MapDosPath(const SaveRoots& roots, int pending_slot, const char* path, PathOp op, char* buf, size_t size, RedirectLog* log);

}
