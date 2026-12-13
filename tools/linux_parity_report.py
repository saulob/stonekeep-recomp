#!/usr/bin/env python3
"""The Windows / Linux feature inventory (docs/LINUX_PARITY.md), written from tests/feature_contract.json.

    python3 -I tools/linux_parity_report.py --write    # rewrite docs/LINUX_PARITY.md
    python3 -I tools/linux_parity_report.py --check    # exit 1 when the contract is invalid or the file is stale
    python3 -I tools/linux_parity_report.py --summary  # counts only

Adapted from Jurassic Park: Trespasser Recompiled's report. A status is only as strong as its evidence: HEADLESS PASS and
RUNTIME VERIFIED need a recorded run, and every evidence file must exist and still contain its pattern."""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONTRACT = ROOT / "tests" / "feature_contract.json"
OUT = ROOT / "docs" / "LINUX_PARITY.md"
STATUSES = ("RUNTIME VERIFIED", "HEADLESS PASS", "IMPLEMENTED", "PENDING", "BLOCKED", "NOT APPLICABLE")
VERIFIED = ("RUNTIME VERIFIED", "HEADLESS PASS")
PLATFORMS = ("windows", "linux")
ABBREVIATION = {"RUNTIME VERIFIED": "RV", "HEADLESS PASS": "HP", "IMPLEMENTED": "IM", "PENDING": "PE", "BLOCKED": "BL",
                "NOT APPLICABLE": "NA"}


def problems_of(contract):
    problems = []
    seen = set()
    for feature in contract["features"]:
        fid = feature.get("id", "?")
        if fid in seen:
            problems.append(f"{fid}: duplicate id")
        seen.add(fid)
        if feature.get("scope") not in ("global", "windows", "linux"):
            problems.append(f"{fid}: scope must be global, windows or linux")
        for platform in PLATFORMS:
            section = feature[platform]
            status = section.get("status")
            if status not in STATUSES:
                problems.append(f"{fid} {platform}: unknown status {status!r}")
            if status == "NOT APPLICABLE" and feature["scope"] in ("global", platform):
                problems.append(f"{fid} {platform}: NOT APPLICABLE on a platform the feature belongs to")
            if status in VERIFIED and not section.get("run"):
                problems.append(f"{fid} {platform}: {status} without a recorded run (date, command, result)")
            for run_id in section.get("run", []):
                run = contract.get("runs", {}).get(run_id)
                if not run:
                    problems.append(f"{fid} {platform}: run {run_id} is not in the contract's runs")
                elif run["platform"] != platform or run["result"] != "PASS":
                    problems.append(f"{fid} {platform}: run {run_id} is not a passing {platform} run")
            if status in VERIFIED and not feature.get("shared") and not section.get("evidence"):
                problems.append(f"{fid} {platform}: {status} cites no suite")
            if status not in VERIFIED and not section.get("reason"):
                problems.append(f"{fid} {platform}: {status} needs a reason")
            for path in section.get("implementation", []):
                if not (ROOT / path).is_file():
                    problems.append(f"{fid} {platform}: implementation file {path} is missing")
        for item in feature.get("shared", []) + feature["windows"].get("evidence", []) + feature["linux"].get("evidence", []):
            path = ROOT / item["file"]
            if not path.is_file():
                problems.append(f"{fid}: evidence file {item['file']} is missing")
            elif not re.search(item["pattern"], path.read_text(encoding="utf-8", errors="replace")):
                problems.append(f"{fid}: {item['file']} no longer contains {item['pattern']!r}")
    problems += edition_problems(contract)
    return problems


def edition_problems(contract):
    problems = []
    ids = [e["id"] for e in contract.get("editions", [])]
    for run_id, run in contract.get("runs", {}).items():
        for key in ("platform", "date", "command", "result", "data"):
            if not run.get(key):
                problems.append(f"run {run_id}: {key} is missing")
        if run.get("data") not in ("independent", "edition"):
            problems.append(f"run {run_id}: data must be independent or edition")
        for edition in run.get("editions", []):
            if edition not in ids:
                problems.append(f"run {run_id}: unknown edition {edition}")
    results = contract.get("edition_results", {})
    for platform in PLATFORMS:
        recorded = results.get(platform)
        if not recorded:
            problems.append(f"edition_results: {platform} has no recorded import validation")
            continue
        if not recorded.get("originals_untouched"):
            problems.append(f"edition_results {platform}: the original installations were not proven untouched")
        for source in contract.get("edition_sources", []):
            if source.get("pending"):
                continue
            entry = next((e for e in recorded["sources"] if e["source"] == source["id"]), None)
            if not entry or not entry.get("ok"):
                problems.append(f"edition_results {platform}: {source['id']} did not import and validate")
    if all(results.get(p) for p in PLATFORMS):
        for source in contract.get("edition_sources", []):
            if source.get("pending"):
                continue
            digests = {p: next((e.get("manifest") for e in results[p]["sources"] if e["source"] == source["id"]), None)
                       for p in PLATFORMS}
            if digests["windows"] != digests["linux"]:
                problems.append(f"edition_results: {source['id']} imports differ between Windows and Linux")
    for source in contract.get("edition_sources", []):
        if source["edition"] not in ids:
            problems.append(f"edition source {source['id']}: unknown edition {source['edition']}")
        if "pending" in source and not (isinstance(source["pending"], str) and source["pending"].strip()):
            problems.append(f"edition source {source['id']}: pending needs a reason")
    return problems


def suites(feature, platform):
    names = []
    for item in feature.get("shared", []) + feature[platform].get("evidence", []):
        if item["suite"] not in names:
            names.append(item["suite"])
    return ", ".join(f"`{n}`" for n in names) or "-"


def cell(text):
    return str(text).replace("|", "\\|").replace("\n", " ")


def edition_cell(contract, feature, platform, edition):
    section = feature[platform]
    status = section["status"]
    if status not in VERIFIED:
        return ABBREVIATION[status]
    runs = [contract["runs"][r] for r in section.get("run", [])]
    if any(r["data"] == "edition" and edition in r["editions"] for r in runs):
        return ABBREVIATION[status]
    if any(r["data"] == "independent" for r in runs):
        return ABBREVIATION[status] + "\u2020"
    return ABBREVIATION["IMPLEMENTED"]


def edition_lines(contract):
    editions = contract["editions"]
    lines = [
        "",
        "## Platform x edition x feature",
        "",
        "Cells use the abbreviations RV (RUNTIME VERIFIED), HP (HEADLESS PASS), IM (IMPLEMENTED), PE (PENDING), BL (BLOCKED)",
        "and NA (NOT APPLICABLE). HP\u2020 means the passing suite uses edition-independent fixtures, not that edition's files;",
        "IM on a feature whose suites passed means no recorded run read that edition's data. Each feature's runs are listed",
        "below the table.",
        "",
        "| Feature | " + " | ".join(f"Win {e['id']} | Linux {e['id']}" for e in editions) + " |",
        "| --- |" + " --- |" * (2 * len(editions)),
    ]
    for feature in contract["features"]:
        cells = []
        for edition in editions:
            cells += [edition_cell(contract, feature, p, edition["id"]) for p in PLATFORMS]
        lines.append(f"| {feature['id']} | " + " | ".join(cells) + " |")
    lines += ["", "## Recorded runs", "", "| Run | Platform | Date | Reads | Result | Command |", "| --- | --- | --- | --- | --- | --- |"]
    for run_id, run in contract["runs"].items():
        reads = "edition data: " + ", ".join(run["editions"]) if run["data"] == "edition" else "edition-independent fixtures"
        lines.append("| " + " | ".join(cell(x) for x in (run_id, run["platform"], run["date"], reads, run["result"],
                                                            f"`{run['command']}`")) + " |")
    lines += ["", "## Real installations: import, validation and file manifests", "",
              "Every source below that is not PENDING was discovered, imported into an isolated temporary folder, validated as the",
              "listed edition and hashed file by file (`tools/edition_matrix.py`, `stonekeep_validate --manifest`); the originals",
              "were compared before and after and were not touched. The manifest digest covers every imported path, size and SHA-256.",
              "A PENDING source has no result for the importer in the tree; its reason follows the table.", "",
              "| Source | Edition | Windows | Linux | Files | Bytes | Manifest (first 16) | Same on both | Checks passed (Windows / Linux) |",
              "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    pending = []
    for source in contract["edition_sources"]:
        if source.get("pending"):
            pending.append(f"- {source['label']}: {source['pending']}")
            lines.append("| " + " | ".join(cell(x) for x in (source["label"], source["edition"], "PENDING", "PENDING", "-", "-", "-", "-", "-")) + " |")
            continue
        found = {p: next((e for e in contract["edition_results"][p]["sources"] if e["source"] == source["id"]), {})
                 for p in PLATFORMS}
        both = found["windows"].get("manifest") and found["windows"].get("manifest") == found["linux"].get("manifest")
        lines.append("| " + " | ".join(cell(x) for x in (
            source["label"], source["edition"], "ok" if found["windows"].get("ok") else "FAILED",
            "ok" if found["linux"].get("ok") else "FAILED", found["windows"].get("files", "-"), found["windows"].get("bytes", "-"),
            f"`{found['windows'].get('manifest', '-')[:16]}`", "yes" if both else "NO",
            " / ".join(", ".join(n for n, ok in found[p].get("checks", {}).items() if ok) or "-" for p in PLATFORMS))) + " |")
    if pending:
        lines += ["", "Pending:", ""] + pending
    return lines


def render(contract):
    features = contract["features"]
    counts = {}
    for feature in features:
        for platform in PLATFORMS:
            key = (platform, feature[platform]["status"])
            counts[key] = counts.get(key, 0) + 1
    summary = "; ".join(
        f"{platform.capitalize()}: " + ", ".join(f"{counts[(platform, s)]} {s}" for s in STATUSES if (platform, s) in counts)
        for platform in PLATFORMS)
    lines = [
        "# Windows / Linux feature inventory",
        "",
        "Generated by `tools/linux_parity_report.py` from `tests/feature_contract.json`; do not edit by hand.",
        "`tools/test.ps1` and `tools/test.sh` run `--check`, which fails a stale file, a missing evidence file or pattern, an",
        "unknown status, and HEADLESS PASS or RUNTIME VERIFIED without a recorded run.",
        "",
        "Statuses: **IMPLEMENTED** code and tests are in the tree but were not run in this state. **HEADLESS PASS** its suites",
        "passed (the run is recorded). **RUNTIME VERIFIED** checked in the running game by a person (recorded). **PENDING**",
        "implemented, waiting for a run tests cannot replace. **BLOCKED** cannot be done or checked now. **NOT APPLICABLE** a",
        "feature of the other platform only. Steam Deck is never called validated without the hardware.",
        "",
        f"{len(features)} features. {summary}.",
        "",
        "| Feature | Windows | Linux | Shared and Windows evidence | Linux evidence | Notes |",
        "| --- | --- | --- | --- | --- | --- |",
    ]
    for feature in features:
        notes = " ".join(f"{p.capitalize()}: {feature[p]['reason']}" for p in PLATFORMS if feature[p].get("reason"))
        lines.append("| " + " | ".join(cell(x) for x in (
            f"**{feature['id']}** {feature['name']}", feature["windows"]["status"], feature["linux"]["status"],
            suites(feature, "windows"), suites(feature, "linux"), notes or "-")) + " |")
    lines += edition_lines(contract)
    lines.append("")
    return "\n".join(lines)


def main():
    contract = json.loads(CONTRACT.read_bytes().replace(b"\r\n", b"\n").decode("utf-8"))
    mode = sys.argv[1] if len(sys.argv) > 1 else "--check"
    problems = problems_of(contract)
    text = render(contract)
    if mode == "--write":
        if problems:
            print("\n".join(problems))
            return 1
        OUT.write_text(text, encoding="utf-8", newline="\n")
        print(f"{OUT.relative_to(ROOT)}: {len(contract['features'])} features")
        return 0
    if mode == "--summary":
        print(next(line for line in text.splitlines() if line.startswith(f"{len(contract['features'])} features.")))
        return 0
    current = OUT.read_bytes().decode("utf-8").replace("\r\n", "\n") if OUT.is_file() else ""
    if current != text:
        problems.append("docs/LINUX_PARITY.md is not what tests/feature_contract.json produces: run tools/linux_parity_report.py --write")
    if problems:
        print("\n".join(problems))
        return 1
    print(f"parity contract: {len(contract['features'])} features, consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main())
