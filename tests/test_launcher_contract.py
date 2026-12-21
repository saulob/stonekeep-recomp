import os
import re
import unittest

from source_text import SourceText

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as handle:
        return SourceText(handle.read(), "/".join(map(str, parts)))


LAUNCHER = read("src", "launcher", "main.cpp")
PAGES = read("src", "launcher", "launcher_pages.cpp")
RUNTIME = read("src", "runtime", "main.cpp")
SETTINGS = read("src", "core", "settings.h")
PRESENT = read("src", "runtime", "present", "present_win.c")


class SingleExecutableTests(unittest.TestCase):
    def test_the_launcher_is_a_library_call_inside_stonekeep_exe(self):
        cmake = read("CMakeLists.txt")
        self.assertNotIn("add_executable(stonekeep_launcher ", cmake)
        self.assertNotIn("STONEKEEP_BUILD_LAUNCHER", cmake)
        self.assertIn("add_executable(stonekeep WIN32", cmake)
        self.assertIn("src/launcher/main.cpp", cmake[cmake.index("add_executable(stonekeep WIN32"):cmake.index("target_include_directories(stonekeep PRIVATE")])
        self.assertIn("RunLauncher()", RUNTIME)
        self.assertNotIn("int main(", LAUNCHER)
        self.assertNotIn("RunProcess", LAUNCHER)
        self.assertNotIn("Log().Open(", LAUNCHER)

    def test_dev_tools_are_not_part_of_the_default_build(self):
        self.assertIn("add_executable(stonekeep_validate EXCLUDE_FROM_ALL", read("CMakeLists.txt"))
        # The update helper ships with the program; nothing else is built by default.
        self.assertIn("function Get-Targets { return @('stonekeep', 'trg-updater') }", read("tools", "build.ps1"))

    def test_the_launcher_is_skipped_for_headless_and_explicit_game_runs(self):
        for flag in ('"--skip-launcher"', "game_arg.empty()", "!headless"):
            self.assertIn(flag, RUNTIME)


class LauncherDpiTests(unittest.TestCase):
    def test_fonts_are_logical_and_the_display_scale_is_applied_once(self):
        self.assertIn("LoadSystemFonts(trg::layout::kTextBody)", LAUNCHER)
        self.assertIn("FontScaleDpi", LAUNCHER)
        self.assertIn("SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x", LAUNCHER)
        self.assertNotIn("ScaleAllSizes", LAUNCHER)

    def test_window_size_follows_the_display_scale(self):
        self.assertIn("ScaledWindowSize(1280, 720", LAUNCHER)
        self.assertIn("SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN", LAUNCHER)


class ImportSourceTests(unittest.TestCase):
    def test_play_offers_both_sources_with_file_focused_first(self):
        play = PAGES[PAGES.index("void PlayRows("):PAGES.index("void DisplayRows(")]
        self.assertIn('ImGui::OpenPopup("install_source")', play)
        self.assertIn('"Import Game File"', play)
        self.assertIn('"Import Game Folder"', play)
        self.assertIn("if (source == InstallSource::kFile) ImGui::SetItemDefaultFocus()", play)

    def test_native_and_builtin_choices_reach_the_same_discovery_and_import(self):
        self.assertIn("trg::BrowseForFile", LAUNCHER)
        self.assertIn("sk::GameFilePatterns()", LAUNCHER)
        self.assertIn("trg::BrowseForFolder", LAUNCHER)
        self.assertIn("folder_browser_.Open(sk::CurrentLayout().root, title, file)", LAUNCHER)
        self.assertIn("SourceChosen(*picked)", LAUNCHER)
        self.assertIn("SourceChosen(sk::PathFromUtf8(picked))", LAUNCHER)
        self.assertIn("StartSearch(PathToUtf8(picked))", LAUNCHER)
        self.assertEqual(1, LAUNCHER.count("sk::DiscoverInstallations("))
        self.assertEqual(1, LAUNCHER.count("sk::ImportGame("))
        self.assertIn("options.media = media", LAUNCHER)


class SettingsContractTests(unittest.TestCase):
    def keys_used(self, text):
        return set(re.findall(r"keys::(k[A-Z]\w+)", text))

    def test_every_setting_the_launcher_offers_reaches_the_game(self):
        runtime = self.keys_used(RUNTIME)
        launcher_only = {"kGameSource", "kLastExit", "kWindowed", "kBorderless", "kLetterbox", "kStretch",
                         "kDefaultMonitor", "kDefaultFilter", "kDefaultCursorSpeed", "kCursorSpeedMin",
                         "kCursorSpeedMax", "kDefaultStickDeadzone", "kStickDeadzoneMin", "kStickDeadzoneMax",
                         "kDefaultTriggerThreshold", "kTriggerThresholdMin", "kTriggerThresholdMax"}
        for key in self.keys_used(PAGES) - launcher_only:
            self.assertIn(key, runtime | {"kDisplayModes"}, key)

    def test_every_key_is_declared_once(self):
        for key in self.keys_used(PAGES) | self.keys_used(RUNTIME):
            self.assertEqual(len(re.findall(r"\b%s\b\s*(\[\]|=)" % key, SETTINGS)), 1, key)

    def test_no_audio_settings_remain(self):
        for text in (LAUNCHER, PAGES, RUNTIME, SETTINGS):
            self.assertIsNone(re.search(r'"audio\.(?!h")\w', text))
        self.assertNotIn("master_volume\")", RUNTIME)
        self.assertIn("Migrate(", RUNTIME)
        self.assertIn("Migrate(", read("src", "launcher", "settings_store.cpp"))

    def test_the_game_has_no_second_settings_file(self):
        self.assertNotIn("controller.ini", RUNTIME)
        self.assertNotIn("present_ini", PRESENT)
        self.assertNotIn("GetPrivateProfileString", PRESENT)

class OptionsAndInputContractTests(unittest.TestCase):
    def test_the_f10_menu_has_no_controller_row_or_controls_section(self):
        menu = read("src", "runtime", "settings_menu.c") + read("src", "runtime", "settings_menu.h")
        self.assertNotIn("SM_CONTROLLER", menu)
        self.assertNotIn('"Controls"', menu)
        self.assertNotIn('"Controller"', menu)
        self.assertIn("SM_INFINITE_HEALTH", menu)
        self.assertIn("SM_INFINITE_ALLY_HEALTH", menu)
        self.assertLess(menu.index("SM_INFINITE_HEALTH,"), menu.index("SM_INFINITE_ALLY_HEALTH,"))
        self.assertLess(menu.index("SM_INFINITE_ALLY_HEALTH,"), menu.index("SM_UNLOCK_DOORS,"))
        self.assertIn("SM_UNLOCK_DOORS", menu)
        self.assertIn("SM_UNARMED_DAMAGE", menu)
        self.assertNotIn("v.controller", RUNTIME)
        self.assertIn("SetSetting(keys::kController, g_pad_config.enabled", RUNTIME)  # the launcher's setting still applies
        self.assertIn('ui.Toggle("Controller"', PAGES)

    def test_the_game_options_have_one_owner(self):
        self.assertNotIn("kMouseSensitivity", SETTINGS + PAGES + RUNTIME)
        self.assertNotIn("ApplyConfigSettings", RUNTIME)
        self.assertIn("UpdateGameConfig", RUNTIME)

    def test_b_no_longer_skips_a_movie(self):
        pad = read("src", "runtime", "gamepad.c") + read("src", "runtime", "gamepad.h")
        self.assertNotIn("b_consumed", pad)
        self.assertNotIn("B skips", pad)
        self.assertIn("sk_skip_movie_step", RUNTIME)
        self.assertIn("sk_skip_target(", RUNTIME)

    def test_the_new_overrides_are_registered_in_the_lift(self):
        lift = read("tools", "run_lift.py")
        for address, host in {"0x4367A0": "sk_apply_damage", "0x4B6FF1": "sos_midi_set_song_volume",
                              "0x422D69": "sk_option_adjusted", "0x422D9F": "sk_option_adjusted",
                              "0x422E2F": "sk_option_adjusted", "0x415607": "sk_party_melee",
                              "0x464FB0": "sk_projectile_hit", "0x495DC0": "sk_effect_impact",
                              "0x4359B0": "sk_monster_damage", "0x41554E": "sk_melee_components",
                              "0x4156C2": "sk_monster_strike"}.items():
            self.assertRegex(lift, r'%s: "%s"' % (address, host))

    def test_the_mouse_setting_scales_moves_in_the_presenter_not_positions(self):
        self.assertIn("sk_pointer_move", PRESENT)
        self.assertIn("pointer_percent", RUNTIME)
        self.assertNotIn("0x0F", PRESENT)

    def test_every_hotkey_comes_from_one_table(self):
        hotkeys = read("src", "runtime", "hotkeys.c")
        self.assertIn("k_hotkeys", hotkeys)
        self.assertNotIn("switch (vk)", hotkeys)
        menu = read("src", "runtime", "settings_menu.c")
        self.assertIn("sk_hotkey_label", menu)
        for text in ('"F11 switches', '"F12 switches', '"F9 switches', '"F6 switches'):
            self.assertNotIn(text, RUNTIME)


class HotkeyDocumentationTests(unittest.TestCase):
    def test_every_hotkey_is_documented_on_the_controls_page(self):
        policy = read("src", "runtime", "hotkeys.c")
        documented = {"SK_VK_F6": "F6", "SK_VK_F9": "F9", "SK_VK_F10": "F10", "SK_VK_F11": "F11",
                      "SK_VK_F12": "F12"}
        for constant, name in documented.items():
            self.assertRegex(policy, r"\{SK_KEY_\w+, %s," % constant)
            self.assertRegex(PAGES, r'ui\.Info\("[^"]+", "%s' % name)
        self.assertIn("Alt+Enter", PAGES)
        self.assertRegex(PAGES, r'ui\.Info\("[^"]+", "F1"')
        self.assertIn("Alt+F4", PAGES)


if __name__ == "__main__":
    unittest.main()


class StorageContractTests(unittest.TestCase):
    def test_the_data_stays_out_of_the_repository_and_of_packages(self):
        ignored = read(".gitignore").split()
        for pattern in ("/game/", "/user/", "/logs/", "*.dmp", "*.crash.txt", "scene_capture_*/", "build/"):
            self.assertIn(pattern, ignored)
        packaging = read("packaging", "README.md")
        for folder in ("game/", "user/", "logs/", "scene_capture", ".dmp"):
            self.assertIn(folder, packaging)

    def test_no_code_reads_the_old_default_data_folder(self):
        for parts in (("src", "core", "paths.cpp"), ("src", "runtime", "main.cpp"), ("src", "launcher", "main.cpp"),
                      ("src", "launcher", "launcher_pages.cpp"), ("src", "core", "install.cpp"), ("src", "core", "settings.cpp")):
            self.assertNotIn("LOCALAPPDATA", read(*parts), parts)
            self.assertNotIn("Stonekeep Recompiled\\\\", read(*parts), parts)

    def test_there_is_no_migration_tool_or_warning(self):
        for parts in (("src", "core", "migrate.cpp"), ("src", "core", "migrate.h"), ("tools", "migrate.cpp")):
            self.assertFalse(os.path.exists(os.path.join(ROOT, *parts)), parts)
        for parts in (("CMakeLists.txt",), ("CMakePresets.json",), ("tools", "build.ps1"), ("src", "launcher", "main.cpp"),
                      ("src", "launcher", "launcher_pages.cpp"), ("README.md",)):
            text = read(*parts)
            for needle in ("stonekeep_migrate", "HasLegacyData", "Data from a previous version", "RunMigration"):
                self.assertNotIn(needle, text, (parts, needle))

    def test_no_member_is_read_from_a_translated_c_string(self):
        # Tr returns const char* for a literal or a char array, so `.c_str()` there does not compile.
        misuse = re.compile(r'\bTr\(\s*(?:"(?:[^"\\]|\\.)*"|k[A-Z]\w*)\s*\)\s*\.')
        self.assertRegex("Tr(kSupportedFormats).c_str()", misuse)
        for folder, _, names in os.walk(os.path.join(ROOT, "src")):
            for name in names:
                if name.endswith(".cpp"):
                    self.assertNotRegex(read(folder, name), misuse, name)

    def test_the_game_and_the_launcher_resolve_paths_in_one_place(self):
        for text in (RUNTIME, LAUNCHER, PAGES):
            self.assertNotIn("current_path()", text)
            self.assertNotIn("GetCurrentDirectory", text)

    def test_one_fault_handler_reports_the_crash(self):
        guard = read("src", "runtime", "crash_guard.c")
        dos32 = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        self.assertIn("dos32_on_fault", dos32)
        self.assertIn("dos32_on_fault", RUNTIME)
        self.assertEqual(guard.count("AddVectoredExceptionHandler"), 0)
        self.assertEqual(dos32.count("AddVectoredExceptionHandler"), 1)
        self.assertIn("SetUnhandledExceptionFilter", guard)
        self.assertNotIn("SetUnhandledExceptionFilter", RUNTIME)

    def test_the_game_files_are_redirected_through_the_virtual_filesystem(self):
        vfs = read("src", "core", "save_vfs.cpp")
        header = read("src", "core", "save_vfs.h")
        dos32_header = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.h")

        # the runtime hands every path of the DOS layer to the shared mapping and keeps none of the rules itself
        self.assertIn("dos32_map_path = MapSavePath;", RUNTIME)
        mapper = RUNTIME[RUNTIME.index('extern "C" const char* MapSavePath('):RUNTIME.index("// For the crash report")]
        self.assertIn("sk::MapDosPath(g_save_roots, g_slot_save.slot, path, static_cast<sk::PathOp>(op), buf, size, &redirect_log)", mapper)
        self.assertIn("return mapped.path;", mapper)
        self.assertNotIn("MapGamePath", RUNTIME)
        self.assertNotIn("UpdateGameConfig(", RUNTIME)
        self.assertIn("UpdateGameConfigFile", RUNTIME)
        self.assertIn("src/core/save_vfs.cpp", read("CMakeLists.txt"))

        # the cast of the DOS layer's operation is only valid while both enumerations keep their order
        dos_ops = [name.replace("_", "").lower() for name in re.findall(r"^\s*DOS32_PATH_(\w+)", dos32_header, re.M)]
        vfs_ops = [name[1:].lower() for name in re.findall(r"\b(k[A-Z]\w*)", re.search(r"enum class PathOp \{([^}]*)\}", header).group(1))]
        self.assertEqual(dos_ops, vfs_ops, "save_vfs.h PathOp and dos32.h dos32_path_op differ in order")

        # a player's file always gets a path of its own: a folder that cannot be made fails the open instead of using the game folder
        mapping = vfs[vfs.index("bool MapGamePath("):vfs.index("const char* FitDosPath(")]
        self.assertIn("StorageFor(roots, relative)", mapping)
        self.assertIn("*out = PathToUtf8(target);", mapping)
        self.assertIn("std::filesystem::copy_file(original, target", mapping)
        self.assertRegex(mapping, r"case PathOp::kCreate:\s*case PathOp::kMkdir:\s*MakeParents\(target, error\);")
        self.assertNotIn("*out = PathToUtf8(original)", mapping)

        # a path that does not fit the DOS buffer is never cut: reads and searches stay as they are, changes fail
        fit = vfs[vfs.index("const char* FitDosPath("):vfs.index("DosPath MapDosPath(")]
        self.assertIn("op == PathOp::kRead || op == PathOp::kFind", fit)
        self.assertIn("buf[0] = 0;", fit)
        self.assertIn("std::memcpy(buf, mapped.c_str(), mapped.size() + 1);", fit)

        # the pending save of a slot goes first, then the class of the file, and the result is the redirected path
        dispatch = vfs[vfs.index("DosPath MapDosPath("):]
        self.assertIn("MapPendingSave(roots.saves_dir, pending_slot", dispatch)
        self.assertIn("MapGamePath(roots, path, op, &mapped, &error)", dispatch)
        self.assertIn("if (!redirected) return {};", dispatch)
        self.assertIn("FitDosPath(op, mapped, buf, size, &too_long)", dispatch)
        self.assertIn("return {fitted, true};", dispatch)
