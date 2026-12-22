#include "core/save_guard.h"

#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

#include "core/game_version.h"
#include "core/paths.h"

namespace sk {
namespace {
namespace fs = std::filesystem;

constexpr int kSlots = 20;
constexpr uintmax_t kNameFileBytes = 0x100 + 2 * 0x7E4 + 4; // gameinfo.dat: the name, two thumbnails, two words
constexpr uintmax_t kPartyBytes = 15 + 4 * 0x4CF;           // the fixed start of gameinfo.sav

std::string SlotName(int slot) {
    char name[16];
    std::snprintf(name, sizeof name, "game%02d", slot);
    return name;
}

std::error_code FlushPath(const fs::path& path, bool folder) {
#ifdef _WIN32
    if (folder) return {}; // NTFS journals renames and new names in order
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {int(GetLastError()), std::system_category()};
    const DWORD failure = FlushFileBuffers(file) ? 0 : GetLastError();
    CloseHandle(file);
    return {int(failure), std::system_category()};
#else
    const int file = open(path.c_str(), folder ? O_RDONLY | O_DIRECTORY : O_RDONLY);
    if (file < 0) return {errno, std::generic_category()};
    const int failure = fsync(file) == 0 ? 0 : errno;
    close(file);
    const bool unsupported = folder && failure == EINVAL; // some file systems cannot flush a folder
    return {unsupported ? 0 : failure, std::generic_category()};
#endif
}

bool Present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

// The files of a real folder that holds nothing but regular files.
bool ListFiles(const fs::path& folder, std::vector<fs::path>* files) {
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(folder, ec))) return false;
    fs::directory_iterator it(folder, ec);
    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        if (!fs::is_regular_file(it->symlink_status(status))) return false;
        files->push_back(it->path());
    }
    return !ec;
}

class Transaction {
public:
    Transaction(const fs::path& saves, int slot, std::string* error, const SaveGuardOptions& options)
        : saves_(saves), error_(error), options_(options) {
        if (saves.empty() || !saves.is_absolute() || slot < 0 || slot >= kSlots) {
            Report("not a save slot");
            return;
        }
        slot_ = ResolveNoCase(saves, "savegame/" + SlotName(slot));
        work_ = PendingSave(saves, slot);
        old_ = saves / "pending" / (SlotName(slot) + ".old");
        marker_ = saves / "pending" / (SlotName(slot) + ".complete");
        valid_ = true;
    }

    bool Unsettled() const { return valid_ && (Present(work_) || Present(old_) || Present(marker_)); }

    bool Recover() {
        if (!valid_) return false;
        if (Present(marker_)) {
            if (Present(work_)) {
                if (Present(slot_) && !(Discard(old_) && Rename(slot_, old_))) return false;
                if (!Rename(work_, slot_)) return false;
            } else if (!Present(slot_) && Present(old_) && !Rename(old_, slot_)) {
                return false;
            }
            if (!FlushFolders() || !Remove(marker_)) return false;
        }
        const bool settled = !Present(old_) || (Present(slot_) ? Discard(old_) : Rename(old_, slot_));
        return Discard(work_) && settled;
    }

    bool Begin() {
        if (!Recover()) return false;
        std::vector<fs::path> files;
        if (Present(slot_) && !ListFiles(slot_, &files)) return Report("the slot holds something that is not a save file: " + PathToUtf8(slot_));
        return CreateFolders(slot_.parent_path()) && CreateFolders(work_);
    }

    bool Finish(bool written) {
        if (!valid_) return false;
        if (!written) Report("the game could not write every file");
        if (!written || !Whole() || !FlushWork() || !Mark()) {
            Abandon();
            return false;
        }
        const bool earlier = Present(slot_);
        if (earlier && !Rename(slot_, old_)) {
            Abandon();
            return false;
        }
        if (!Rename(work_, slot_)) {
            if (Remove(marker_) && (!earlier || Rename(old_, slot_))) Abandon();
            return false;
        }
        if (FlushFolders() && Remove(marker_)) Discard(old_);
        return true;
    }

private:
    bool Report(const std::string& text) {
        if (error_ && error_->empty()) *error_ = text;
        return false;
    }

    template <class Operation>
    bool Try(const char* name, const fs::path& path, Operation&& operation) {
        std::error_code ec;
        for (int attempt = 0; attempt < options_.attempts; ++attempt) {
            if (attempt && options_.pause_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(options_.pause_ms));
            ec = options_.fault ? options_.fault(name, path) : std::error_code();
            if (!ec) ec = operation();
            if (!ec) return true;
        }
        return Report(std::string("cannot ") + name + " " + PathToUtf8(path) + ": " + ec.message());
    }

    bool CreateFolders(const fs::path& folder) {
        return Try("create", folder, [&] {
            std::error_code ec;
            fs::create_directories(folder, ec);
            return ec;
        });
    }

    bool Flush(const fs::path& path, bool folder) {
        return Try("flush", path, [&] { return FlushPath(path, folder); });
    }

    bool FlushFolders() { return Flush(slot_.parent_path(), true) && Flush(marker_.parent_path(), true); }

    bool Rename(const fs::path& from, const fs::path& to) {
        return Try("rename", from, [&] {
            std::error_code ec;
            fs::rename(from, to, ec);
            return ec;
        });
    }

    bool Remove(const fs::path& path) {
        return Try("remove", path, [&] {
            std::error_code ec;
            fs::remove(path, ec);
            std::error_code ignored;
            if (ec) fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, ignored);
            return ec;
        });
    }

    bool Discard(const fs::path& folder) {
        if (!Present(folder)) return true;
        std::vector<fs::path> files;
        if (!IsSafeRemovalTarget(folder, saves_) || !ListFiles(folder, &files))
            return Report("holds something that is not a save file: " + PathToUtf8(folder));
        for (const fs::path& file : files)
            if (!Remove(file)) return false;
        return Remove(folder);
    }

    void Abandon() {
        if (!Present(marker_) || Remove(marker_)) Discard(work_);
    }

    bool Whole() {
        const fs::path name = ResolveNoCase(work_, "gameinfo.dat"), party = ResolveNoCase(work_, "gameinfo.sav");
        std::error_code ec;
        if (!fs::is_regular_file(name, ec) || fs::file_size(name, ec) != kNameFileBytes || ec) return Report("gameinfo.dat is incomplete");
        if (!fs::is_regular_file(party, ec) || fs::file_size(party, ec) < kPartyBytes || ec) return Report("gameinfo.sav is incomplete");
        std::ifstream in(party, std::ios::binary);
        std::array<char, 2> type{};
        in.read(type.data(), std::streamsize(type.size()));
        return (in && type[0] == 1 && type[1] == 0) || Report("gameinfo.sav is not a saved game");
    }

    bool FlushWork() {
        std::vector<fs::path> files;
        if (!ListFiles(work_, &files)) return Report("cannot list " + PathToUtf8(work_));
        for (const fs::path& file : files)
            if (!Flush(file, false)) return false;
        return Flush(work_, true);
    }

    bool Mark() {
        return Try("create", marker_, [&] {
            std::ofstream out(marker_, std::ios::binary | std::ios::trunc);
            out.close();
            return out ? std::error_code() : std::make_error_code(std::errc::io_error);
        }) && Flush(marker_, false) && Flush(marker_.parent_path(), true);
    }

    fs::path saves_, slot_, work_, old_, marker_;
    std::string* error_;
    const SaveGuardOptions& options_;
    bool valid_ = false;
};

}

fs::path PendingSave(const fs::path& saves, int slot) { return saves / "pending" / SlotName(slot); }

bool MapPendingSave(const fs::path& saves, int slot, const std::string& relative, std::string* out) {
    const std::string folder = "savegame\\" + SlotName(slot);
    if (relative.size() < folder.size()) return false;
    for (size_t i = 0; i < folder.size(); ++i) {
        const char c = relative[i] == '/' ? '\\' : char(std::tolower(static_cast<unsigned char>(relative[i])));
        if (c != folder[i]) return false;
    }
    fs::path path = PendingSave(saves, slot);
    if (relative.size() > folder.size()) {
        const std::string leaf = relative.substr(folder.size() + 1);
        if ((relative[folder.size()] != '\\' && relative[folder.size()] != '/') || leaf.find_first_of("\\/") != std::string::npos || leaf == "..")
            return false;
        path = ResolveNoCase(path, leaf);
    }
    *out = PathToUtf8(path);
    return true;
}

bool BeginSave(const fs::path& saves, int slot, std::string* error, const SaveGuardOptions& options) {
    return Transaction(saves, slot, error, options).Begin();
}

bool FinishSave(const fs::path& saves, int slot, bool written, std::string* error, const SaveGuardOptions& options) {
    return Transaction(saves, slot, error, options).Finish(written);
}

bool BeginSlotSave(const fs::path& saves, int slot, unsigned failed_operations, SlotSave* save, std::string* error, const SaveGuardOptions& options) {
    *save = SlotSave();
    if (!BeginSave(saves, slot, error, options)) return false;
    save->slot = slot;
    save->failures_at_start = failed_operations;
    return true;
}

bool FinishSlotSave(const fs::path& saves, int slot, SlotSave* save, bool written, unsigned failed_operations, std::string* error,
                    const SaveGuardOptions& options) {
    const bool begun = save->slot >= 0 && save->slot == slot;
    save->failures = failed_operations - save->failures_at_start;
    save->slot = -1;
    if (!begun) {
        if (error && error->empty()) *error = "no save of this slot was begun";
        return false;
    }
    return FinishSave(saves, slot, written && !save->failures, error, options);
}

int RecoverSaves(const fs::path& saves, std::string* error, const SaveGuardOptions& options) {
    int settled = 0;
    if (saves.empty() || !Present(saves / "pending")) return 0;
    for (int slot = 0; slot < kSlots; ++slot) {
        Transaction transaction(saves, slot, error, options);
        if (transaction.Unsettled() && transaction.Recover()) ++settled;
    }
    return settled;
}

}
