#!/usr/bin/env python3
"""Per-edition validation of the real installations, the same on Windows and Linux.

    python tools/edition_matrix.py --validate <stonekeep_validate> --editions-root <folder> --work <temp folder> --out <json>

For every edition the importer recognises it discovers the installation, imports it into a folder under --work, validates the
import, lists every imported file with its SHA-256 (stonekeep_validate --manifest) and checks that the originals were not
touched (size, modification time and SHA-256 of every file and the modification time of every folder under the editions root,
before and after; each difference is reported). One installation imported with and without Interplay's patch archive must give
the same files. The JSON written to --out is what tests/feature_contract.json cites;
--compare checks a Windows and a Linux result against each other.

Nothing here starts the game. Only folders this script created under --work are ever removed, and only when they hold its marker."""
import argparse
import hashlib
import json
import os
import shlex
import subprocess
import sys
import time

MARKER = ".stonekeep-edition-matrix"
# (edition, label, folder under the editions root, extra stonekeep_validate arguments)
EDITIONS = (
    ("gog-en", "GOG English", "EnglishGOG", ()),
    ("gog-fr", "GOG French", "French", ()),
    ("gog-de", "GOG German", "German", ()),
    ("gog-ptbr", "GOG Brazilian Portuguese", "Portuguese_Brazilian", ()),
    ("retail-en", "Retail CD-ROM English (installed copy + ISO)", "Stonekeep-Preinstalled/C/STONEK", ()),
    ("retail-en", "Retail CD-ROM English (CUE + SK_P12.ZIP)", "Stonekeep_1995/stonkeep/STONKEEP", ()),
    ("retail-en", "Retail CD-ROM English (CUE, SK_P12.ZIP ignored)", "Stonekeep_1995/stonkeep/STONKEEP", ("--no-official-patch",)),
    # The CD alone, as its installer would set it up: no installation, no patch, no installer run.
    ("retail-en", "Retail CD-ROM English (ISO alone)", "Stonekeep (1995)(Interplay).iso", ("--cd-alone", "--no-official-patch")),
    ("retail-en", "Retail CD-ROM English (BIN/CUE alone)", "Stonekeep_1995/stonkeep/CD/StoneKeep.cue", ("--cd-alone", "--no-official-patch")),
    ("gog-en", "GOG English (CD folder alone)", "EnglishGOG/CD", ("--cd-alone",)),
    ("gog-fr", "GOG French (CD folder alone)", "French/CD", ("--cd-alone",)),
    ("gog-de", "GOG German (CD folder alone)", "German/CD", ("--cd-alone",)),
    ("gog-ptbr", "GOG Brazilian Portuguese (CD folder alone)", "Portuguese_Brazilian/CD", ("--cd-alone",)),
)
CODE_SHA256 = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2"  # the 1.2 executable every edition's code is


def source_id(tail, options):
    return tail + "".join(" " + option for option in options)


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def find_code_exe(root):
    """The official 1.2 executable among the originals (GOG English SK.EXE, or a PATCH/SK_V12.EXE), read only. Every
    edition plays its code, so the checks that emulate it use this one whatever edition they read the data of."""
    for _edition, _label, tail, _options in EDITIONS:
        base = os.path.join(root, *tail.split("/"))
        for parts in (("SK.EXE",), ("PATCH", "SK_V12.EXE")):
            path = find_ignoring_case(base, *parts)
            if os.path.isfile(path) and os.path.getsize(path) == 1203449 and sha256_of(path) == CODE_SHA256:
                return path
    return None


def snapshot(root, hashed=True):
    """What every file and folder under root is now, by relative path."""

    def fail(error):
        raise error

    state = {}
    for folder, subfolders, names in os.walk(root, onerror=fail):
        subfolders.sort()
        for path, is_folder in [(folder, True)] + [(os.path.join(folder, name), False) for name in sorted(names)]:
            try:
                info = os.stat(path)
                entry = {"mtime_ns": info.st_mtime_ns}
                if not is_folder:
                    entry["size"] = info.st_size
                    if hashed:
                        entry["sha256"] = sha256_of(path)
            except OSError as error:
                entry = {"error": str(error)}
            state[os.path.relpath(path, root)] = entry
    return state


def without_hashes(state):
    return {path: {key: value for key, value in entry.items() if key != "sha256"} for path, entry in state.items()}


def changes(before, after):
    found = []
    for path in sorted(set(before) | set(after)):
        old, new = before.get(path), after.get(path)
        if old is None:
            kind = "created"
        elif new is None:
            kind = "removed"
        elif "error" in old or "error" in new:
            kind = "unreadable"
        elif old == new:
            continue
        elif "size" not in old and "size" not in new:
            kind = "folder touched (an entry in it was created, removed or renamed)"
        elif (old.get("size"), old.get("sha256")) != (new.get("size"), new.get("sha256")):
            kind = "content changed"
        else:
            kind = "timestamp only"
        found.append({"path": path, "change": kind, "before": old, "after": new})
    return found


def describe_entry(entry):
    if entry is None:
        return "absent"
    if "error" in entry:
        return "unreadable: " + entry["error"]
    parts = ["%d bytes" % entry["size"] if "size" in entry else "folder"]
    seconds, nanoseconds = divmod(entry["mtime_ns"], 1000000000)
    parts.append("modified %s.%09d" % (time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(seconds)), nanoseconds))
    if "sha256" in entry:
        parts.append("sha256 " + entry["sha256"])
    return ", ".join(parts)


def describe_change(root, change):
    return "original %s: %s\n   before: %s\n   after:  %s\n   first seen: %s" % (
        change["change"], os.path.normpath(os.path.join(root, change["path"])), describe_entry(change["before"]),
        describe_entry(change["after"]), change.get("seen", "at the final check"))


def run(command, timeout):
    started = time.time()
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired:
        return 124, "", "timeout after %d s" % timeout, time.time() - started
    except OSError as error:
        return 127, "", "%s: %s" % (command[0], error), time.time() - started
    return done.returncode, done.stdout, done.stderr, time.time() - started


def inside(path, folder):
    path, folder = (os.path.normcase(os.path.realpath(item)) for item in (path, folder))
    try:
        return path != folder and os.path.commonpath([path, folder]) == folder
    except ValueError:
        return False


def remove_own_folder(path, work):
    """Removes a folder this script made: inside --work, holding the marker, and never the work folder itself."""
    if not (inside(path, work) and os.path.isfile(os.path.join(path, MARKER))):
        raise RuntimeError("refusing to remove %s" % path)
    for folder, subfolders, names in os.walk(path, topdown=False):
        for name in names:
            os.chmod(os.path.join(folder, name), 0o600)
            os.remove(os.path.join(folder, name))
        for name in subfolders:
            os.rmdir(os.path.join(folder, name))
    os.rmdir(path)


def find_ignoring_case(base, *parts):
    """The path under base whose names match parts regardless of case (a German GOG import keeps its lower-case names)."""
    path = base
    for part in parts:
        match = next((name for name in sorted(os.listdir(path)) if name.lower() == part.lower()), part) if os.path.isdir(path) else part
        path = os.path.join(path, match)
    return path


def run_checks(checks, installed, edition, timeout, code_exe=None):
    """Runs each NAME=command against the imported edition; the game folder reaches the tests as the environment they read."""
    environment = dict(os.environ, STONEKEEP_GAME=installed, STONEKEEP_GAME_DIR=installed,
                       STONEKEEP_VOICES=find_ignoring_case(installed, "CD", "DATA", "VOICES"), STONEKEEP_VOICES_EDITION=edition,
                       STONEKEEP_L10N_PREPARED=os.path.dirname(installed))
    if code_exe:
        environment["STONEKEEP_CODE_EXE"] = code_exe
    music = find_ignoring_case(installed, "CD", "IDATA", "TESTMIDI.HMP")
    if os.path.isfile(music):
        environment["STONEKEEP_HMP"] = music
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    results = {}
    for name, command in checks:
        started = time.time()
        if not os.path.isabs(command[0]) and os.path.isfile(os.path.join(repo, command[0])):
            command = [os.path.join(repo, command[0])] + command[1:]
        try:
            done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                                  timeout=timeout, env=environment, cwd=repo)
            code, text = done.returncode, done.stdout + done.stderr
        except (subprocess.TimeoutExpired, OSError) as error:
            code, text = 124, str(error)
        lines = [line for line in text.strip().splitlines() if line.strip()]
        results[name] = {"ok": code == 0, "seconds": round(time.time() - started, 1), "last": lines[-1][:160] if lines else ""}
    return results


def parse_import(text):
    values = {}
    for line in text.splitlines():
        if ": " in line:
            key, value = line.split(": ", 1)
            values[key.strip()] = value.strip()
    return values


def validate_edition(validate, root, row, work, keep, timeout, checks, index=0, code_exe=None):
    edition, label, tail, options = row
    parent = os.path.join(work, "%02d-%s-%s" % (index, edition, tail.replace("/", "_")))
    result = {"edition": edition, "label": label, "source": source_id(tail, options), "folder": tail, "ok": False}
    native_tail = tail.replace("/", "\\") if os.name == "nt" else tail
    os.makedirs(work, exist_ok=True)
    if os.path.exists(parent):
        result["error"] = "the import folder already exists: " + parent
        return result
    os.makedirs(parent)
    with open(os.path.join(parent, MARKER), "w") as handle:
        handle.write("created by tools/edition_matrix.py\n")
    installed = os.path.join(parent, "prepared", edition)  # the layout the localization checks read
    try:
        command = [validate, "--source", root, "--edition", edition, "--root", native_tail, "--import-to", installed,
                   "--staging", os.path.join(parent, "staging")] + list(options)
        code, out, err, seconds = run(command, timeout)
        imported = parse_import(out)
        result.update(import_ok=imported.get("import ok") == "yes", version=imported.get("version", ""),
                      original=imported.get("original", ""), official_patch_added=imported.get("official patch added") == "yes",
                      scripts_derived=imported.get("scripts made from the release", "-"),
                      cd_extracted=imported.get("cd extracted from image") == "yes",
                      hd_from_cd=imported.get("hard-disk files made from the CD") == "yes", import_seconds=round(seconds, 1))
        if code != 0 or not result["import_ok"]:
            result["error"] = (imported.get("error") or err or out or "exit code %d" % code)[-400:]
            return result
        code, out, err, seconds = run([validate, "--install", installed], timeout)
        checked = parse_import(out)
        result.update(install_ok=checked.get("ok") == "yes", install_id=checked.get("id", ""),
                      exe_sha256=checked.get("SK.EXE SHA-256", ""), executable=checked.get("executable", ""),
                      code_sha256=checked.get("code SHA-256", ""))
        if code != 0 or not result["install_ok"] or result["install_id"] != edition:
            result["error"] = "the imported folder does not validate as %s: %s" % (edition, (out + err)[-300:])
            return result
        code, out, err, seconds = run([validate, "--manifest", installed], max(timeout, 1800))
        last = out.strip().splitlines()[-1] if out.strip() else ""
        if code != 0 or not last.startswith("manifest: "):
            result["error"] = "manifest failed: " + (err or out)[-300:]
            return result
        digest, files, size = last[len("manifest: "):].split()
        result.update(manifest=digest, files=int(files.split("=")[1]), bytes=int(size.split("=")[1]), ok=True)
        if checks:
            result["checks"] = run_checks(checks, installed, edition, timeout, code_exe)
            result["ok"] = all(item["ok"] for item in result["checks"].values())
        return result
    finally:
        if not keep:
            remove_own_folder(parent, work)


def same_source_problems(results):
    """One installation imported with and without the patch archive must give the same prepared files."""
    by_tail = {}
    for result in results:
        by_tail.setdefault(result.get("folder", result["source"]), []).append(result)
    problems = []
    for tail, group in by_tail.items():
        digests = {r.get("manifest") for r in group if r.get("ok")}
        if len(digests) > 1:
            problems.append("%s: the imports of one installation differ (%s)" % (tail, ", ".join(r["source"] for r in group)))
    return problems


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--validate", help="the stonekeep_validate executable")
    parser.add_argument("--editions-root", help="the folder holding the original installations (read only)")
    parser.add_argument("--work", help="a folder outside the repository for the imports")
    parser.add_argument("--out", help="the JSON result")
    parser.add_argument("--platform", default="windows" if os.name == "nt" else "linux")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--check", action="append", default=[], metavar="NAME=COMMAND",
                        help="a command run on every imported edition with STONEKEEP_GAME, STONEKEEP_GAME_DIR and STONEKEEP_VOICES set")
    parser.add_argument("--keep", action="store_true", help="keep the imported folders under --work")
    parser.add_argument("--compare", nargs=2, metavar=("A.json", "B.json"))
    args = parser.parse_args()
    if args.compare:
        a, b = (json.load(open(path, encoding="utf-8")) for path in args.compare)
        rows, bad = [], 0
        for left, right in zip(a["editions"], b["editions"]):
            same = left.get("manifest") and left.get("manifest") == right.get("manifest")
            bad += not same
            rows.append("%-10s %-48s %s" % (left["edition"], left["label"], "identical" if same else "DIFFERENT"))
        print("\n".join(rows))
        return 1 if bad or len(a["editions"]) != len(b["editions"]) else 0
    if not (args.validate and args.editions_root and args.work and args.out):
        parser.error("--validate, --editions-root, --work and --out are needed")
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if os.path.realpath(args.work) == os.path.realpath(repo) or inside(args.work, repo):
        parser.error("--work must be outside the repository")
    args.validate = os.path.abspath(args.validate)
    checks = [(item.split("=", 1)[0], shlex.split(item.split("=", 1)[1])) for item in args.check]
    root = os.path.abspath(args.editions_root)
    if not os.path.isdir(root):
        parser.error("--editions-root is not a folder: " + root)
    for option, path in (("--work", args.work), ("--out", args.out)):
        if inside(path, root) or inside(path + os.sep + "_", root):
            parser.error(option + " must be outside the originals")
    print("hashing the originals", flush=True)
    before = snapshot(root)
    last, seen = without_hashes(before), {}
    results = []
    try:
        code_exe = find_code_exe(root) if checks else None
        if checks:
            print("code executable for the emulated checks: %s" % (code_exe or "none found"), flush=True)
        for index, row in enumerate(EDITIONS):
            print("== %s: %s" % (row[0], row[1]), flush=True)
            result = validate_edition(args.validate, root, row, args.work, args.keep, args.timeout, checks, index, code_exe)
            failed = [name for name, item in result.get("checks", {}).items() if not item["ok"]]
            print("   %s" % ("ok" if result["ok"] else "FAILED: " + (result.get("error") or "checks " + ", ".join(failed))),
                  flush=True)
            results.append(result)
            now = snapshot(root, hashed=False)
            for change in changes(last, now):
                seen.setdefault(change["path"], "after %s, %s" % (row[1], time.strftime("%H:%M:%S")))
                print("   WARNING: original %s: %s" % (change["change"], os.path.join(root, change["path"])), flush=True)
            last = now
    finally:
        print("hashing the originals again", flush=True)
        modified = changes(before, snapshot(root))
        for change in modified:
            if change["path"] in seen:
                change["seen"] = seen[change["path"]]
            print(describe_change(root, change), flush=True)
    untouched = not modified
    same = same_source_problems(results)
    for problem in same:
        print(problem)
    summary = {"platform": args.platform, "date": time.strftime("%Y-%m-%d"), "originals_untouched": untouched,
               "original_changes": [dict(change, path=os.path.normpath(os.path.join(root, change["path"]))) for change in modified],
               "same_source_same_files": not same, "editions": results,
               "passed": untouched and not same and all(r["ok"] for r in results)}
    with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(summary, handle, indent=1)
        handle.write("\n")
    print("originals untouched: %s; %d/%d imports validated" % (untouched, sum(r["ok"] for r in results), len(results)))
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
