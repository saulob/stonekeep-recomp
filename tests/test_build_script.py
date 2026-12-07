import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def script():
    with open(os.path.join(ROOT, "build.ps1"), encoding="utf-8") as handle:
        return handle.read()


class BuildScriptTests(unittest.TestCase):
    def parameter_names(self):
        block = script()[script().index("param("):]
        block = block[:block.index("\n)")]
        return {name.lower() for name in re.findall(r"\$(\w+)\s*(?:=|,|$)", block, re.M)}

    def test_no_variable_shadows_a_parameter(self):
        text = script()
        body = text[text.index("\n)") + 2:]
        assigned = set()
        for match in re.finditer(r"foreach\s*\(\s*\$(\w+)\s+in|^\s*\$(\w+)\s*=", body, re.M):
            assigned.add((match.group(1) or match.group(2)).lower())
        clash = self.parameter_names() & assigned
        self.assertFalse(clash, "case-insensitive clash with parameters: %s" % sorted(clash))

    def test_one_product_and_run_starts_it(self):
        text = script()
        self.assertNotIn("$Target", text)
        self.assertNotIn("stonekeep_launcher", text)
        self.assertIn("'stonekeep.exe'", text[text.index("$process = Start-Process") - 200:text.index("$process = Start-Process")])

    def test_tools_entry_point_forwards_to_the_root_script(self):
        with open(os.path.join(ROOT, "tools", "build.ps1"), encoding="utf-8") as handle:
            self.assertIn("build.ps1') @args", handle.read())


if __name__ == "__main__":
    unittest.main()
