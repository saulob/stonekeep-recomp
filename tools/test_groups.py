#!/usr/bin/env python3
"""The test groups of tools/test_groups.json for tools/test.sh, and the checks that keep that file honest.

    test_groups.py groups --platform linux [--focus NAME]     one line per group, fields separated by |
    test_groups.py targets --platform linux --groups a,b      the build targets those groups need
    test_groups.py needs --names a,b                          why a real-data group cannot run here: name|reason lines
    test_groups.py data-environment                           the variables that hand real game data to a test
    test_groups.py validate                                   every CTest test, test file and script is classified
    test_groups.py estimate|record --history FILE ...         the duration history shared with tools/test.ps1

Nothing here runs a test or reads game data, except `needs`, which only looks for the files a real-data group reads."""
import argparse
import glob
import importlib.util
import json
import os
import re
import statistics
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MANIFEST = os.path.join(ROOT, "tools", "test_groups.json")
HISTORY_SCHEMA = 1
HISTORY_SAMPLES = 8


def load(path=MANIFEST):
    with open(path, encoding="utf-8") as handle:
        return json.load(handle)


def applies(group, platform):
    return platform in group.get("platforms", ("windows", "linux"))


def real_data(group):
    """A group that reads the original executable (read only): only a focus other than the default, or its name, selects it."""
    return bool(group.get("real_data"))


def select(manifest, platform, focus=None, names=None):
    """The groups of one run, in manifest order: the self-contained suite, one focus, or the named groups."""
    groups = [group for group in manifest["groups"] if applies(group, platform)]
    if not names and (not focus or focus == manifest["default_focus"]):
        groups = [group for group in groups if not real_data(group)]
    if names:
        unknown = sorted(set(names) - {group["name"] for group in manifest["groups"]})
        if unknown:
            raise SystemExit("unknown group: " + ", ".join(unknown))
        return [group for group in groups if group["name"] in names]
    if focus:
        if focus not in manifest["focus"]:
            raise SystemExit("unknown focus %s; known: %s" % (focus, ", ".join(sorted(manifest["focus"]))))
        wanted = set(manifest["focus"][focus])
        return [group for group in groups if group["name"] in wanted or group.get("always")]
    return groups


def command_of(group, platform):
    """The words of a command or script group on this platform, joined by spaces (none of them holds one)."""
    if group["kind"] == "command":
        return " ".join(group["command"])
    if group["kind"] == "script":
        return " ".join(group.get(platform, ()))
    return ""


def targets_of(groups, extra=(), skip=()):
    found = []
    for group in groups:
        if group["name"] in skip:
            continue
        for target in group.get("targets", ()):
            if target not in found:
                found.append(target)
    for target in extra:
        if target not in found:
            found.append(target)
    return found


def unmet(group):
    """Why this real-data group cannot run with the interpreter that runs this script, or an empty list."""
    reasons = []
    for need in group.get("requires", ()):
        if need == "lifted":
            if not glob.glob(os.path.join(ROOT, "src", "recomp", "gen", "recomp_*.c")):
                reasons.append("src/recomp/gen holds no generated recompilation (lift the original SK.EXE: tools/build.ps1 or tools/build.sh)")
        elif need == "original_exe":
            sys.path.insert(0, os.path.join(ROOT, "tools"))
            import sk_maps

            if not os.path.isfile(sk_maps.game_exe(sk_maps.default_game_dir())):
                reasons.append("the original SK.EXE is not in game/prepared/<edition> (import an edition first) and STONEKEEP_CODE_EXE names none")
        elif need == "unicorn":
            missing = [name for name in ("unicorn", "capstone") if importlib.util.find_spec(name) is None]
            if missing:
                reasons.append("this Python lacks %s (tools/setup.ps1 -Research creates build/research-venv with them)" % " and ".join(missing))
        else:
            reasons.append("unknown requirement %s" % need)
    return reasons


def ctest_names_in_cmake(text=None):
    """The names add_test(NAME x ...) registers in CMakeLists.txt, with the foreach that expands the audio tests."""
    if text is None:
        with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as handle:
            text = handle.read()
    names = set()
    for token in re.findall(r"add_test\(\s*NAME\s+(\S+)", text):
        variable = re.fullmatch(r"\$\{(\w+)\}", token)
        if not variable:
            names.add(token)
            continue
        loop = re.search(r"foreach\(\s*%s((?:\s+\w+)+)\s*\)" % variable.group(1), text)
        names.update(loop.group(1).split() if loop else ())
    return names


def problems(manifest=None):
    """What is wrong with the classification of tests: each one is a self-contained group or a named research check."""
    manifest = manifest or load()
    found = []
    names = [group["name"] for group in manifest["groups"]]
    for name in sorted({name for name in names if names.count(name) > 1}):
        found.append("group %s is listed twice" % name)
    grouped = {test for group in manifest["groups"] if group["kind"] == "ctest" for test in group["tests"]}
    research = set(manifest["research"]["melee_flow"]["tests"])
    registered = ctest_names_in_cmake()
    for test in sorted(registered - grouped - research):
        found.append("CTest test %s is in no group" % test)
    for test in sorted((grouped | research) - registered):
        found.append("group names CTest test %s, which CMakeLists.txt does not register" % test)
    for test in sorted(grouped & research):
        found.append("%s is both self-contained and research" % test)
    for focus, members in manifest["focus"].items():
        for member in members:
            if member not in names:
                found.append("focus %s names the unknown group %s" % (focus, member))
    if manifest["default_focus"] not in manifest["focus"]:
        found.append("the default focus is not a focus")
    by_name = {group["name"]: group for group in manifest["groups"]}
    for member in manifest["focus"].get(manifest["default_focus"], ()):
        if real_data(by_name.get(member, {})):
            found.append("the default focus runs the real-data group %s" % member)
    for group in manifest["groups"]:
        if real_data(group):
            if not group.get("requires"):
                found.append("real-data group %s names no requirement" % group["name"])
            if not group.get("essential"):
                found.append("real-data group %s is not essential, so a skip would pass silently" % group["name"])
            if not any(group["name"] in members for focus, members in manifest["focus"].items() if focus != manifest["default_focus"]):
                found.append("real-data group %s is in no focus" % group["name"])
        elif group.get("requires") or group.get("essential") or group.get("interpreter"):
            found.append("group %s declares real-data fields but is not real_data" % group["name"])
    tests_dir = os.path.join(ROOT, "tests")
    modules = {module for group in manifest["groups"] if group["kind"] == "python" for module in group["modules"]}
    for module in sorted(modules):
        if not os.path.isfile(os.path.join(tests_dir, module + ".py")):
            found.append("group module tests/%s.py does not exist" % module)
    research_files = set()
    for check in manifest["research"]["checks"] + manifest["research"]["capture_checks"] + [manifest["research"]["edition_text"]]:
        for part in check["command"]:
            match = re.match(r"(?:tests\.|tests/)(\w+)", part)
            if match:
                research_files.add(match.group(1))
    for name in sorted(f[:-3] for f in os.listdir(tests_dir) if re.match(r"test_\w+\.py$", f)):
        if name not in modules and name not in research_files:
            found.append("tests/%s.py is neither a self-contained group nor a research check" % name)
    return found


def run_python(modules, require_all=False):
    """The modules of one group in one process, the way `unittest discover -s tests` loads them. Skips are counted, never hidden;
    with require_all (an essential group) a skip makes the run incomplete, exit code 3."""
    import unittest

    tests_dir = os.path.join(ROOT, "tests")
    sys.path.insert(0, tests_dir)
    os.chdir(ROOT)
    suite = unittest.TestSuite()
    skipped = []
    for module in modules:
        try:
            suite.addTests(unittest.defaultTestLoader.loadTestsFromName(module))
        except unittest.SkipTest as skip:
            skipped.append((module, str(skip)))
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    skipped += [(str(test), reason) for test, reason in result.skipped]
    reasons = {}
    for _test, reason in skipped:
        reasons[reason] = reasons.get(reason, 0) + 1
    for reason, count in sorted(reasons.items()):
        print("skipped %d: %s" % (count, reason))
    print("python group: %d run, %d skipped, %d failed" % (result.testsRun, len(skipped), len(result.failures) + len(result.errors)))
    if not result.wasSuccessful():
        return 1
    if require_all and (skipped or not result.testsRun):
        print("INCOMPLETE: %d essential check(s) did not run; the group is not a pass" % max(len(skipped), 1))
        return 3
    return 0


def read_history(path):
    """(history, writable): a missing, unreadable or older file starts empty; a newer schema is read-only to this script."""
    empty = {"schema": HISTORY_SCHEMA, "groups": {}, "runs": {}}
    try:
        with open(path, encoding="utf-8") as handle:
            data = json.load(handle)
    except FileNotFoundError:
        return empty, True
    except (OSError, ValueError):
        return empty, True
    if not isinstance(data, dict) or not isinstance(data.get("schema"), int):
        return empty, True
    if data["schema"] > HISTORY_SCHEMA:
        return empty, False
    if data["schema"] < HISTORY_SCHEMA:
        return empty, True
    data.setdefault("groups", {})
    data.setdefault("runs", {})
    return data, True


def estimate(data, platform, mode, group, nominal):
    """What a group should take: its own recent passes in this mode, else any mode on this platform, else the nominal guess."""
    def seconds(key):
        return [float(sample["seconds"]) for sample in data["groups"].get(key, ()) if float(sample.get("seconds", 0)) > 0]

    own = seconds("%s|%s|%s" % (platform, mode, group))
    if own:
        return statistics.median(own), True, own[-1]
    other = []
    for key in data["groups"]:
        parts = key.split("|", 2)
        if len(parts) == 3 and parts[0] == platform and parts[2] == group:
            other += seconds(key)
    if other:
        return statistics.median(other), False, None
    return float(nominal), False, None


def append_sample(table, key, sample):
    samples = list(table.get(key, ()))
    samples.append(sample)
    table[key] = samples[-HISTORY_SAMPLES:]


def write_history(path, data):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    partial = "%s.%d.tmp" % (path, os.getpid())
    with open(partial, "w", encoding="utf-8", newline="\n") as handle:
        json.dump({"schema": HISTORY_SCHEMA, "groups": dict(sorted(data["groups"].items())), "runs": dict(sorted(data["runs"].items()))},
                  handle, indent=2)
        handle.write("\n")
    os.replace(partial, path)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    groups = sub.add_parser("groups")
    groups.add_argument("--platform", required=True)
    groups.add_argument("--focus")
    groups.add_argument("--names", default="")
    targets = sub.add_parser("targets")
    targets.add_argument("--platform", required=True)
    targets.add_argument("--focus")
    targets.add_argument("--names", default="")
    targets.add_argument("--exclude", default="")
    need = sub.add_parser("needs")
    need.add_argument("--names", required=True)
    sub.add_parser("data-environment")
    sub.add_parser("default-focus")
    python = sub.add_parser("run-python")
    python.add_argument("--require-all", action="store_true")
    python.add_argument("modules", nargs="+")
    sub.add_parser("validate")
    est = sub.add_parser("estimate")
    rec = sub.add_parser("record")
    many = sub.add_parser("estimates")
    many.add_argument("--history", required=True)
    many.add_argument("--platform", required=True)
    many.add_argument("--mode", required=True)
    many.add_argument("--names", required=True)
    done = sub.add_parser("record-run")
    done.add_argument("--history", required=True)
    done.add_argument("--platform", required=True)
    done.add_argument("--mode", required=True)
    done.add_argument("--results", required=True, help="a file of name|status|seconds|checks lines")
    done.add_argument("--total", type=float, required=True)
    done.add_argument("--complete", type=int, default=0)
    for command in (est, rec):
        command.add_argument("--history", required=True)
        command.add_argument("--platform", required=True)
        command.add_argument("--mode", required=True)
    est.add_argument("--group", required=True)
    est.add_argument("--nominal", type=float, default=60)
    rec.add_argument("--group")
    rec.add_argument("--seconds", type=float, required=True)
    rec.add_argument("--checks", type=int)
    rec.add_argument("--run", help="record a whole run under this key instead of a group")
    rec.add_argument("--groups-count", type=int, default=0)
    args = parser.parse_args(argv)
    manifest = load()
    if args.command in ("groups", "targets"):
        names = [name for name in args.names.split(",") if name]
        chosen = select(manifest, args.platform, args.focus, names)
        if args.command == "targets":
            for target in targets_of(chosen, skip={name for name in args.exclude.split(",") if name}):
                print(target)
            return 0
        for group in chosen:
            print("|".join([group["name"], group["kind"], group.get("lane", "main"), "1" if group.get("timing") else "0",
                             str(group.get("nominal", 60)), ",".join(group.get("tests", ())), ",".join(group.get("targets", ())),
                             ",".join(group.get("modules", ())), group.get("directory", ""), command_of(group, args.platform),
                             "1" if real_data(group) else "0", "1" if group.get("essential") else "0",
                             group.get("interpreter", ""), group["title"]]))
        return 0
    if args.command == "needs":
        by_name = {group["name"]: group for group in manifest["groups"]}
        for name in [name for name in args.names.split(",") if name]:
            reasons = unmet(by_name[name])
            if reasons:
                print("%s|%s" % (name, "; ".join(reasons)))
        return 0
    if args.command == "run-python":
        return run_python(args.modules, args.require_all)
    if args.command == "default-focus":
        print(manifest["default_focus"])
        return 0
    if args.command == "data-environment":
        print("\n".join(manifest["data_environment"]))
        return 0
    if args.command == "validate":
        found = problems(manifest)
        print("\n".join(found))
        return 1 if found else 0
    data, writable = read_history(args.history)
    if args.command == "estimates":
        nominal = {group["name"]: group.get("nominal", 60) for group in manifest["groups"]}
        for name in [name for name in args.names.split(",") if name]:
            seconds, known, previous = estimate(data, args.platform, args.mode, name, nominal.get(name, 60))
            print("%s|%.2f|%d|%s" % (name, seconds, known, "" if previous is None else "%.2f" % previous))
        return 0
    if args.command == "record-run":
        if not writable:
            return 0
        stamp = time.strftime("%Y-%m-%dT%H:%M:%S")
        passed = 0
        skipped = []
        with open(args.results, encoding="utf-8") as handle:
            for line in handle:
                name, status, seconds, checks = (line.rstrip("\n").split("|") + ["", "", "", ""])[:4]
                if status == "SKIPPED":
                    skipped.append(name)
                if status != "PASS" or not seconds:
                    continue
                sample = {"seconds": round(float(seconds), 2), "at": stamp}
                if checks:
                    sample["checks"] = int(checks)
                append_sample(data["groups"], "%s|%s|%s" % (args.platform, args.mode, name), sample)
                passed += 1
        if args.complete:
            key = args.mode + ("|without " + ", ".join(sorted(skipped)) if skipped else "")
            append_sample(data["runs"], key, {"seconds": round(args.total, 2), "at": stamp, "groups": passed})
        write_history(args.history, data)
        return 0
    if args.command == "estimate":
        seconds, known, previous = estimate(data, args.platform, args.mode, args.group, args.nominal)
        print("%.2f\t%d\t%s" % (seconds, known, "" if previous is None else "%.2f" % previous))
        return 0
    if not writable:
        return 0
    stamp = time.strftime("%Y-%m-%dT%H:%M:%S")
    if args.run:
        append_sample(data["runs"], args.run, {"seconds": round(args.seconds, 2), "at": stamp, "groups": args.groups_count})
    else:
        sample = {"seconds": round(args.seconds, 2), "at": stamp}
        if args.checks is not None:
            sample["checks"] = args.checks
        append_sample(data["groups"], "%s|%s|%s" % (args.platform, args.mode, args.group), sample)
    write_history(args.history, data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
