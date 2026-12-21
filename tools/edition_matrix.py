#!/usr/bin/env python3
"""Real-media validation, only when asked for with an explicit folder, the same on Windows and Linux. The automatic tests never
run it and never look for the folder: they use synthetic installations (tools/test.ps1, tools/test.sh).

    python tools/edition_matrix.py --validate <stonekeep_validate> --editions-root <folder> --work <temp folder> --out <json>
    python tools/edition_matrix.py --validate <stonekeep_validate> --game <prepared edition folder> --out <json>

For every edition the importer recognises it discovers the installation, imports it into a folder under --work, validates the
import, lists every imported file with its SHA-256 (stonekeep_validate --manifest) and checks that the originals were not
touched (size, modification time and SHA-256 of every file and the modification time of every folder under the editions root,
before and after; each difference is reported). One installation imported with and without Interplay's patch archive must give
the same files. A check already run on files with the same manifest, edition and test version in this run is not run again; the
result says which row it was taken from. The JSON written to --out is what tests/feature_contract.json cites;
--compare checks a Windows and a Linux result against each other.

Nothing here starts the game. Only folders this script created under --work are ever removed, and only when they hold its marker."""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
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
    ("retail-en", "Retail ISO selected directly", "Stonekeep (1995)(Interplay).iso", ()),
    ("retail-en", "Retail BIN selected directly", "Stonekeep_1995/stonkeep/CD/StoneKeep.bin", ()),
    ("retail-en", "Retail CUE selected directly", "Stonekeep_1995/stonkeep/CD/StoneKeep.cue", ()),
    ("retail-en", "Retail ZIP with installation and BIN/CUE", "Stonekeep_1995.zip", ()),
    ("repack-ru", "Russian ISO", "STONEKEEP.RUS.WINDOWS7.iso", ()),
    # GOG.com installers, read without running them: the four on one ISO, the CD inside the 2012 one, the loose ones.
    ("gog-en", "GOG English installer on ISO", "din-stonekeepgogwin.iso", ()),
    ("gog-fr", "GOG French installer on ISO", "din-stonekeepgogwin.iso", ()),
    ("gog-de", "GOG German installer on ISO", "din-stonekeepgogwin.iso", ()),
    ("gog-ptbr", "GOG Brazilian Portuguese installer on ISO", "din-stonekeepgogwin.iso", ()),
    ("gog-en", "GOG 2012 installer of the GOG English CD on BIN", "ik-skeep.bin", ()),
    ("gog-en", "GOG 2012 installer of the GOG English CD on CUE", "ik-skeep.cue", ()),
    ("gog-fr", "GOG French installer (EXE + BIN)", "setup_stonekeep_1.2_gog_(french)_(81082).exe", ()),
    ("gog-de", "GOG German installer (EXE + BIN)", "setup_stonekeep_1.2_gog_(german)_(81082).exe", ()),
    ("gog-ptbr", "GOG Brazilian Portuguese installer (EXE + BIN)", "setup_stonekeep_1.2_gog_(portuguese_brazilian)_(81082).exe", ()),
)
DIRECT_SOURCES = {row[2] for row in EDITIONS if not row[3] and row[2].lower().endswith((".iso", ".bin", ".cue", ".zip", ".exe"))}
# Sources that hold the same CD as another row and so must give the same prepared files.
SAME_FILES = {name: "EnglishGOG/CD --cd-alone" for name in ("ik-skeep.bin", "ik-skeep.cue")}
CODE_SHA256 = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2"  # the 1.2 executable every edition's code is
TIMED_CHECKS = {"speech", "sos_host", "shared"}  # they measure time, so nothing runs beside them


def source_id(tail, options):
    return tail + "".join(" " + option for option in options)


def row_id(row):
    """The row's source, and its edition when one file holds several (the four installers on one ISO)."""
    edition, _label, tail, options = row
    shared = sum(1 for other in EDITIONS if other[2] == tail and other[3] == options) > 1
    return source_id(tail, options) + (" [%s]" % edition if shared else "")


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


def test_version(command, repo, hashes):
    """What a check is: its command and the content of every file it names (the program or script, the module of a unittest, and
    the Python tests and helpers a Python check imports)."""
    digest = hashlib.sha256()
    names_python = False
    for part in command:
        digest.update(part.encode("utf-8", "replace") + b"\0")
        module = re.fullmatch(r"tests\.(\w+)", part)
        for path in (part, os.path.join(repo, part), os.path.join(repo, "tests", module.group(1) + ".py") if module else part):
            if os.path.isfile(path):
                hashes.setdefault(path, sha256_of(path))
                digest.update(hashes[path].encode())
                break
        names_python = names_python or bool(module) or part.endswith(".py")
    if names_python:
        for folder, name in [("tests", n) for n in sorted(os.listdir(os.path.join(repo, "tests"))) if n.endswith(".py")] + [("tools", "sk_maps.py")]:
            path = os.path.join(repo, folder, name)
            hashes.setdefault(path, sha256_of(path))
            digest.update(hashes[path].encode())
    return digest.hexdigest()


def run_checks(checks, installed, edition, timeout, code_exe=None, identity=None, reuse=None, label="", extra_environment=None,
               jobs=1, report=None):
    """Runs each NAME=command against the imported edition; the game folder reaches the tests as the environment they read.
    A check whose test version, edition, prepared-files manifest (`identity`) and code executable were already run in this
    run (`reuse`) is not run again; its result is the earlier one and names the row it came from."""
    environment = dict(os.environ, STONEKEEP_GAME=installed, STONEKEEP_GAME_DIR=installed,
                       STONEKEEP_VOICES=find_ignoring_case(installed, "CD", "DATA", "VOICES"), STONEKEEP_VOICES_EDITION=edition,
                       STONEKEEP_L10N_PREPARED=os.path.dirname(installed))
    environment.update(extra_environment or {})
    if code_exe:
        environment["STONEKEEP_CODE_EXE"] = code_exe
    music = find_ignoring_case(installed, "CD", "IDATA", "TESTMIDI.HMP")
    if os.path.isfile(music):
        environment["STONEKEEP_HMP"] = music
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    hashes = reuse["hashes"] if reuse is not None else {}
    code_sha = sha256_of(code_exe) if code_exe and os.path.isfile(code_exe) else ""
    results, pending = {}, []
    for name, command in checks:
        if not os.path.isabs(command[0]) and os.path.isfile(os.path.join(repo, command[0])):
            command = [os.path.join(repo, command[0])] + command[1:]
        key = None
        if identity and reuse is not None:
            key = (name, test_version(command, repo, hashes), identity, edition, code_sha, tuple(sorted((extra_environment or {}).items())))
            if key in reuse["results"]:
                source, earlier = reuse["results"][key]
                results[name] = dict(earlier, seconds=0.0, reused_from=source)
                continue
        results[name] = None
        pending.append((name, command, key))

    def check(name, command, key):
        started = time.time()
        try:
            done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                                  timeout=timeout, env=environment, cwd=repo)
            code, text = done.returncode, done.stdout + done.stderr
        except subprocess.TimeoutExpired:
            code, text = 124, "timeout after %d s (elapsed %.1f s)" % (timeout, time.time() - started)
        except OSError as error:
            code, text = 127, "%s: %s" % (command[0], error)
        lines = [line for line in text.strip().splitlines() if line.strip()]
        return name, key, {"ok": code == 0, "seconds": round(time.time() - started, 1), "last": lines[-1][:160] if lines else ""}

    def finish(name, key, item):
        results[name] = item
        if key:
            item["test_version"] = key[1][:16]
            reuse["results"][key] = (label, item)
        if report:
            done = sum(1 for value in results.values() if value)
            report("check %d/%d %s %s (%.0f s)" % (done, len(results), name, "ok" if item["ok"] else "FAILED", item["seconds"]))

    alone = [item for item in pending if jobs < 2 or item[0] in TIMED_CHECKS]
    for item in alone:
        finish(*check(*item))
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(jobs, 1)) as pool:
        for done in concurrent.futures.as_completed([pool.submit(check, *item) for item in pending if item not in alone]):
            finish(*done.result())
    return results


def parse_import(text):
    values = {}
    for line in text.splitlines():
        if ": " in line:
            key, value = line.split(": ", 1)
            values[key.strip()] = value.strip()
    return values


def validate_edition(validate, root, row, work, keep, timeout, checks, index=0, code_exe=None, reuse=None, environment=None,
                     jobs=1, report=None):
    edition, label, tail, options = row
    parent = os.path.join(work, "%02d-%s-%s" % (index, edition, tail.replace("/", "_")))
    result = {"edition": edition, "label": label, "source": row_id(row), "folder": tail, "ok": False}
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
        selection = [os.path.join(root, native_tail)] if not options and tail in DIRECT_SOURCES else [root, "--root", native_tail]
        command = [validate, "--source", *selection, "--edition", edition, "--import-to", installed,
                   "--staging", os.path.join(parent, "staging")] + list(options)
        if report:
            report("importing")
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
        if report:
            report("hashing the imported files")
        code, out, err, seconds = run([validate, "--manifest", installed], max(timeout, 1800))
        last = out.strip().splitlines()[-1] if out.strip() else ""
        if code != 0 or not last.startswith("manifest: "):
            result["error"] = "manifest failed: " + (err or out)[-300:]
            return result
        digest, files, size = last[len("manifest: "):].split()
        result.update(manifest=digest, files=int(files.split("=")[1]), bytes=int(size.split("=")[1]), ok=True)
        if checks:
            result["checks"] = run_checks(checks, installed, edition, timeout, code_exe, digest, reuse, row_id(row), environment,
                                          jobs, report)
            result["ok"] = all(item["ok"] for item in result["checks"].values())
        return result
    finally:
        if not keep:
            remove_own_folder(parent, work)


def selected_rows(only):
    """(index, row) of the whole matrix, or of the rows whose id holds one of `only` and the rows they are compared with."""
    rows = list(enumerate(EDITIONS))
    if not only:
        return rows
    wanted = {row_id(row) for _index, row in rows if any(text in row_id(row) for text in only)}
    wanted |= {reference for source, reference in SAME_FILES.items() if source in wanted}
    return [(index, row) for index, row in rows if row_id(row) in wanted]


def same_source_problems(results):
    """One installation imported with and without the patch archive, or from its BIN and its CUE, must give the same
    prepared files."""
    by_tail = {}
    for result in results:
        tail = result.get("folder", result["source"])
        if tail.lower().endswith((".bin", ".cue")):
            tail = tail[:-4]
        by_tail.setdefault((tail, result["edition"]), []).append(result)
    problems = []
    for tail, group in by_tail.items():
        digests = {r.get("manifest") for r in group if r.get("ok")}
        if len(digests) > 1:
            problems.append("%s: the imports of one installation differ (%s)" % (tail[0], ", ".join(r["source"] for r in group)))
    by_source = {result["source"]: result for result in results if result.get("ok")}
    for source, reference in SAME_FILES.items():
        if source in by_source and reference in by_source and by_source[source].get("manifest") != by_source[reference].get("manifest"):
            problems.append("%s: the prepared files differ from those of %s" % (source, reference))
    return problems


def expand_checks(manifest_path, build_dir, python, research_python, scene_captures, audio_blocks):
    """The research checks of tools/test_groups.json as (name, command) pairs, and the (name, reason) of those that cannot run."""
    with open(manifest_path, encoding="utf-8") as handle:
        research = json.load(handle)["research"]
    suffix = ".exe" if os.name == "nt" else ""
    replacements = {"{build}": build_dir, "{python}": python, "{research_python}": research_python or "",
                    "{game_python}": research_python or python}
    given = {"scene_captures": scene_captures, "audio_blocks": audio_blocks, "research_python": research_python}
    reasons = {"scene_captures": "no --scene-captures folder given", "audio_blocks": "no --audio-blocks file given",
               "research_python": "no research environment (build/research-venv or --research-python)"}
    checks, unavailable = [], []
    for check in research["checks"] + research["capture_checks"]:
        missing = [need for need in check["needs"] if need in given and not given[need]]
        if missing:
            unavailable.append((check["name"], reasons[missing[0]]))
            continue
        command = []
        for part in check["command"]:
            part = re.sub(r"\{exe:(\w+)\}", lambda match: os.path.join(build_dir, match.group(1) + suffix), part)
            for key, value in replacements.items():
                part = part.replace(key, value)
            command.append(part)
        checks.append((check["name"], command))
    return checks, unavailable


def find_code_in(folder):
    """The official 1.2 executable of a prepared edition folder, when it holds one."""
    for parts in (("SK.EXE",), ("PATCH", "SK_V12.EXE")):
        path = find_ignoring_case(folder, *parts)
        if os.path.isfile(path) and os.path.getsize(path) == 1203449 and sha256_of(path) == CODE_SHA256:
            return path
    return None


def check_prepared(validate, folder, edition, timeout, checks, environment):
    """The checks on one prepared edition folder, read only; nothing is imported."""
    installed = os.path.abspath(folder)
    result = {"edition": edition, "label": "prepared folder " + os.path.basename(installed), "source": os.path.basename(installed), "ok": False}
    code, out, err, _seconds = run([validate, "--install", installed], timeout)
    checked = parse_import(out)
    result.update(install_ok=checked.get("ok") == "yes", install_id=checked.get("id", ""))
    if code != 0 or not result["install_ok"] or result["install_id"] != edition:
        result["error"] = "the folder does not validate as %s: %s" % (edition, (out + err)[-300:])
        return result
    code, out, err, _seconds = run([validate, "--manifest", installed], max(timeout, 1800))
    last = out.strip().splitlines()[-1] if out.strip() else ""
    if code != 0 or not last.startswith("manifest: "):
        result["error"] = "manifest failed: " + (err or out)[-300:]
        return result
    digest, files, size = last[len("manifest: "):].split()
    result.update(manifest=digest, files=int(files.split("=")[1]), bytes=int(size.split("=")[1]))
    code_exe = find_code_in(installed) or (os.environ.get("STONEKEEP_CODE_EXE") or None)
    result["checks"] = run_checks(checks, installed, edition, timeout, code_exe, digest, {"hashes": {}, "results": {}}, result["source"], environment)
    result["ok"] = all(item["ok"] for item in result["checks"].values())
    return result


def print_checks(result):
    failed = [name for name, item in result.get("checks", {}).items() if not item["ok"]]
    print("   %s" % ("ok" if result["ok"] else "FAILED: " + (result.get("error") or "checks " + ", ".join(failed))), flush=True)
    reused = {name: item["reused_from"] for name, item in result.get("checks", {}).items() if item.get("reused_from")}
    if reused:
        print("   checks taken from rows with the same files, edition and test version: " + ", ".join(
            "%s (%s)" % (name, source) for name, source in sorted(reused.items())), flush=True)
    for name in failed:
        detail = result["checks"][name].get("last", "")
        if detail:
            print("      %s: %s" % (name, detail), flush=True)


def marker(kind, *fields):
    """A line the progress area of tools/test.ps1 reads (tools/_validation.ps1)."""
    print("@@stonekeep-%s|%s" % (kind, "|".join(" ".join(str(field).split()).replace("|", "/") for field in fields)), flush=True)


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--validate", help="the stonekeep_validate executable")
    parser.add_argument("--editions-root", help="the folder holding the original installations (read only)")
    parser.add_argument("--game", help="one prepared edition folder (game/prepared/<edition>): only the checks are run, on it")
    parser.add_argument("--edition", help="the edition id of --game; the folder's name when omitted")
    parser.add_argument("--work", help="a folder outside the repository for the imports")
    parser.add_argument("--out", help="the JSON result")
    parser.add_argument("--platform", default="windows" if os.name == "nt" else "linux")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--check", action="append", default=[], metavar="NAME=COMMAND",
                        help="a command run on every imported edition with STONEKEEP_GAME, STONEKEEP_GAME_DIR and STONEKEEP_VOICES set")
    parser.add_argument("--checks-from", metavar="test_groups.json", help="the research checks of tools/test_groups.json")
    parser.add_argument("--build-dir", help="the test build folder {exe:NAME} and {build} stand for")
    parser.add_argument("--python", default=sys.executable)
    parser.add_argument("--research-python", help="the Python with Unicorn (build/research-venv)")
    parser.add_argument("--scene-captures", help="a folder of Alt+F8 captures; only given by the developer")
    parser.add_argument("--audio-blocks", help="a blocks.bin of `stonekeep --audio-diag`; only given by the developer")
    parser.add_argument("--only", action="append", default=[], metavar="TEXT",
                        help="only the sources whose id holds TEXT, with those they are compared with; repeatable")
    parser.add_argument("--keep", action="store_true", help="keep the imported folders under --work")
    parser.add_argument("--jobs", type=int, default=1, help="checks of one import that run at once (at most 2)")
    parser.add_argument("--markers", action="store_true", help="also print the progress lines tools/test.ps1 collects")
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
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if not (args.validate and args.out and (args.game or (args.editions_root and args.work))):
        parser.error("--validate, --out and either --game or --editions-root with --work are needed")
    args.validate = os.path.abspath(args.validate)
    checks = [(item.split("=", 1)[0], shlex.split(item.split("=", 1)[1])) for item in args.check]
    environment, unavailable = {}, []
    if args.checks_from:
        if not args.build_dir:
            parser.error("--checks-from needs --build-dir")
        more, unavailable = expand_checks(args.checks_from, os.path.abspath(args.build_dir), args.python, args.research_python,
                                          args.scene_captures, args.audio_blocks)
        checks += more
    if args.scene_captures:
        environment["STONEKEEP_SCENE_CAPTURES"] = os.path.abspath(args.scene_captures)
    if args.audio_blocks:
        environment["STONEKEEP_AUDIO_BLOCKS"] = os.path.abspath(args.audio_blocks)
    for name, reason in unavailable:
        print("not run: %s (%s)" % (name, reason), flush=True)
    if args.game:
        edition = args.edition or os.path.basename(os.path.normpath(args.game))
        if not os.path.isdir(args.game):
            parser.error("--game is not a folder: " + args.game)
        print("== %s: %s" % (edition, args.game), flush=True)
        result = check_prepared(args.validate, args.game, edition, args.timeout, checks, environment)
        print_checks(result)
        summary = {"platform": args.platform, "date": time.strftime("%Y-%m-%d"), "editions": [result], "not_run": dict(unavailable),
                   "passed": result["ok"]}
        with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(summary, handle, indent=1)
            handle.write("\n")
        return 0 if summary["passed"] else 1
    if os.path.realpath(args.work) == os.path.realpath(repo) or inside(args.work, repo):
        parser.error("--work must be outside the repository")
    rows = selected_rows(args.only)
    if not rows:
        parser.error("--only matches no source: " + ", ".join(args.only))
    root = os.path.abspath(args.editions_root)
    if not os.path.isdir(root):
        parser.error("--editions-root is not a folder: " + root)
    for option, path in (("--work", args.work), ("--out", args.out)):
        if inside(path, root) or inside(path + os.sep + "_", root):
            parser.error(option + " must be outside the originals")
    jobs = max(1, min(args.jobs, 2))
    if args.markers:
        marker("plan", len(rows))
        marker("running", "hashing the originals")
    print("hashing the originals", flush=True)
    before = snapshot(root)
    last, seen = without_hashes(before), {}
    results = []
    reuse = {"hashes": {}, "results": {}}
    try:
        code_exe = find_code_exe(root) if checks else None
        if checks:
            print("code executable for the emulated checks: %s" % (code_exe or "none found"), flush=True)
        for number, (index, row) in enumerate(rows, 1):
            position = "%d/%d" % (number, len(rows))
            print("== [%s] %s: %s" % (position, row[0], row[1]), flush=True)

            def report(stage, position=position, label=row[1]):
                print("   " + stage, flush=True)
                if args.markers:
                    marker("running", "source %s %s: %s" % (position, label, stage))

            started = time.time()
            result = validate_edition(args.validate, root, row, args.work, args.keep, args.timeout, checks, index, code_exe, reuse,
                                      environment, jobs, report)
            print_checks(result)
            if args.markers:
                failed = [name for name, item in result.get("checks", {}).items() if not item["ok"]]
                detail = "" if result["ok"] else result.get("error") or "checks " + ", ".join(failed)
                marker("result", args.platform, "passed" if result["ok"] else "failed", "%.1f" % (time.time() - started),
                       row_id(row), "", detail[:200])
            results.append(result)
            now = snapshot(root, hashed=False)
            for change in changes(last, now):
                seen.setdefault(change["path"], "after %s, %s" % (row[1], time.strftime("%H:%M:%S")))
                print("   WARNING: original %s: %s" % (change["change"], os.path.join(root, change["path"])), flush=True)
            last = now
    finally:
        if args.markers:
            marker("running", "hashing the originals again")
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
               "same_source_same_files": not same, "editions": results, "not_run": dict(unavailable),
               "passed": untouched and not same and all(r["ok"] for r in results)}
    if args.only:
        summary["only"] = args.only
    with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(summary, handle, indent=1)
        handle.write("\n")
    ran = sum(1 for r in results for item in r.get("checks", {}).values() if not item.get("reused_from"))
    taken = sum(1 for r in results for item in r.get("checks", {}).values() if item.get("reused_from"))
    print("originals untouched: %s; %d/%d imports validated; %d checks run, %d taken from identical rows"
          % (untouched, sum(r["ok"] for r in results), len(results), ran, taken))
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
