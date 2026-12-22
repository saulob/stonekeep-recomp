#include "core/save_vfs.h"

#include <cctype>
#include <cstring>
#include <system_error>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/storage_diagnostics.h"

namespace sk {
namespace {

std::string Normalize(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '/') c = '\\';
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string TrimSeparators(const std::string& text) {
    size_t begin = 0;
    while (begin < text.size() && text[begin] == '\\') ++begin;
    size_t end = text.size();
    while (end > begin && text[end - 1] == '\\') --end;
    return text.substr(begin, end - begin);
}

bool IsSlotFolder(const std::string& name) {
    return name.size() == 6 && name.compare(0, 4, "game") == 0 && std::isdigit(static_cast<unsigned char>(name[4])) &&
           std::isdigit(static_cast<unsigned char>(name[5]));
}

// SK.EXE opens testfp0.dat, testfp1.dat... at start (0x421228) to learn how many files it may hold open, then removes them.
bool IsHandleProbe(const std::string& path) {
    if (path.size() < 11 || path.compare(0, 6, "testfp") != 0 || path.compare(path.size() - 4, 4, ".dat") != 0) return false;
    for (size_t i = 6; i + 4 < path.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(path[i]))) return false;
    return true;
}

bool Exists(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

bool MakeParents(const std::filesystem::path& file, std::string* error) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec && !std::filesystem::is_directory(file.parent_path())) {
        if (error) *error = "cannot create " + PathToUtf8(file.parent_path()) + ": " + ec.message();
        return false;
    }
    return true;
}

// The folder a directory search looks in: the path without its pattern.
std::filesystem::path SearchFolder(const std::filesystem::path& path) {
    const std::string leaf = PathToUtf8(path.filename());
    return leaf.find_first_of("*?") == std::string::npos ? path : path.parent_path();
}

}

FileClass ClassifyGameFile(const std::string& relative) {
    const std::string path = TrimSeparators(Normalize(relative));
    if (path == "config") return FileClass::kConfig;
    if (path == "savegame" || IsHandleProbe(path)) return FileClass::kSession;
    if (path.compare(0, 9, "savegame\\") != 0) return FileClass::kOriginal;
    const std::string rest = path.substr(9);
    const size_t slash = rest.find('\\');
    return IsSlotFolder(rest.substr(0, slash)) ? FileClass::kPersistent : FileClass::kSession;
}

bool IsStartWrite(const std::filesystem::path& game, const std::string& program, const std::string& relative, PathOp op) {
    const std::string path = TrimSeparators(Normalize(relative));
    if (path.empty() || path.find('\\') != std::string::npos) return false;
    if (op == PathOp::kDelete) return !Exists(ResolveNoCase(game, path));
    if (op == PathOp::kMkdir) return path == "data" || path == "patch";
    std::string marker = Normalize(program);
    marker = marker.substr(marker.find_last_of('\\') + 1);
    return (op == PathOp::kCreate || op == PathOp::kWrite) && path == marker.substr(0, marker.rfind('.')) + ".dat";
}

OwnWrite ClassifyOwnWrite(const std::filesystem::path& game, const std::string& program, const std::string& relative, PathOp op) {
    if (relative.empty() || op == PathOp::kRead || op == PathOp::kFind || op == PathOp::kRenameFrom) return OwnWrite::kNone;
    if (!IsStartWrite(game, program, relative, op)) return OwnWrite::kUnexpected;
    return op == PathOp::kCreate || op == PathOp::kWrite ? OwnWrite::kFirstRunMarker : OwnWrite::kStartHousekeeping;
}

std::string RelativeToGame(const std::filesystem::path& game, const std::string& host_path) {
    const std::string root = TrimSeparators(Normalize(PathToUtf8(game)));
    const std::string path = Normalize(host_path);
    const size_t start = path.find_first_not_of('\\');
    if (root.empty() || start == std::string::npos || path.compare(start, root.size(), root) != 0) return {};
    const size_t end = start + root.size();
    if (end < path.size() && path[end] != '\\') return {};
    std::string tail = host_path.substr(end);
    for (char& c : tail)
        if (c == '/') c = '\\';
    return TrimSeparators(tail);
}

// A relative DOS path as a native one.
std::filesystem::path ToPath(const std::string& relative) {
    std::filesystem::path out;
    size_t begin = 0;
    const std::string path = TrimSeparators(relative);
    while (begin <= path.size()) {
        size_t end = path.find_first_of("\\/", begin);
        if (end == std::string::npos) end = path.size();
        if (end > begin) out /= PathFromUtf8(path.substr(begin, end - begin));
        begin = end + 1;
    }
    return out;
}

bool IsVoicesIndex(const SaveRoots& roots, const std::string& relative) {
    return !roots.voices_index.empty() && TrimSeparators(Normalize(relative)) == "savegame\\voiceshd";
}

std::filesystem::path StorageFor(const SaveRoots& roots, const std::string& relative) {
    if (IsVoicesIndex(roots, relative)) return roots.session_dir / "savegame" / PathFromUtf8(roots.voices_index);
    switch (ClassifyGameFile(relative)) {
    case FileClass::kConfig:
        return roots.config_dir / "CONFIG";
    case FileClass::kPersistent:
        return roots.saves_dir / ToPath(relative);
    case FileClass::kSession:
        return roots.session_dir / ToPath(relative);
    case FileClass::kOriginal:
        break;
    }
    return {};
}

bool MapGamePath(const SaveRoots& roots, const std::string& host_path, PathOp op, std::string* out, std::string* error) {
    const std::string relative = RelativeToGame(roots.game, host_path);
    if (relative.empty()) return false;
    const std::filesystem::path target = StorageFor(roots, relative);
    if (target.empty()) return false;
    const std::filesystem::path original = roots.game / ToPath(relative);
    switch (op) {
    case PathOp::kRead:
    case PathOp::kRenameFrom:
        if (!Exists(target) && !IsVoicesIndex(roots, relative)) return false;
        break;
    case PathOp::kFind:
        if (!Exists(SearchFolder(target)) && !IsVoicesIndex(roots, relative)) return false;
        break;
    case PathOp::kWrite:
        if (!Exists(target) && Exists(original) && !IsVoicesIndex(roots, relative) && MakeParents(target, error)) {
            std::error_code ec;
            std::filesystem::copy_file(original, target, std::filesystem::copy_options::none, ec);
            if (ec && error) *error = "cannot copy " + PathToUtf8(original) + ": " + ec.message();
        }
        break;
    case PathOp::kCreate:
    case PathOp::kMkdir:
        MakeParents(target, error); // when it fails, the open of `target` fails: never the original folder instead
        break;
    case PathOp::kDelete:
        break;
    }
    *out = PathToUtf8(target);
    return true;
}

const char* FitDosPath(PathOp op, const std::string& mapped, char* buf, size_t size, bool* too_long) {
    const bool fits = mapped.size() < size;
    if (too_long) *too_long = !fits;
    if (!fits && (op == PathOp::kRead || op == PathOp::kFind)) return nullptr;
    if (!fits) {
        buf[0] = 0;
        return buf;
    }
    std::memcpy(buf, mapped.c_str(), mapped.size() + 1);
    return buf;
}

DosPath MapDosPath(const SaveRoots& roots, int pending_slot, const char* path, PathOp op, char* buf, size_t size, RedirectLog* log) {
    std::string mapped, error;
    const bool redirected =
        (pending_slot >= 0 && MapPendingSave(roots.saves_dir, pending_slot, RelativeToGame(roots.game, path), &mapped)) ||
        MapGamePath(roots, path, op, &mapped, &error);
    if (!error.empty() && log->failures.fetch_add(1) < RedirectLog::kMostReports) ReportStorageFailure("the player's files", error);
    if (!redirected) return {};
    bool too_long = false;
    const char* fitted = FitDosPath(op, mapped, buf, size, &too_long);
    if (too_long && log->too_long.fetch_add(1) < RedirectLog::kMostReports)
        ReportStorageFailure("the player's files", "path longer than the DOS layer accepts: " + mapped);
    return {fitted, true};
}

}
