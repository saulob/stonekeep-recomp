// The crash reporter of each system (crash_guard.c, crash_guard_posix.c): this program starts itself, the child fails, and
// the parent reads the report it left. No window and no error dialog.
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <system_error>

#include "core/log.h"
#include "core/paths.h"
#include "core/process.h"
#include "runtime/crash_guard.h"

namespace {

namespace fs = std::filesystem;

int g_checks = 0;
int g_failures = 0;

void Check(bool condition, const char* what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

size_t Context(char* out, size_t size) {
    return static_cast<size_t>(std::snprintf(out, size, "Test context: the child of crash_guard_tests\n"));
}

int Child(const std::string& kind, const fs::path& directory) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    if (!sk::Log().Open("stonekeep", directory)) return 90;
    const SkCrashHooks hooks = {"0.0.0", "test", nullptr, Context};
    sk_crash_guard_install(&hooks);
    if (kind == "fault") {
        volatile int* volatile nowhere = reinterpret_cast<int*>(8);
        *nowhere = 1;
    }
    if (kind == "abort") std::abort();
    if (kind == "stop") sk_crash_guard_report_here("test stop", SK_CRASH_FATAL_STOP, 5);
    return 99;
}

std::string ReadAll(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

void Run(const fs::path& self, const fs::path& root, const char* kind, int exit_code, const char* reason) {
    const fs::path directory = root / kind;
    fs::create_directories(directory);
    const sk::ProcessResult result = sk::RunProcess(self, {"--crash", kind, sk::PathToUtf8(directory)}, directory);
    const std::string report = ReadAll(directory / "stonekeep_001.crash.txt");
    const std::string log = ReadAll(directory / "stonekeep_001.log");
    std::printf("%s: exit %d, report %zu bytes\n", kind, result.exit_code, report.size());
    Check(result.started && result.exit_code == exit_code, "the child ends with the exit code of its failure");
    Check(report.find("CRASH REPORT") != std::string::npos, "stonekeep_001.crash.txt holds the report");
    Check(report.find("Test context: the child of crash_guard_tests") != std::string::npos, "the host's lines are in it");
    Check(report.find(reason) != std::string::npos, "the report names the failure");
    Check(log.find("CRASH") != std::string::npos, "the log holds the crash too");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--crash") == 0) return Child(argv[2], sk::PathFromUtf8(argv[3]));
    std::random_device random;
    const fs::path root = fs::temp_directory_path() / ("stonekeep-crash-test-" + std::to_string(random()));
    fs::create_directories(root);
    const fs::path self = fs::absolute(argv[0]);
#ifdef _WIN32
    Run(self, root, "fault", static_cast<int>(0xC0000005u), "ACCESS_VIOLATION");
    Run(self, root, "abort", 3, "abort() was called");
#else
    Run(self, root, "fault", 128 + SIGSEGV, "SIGSEGV");
    Run(self, root, "abort", 128 + SIGABRT, "abort() was called");
#endif
    Run(self, root, "stop", 5, "test stop");
    std::error_code ec;
    fs::path temp = fs::weakly_canonical(fs::temp_directory_path(), ec);
    if (!temp.has_filename()) temp = temp.parent_path();
    const fs::path mine = fs::weakly_canonical(root, ec);
    if (!ec && mine.parent_path() == temp && mine.filename().string().rfind("stonekeep-crash-test-", 0) == 0)
        fs::remove_all(mine, ec);
    std::printf("crash guard tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
