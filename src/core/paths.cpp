#include "core/paths.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace sk {
namespace {

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}
#endif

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

namespace {

bool EndsWith(const std::filesystem::path& path, const char* name) {
    std::string leaf = PathToUtf8(path.filename());
    return leaf == name;
}

// <repo>/build/stage, <repo>/build/cmake/<toolchain> and <repo>/build/cmake/<toolchain>/bin.
std::filesystem::path RepositoryOf(const std::filesystem::path& exe_dir) {
    const std::filesystem::path parent = exe_dir.parent_path();
    if (EndsWith(exe_dir, "stage") && EndsWith(parent, "build")) return parent.parent_path();
    for (const std::filesystem::path& toolchain : {exe_dir, parent}) {
        const std::filesystem::path cmake = toolchain.parent_path();
        if (!toolchain.empty() && EndsWith(cmake, "cmake") && EndsWith(cmake.parent_path(), "build") &&
            (toolchain == exe_dir || EndsWith(exe_dir, "bin")))
            return cmake.parent_path().parent_path();
    }
    return {};
}

std::filesystem::path PortableRootOf(const LayoutInput& input, LayoutMode* mode) {
    *mode = LayoutMode::kPortable;
    if (!input.portable_dir.empty()) return PathFromUtf8(input.portable_dir);
    if (!input.linux || input.appimage.empty()) return input.exe_dir;
    const auto writable = [&](const std::filesystem::path& dir) { return !input.writable || input.writable(dir); };
    const std::filesystem::path beside = PathFromUtf8(input.appimage).parent_path();
    if (writable(beside)) return beside;
    *mode = LayoutMode::kUserData;
    const std::filesystem::path base = !input.xdg_data_home.empty()
        ? PathFromUtf8(input.xdg_data_home)
        : std::filesystem::path(input.home.empty() ? "." : PathFromUtf8(input.home)) / ".local" / "share";
    return base / "stonekeep-recompiled";
}

std::filesystem::path Chosen(const std::string& given, const std::filesystem::path& fallback) {
    return given.empty() ? fallback : Absolute(PathFromUtf8(given));
}

std::mutex g_layout_mutex;
const Layout* g_layout_override = nullptr;

}

Layout ResolveLayout(const LayoutInput& input) {
    Layout layout;
    const std::filesystem::path exe_dir = Absolute(input.exe_dir);
    const std::filesystem::path repository = input.portable_dir.empty() ? RepositoryOf(exe_dir) : std::filesystem::path();
    std::filesystem::path logs;
    if (!repository.empty()) {
        layout.mode = LayoutMode::kDevelopment;
        layout.root = repository;
        logs = repository / "build" / "logs";
        layout.build_logs_dir = logs / "build";
    } else {
        LayoutInput absolute = input;
        absolute.exe_dir = exe_dir;
        layout.root = Absolute(PortableRootOf(absolute, &layout.mode));
        logs = layout.root / "logs";
    }
    layout.game_dir = layout.root / "game";
    layout.prepared_dir = Chosen(input.game_dir, layout.game_dir / "prepared");
    layout.user_dir = Chosen(input.user_dir, layout.root / "user");
    layout.logs_dir = Chosen(input.logs_dir, logs);
    layout.settings_file = layout.user_dir / "stonekeep.ini";
    layout.config_dir = layout.user_dir / "config";
    layout.saves_dir = layout.user_dir / "saves";
    layout.cache_dir = layout.user_dir / "cache";
    return layout;
}

LayoutInput LayoutInputFromEnvironment() {
    const auto get = [](const char* name) {
        const char* value = std::getenv(name);
        return std::string(value ? value : "");
    };
    LayoutInput input;
    input.exe_dir = ExecutableDir();
    input.portable_dir = get("STONEKEEP_PORTABLE_DIR");
    input.user_dir = get("STONEKEEP_USER_DIR");
    input.logs_dir = get("STONEKEEP_LOGS_DIR");
    input.game_dir = get("STONEKEEP_GAME_DIR");
#ifndef _WIN32
    input.linux = true;
    input.appimage = get("APPIMAGE");
    input.xdg_data_home = get("XDG_DATA_HOME");
    input.home = get("HOME");
    input.writable = [](const std::filesystem::path& dir) { return access(dir.c_str(), W_OK | X_OK) == 0; };
#endif
    return input;
}

const Layout& CurrentLayout() {
    std::lock_guard<std::mutex> lock(g_layout_mutex);
    if (g_layout_override) return *g_layout_override;
    static const Layout resolved = ResolveLayout(LayoutInputFromEnvironment());
    return resolved;
}

void SetLayoutForTesting(const Layout* layout) {
    std::lock_guard<std::mutex> lock(g_layout_mutex);
    g_layout_override = layout;
}

std::filesystem::path UserDataDir() { return CurrentLayout().user_dir; }
std::filesystem::path LogsDir() { return CurrentLayout().logs_dir; }
std::filesystem::path SettingsPath() { return CurrentLayout().settings_file; }
std::filesystem::path PreparedDir() { return CurrentLayout().prepared_dir; }
std::filesystem::path InstallDir() { return InstallDirFor("gog-en"); }
std::filesystem::path StagingRoot() { return CurrentLayout().cache_dir / "staging"; }

std::string EditionFolder(const std::string& version_id) {
    if (version_id.empty()) return "gog-en";
    std::string name;
    for (char c : version_id) name += std::isalnum(static_cast<unsigned char>(c)) || c == '-' ? c : '_';
    return name;
}

std::filesystem::path InstallDirFor(const std::string& version_id) {
    return CurrentLayout().prepared_dir / EditionFolder(version_id);
}
std::filesystem::path GameConfigDirFor(const std::string& version_id) {
    return CurrentLayout().config_dir / EditionFolder(version_id);
}
std::filesystem::path SavesDirFor(const std::string& version_id) {
    return CurrentLayout().saves_dir / EditionFolder(version_id);
}
std::filesystem::path SessionDirFor(const std::string& version_id) {
    return CurrentLayout().cache_dir / EditionFolder(version_id);
}

std::string PathToUtf8(const std::filesystem::path& path) {
#ifdef _WIN32
    return WideToUtf8(path.wstring());
#else
    return path.string();
#endif
}

std::filesystem::path PathFromUtf8(const std::string& text) {
#ifdef _WIN32
    return std::filesystem::path(Utf8ToWide(text));
#else
    return std::filesystem::path(text);
#endif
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

bool HasLinkComponent(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path current;
    for (const auto& part : path) {
        current /= part;
        if (current == current.root_path()) continue;
        const auto status = std::filesystem::symlink_status(current, ec);
        if (ec == std::errc::no_such_file_or_directory || status.type() == std::filesystem::file_type::not_found) continue;
        if (ec || std::filesystem::is_symlink(status)) return true;
#ifdef _WIN32
        const DWORD attr = GetFileAttributesW(current.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    }
    return false;
}

bool SafeMediaName(const std::string& name) {
    if (name.empty() || name.size() > 255 || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("/\\:*?\"<>|") != std::string::npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; })) return false;
    std::string stem = name.substr(0, name.find_first_of(" ."));
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (stem == "con" || stem == "aux" || stem == "prn" || stem == "nul" || stem == "conin$" || stem == "conout$") return false;
    return !(stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && std::isdigit(static_cast<unsigned char>(stem[3])));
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
