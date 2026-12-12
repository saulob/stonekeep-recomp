"""The port's party_has (src/runtime/objectives.c) against SK.EXE's own answers over inventories of our own: records
them under Unicorn (tools/unicorn/party_has_cases.py) in a temporary folder and runs stonekeep_objective_tests on them.
    <research python> tests/party_has_retail.py <stonekeep_objective_tests>
Skipped without the installed game."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import sk_maps  # noqa: E402


def main(argv):
    if len(argv) != 1:
        print(__doc__)
        return 2
    game = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
    if not os.path.isfile(sk_maps.game_exe(game)):
        print("party_has: no installed game, skipped")
        return 0
    environment = dict(os.environ, STONEKEEP_GAME=game, STONEKEEP_GAME_DIR=game)
    with tempfile.TemporaryDirectory(prefix="skparty-") as directory:
        cases = os.path.join(directory, "party_has.bin")
        generator = os.path.join(ROOT, "tools", "unicorn", "party_has_cases.py")
        done = subprocess.run([sys.executable, "-B", generator, cases], env=environment, timeout=90)
        if done.returncode:
            return done.returncode
        environment["STONEKEEP_PARTY_CASES"] = cases
        return subprocess.run([argv[0]], env=environment, timeout=25).returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
