#include "core/process.h"

#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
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
    const std::string workdir = PathToUtf8(working_directory);
    // Closed by a successful exec, so a byte on it means the program never started, as with CreateProcess.
    int failed[2];
    if (pipe2(failed, O_CLOEXEC) != 0) {
        result.error = "cannot create a pipe";
        return result;
    }
    const pid_t pid = fork();
    if (pid == 0) {
        if (workdir.empty() || chdir(workdir.c_str()) == 0) execv(argv[0], argv.data());
        const char byte = 1;
        [[maybe_unused]] const ssize_t sent = write(failed[1], &byte, 1);
        _exit(127);
    }
    close(failed[1]);
    if (pid < 0) {
        close(failed[0]);
        result.error = "cannot fork";
        return result;
    }
    char byte = 0;
    ssize_t received;
    do received = read(failed[0], &byte, 1);
    while (received < 0 && errno == EINTR);
    close(failed[0]);
    int status = 0;
    pid_t waited;
    do waited = waitpid(pid, &status, 0);
    while (waited < 0 && errno == EINTR);
    if (received > 0) {
        result.error = "cannot start " + argv_storage.front();
        return result;
    }
    result.started = true;
    if (waited == pid && WIFEXITED(status)) result.exit_code = WEXITSTATUS(status);
#endif
    return result;
}

}
