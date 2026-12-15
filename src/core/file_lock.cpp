#include "core/file_lock.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <system_error>
#include <thread>

namespace sk {

FileLock::FileLock(const std::filesystem::path& path, const std::function<void()>& after_open) {
#ifndef _WIN32
    path_ = path;
#endif
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
#ifdef _WIN32
    // A holder that has just closed leaves the file waiting for its deletion, which denies access for a moment.
    constexpr int kAttempts = 50;
    for (int attempt = 1; attempt <= kAttempts; ++attempt) {
        HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        const DWORD error = handle == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (after_open) after_open();
        if (handle != INVALID_HANDLE_VALUE) {
            handle_ = handle;
            state_ = State::kHeld;
            return;
        }
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) {
            state_ = State::kBusy;
            return;
        }
        if (error != ERROR_ACCESS_DENIED) return;
        if (attempt < kAttempts) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
#else
    constexpr int kAttempts = 5;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) return;
        if (after_open) after_open();
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            const bool busy = errno == EWOULDBLOCK;
            close(fd);
            if (busy) state_ = State::kBusy;
            return;
        }
        struct stat on_disk {}, opened {};
        if (stat(path.c_str(), &on_disk) == 0 && fstat(fd, &opened) == 0 && on_disk.st_ino == opened.st_ino &&
            on_disk.st_dev == opened.st_dev) {
            fd_ = fd;
            state_ = State::kHeld;
            return;
        }
        close(fd);
        state_ = State::kBusy;
    }
#endif
}

FileLock::~FileLock() {
    if (state_ != State::kHeld) return;
#ifdef _WIN32
    CloseHandle(static_cast<HANDLE>(handle_));
#else
    unlink(path_.c_str());
    close(fd_);
#endif
}

}  // namespace sk
