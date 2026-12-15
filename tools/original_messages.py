"""The executable's messages of each release, read from its own SK.EXE into the message packs.

tools/original_messages.json records, per message and language, the code site of the release's executable that uses it.
The site was chosen as the one whose surrounding instructions are those of the 1.2 executable's site for the same
English text. A release whose site holds no text of its language keeps the English row.

    original_messages.py verify --editions <folder>   the packs against the executables found under the folder
    original_messages.py write --editions <folder>    regenerate the rows of the message packs
    original_messages.py locate --editions <folder>   recompute the sites (needs capstone)

The folder is read only.
"""
import argparse
import bisect
import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "third_party" / "pcrecomp" / "tools" / "le"))
from le_parse import LEImage  # noqa: E402

MANIFEST = ROOT / "tools" / "original_messages.json"
PACKS = ROOT / "assets" / "translations"
TRANSLATED = ("fr", "de", "pt-BR")
CODEPAGE = "cp850"
DEATH_SLOT = 80


def load_manifest():
    return json.loads(MANIFEST.read_text(encoding="utf-8"))


class Release:
    def __init__(self, data):
        image, self.base, objects, relocations = LEImage(data).build()
        self.image = bytes(image)
        code = next(o for o in objects if o["flags"] & 4)
        self.code_start, self.code_end = code["addr"], code["addr"] + code["vsize"]
        self.sites = {r["at"]: r["target"] for r in relocations}

    def string(self, address):
        start = address - self.base
        return self.image[start:self.image.index(b"\0", start)].decode(CODEPAGE)

    def message(self, site, line=None):
        return self.string(self.sites[site] + (line or 0) * DEATH_SLOT).strip("\n ")


def find_releases(folder, manifest):
    wanted = {sha: language for language, sha in manifest["releases"].items()}
    found = {}
    for path in Path(folder).rglob("*"):
        if path.name.lower() != "sk.exe" or not path.is_file():
            continue
        data = path.read_bytes()
        language = wanted.get(hashlib.sha256(data).hexdigest())
        if language and language not in found:
            found[language] = Release(data)
    return found


def row_text(release, message, language):
    """The pack's row of a translated language, from that release's executable."""
    entry = message[language]
    if "english" in entry:
        return message["key"]
    text = release.message(int(entry["site"], 16), message.get("line"))
    if "cut" in entry:
        if entry["cut"] not in text:
            raise ValueError("%s: %r is not in %r" % (language, entry["cut"], text))
        text = text.replace(entry["cut"], "")
    return text


def unescape(text):
    return re.sub(r"\\(.)", lambda m: {"n": "\n", "t": "\t", "s": " "}.get(m.group(1), m.group(1)), text)


def escape(text):
    return text.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")


def pack_rows(language):
    rows = {}
    for line in (PACKS / (language + ".messages.txt")).read_text(encoding="utf-8").splitlines()[1:]:
        key, tab, text = line.partition("\t")
        if tab:
            rows[unescape(key)] = unescape(text)
    return rows


def text_sha256(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def verify(folder):
    manifest = load_manifest()
    releases = find_releases(folder, manifest)
    problems = ["no %s SK.EXE under %s" % (language, folder) for language in manifest["releases"] if language not in releases]
    for language in TRANSLATED:
        if language not in releases:
            continue
        rows = pack_rows(language)
        for message in manifest["messages"]:
            expected = row_text(releases[language], message, language)
            if rows.get(message["key"]) != expected:
                problems.append("%s: %r is %r, the release has %r" % (language, message["key"], rows.get(message["key"]), expected))
    if "en" in releases:
        for message in manifest["messages"]:
            found = releases["en"].message(int(message["en"], 16), message.get("line"))
            if found != message["key"]:
                problems.append("en: site %s holds %r, not %r" % (message["en"], found, message["key"]))
    return problems


def write(folder):
    manifest = load_manifest()
    releases = find_releases(folder, manifest)
    missing = [language for language in TRANSLATED if language not in releases]
    if missing:
        raise SystemExit("no SK.EXE under %s for %s" % (folder, ", ".join(missing)))
    for language in TRANSLATED:
        texts = {m["key"]: row_text(releases[language], m, language) for m in manifest["messages"]}
        path = PACKS / (language + ".messages.txt")
        data = path.read_bytes().decode("utf-8")
        newline = "\r\n" if "\r\n" in data else "\n"
        lines = data.split(newline)
        for index, line in enumerate(lines[1:], 1):
            key, tab, _ = line.partition("\t")
            if tab and unescape(key) in texts:
                lines[index] = key + "\t" + escape(texts[unescape(key)])
        path.write_bytes(newline.join(lines).encode("utf-8"))
        for message in manifest["messages"]:
            message[language]["sha256"] = text_sha256(texts[message["key"]])
    save_manifest(manifest)


def save_manifest(manifest):
    head = json.dumps({"releases": manifest["releases"]}, indent=1)[:-2]
    rows = ",\n".join("  " + json.dumps(m, ensure_ascii=False) for m in manifest["messages"])
    MANIFEST.write_text(head + ',\n "messages": [\n' + rows + "\n ]\n}\n", encoding="utf-8", newline="\n")


class Code:
    """The instructions of a release's code, with addresses masked, so the same routine of two builds compares equal."""

    WINDOWS = ((40, 40), (24, 24), (60, 0), (0, 60), (100, 20), (20, 100), (12, 12), (8, 8), (6, 6), (12, 0), (0, 12),
               (4, 4), (4, 0), (0, 4))

    def __init__(self, release):
        from capstone import CS_ARCH_X86, CS_MODE_32, Cs
        decoder = Cs(CS_ARCH_X86, CS_MODE_32)
        decoder.skipdata = True
        self.addresses, self.tokens = [], []
        fields = sorted(at for at in release.sites if release.code_start <= at < release.code_end)
        code = release.image[release.code_start - release.base:release.code_end - release.base]
        for address, size, mnemonic, operands in decoder.disasm_lite(code, release.code_start):
            index = bisect.bisect_right(fields, address + size - 1)
            if mnemonic.startswith(("call", "j", "loop")) and operands.startswith("0x"):
                operands = "A"
            elif index and fields[index - 1] >= address:
                operands = re.sub(r"0x[0-9a-f]+", "A", operands)
            self.addresses.append(address)
            self.tokens.append(mnemonic + " " + operands)

    def index(self, address):
        return bisect.bisect_right(self.addresses, address) - 1

    def matches(self, window):
        size = len(window)
        return [i for i in range(len(self.tokens) - size + 1) if self.tokens[i] == window[0] and self.tokens[i:i + size] == window]


def locate_site(english, native, release, site):
    """The field of `release` that matches the 1.2 executable's `site`, by the widest unique run of equal instructions."""
    here = english.index(site)
    for before, after in Code.WINDOWS:
        hits = native.matches(english.tokens[here - before:here + after + 1])
        if len(hits) != 1:
            continue
        index = hits[0] + before
        fields = [at for at in range(native.addresses[index], native.addresses[index + 1]) if at in release.sites]
        return fields[0] if len(fields) == 1 else None
    return None


def locate(folder):
    manifest = load_manifest()
    releases = find_releases(folder, manifest)
    code = {language: Code(release) for language, release in releases.items()}
    problems = []
    for language in TRANSLATED:
        for message in manifest["messages"]:
            entry = message[language]
            if "manual" in entry:
                continue
            found = locate_site(code["en"], code[language], releases[language], int(message["en"], 16))
            if found != int(entry["site"], 16):
                problems.append("%s: %r is at %s, located %s" % (language, message["key"], entry["site"], found and hex(found)))
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("verify", "write", "locate"))
    parser.add_argument("--editions", required=True)
    args = parser.parse_args()
    if args.command == "write":
        write(args.editions)
        return 0
    problems = (verify if args.command == "verify" else locate)(args.editions)
    print("\n".join(problems) or "%s: consistent" % args.command)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
