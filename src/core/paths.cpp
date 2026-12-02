#include "core/paths.h"

#include <cctype>

#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#else
#include <cstdlib>
#include <unistd.h>
#endif

namespace sk {
namespace {

std::wstring Utf8ToWide(const std::string& text) {
#ifdef _WIN32
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, out.data(), n);
    return out;
#else
    return std::wstring(text.begin(), text.end());
#endif
}

std::string WideToUtf8(const std::wstring& text) {
#ifdef _WIN32
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
#else
    return std::string(text.begin(), text.end());
#endif
}

}

std::filesystem::path ExecutablePath() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n == 0) return {};
    buffer.resize(n);
    return std::filesystem::path(buffer);
#else
    std::string buffer(4096, '\0');
    ssize_t n = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (n <= 0) return {};
    buffer.resize(static_cast<size_t>(n));
    return std::filesystem::path(buffer);
#endif
}

std::filesystem::path ExecutableDir() {
    std::filesystem::path path = ExecutablePath();
    return path.empty() ? std::filesystem::current_path() : path.parent_path();
}

std::filesystem::path UserDataDir() {
#ifdef _WIN32
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
        std::filesystem::path path(known);
        CoTaskMemFree(known);
        return path / L"Stonekeep Recompiled";
    }
    return ExecutableDir() / L"user";
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg && *xdg) return std::filesystem::path(xdg) / "stonekeep-recompiled";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home && *home ? home : ".") / ".local/share/stonekeep-recompiled";
#endif
}

std::filesystem::path LogsDir() { return UserDataDir() / "logs"; }
std::filesystem::path SettingsPath() { return UserDataDir() / "settings.ini"; }
std::filesystem::path InstallDir() { return UserDataDir() / "install"; }

std::filesystem::path InstallDirFor(const std::string& version_id) {
    if (version_id.empty() || version_id == "gog-en") return InstallDir();
    std::string name = "install-";
    for (char c : version_id) name += std::isalnum(static_cast<unsigned char>(c)) || c == '-' ? c : '_';
    return UserDataDir() / name;
}
std::filesystem::path StagingRoot() { return UserDataDir() / "staging"; }

std::string PathToUtf8(const std::filesystem::path& path) {
    return WideToUtf8(path.wstring());
}

std::filesystem::path PathFromUtf8(const std::string& text) {
    return std::filesystem::path(Utf8ToWide(text));
}

std::filesystem::path Absolute(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path result = std::filesystem::absolute(path, ec);
    return ec ? path : result.lexically_normal();
}

bool EnsureDirectory(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) return true;
    if (std::filesystem::create_directories(path, ec)) return true;
    if (error) *error = ec ? ec.message() : "cannot create directory: " + PathToUtf8(path);
    return false;
}

bool IsPathInside(const std::filesystem::path& child, const std::filesystem::path& parent) {
    if (child.empty() || parent.empty()) return false;
    std::error_code ec;
    std::filesystem::path c = std::filesystem::weakly_canonical(Absolute(child), ec);
    if (ec) return false;
    std::filesystem::path p = std::filesystem::weakly_canonical(Absolute(parent), ec);
    if (ec) return false;
    auto ci = c.begin();
    auto pi = p.begin();
    for (; pi != p.end(); ++pi, ++ci) {
        if (ci == c.end() || *ci != *pi) return false;
    }
    return ci != c.end();
}

bool IsSafeRemovalTarget(const std::filesystem::path& path, const std::filesystem::path& allowed_root) {
    if (path.empty() || allowed_root.empty()) return false;
    std::error_code ec;
    std::filesystem::path c = std::filesystem::weakly_canonical(Absolute(path), ec);
    if (ec) return false;
    std::filesystem::path r = std::filesystem::weakly_canonical(Absolute(allowed_root), ec);
    if (ec) return false;
    if (c == r) return false;
    if (c == c.root_path() || r == r.root_path()) return false;
    return IsPathInside(c, r);
}

}
