import os
import re
import unittest

from source_text import SourceText

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as handle:
        return SourceText(handle.read(), "/".join(map(str, parts)))


class Dos32PatchTests(unittest.TestCase):
    def test_irq_restores_the_interrupt_flag(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        body = source[source.index("static void irq(int v)"):source.index("int dos32_irq")]
        self.assertIn("int if_at_entry = g_if;", body)
        self.assertLess(body.index("call_guest"), body.index("g_if = if_at_entry;"))

    def test_resolve_hook_is_consulted_before_modules(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        body = source[source.index("recomp_func_t recomp_lookup_manual"):]
        self.assertLess(body.index("dos32_resolve_hook"), body.index("module_lookup(va)"))

    def test_every_failed_file_operation_is_counted(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        body = source[source.index("static void int21(regs_t* r)"):source.index("static void int10(regs_t* r)")]
        self.assertEqual(body.count("file_error("), 5)
        self.assertIn('close_handle(h)) { file_error("close", fh_name[h], errno); FAIL(r, 5);', body)
        self.assertIn('if (put < 0 || (uint32_t)put != n) file_error("write", ', body)
        self.assertEqual(source.count("file_errors++"), 1)
        report = source[source.index("static void file_error("):source.index("static int path_on_cd")]
        self.assertIn("file_errors++;", report)
        self.assertIn("dos32_file_errors", read("third_party", "pcrecomp", "PATCHES.md"))

    def test_a_missing_file_opened_for_writing_is_not_a_failure_and_a_failed_create_is(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        body = source[source.index("    case 0x3C: case 0x3D: case 0x5B: {"):source.index("    case 0x3E: {")]
        self.assertIn("const int probe = AH(r) == 0x3D && why == ENOENT && use[0];", body)
        self.assertIn("if (fl != _O_RDONLY && !probe) file_error(", body)
        self.assertIn("is not counted", read("third_party", "pcrecomp", "PATCHES.md"))

    def test_a_seek_offset_is_signed_on_every_platform(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        body = source[source.index("    case 0x42: {"):source.index("    case 0x43:")]
        self.assertIn("int32_t off = (int32_t)((uint32_t)CX(r) << 16 | DX(r));", body)
        self.assertNotRegex(body, r"\blong off\b")
        self.assertIn("int 21h 42h", read("third_party", "pcrecomp", "PATCHES.md"))

    def test_patches_are_documented(self):
        notes = read("third_party", "pcrecomp", "PATCHES.md")
        self.assertIn("irq()", notes)
        self.assertIn("dos32_resolve_hook", notes)
        self.assertIn("acts only on the guest thread", notes)

    def test_the_fault_handler_ends_the_process_only_for_the_guest_thread(self):
        source = read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c")
        handler = source[source.index("static LONG CALLBACK on_fault"):source.index("static void watch_faults")]
        guard = handler.index("if (GetCurrentThreadId() != guest_thread_id) return EXCEPTION_CONTINUE_SEARCH;")
        self.assertLess(guard, handler.index("dos32_on_fault(ep)"))
        self.assertLess(guard, handler.index("TerminateProcess"))
        watch = source[source.index("static void watch_faults"):]
        self.assertLess(watch.index("guest_thread_id = GetCurrentThreadId();"), watch.index("AddVectoredExceptionHandler"))

    def test_the_session_marker_survives_a_settings_save(self):
        source = read("src", "runtime", "main.cpp")
        body = source[source.index("void MarkSessionOpen(bool open)"):source.index("void FinishLog(")]
        self.assertIn('g_settings.SetInt("session", "last_exit", -1);', body)
        self.assertIn('g_settings.Remove("session", "last_exit");', body)

    def test_no_debug_instrumentation_is_left(self):
        self.assertNotIn("DEBUG_SAULO", read("third_party", "pcrecomp", "runtime", "dos32", "dos32.c"))
        self.assertNotIn("DEBUG_SAULO", read("CMakeLists.txt"))
        for folder in (("src", "runtime"), ("src", "launcher"), ("assets", "translations")):
            for directory, _, names in os.walk(os.path.join(ROOT, *folder)):
                for name in names:
                    with open(os.path.join(directory, name), encoding="utf-8", errors="replace") as handle:
                        self.assertNotIn("DEBUG_SAULO", SourceText(handle.read(), os.path.relpath(os.path.join(directory, name), ROOT)))


class LiftEntryTests(unittest.TestCase):
    def test_midi_tick_callback_is_lifted_from_its_real_entry(self):
        source = read("tools", "run_lift.py")
        self.assertRegex(source, r"LINEAR_ENTRIES\s*=\s*\{0x4BEEE6:\s*0x4BEEFC\}")

    def test_overrides_do_not_replace_the_voice_index_with_a_stub(self):
        host = read("src", "runtime", "hmi_host.c")
        body = host[host.index("void hmi_midi_init"):host.index("void hmi_midi_driver")]
        self.assertIn("lifted();", body)

    def test_every_sos_override_returns_to_its_caller(self):
        host = read("src", "runtime", "sos_host.c")
        overrides = re.findall(r"^void (sos_\w+)\(void \(\*lifted\)\(void\)\) \{", host, re.M)
        self.assertGreaterEqual(len(overrides), 10)
        for name in overrides:
            body = host[host.index("void %s(" % name):]
            body = body[:body.index("\n}\n")]
            self.assertTrue("near_return(" in body or "lifted();" in body, name)

    def test_overrides_match_the_host_functions(self):
        lift, hooks = read("tools", "run_lift.py").split("\nCALL_HOOKS = {", 1)
        hooks = hooks[:hooks.index("\n}")]
        hosts = read("src", "runtime", "menu_state.c") + read("src", "runtime", "door_unlock.c") + read("src", "runtime", "movie_clock.c") + read("src", "runtime", "exit_text.c") + read("src", "runtime", "noclip.c") + read("src", "runtime", "inventory_hook.c")
        for name in re.findall(r'0x[0-9A-F]{6}: "(\w+)"', hooks):
            self.assertIn("void %s(void) {" % name, hosts, name)
        names = set(re.findall(r'0x[0-9A-F]{6}: "(\w+)"', lift))
        sources = read("src", "runtime", "sos_host.c") + read("src", "runtime", "hmi_host.c") + read("src", "runtime", "gfx_trace.h") + read("src", "runtime", "menu_state.c") + read("src", "runtime", "infinite_health.c") + read("src", "runtime", "sk_levels.c") + read("src", "runtime", "damage_multiplier.c") + read("src", "runtime", "noclip.c") + read("src", "runtime", "movie_clock.c") + read("src", "runtime", "exit_text.c") + read("src", "runtime", "inventory_hook.c") + read("src", "runtime", "journal_hook.c")
        for name in names:
            self.assertIn("void %s(void (*lifted)(void))" % name, sources, name)

    def test_save_rows_follow_the_screen_copy(self):
        trace = read("src", "runtime", "gfx_trace.c")
        flip = trace[trace.index("void gfx_present_screen("):trace.index("void gfx_capture_start(")]
        self.assertLess(flip.index("sk_menu_begin_present()"), flip.index("lifted();"))
        self.assertLess(flip.index("lifted();"), flip.index("sk_menu_end_present()"))
        host = read("src", "runtime", "main.cpp")
        frame = host[host.index("int GameFrame("):host.index("bool SkipBlocked(")]
        self.assertIn("menu_hd::read_frame(dos32_frame,", frame)
        self.assertIn("saves.update(menu, visible_page, rows)", frame)

    def test_midi_driver_loader_is_the_games_own_code(self):
        host = read("src", "runtime", "hmi_host.c")
        body = host[host.index("void hmi_midi_driver"):]
        self.assertIn("lifted();", body)
        self.assertNotIn("return_to_caller(", body)


if __name__ == "__main__":
    unittest.main()
