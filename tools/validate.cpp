#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#include "core/game_version.h"
#include "core/install.h"
#include "core/paths.h"

namespace {

std::vector<std::string> Arguments(int argc, char** argv) {
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    if (!wide) return out;
    for (int i = 0; i < count; ++i) {
        int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string value(size > 1 ? static_cast<size_t>(size - 1) : 0, '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, value.data(), size, nullptr, nullptr);
        out.push_back(std::move(value));
    }
    LocalFree(wide);
    return out;
#else
    std::vector<std::string> out;
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
#endif
}

}

int main(int argc, char** argv) {
    std::vector<std::string> args = Arguments(argc, argv);
    std::filesystem::path source;
    std::filesystem::path install;
    std::filesystem::path import_to;
    std::filesystem::path staging;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--source" && i + 1 < args.size()) source = sk::PathFromUtf8(args[++i]);
        else if (arg == "--install" && i + 1 < args.size()) install = sk::PathFromUtf8(args[++i]);
        else if (arg == "--import-to" && i + 1 < args.size()) import_to = sk::PathFromUtf8(args[++i]);
        else if (arg == "--staging" && i + 1 < args.size()) staging = sk::PathFromUtf8(args[++i]);
    }
    if (source.empty() && install.empty()) {
        std::fprintf(stderr, "usage: stonekeep_validate --source <original folder> | --install <imported folder>\n");
        return 2;
    }
    if (!import_to.empty()) {
        if (source.empty()) {
            std::fprintf(stderr, "--import-to needs --source\n");
            return 2;
        }
        sk::ImportOptions options;
        options.source = source;
        options.destination = import_to;
        options.staging_root = staging;
        int last_percent = -1;
        sk::ImportResult result = sk::ImportGame(
            options,
            [&](long long done, long long total, const std::string& current) {
                int percent = total > 0 ? static_cast<int>(done * 100 / total) : 0;
                if (percent / 5 != last_percent / 5) {
                    last_percent = percent;
                    std::printf("%3d%% %s\n", percent, current.c_str());
                    std::fflush(stdout);
                }
            },
            nullptr);
        std::printf("import ok: %s\n", result.ok ? "yes" : "no");
        std::printf("version: %s\n", result.version_name.c_str());
        std::printf("files: %lld\n", result.files);
        std::printf("bytes: %lld\n", result.bytes);
        if (!result.error.empty()) std::printf("error: %s\n", result.error.c_str());
        return result.ok ? 0 : 1;
    }
    sk::InstallCheck check = source.empty() ? sk::ValidateInstalled(install) : sk::ValidateSource(source);
    std::printf("ok: %s\n", check.ok ? "yes" : "no");
    std::printf("version: %s\n", check.version_name.c_str());
    std::printf("id: %s\n", check.version_id.c_str());
    std::printf("SK.EXE SHA-256: %s\n", check.exe_sha256.c_str());
    if (!check.error.empty()) std::printf("error: %s\n", check.error.c_str());
    for (const std::string& missing : check.missing) std::printf("missing: %s\n", missing.c_str());
    return check.ok ? 0 : 1;
}
