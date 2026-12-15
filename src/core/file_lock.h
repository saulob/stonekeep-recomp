#pragma once

#include <filesystem>
#include <functional>

namespace sk {

// An exclusive lock between processes on a file that is removed when the lock is released; the system lets go of it
// when the process ends, however it ends. Windows: a handle opened without sharing and deleted on close. Linux: flock
// on a file the holder unlinks before it closes, and a lock counts only while the path still names the locked file.
class FileLock {
public:
    enum class State { kHeld, kBusy, kUnavailable };

    // after_open runs between opening the file and locking it; only tests set it.
    explicit FileLock(const std::filesystem::path& path, const std::function<void()>& after_open = {});
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

    bool held() const { return state_ == State::kHeld; }
    bool busy() const { return state_ == State::kBusy; }

private:
    State state_ = State::kUnavailable;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    std::filesystem::path path_;
    int fd_ = -1;
#endif
};

}  // namespace sk
