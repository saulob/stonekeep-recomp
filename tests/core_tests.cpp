#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/game_config.h"
#include "core/game_version.h"
#include "core/install.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/script_fixes.h"
#include "core/settings.h"
#include "core/sha256.h"

namespace {

void TestSha256() {
    const char* text = "abc";
    std::string hash = sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text), 3);
    assert(hash == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

void TestIni() {
    sk::IniFile ini;
    assert(ini.LoadText("[display]\nscale = sharp\nvsync = 1\n"));
    assert(ini.Get("display", "scale") == "sharp");
    assert(ini.GetBool("display", "vsync", false));
    ini.SetInt("display", "fps_limit", 60);
    ini.SetBool("display", "fps_overlay", true);
    assert(ini.GetInt("display", "fps_limit", 0) == 60);
    assert(ini.GetBool("display", "fps_overlay", false));
    std::filesystem::path path = std::filesystem::temp_directory_path() / "stonekeep_core_test.ini";
    std::string error;
    assert(ini.Save(path, &error));
    sk::IniFile loaded;
    assert(loaded.Load(path, &error));
    assert(loaded.GetInt("display", "fps_limit", 0) == 60);
    std::filesystem::remove(path);
}

void TestPaths() {
    std::filesystem::path root = std::filesystem::temp_directory_path() / "stonekeep_path_test";
    std::filesystem::create_directories(root / "child");
    assert(sk::IsPathInside(root / "child" / "file.txt", root));
    assert(!sk::IsPathInside(root, root));
    assert(!sk::IsPathInside(root / ".." / "outside", root));
    assert(sk::IsSafeRemovalTarget(root / "child", root));
    assert(!sk::IsSafeRemovalTarget(root, root));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

// Releases that share one executable at PATCH/SK_V12.EXE are told apart by their data; a build that is only identified
// is refused with its note; an import copies the release's executable and no PATCH script the release does not need.
std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }

void MakeLocalized(const std::filesystem::path& source, const std::string& master) {
    for (const char* dir : {"DATA", "CD/DATA", "CD/MOVIES", "PATCH"}) std::filesystem::create_directories(source / dir);
    std::ofstream(source / "PATCH" / "SK_V12.EXE", std::ios::binary) << "fake shared 1.2";
    std::ofstream(source / "PATCH" / "WAHOOKA.S02", std::ios::binary) << "w";
    std::ofstream(source / "CONFIG", std::ios::binary) << "CD=D:\n";
    std::ofstream(source / "CD" / "DATA" / "MASTER", std::ios::binary) << master;
    std::ofstream(source / "CD" / "DATA" / "SK.EXE", std::ios::binary) << "fake native";
    std::ofstream(source / "DATA" / "GROUP01", std::ios::binary) << "g";
}

std::string VariantSections() {
    const std::string exe = "fake shared 1.2", native = "fake native";
    std::string out;
    for (const std::string master : {"A", "B"}) {
        out += "[variant-" + master + "]\nname = Variant " + master + "\nversion = 1.2\ntext_language = Lang" + master +
               "\nvoice_language = English\nexe = PATCH/SK_V12.EXE\nexe_size = " + std::to_string(exe.size()) +
               "\nexe_sha256 = " + Hash(exe) + "\nrequired = PATCH/SK_V12.EXE|CONFIG|DATA|CD/DATA" +
               "\nkey_files = CD/DATA/MASTER|1|" + Hash(master) + "\n";
    }
    out += "[variant-native]\nname = Variant native\nversion = 1.05\nexe = CD/DATA/SK.EXE\nexe_size = " +
           std::to_string(native.size()) + "\nexe_sha256 = " + Hash(native) + "\nsupported = 0\nnote = not recompiled\n";
    return out;
}

void TestVariants(const std::filesystem::path& root) {
    const std::filesystem::path a = root / "variant-a", b = root / "variant-b", c = root / "variant-c";
    MakeLocalized(a, "A");
    MakeLocalized(b, "B");
    MakeLocalized(c, "C");
    sk::InstallCheck check = sk::ValidateSource(a);
    assert(check.ok && check.version_id == "variant-a" && check.text_language == "LangA" && check.exe == "PATCH/SK_V12.EXE");
    check = sk::ValidateSource(b);
    assert(check.ok && check.version_id == "variant-b" && check.voice_language == "English");
    check = sk::ValidateSource(c);
    assert(!check.ok && check.error.find("matches none") != std::string::npos);
    std::filesystem::remove(c / "PATCH" / "SK_V12.EXE");
    check = sk::ValidateSource(c);
    assert(!check.ok && check.error.find("identified: not recompiled") != std::string::npos);

    sk::ImportOptions options;
    options.source = a;
    options.destination = root / "install-variant-a";
    options.staging_root = root / "staging";
    const sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
    assert(result.ok && result.version_id == "variant-a");
    assert(std::filesystem::exists(options.destination / "PATCH" / "SK_V12.EXE"));
    assert(!std::filesystem::exists(options.destination / "PATCH" / "WAHOOKA.S02"));
    assert(!std::filesystem::exists(options.destination / "CD" / "DATA" / "SK.EXE"));
    assert(sk::ValidateInstalled(options.destination).ok);

    assert(sk::InstallDirFor("gog-en") == sk::InstallDir());
    assert(sk::InstallDirFor("gog-fr") == sk::PreparedDir() / "gog-fr");
    assert(sk::InstallDirFor("gog-fr") != sk::InstallDirFor("gog-ptbr"));
}

std::string FakeVersionFile(const std::filesystem::path& root, const std::filesystem::path& source) {
    std::filesystem::create_directories(source / "DATA");
    std::filesystem::create_directories(source / "CD" / "DATA");
    std::filesystem::create_directories(source / "CD" / "MOVIES");
    std::string sk = "fake sk.exe for the importer test";
    std::ofstream(source / "SK.EXE", std::ios::binary) << sk;
    std::ofstream(source / "CONFIG", std::ios::binary) << "CD=D:\n";
    for (const char* name : {"DATA/GROUP01", "DATA/GROUP24", "CD/DATA/MASTER", "CD/DATA/HMIDRV.386",
                             "CD/DATA/HMIMDRV.386", "CD/DATA/VOICES", "CD/MOVIES/IPLOGOH.MVE"}) {
        std::filesystem::path path = source / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << "x";
    }
    std::string hash = sk::Sha256Hex(reinterpret_cast<const uint8_t*>(sk.data()), sk.size());
    std::filesystem::path versions = root / "versions.ini";
    std::ofstream out(versions, std::ios::binary);
    out << "[test]\n"
        << "name = Importer test\n"
        << "exe = SK.EXE\n"
        << "exe_size = " << sk.size() << "\n"
        << "exe_sha256 = " << hash << "\n"
        << "required = SK.EXE|CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/HMIDRV.386|"
           "CD/DATA/HMIMDRV.386|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|DATA/GROUP01|DATA/GROUP24\n"
        << "key_files = SK.EXE|" << sk.size() << "|" << hash << ";CD/DATA/MASTER|1|;"
           "CD/DATA/HMIDRV.386|1|;CD/DATA/HMIMDRV.386|1|;CD/DATA/VOICES|1|;"
           "CD/MOVIES/IPLOGOH.MVE|1|;DATA/GROUP01|1|;DATA/GROUP24|1|\n"
        << VariantSections();
    return versions.string();
}

void TestImport(const std::filesystem::path& root) {
    std::filesystem::path source = root / "source";
    std::filesystem::path destination = root / "install";
    std::filesystem::path staging = root / "staging";
    std::filesystem::create_directories(source);
    FakeVersionFile(root, source);
    sk::InstallCheck check = sk::ValidateSource(source);
    assert(check.ok);
    assert(check.version_id == "test");
    std::filesystem::create_directories(destination / "savegame");
    std::ofstream(destination / "savegame" / "keep.sav") << "save";
    sk::ImportOptions options;
    options.source = source;
    options.destination = destination;
    options.staging_root = staging;
    sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
    assert(result.ok);
    assert(std::filesystem::exists(destination / "SK.EXE"));
    assert(std::filesystem::exists(destination / "savegame" / "keep.sav"));
    assert(sk::ValidateInstalled(destination).ok);
    std::ofstream(destination / "CONFIG") << "CD=D:\\\nuser=1\n";
    result = sk::ImportGame(options, nullptr, nullptr);
    assert(result.ok);
    std::ifstream preserved(destination / "CONFIG");
    std::stringstream preserved_text;
    preserved_text << preserved.rdbuf();
    assert(preserved_text.str().find("user=1") != std::string::npos);
    std::filesystem::path cancelled_destination = root / "cancelled-install";
    sk::ImportOptions cancelled_options = options;
    cancelled_options.destination = cancelled_destination;
    sk::ImportResult cancelled = sk::ImportGame(cancelled_options, nullptr, [] { return true; });
    assert(!cancelled.ok);
    assert(cancelled.cancelled);
    assert(!std::filesystem::exists(cancelled_destination));
    for (const std::filesystem::path& held :
         {destination, destination / "originals", root / "install.old" / "originals"}) {
        FakeVersionFile(root, held);
        sk::ImportOptions holding = options;
        holding.source = held;
        const sk::ImportResult refused = sk::ImportGame(holding, nullptr, nullptr);
        assert(!refused.ok && refused.error.find("inside the folder") != std::string::npos);
        assert(std::filesystem::exists(held / "SK.EXE"));
    }
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    assert(!sk::UserDataDir().empty());
    assert(!sk::SettingsPath().empty());
}

void TestVersions() {
    const auto& versions = sk::KnownVersions();
    assert(!versions.empty());
    const sk::GameVersion* version = sk::FindVersion("gog-en");
    assert(version != nullptr);
    assert(version->exe_sha256 == "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2");
    assert(version->exe_size == 1203449);
    assert(version->version == "1.2" && version->edition == "GOG.com" && version->supported);
    assert(sk::VersionLabel(*version) == "GOG.com English v1.2");
    assert(version->prepared_version == "1.2" && version->code_sha256 == version->exe_sha256 && version->run_as == "SK.EXE");
    // Its CD holds the same 1.2 executable, which identifies the CD imported alone.
    assert(version->executables.size() == 2 && version->executables[1].relative_path == "CD/DATA/SK.EXE" &&
           version->executables[1].sha256 == version->exe_sha256 && version->executables[1].size == version->exe_size);
    assert(std::find(version->required.begin(), version->required.end(), "SK.EXE") == version->required.end());
    for (const char* id : {"gog-en", "retail-en", "gog-fr", "gog-ptbr"}) assert(sk::FindVersion(id)->captions);
    assert(!sk::FindVersion("gog-de")->captions);  // its SETUP.EXE writes #caption_on_
    // Every other release is identified by its own CD\DATA\SK.EXE (or by the official 1.2 one an earlier import kept)
    // and plays the recompiled 1.2 code, started as PATCH\SK_V12.EXE.
    const struct {
        const char* id;
        const char* version;
        const char* exe_sha256;
    } own[] = {{"retail-en", "1.05", "a9ef6071f405d4713666b365768e3fe687dbc9b5f2063b6b7325cc66eba1d63a"},
               {"gog-fr", "1.05", "61fb6be3ddcc812eb263721031658949605cd64ea36c5a11dac426a4483dcb09"},
               {"gog-de", "1.1", "dc729e4fea0b7177d65b4a3ac604e6d8f29b4b25ca30f3049c38d5b45b772416"},
               {"gog-ptbr", "1.05", "e9def6e13c2038614fff739cacbf334d0a38a3af6c990f4f6be2a6dec1a79acd"}};
    for (const auto& expected : own) {
        const sk::GameVersion* release = sk::FindVersion(expected.id);
        assert(release && release->supported && release->exe == "CD/DATA/SK.EXE" && release->exe_sha256 == expected.exe_sha256);
        assert(release->version == expected.version && release->prepared_version == "1.2");
        assert(release->code_sha256 == version->exe_sha256 && release->run_as == "PATCH/SK_V12.EXE");
        assert(release->executables.size() == 2 && release->executables[1].relative_path == "PATCH/SK_V12.EXE" &&
               release->executables[1].sha256 == version->exe_sha256 && release->executables[1].size == version->exe_size);
        for (const std::string& required : release->required) assert(required.rfind("PATCH/", 0) != 0);
    }
    for (const char* id : {"gog-en", "retail-en", "gog-fr", "gog-de", "gog-ptbr"})
        assert((sk::FindVersion(id)->script_fixes == std::vector<std::string>{"WAHOOKA.S02", "DOMBUR.S10"}));
    for (const char* id : {"retail-cd-en-1.0", "gog-fr-native", "gog-de-native", "gog-ptbr-native"}) assert(sk::FindVersion(id) == nullptr);
    assert(sk::FindVersion("gog-de")->voice_language == "German");
    assert(sk::FindVersion("gog-fr")->voice_language == "English" && sk::FindVersion("gog-ptbr")->voice_language == "English");

    // The official 1.1 fixes the 1.2 patch carries (README_PATCH.TXT #7 and #8), as edits within each script's size.
    const sk::ScriptFix* wahooka = sk::FindScriptFix("wahooka.s02");
    const sk::ScriptFix* dombur = sk::FindScriptFix("DOMBUR.S10");
    assert(wahooka && wahooka->group == "CD/DATA/GROUP02" && wahooka->from_size == 3828 && wahooka->to_size == 3828);
    assert(wahooka->to_sha256 == "4a129d7659fa73ebee67d7a2b001854deae25ef94783bf22a9c4666457e5b2d7");
    assert(dombur && dombur->group == "CD/DATA/GROUP24" && dombur->from_size == 5065 && dombur->to_size == 5088);
    assert(dombur->to_sha256 == "790e5bb860467b808d0ed8622bd762031bcf1248f978eaffa4dc8e42b2b0bba1");
    for (const sk::ScriptFix* fix : {wahooka, dombur}) {
        size_t changed = 0;
        uint64_t end = 0;
        for (const sk::ByteEdit& edit : fix->edits) {
            assert(edit.offset >= end && !edit.bytes.empty());
            end = edit.offset + edit.bytes.size();
            changed += edit.bytes.size();
        }
        assert(end <= static_cast<uint64_t>(fix->to_size) && changed < 32);  // a few bytes, never a copy of the script
    }
    assert(sk::FindScriptFix("OTHER.S01") == nullptr);
}

void TestSettingsMigration() {
    namespace keys = sk::settings;
    sk::IniFile ini;
    assert(ini.LoadText("[display]\nfullscreen = 1\nscale = integer\nvivid = 1\noutput_size = 1280x960\n"
                        "fps_overlay = 1\nfps_limit = 0\ncontroller = 0\ngdi = 0\nwindow = 1,2,800,600\n"
                        "[audio]\nmute = 1\nmaster_volume = 0\nmusic_volume = 10\n[sound]\nmute = 1\n"
                        "[input]\nmouse_mode = relative\nmouse_sensitivity = 7\n[game]\nsource = D:\\Games\\SK\n"));
    const std::vector<std::string> log = keys::Migrate(ini);
    assert(!log.empty());
    assert(ini.Get("display", "mode") == "borderless");
    assert(ini.Get("graphics", "filter") == "nearest");
    assert(ini.Get("graphics", "integer_scaling") == "1");
    assert(ini.Get("graphics", "vivid") == "1");
    assert(ini.Get("display", "window_size") == "1280x960");
    assert(ini.Get("gameplay", "frame_counter") == "1");
    assert(!ini.Has("graphics", "fps_limit")); // the limit now follows the monitor
    assert(ini.Get("input", "controller") == "0");
    assert(ini.Get("display", "window") == "1,2,800,600");
    assert(!ini.Has("input", "mouse_sensitivity")); // the Options menu's value in CONFIG and the saves applies
    for (const char* key : {"fullscreen", "scale", "vivid", "output_size", "fps_overlay", "fps_limit", "controller", "gdi"})
        assert(!ini.Has("display", key));
    for (const char* key : {"mute", "master_volume", "music_volume"}) assert(!ini.Has("audio", key));
    assert(!ini.Has("sound", "mute") && !ini.Has("input", "mouse_mode"));
    assert(keys::Migrate(ini).empty()); // once only

    sk::IniFile smooth;
    assert(smooth.LoadText("[display]\nscale = smooth\nfps_limit = 60\nfullscreen = 0\nvivid = 1\n[graphics]\nvivid = 0\n"));
    keys::Migrate(smooth);
    assert(smooth.Get("graphics", "filter") == "bilinear");
    assert(!smooth.Has("graphics", "fps_limit"));
    assert(smooth.Get("display", "mode") == "windowed");
    assert(smooth.Get("graphics", "vivid") == "0"); // a key of the new contract wins over an old one

    keys::ResetToDefaults(ini);
    assert(ini.Get("game", "source") == "D:\\Games\\SK");
    assert(ini.Get("display", "window") == "1,2,800,600");
    assert(!ini.Has("display", "mode") && !ini.Has("graphics", "filter"));
    assert(!ini.Has("gameplay", "infinite_health"));
    assert(std::string(keys::kInfiniteHealth) == "gameplay.infinite_health");
    assert(!ini.Has("gameplay", "infinite_ally_health") && std::string(keys::kInfiniteAllyHealth) == "gameplay.infinite_ally_health");
    assert(!ini.Has("gameplay", "unlock_all_doors"));
    assert(std::string(keys::kUnlockAllDoors) == "gameplay.unlock_all_doors");
    assert(!ini.Has("gameplay", "damage_multiplier") && !ini.Has("gameplay", "show_enemy_health") && !ini.Has("gameplay", "unarmed_damage"));
    assert(std::string(keys::kDamageMultiplier) == "gameplay.damage_multiplier");
    assert(std::string(keys::kUnarmedDamage) == "gameplay.unarmed_damage");
    assert(std::string(keys::kShowEnemyHealth) == "gameplay.show_enemy_health");
    assert(!ini.Has("gameplay", "no_clip") && std::string(keys::kNoClip) == "gameplay.no_clip");
    assert(std::string(keys::kDefaultDamageMultiplier) == "1");

    // The Cheats page keeps the keys earlier builds wrote under [gameplay]: a user's values are never moved or reset.
    sk::IniFile cheats;
    assert(cheats.LoadText("[gameplay]\ninfinite_health = 1\nunlock_all_doors = 1\nskip_dialogue = 1\n"));
    keys::Migrate(cheats);
    assert(cheats.Get("gameplay", "infinite_health") == "1" && cheats.Get("gameplay", "unlock_all_doors") == "1");
    assert(cheats.Get("gameplay", "skip_dialogue") == "1" && !cheats.Has("cheats", "infinite_health"));
    assert(!cheats.Has("gameplay", "damage_multiplier") && !cheats.Has("gameplay", "show_enemy_health") && !cheats.Has("gameplay", "unarmed_damage"));
    sk::IniFile no_clip;
    assert(no_clip.LoadText("[gameplay]\nno_clip = 1\ninfinite_health = 1\n"));
    keys::Migrate(no_clip);
    assert(no_clip.Get("gameplay", "no_clip") == "1" && no_clip.Get("gameplay", "infinite_health") == "1"); // read and kept as written
    no_clip.Set("gameplay", "no_clip", "0");
    assert(no_clip.Get("gameplay", "no_clip") == "0" && no_clip.Get("gameplay", "infinite_health") == "1");
    assert(no_clip.Get("gameplay", "infinite_ally_health", "0") == "0"); // an older settings.ini has no ally key: Off
    no_clip.Set("gameplay", "infinite_ally_health", "1");
    keys::Migrate(no_clip);
    assert(no_clip.Get("gameplay", "infinite_ally_health") == "1" && no_clip.Get("gameplay", "infinite_health") == "1"); // kept as written
    keys::ResetToDefaults(no_clip);
    assert(!no_clip.Has("gameplay", "infinite_ally_health"));
    no_clip.Set("gameplay", "no_clip", "1");
    keys::ResetToDefaults(no_clip);
    assert(!no_clip.Has("gameplay", "no_clip")); // the default (Off) is no key at all
    for (int i = 0; i < SK_COUNT_OF(sk_damage_multipliers); ++i)
        assert(keys::ChoiceIndex(keys::kDamageMultipliers, sk_damage_multipliers[i].key, keys::kDefaultDamageMultiplier) == i);
    assert(keys::ChoiceIndex(keys::kDamageMultipliers, "7", keys::kDefaultDamageMultiplier) == 0);

    sk::IniFile pad;
    assert(pad.LoadText("[input]\npad_left_click = lt\npad_right_click = rt\npad_skip = x\npad_escape = back\n"
                        "pad_enter = start\n"));
    keys::Migrate(pad);
    for (const char* key : {"pad_left_click", "pad_right_click", "pad_skip", "pad_escape", "pad_enter"})
        assert(!pad.Has("input", key)); // the first layout written out whole: the current defaults apply
    sk::IniFile custom;
    assert(custom.LoadText("[input]\npad_left_click = lt\npad_right_click = rt\npad_skip = y\npad_escape = back\n"
                        "pad_enter = start\n"));
    keys::Migrate(custom);
    assert(custom.Get("input", "pad_skip") == "y" && custom.Get("input", "pad_left_click") == "lt"); // the player's own

    assert(keys::FpsLimitValue("unlimited") == 0 && keys::FpsLimitValue("144") == 144 && keys::FpsLimitValue("monitor") == -1);
    assert(keys::ChoiceIndex(keys::kFilters, "bilinear", keys::kDefaultFilter) == 1);
    assert(keys::ChoiceIndex(keys::kFilters, "sharp", keys::kDefaultFilter) == 2);
    assert(keys::ChoiceIndex(keys::kFilters, "crt", keys::kDefaultFilter) == 0);
    for (const char* gone : {"catmull", "crt"}) {
        sk::IniFile old;
        assert(old.LoadText(std::string("[graphics]\nfilter = ") + gone + "\n"));
        assert(!keys::Migrate(old).empty() && old.Get("graphics", "filter") == "sharp");
        assert(keys::Migrate(old).empty());
    }
    sk::IniFile legacy;
    assert(legacy.LoadText("[display]\nscale = catmull\n"));
    keys::Migrate(legacy);
    assert(legacy.Get("graphics", "filter") == "sharp");
    assert(keys::ChoiceIndex(keys::kFilters, "bogus", keys::kDefaultFilter) == 0);
    assert(keys::ChoiceIndex(keys::kRenderers, "enhanced", keys::kDefaultRenderer) == 1);
    assert(keys::ChoiceIndex(keys::kRenderers, "bogus", keys::kDefaultRenderer) == 0);
    assert(keys::ChoiceIndex(keys::kRenderResolutions, "800x600", keys::kDefaultRenderResolution) == 1);
    assert(keys::ChoiceIndex(keys::kRenderResolutions, "3840x2160", keys::kDefaultRenderResolution) == 7);
    assert(keys::ChoiceIndex(keys::kRenderResolutions, "bogus", keys::kDefaultRenderResolution) == 1);
}

}

std::string ReadAll(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

void TestGameConfig(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    const std::filesystem::path config = dir / "CONFIG";
    {
        std::ofstream out(config, std::ios::binary);
        out << "SFX_VOL=9\r\nmusic_vol = 9\r\nBRIGHTNESS=0\r\nmouse_sen=5\r\nSOUND_CARD=1\r\n";
    }
    sk::GameOptions options;
    options.music = 3;
    options.sfx = 0;
    options.mouse = 8;
    std::string error;
    assert(sk::UpdateGameConfig(dir, options, &error));
    assert(ReadAll(config) == "sfx_vol=0\r\nmusic_vol=3\r\nBRIGHTNESS=0\r\nmouse_sen=8\r\nSOUND_CARD=1\r\n");
    assert(!std::filesystem::exists(dir / "CONFIG.tmp"));

    sk::GameOptions only_music;
    only_music.music = 7;
    assert(sk::RewriteConfig("a=1\nmusic_vol=2\nb=2\n", only_music) == "a=1\nmusic_vol=7\nb=2\n"); // other keys and LF kept
    assert(sk::RewriteConfig("a=1\n", only_music) == "a=1\nmusic_vol=7\n");                        // a missing key is added
    sk::GameOptions high;
    high.sfx = 12;
    assert(sk::RewriteConfig("sfx_vol=1\n", high) == "sfx_vol=9\n");
    assert(sk::RewriteConfig("music_vol=4\n", sk::GameOptions{}) == "music_vol=4\n");

    assert(sk::UpdateGameConfig(dir, options, &error)); // nothing to change: nothing rewritten
    const std::filesystem::path bare = dir / "bare";
    std::filesystem::create_directories(bare);
    assert(!sk::UpdateGameConfig(bare, options, &error) && !std::filesystem::exists(bare / "CONFIG")); // never created
    for (const char* refused : {"", ".", "..", "./", "../"}) {
        error.clear();
        assert(!sk::UpdateGameConfig(refused, options, &error) && !error.empty());
    }
    assert(!sk::UpdateGameConfig(dir / "missing", options, &error));
}

int main() {
    std::filesystem::path root = std::filesystem::temp_directory_path() / "stonekeep_core_tests";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root);
    std::filesystem::path source = root / "source";
    std::filesystem::create_directories(source);
    std::string versions = FakeVersionFile(root, source);
#ifdef _WIN32
    _putenv_s("STONEKEEP_VERSIONS_FILE", versions.c_str());
#else
    setenv("STONEKEEP_VERSIONS_FILE", versions.c_str(), 1);
#endif
    TestSha256();
    TestIni();
    TestSettingsMigration();
    TestPaths();
    TestGameConfig(root / "config-test");
    TestVersions();
    TestImport(root / "import-test");
    std::filesystem::create_directories(root / "variants");
    TestVariants(root / "variants");
    std::filesystem::remove_all(root, ec);
    std::puts("stonekeep_core_tests: ok");
    return 0;
}
