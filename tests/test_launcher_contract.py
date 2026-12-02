import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as handle:
        return handle.read()


LAUNCHER = read("src", "launcher", "main.cpp")
PAGES = read("src", "launcher", "launcher_pages.cpp")
RUNTIME = read("src", "runtime", "main.cpp")
SETTINGS = read("src", "core", "settings.h")
PRESENT = read("src", "runtime", "present", "present_win.c")


class LauncherDpiTests(unittest.TestCase):
    def test_fonts_are_logical_and_the_display_scale_is_applied_once(self):
        self.assertIn("LoadSystemFonts(trg::layout::kTextBody)", LAUNCHER)
        self.assertIn("FontScaleDpi", LAUNCHER)
        self.assertIn("SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x", LAUNCHER)
        self.assertNotIn("ScaleAllSizes", LAUNCHER)

    def test_window_size_follows_the_display_scale(self):
        self.assertIn("ScaledWindowSize(1280, 720", LAUNCHER)
        self.assertIn("SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN", LAUNCHER)


class SettingsContractTests(unittest.TestCase):
    def keys_used(self, text):
        return set(re.findall(r"keys::(k[A-Z]\w+)", text))

    def test_every_setting_the_launcher_offers_reaches_the_game(self):
        runtime = self.keys_used(RUNTIME)
        launcher_only = {"kGameSource", "kLastExit", "kWindowed", "kBorderless", "kLetterbox", "kStretch",
                         "kDefaultMonitor", "kDefaultFilter", "kDefaultCursorSpeed", "kCursorSpeedMin",
                         "kCursorSpeedMax", "kDefaultStickDeadzone", "kStickDeadzoneMin", "kStickDeadzoneMax",
                         "kDefaultTriggerThreshold", "kTriggerThresholdMin", "kTriggerThresholdMax",
                         "kDefaultMouseSensitivity"}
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


class HotkeyDocumentationTests(unittest.TestCase):
    def test_every_hotkey_is_documented_on_the_controls_page(self):
        policy = read("src", "runtime", "hotkeys.c")
        documented = {"SK_VK_F6": "F6", "SK_VK_F9": "F9", "SK_VK_F10": "F10", "SK_VK_F11": "F11",
                      "SK_VK_F12": "F12"}
        for constant, name in documented.items():
            self.assertIn("case %s" % constant, policy)
            self.assertRegex(PAGES, r'ui\.Info\("[^"]+", "%s' % name)
        self.assertIn("Alt+Enter", PAGES)
        self.assertIn("Alt+F4", PAGES)


if __name__ == "__main__":
    unittest.main()
