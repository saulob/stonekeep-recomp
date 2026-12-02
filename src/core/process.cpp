#include "core/process.h"

#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "core/paths.h"

namespace sk {
namespace {

#ifdef _WIN32
std::wstring Quote(const std::wstring& text) {
    if (text.find_first_of(L" \t\n\"") == std::wstring::npos) return text;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : text) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
            continue;
        }
        out.append(backslashes, L'\\');
        backslashes = 0;
        out.push_back(c);
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}
#endif

}

ProcessResult RunProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                         const std::filesystem::path& working_directory) {
    ProcessResult result;
#ifdef _WIN32
    std::wstring command = Quote(executable.wstring());
    for (const std::string& argument : arguments) {
        command.push_back(L' ');
        command += Quote(PathFromUtf8(argument).wstring());
    }
    std::vector<wchar_t> mutable_command(command.begin(), command.end());
    mutable_command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    std::wstring workdir = working_directory.wstring();
    if (!CreateProcessW(executable.c_str(), mutable_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        workdir.empty() ? nullptr : workdir.c_str(), &startup, &process)) {
        result.error = "cannot start " + PathToUtf8(executable);
        return result;
    }
    result.started = true;
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    if (GetExitCodeProcess(process.hProcess, &code)) result.exit_code = static_cast<int>(code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
#else
    std::vector<std::string> argv_storage;
    argv_storage.push_back(PathToUtf8(executable));
    argv_storage.insert(argv_storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (std::string& value : argv_storage) argv.push_back(value.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0) {
        result.error = "cannot fork";
        return result;
    }
    if (pid == 0) {
        if (!working_directory.empty()) chdir(PathToUtf8(working_directory).c_str());
        execv(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    result.started = true;
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    return result;
}

}
