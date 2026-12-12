// One game session at a time: a named mutex on Windows, a record-locked file on Linux. The launcher asks whether one is
// running; the game holds the lock until the process ends.
#pragma once

#include <filesystem>
#include <string>

namespace sk {

enum class InstanceLock { kAcquired, kAlreadyRunning, kUnavailable };

// Linux: the lock file, in $XDG_RUNTIME_DIR, else the user's folder.
std::filesystem::path GameLockPath();

// Held until the process ends. kUnavailable leaves the session unguarded (the lock could not be made).
InstanceLock AcquireGameLock(std::string* error = nullptr);

bool GameRunning();

}  // namespace sk
