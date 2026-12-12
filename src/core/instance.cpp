#include "core/instance.h"

#include "core/paths.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace sk {
namespace {

#ifdef _WIN32
constexpr char kGameMutex[] = "Local\\StonekeepRecompiledGame";
#else
// A record lock, not flock(): F_GETLK tells another process it is held without taking it, even for a moment.
int g_lock_fd = -1;

struct flock WholeFile(short type) {
    struct flock lock;
    std::memset(&lock, 0, sizeof lock);
    lock.l_type = type;
    lock.l_whence = SEEK_SET;
    return lock;
}
#endif

}  // namespace

std::filesystem::path GameLockPath() {
#ifdef _WIN32
    return {};
#else
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0] == '/') return std::filesystem::path(runtime) / "stonekeep-recompiled-game.lock";
    return UserDataDir() / "stonekeep-game.lock";
#endif
}

InstanceLock AcquireGameLock(std::string* error) {
#ifdef _WIN32
    HANDLE running = CreateMutexA(nullptr, FALSE, kGameMutex);
    if (!running) {
        if (error) *error = "CreateMutex failed (" + std::to_string(GetLastError()) + ")";
        return InstanceLock::kUnavailable;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(running);
        return InstanceLock::kAlreadyRunning;
    }
    return InstanceLock::kAcquired;  // released by the system when the process ends
#else
    if (g_lock_fd >= 0) return InstanceLock::kAlreadyRunning;  // fcntl would grant this process its own lock again
    const std::filesystem::path path = GameLockPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (error) *error = PathToUtf8(path) + ": " + std::strerror(errno);
        return InstanceLock::kUnavailable;
    }
    struct flock lock = WholeFile(F_WRLCK);
    if (fcntl(fd, F_SETLK, &lock) != 0) {
        const int failure = errno;
        close(fd);
        if (failure == EACCES || failure == EAGAIN) return InstanceLock::kAlreadyRunning;
        if (error) *error = PathToUtf8(path) + ": " + std::strerror(failure);
        return InstanceLock::kUnavailable;
    }
    g_lock_fd = fd;  // stays open: the kernel lets go when the process ends
    return InstanceLock::kAcquired;
#endif
}

bool GameRunning() {
#ifdef _WIN32
    HANDLE mutex = OpenMutexA(SYNCHRONIZE, FALSE, kGameMutex);
    if (!mutex) return false;
    CloseHandle(mutex);
    return true;
#else
    if (g_lock_fd >= 0) return true;  // closing another descriptor of the file would drop this process's own lock
    const int fd = open(GameLockPath().c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    struct flock lock = WholeFile(F_WRLCK);
    const bool held = fcntl(fd, F_GETLK, &lock) == 0 && lock.l_type != F_UNLCK;
    close(fd);
    return held;
#endif
}

}  // namespace sk
