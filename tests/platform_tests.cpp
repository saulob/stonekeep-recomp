// The pieces the Linux port adds beside the Windows code, on any system and without a window: the SDL key tables, the
// controller's F10 chord, the one-session lock, the launcher's own folder picker and the Steam Deck's screen size.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "common/sk_display.h"
#include "core/instance.h"
#include "core/paths.h"
#include "core/process.h"
#include "launcher/folder_browser.h"
#include "runtime/gamepad.h"
#include "runtime/present/present.h"
#include "runtime/present/sdl_keys.h"

namespace {

int g_failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

std::string ReadSource(const char* path) {
    std::ifstream file(std::string(STONEKEEP_SOURCE_DIR) + "/" + path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

void SetVariable(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

class TempFolder {
public:
    TempFolder() {
        std::random_device random;
        root_ = std::filesystem::temp_directory_path() / ("stonekeep-platform-test-" + std::to_string(random()));
        std::filesystem::create_directories(root_);
    }
    ~TempFolder() {
        std::error_code ec;
        std::filesystem::path temp = std::filesystem::weakly_canonical(std::filesystem::temp_directory_path(), ec);
        if (!temp.has_filename()) temp = temp.parent_path();
        const std::filesystem::path mine = std::filesystem::weakly_canonical(root_, ec);
        const std::string name = mine.filename().string();
        if (!ec && mine.parent_path() == temp && name.rfind("stonekeep-platform-test-", 0) == 0)
            std::filesystem::remove_all(mine, ec);
    }
    const std::filesystem::path& path() const { return root_; }

private:
    std::filesystem::path root_;
};

void TestSdlKeysMatchTheWindowsCodes() {
    struct Key {
        int scancode;
        int set1;
        unsigned vk;
    };
    const Key keys[] = {{0x04, 0x1E, 'A'},       {0x1D, 0x2C, 'Z'},       {0x1E, 0x02, '1'},       {0x27, 0x0B, '0'},
                        {0x28, 0x1C, 0x0D},      {0x29, 0x01, 0x1B},      {0x2C, 0x39, 0x20},      {0x3A, 0x3B, 0x70},
                        {0x43, 0x44, 0x79},      {0x44, 0x57, 0x7A},      {0x45, 0x58, 0x7B},      {0x4F, 0xE04D, 0x27},
                        {0x50, 0xE04B, 0x25},    {0x51, 0xE050, 0x28},    {0x52, 0xE048, 0x26},    {0x4A, 0xE047, 0x24},
                        {0x58, 0xE01C, 0x0D},    {0xE0, 0x1D, 0x11},      {0xE4, 0xE01D, 0x11},    {0xE1, 0x2A, 0x10},
                        {0xE5, 0x36, 0x10},      {0xE2, 0x38, 0x12},      {0xE6, 0xE038, 0x12}};
    for (const Key& key : keys) {
        Check(sk_sdl_set1(key.scancode) == key.set1, "an SDL scancode gives the game's set-1 make code");
        Check(sk_sdl_vk(key.scancode) == key.vk, "an SDL scancode gives the virtual key the hotkeys know");
    }
    for (int scancode : {-1, 0, 0x66, 0xE3, 0x200}) {
        Check(sk_sdl_set1(scancode) == 0 && sk_sdl_vk(scancode) == 0, "a key the PC keyboard does not have is ignored");
    }
}

void TestPadChordOpensTheMenuOnce() {
    const unsigned chord = SK_PAD_BIT_BACK | SK_PAD_BIT_START;
    Check(sk_pad_menu_chord(0, chord) == 1, "View and Menu pressed together open the menu");
    Check(sk_pad_menu_chord(SK_PAD_BIT_BACK, chord) == 1, "Menu pressed while View is held opens the menu");
    Check(sk_pad_menu_chord(SK_PAD_BIT_START, chord) == 1, "View pressed while Menu is held opens the menu");
    Check(sk_pad_menu_chord(chord, chord) == 0, "holding the chord does not toggle the menu again");
    Check(sk_pad_menu_chord(chord, chord | SK_PAD_BIT_A) == 0, "another button during the chord does not toggle it");
    Check(sk_pad_menu_chord(0, SK_PAD_BIT_BACK) == 0 && sk_pad_menu_chord(0, SK_PAD_BIT_START) == 0,
          "View or Menu alone keep their game actions");
    const std::string main = ReadSource("src/runtime/main.cpp");
    const size_t tick = main.find("void PadTick(");
    Check(tick != std::string::npos && main.find("PadMenuChord(", tick) != std::string::npos, "the pad's tick checks the chord");
}

void TestOneSessionLock() {
#ifdef _WIN32
    const sk::InstanceLock lock = sk::AcquireGameLock();
    Check(lock != sk::InstanceLock::kUnavailable, "the session mutex can be made");
    Check(sk::GameRunning(), "a held session is seen as running");
    Check(sk::AcquireGameLock() == sk::InstanceLock::kAlreadyRunning, "the held session cannot be taken twice");
#else
    TempFolder folder;
    SetVariable("XDG_RUNTIME_DIR", folder.path().string());
    Check(sk::GameLockPath() == folder.path() / "stonekeep-recompiled-game.lock", "the lock lives in XDG_RUNTIME_DIR");
    Check(!sk::GameRunning(), "no session before the lock is taken");
    std::string error;
    Check(sk::AcquireGameLock(&error) == sk::InstanceLock::kAcquired, "the first session takes the lock");
    Check(sk::GameRunning(), "the session that holds the lock is running");
    Check(sk::AcquireGameLock() == sk::InstanceLock::kAlreadyRunning, "the held session cannot be taken twice");
    const pid_t child = fork();
    if (child == 0) {
        const bool refused = sk::AcquireGameLock() == sk::InstanceLock::kAlreadyRunning;
        _exit(refused ? 0 : 1);
    }
    int status = -1;
    Check(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "a second process is told a session is already running");
    Check(sk::GameRunning(), "the second process's attempt does not release the first one's lock");
#endif
}

// Both systems report a program that cannot start as not started, and pass its exit code through.
void TestRunProcess() {
    TempFolder folder;
#ifdef _WIN32
    const std::filesystem::path shell = std::getenv("ComSpec") ? std::getenv("ComSpec") : "C:\\Windows\\System32\\cmd.exe";
    const std::vector<std::string> exit_seven = {"/d", "/c", "exit", "7"};
#else
    const std::filesystem::path shell = "/bin/sh";
    const std::vector<std::string> exit_seven = {"-c", "exit 7"};
#endif
    const sk::ProcessResult ran = sk::RunProcess(shell, exit_seven, folder.path());
    Check(ran.started && ran.exit_code == 7 && ran.error.empty(), "the exit code of the program comes back");
    const sk::ProcessResult missing = sk::RunProcess(folder.path() / "missing-program", {}, folder.path());
    Check(!missing.started && !missing.error.empty(), "a program that does not exist is not started");
    const sk::ProcessResult nowhere = sk::RunProcess(shell, exit_seven, folder.path() / "missing-folder");
    Check(!nowhere.started && !nowhere.error.empty(), "a working folder that does not exist starts nothing");
}

void TestBuiltInFolderPicker() {
    Check(!sk::UseBuiltInFileChooser(true, false, true, ""), "Windows keeps its own dialog");
    Check(sk::UseBuiltInFileChooser(false, true, true, ""), "Gamescope (Gaming Mode) uses the launcher's picker");
    Check(sk::UseBuiltInFileChooser(false, false, false, ""), "a desktop without zenity or kdialog uses the launcher's picker");
    Check(!sk::UseBuiltInFileChooser(false, false, true, ""), "a desktop with zenity or kdialog uses it");
    Check(sk::UseBuiltInFileChooser(true, false, true, "builtin") && !sk::UseBuiltInFileChooser(false, true, false, "native"),
          "STONEKEEP_FILE_CHOOSER decides first");
    SetVariable("STONEKEEP_FILE_CHOOSER", "BuiltIn");
    Check(sk::FileChooserPreference() == "builtin", "the preference ignores case");
    SetVariable("STONEKEEP_FILE_CHOOSER", "other");
    Check(sk::FileChooserPreference().empty(), "an unknown preference is no preference");

    TempFolder folder;
    for (const char* name : {"b", "A", ".hidden", "Stonekeep \xC3\xA9"}) std::filesystem::create_directories(folder.path() / sk::PathFromUtf8(name));
    std::ofstream(folder.path() / "SK.EXE") << "x";
    const sk::FolderListing listing = sk::ListFolders(folder.path(), false);
    Check(listing.readable && listing.entries.size() == 3, "only visible folders are listed");
    Check(listing.entries.size() == 3 && listing.entries[0].name == "A" && listing.entries[1].name == "b" &&
              listing.entries[2].name == "Stonekeep \xC3\xA9",
          "folders are sorted without regard to case and keep UTF-8 names");
    Check(sk::ListFolders(folder.path(), true).entries.size() == 4, "hidden folders are listed on request");
    Check(!sk::ListFolders(folder.path() / "missing", false).readable, "a missing folder is not readable");
    const std::vector<sk::Place> places = sk::StandardPlaces(folder.path());
    Check(!places.empty() && places.front().label == "Program folder" && places.front().path == folder.path(),
          "the program's folder comes first");
}

void TestSteamDeckScreen() {
    const auto fit = [](const sk_frame_view_t& view, int integer) {
        present_frame frame{};
        frame.w = view.w;
        frame.h = view.h;
        frame.aspect_w = view.aspect_w;
        frame.aspect_h = view.aspect_h;
        present_rect r;
        present_fit(1280, 800, &frame, integer, 0, &r);
        return r;
    };
    const present_rect game = fit(sk_frame_view(320, 200, 0x13), 0);
    Check(game.top == 0 && game.bottom == 800 && game.right - game.left >= 1066 && game.right - game.left <= 1067 &&
              std::abs(game.left - (1280 - game.right)) <= 1,
          "on 1280x800 the 4:3 game is pillarboxed at full height");
    const present_rect integer = fit(sk_frame_view(320, 200, 0x13), 1);
    Check(integer.left == 0 && integer.top == 0 && integer.right == 1280 && integer.bottom == 800,
          "integer scaling fills 1280x800 with four times 320x200");
    const present_rect movie = fit(sk_frame_view(640, 480, SK_MOVIE_MODE), 0);
    Check(movie.left == 0 && movie.right == 1280 && movie.bottom - movie.top >= 711 && movie.bottom - movie.top <= 712 &&
              std::abs(movie.top - (800 - movie.bottom)) <= 1,
          "a movie is letterboxed on 1280x800");
}

}  // namespace

int main() {
    TestSdlKeysMatchTheWindowsCodes();
    TestPadChordOpensTheMenuOnce();
    TestOneSessionLock();
    TestRunProcess();
    TestBuiltInFolderPicker();
    TestSteamDeckScreen();
    if (g_failures == 0) std::printf("platform tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
