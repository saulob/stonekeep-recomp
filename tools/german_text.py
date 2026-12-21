"""The text of the original German release, for the checks of its correction: where a local copy of the release is, how its
resources are read, and a second implementation of sk::CorrectGermanFiles (src/core/german_text.cpp). Both must give the same
bytes: tests/test_german_text.py proves these against the original executables, tests/german_text_tests.cpp compares the
SHA-256 of what the C++ code makes. Reads only; nothing of the release is kept in the repository."""
import hashlib
import os
import struct

import sk_maps

BOOK, MENU_FONT, BOOK_FONT = "BOOKINT.ENC", "MENUFONT.MMP", "BOOKFONT.MMP"
RESOURCES = (BOOK, MENU_FONT, BOOK_FONT)
# The release this correction was proven on.
EXE_SHA256 = "dc729e4fea0b7177d65b4a3ac604e6d8f29b4b25ca30f3049c38d5b45b772416"
CORRECTED_SHA256 = {
    BOOK: "7ba583b27a64b0dbe9aa7861607e9a51a86e7b890507433fbd441a969c4a9c99",
    MENU_FONT: "d85da0e18449fd93d0a021fd9133d41114ac78fd4f92785a5d6944e962f228f3",
    BOOK_FONT: "b4a500faf590bb29cb2c51d6e0e3672e1e42718a1929a342dc29cfa3658e73bf",
}

ORDER = ("1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ~`!@#$%^&*()_+|-=\\{}[]:;\"'<>,./?")
SLOTS = {"y": "z", "z": "y", "Y": "Z", "Z": "Y", "ä": "'", "ö": ";", "ü": "`", "Ä": "\\", "Ö": ":", "Ü": "{", "ß": "-",
         "-": "/", ":": ">", ";": "<", "'": "|"}
COPIED_CELLS = {"`": "[", "\\": '"'}
MENU_ROWS = {"`": 6, "^": 3, ")": 3, "}": 3, "[": 6, "]": 3, "'": 6, "<": 3, ">": 3, "/": 7, "?": 16}
WORDS = {"Yurück": "Zurück", "exyellent": "exzellent", "bemerkenswe": "bemerkenswert_agil etwas_flink"}
FONT_LIMIT = 13000
LINE_LIMIT = 255
MEMBER_FUNCTIONS = ("27", "28", "29", "30", "31", "35", "36")
LABEL_FUNCTIONS = ("32", "34", "37")


class Unusable(ValueError):
    pass


def release_folder():
    """The German release: a folder of STONEKEEP_EDITIONS (or that folder itself) whose CD has its own SK.EXE, or None."""
    root = os.environ.get("STONEKEEP_EDITIONS")
    if not root or not os.path.isdir(root):
        return None
    for folder in [root] + sorted(os.path.join(root, name) for name in os.listdir(root)):
        try:
            exe = sk_maps._find(folder, "CD", "DATA", "SK.EXE")
            sk_maps._find(folder, "CD", "DATA", "GROUP24")
        except (OSError, NotADirectoryError):
            continue
        with open(exe, "rb") as stream:
            if hashlib.sha256(stream.read()).hexdigest() == EXE_SHA256:
                return folder
    return None


def cipher(data):
    return bytes(value ^ (0xFF - (index & 0xFF)) for index, value in enumerate(data))


def read_release(folder):
    return {name: sk_maps.read_resource(folder, 24, name) for name in RESOURCES}


def parse_book(plain):
    """[(label, [piece bytes])], with a piece that lost its opening quote joined to the one before it."""
    at, records = 0, []
    space = b" \t\r\n"

    def skip(at):
        while at < len(plain):
            if plain[at] in space:
                at += 1
            elif plain[at] == ord(";"):
                end = plain.find(b"\n", at)
                at = len(plain) if end < 0 else end
            else:
                break
        return at

    while True:
        at = skip(at)
        if at >= len(plain):
            return records
        start = at
        while at < len(plain) and (chr(plain[at]).isascii() and chr(plain[at]).isalnum() or plain[at] == ord("_")):
            at += 1
        label = plain[start:at].decode("ascii")
        if not label:
            raise Unusable("no label at %d" % at)
        if label == "EOT":
            return records
        at = skip(at)
        if plain[at:at + 1] != b"{":
            raise Unusable("%s has no brace" % label)
        at, pieces = at + 1, []
        while True:
            at = skip(at)
            if plain[at:at + 1] == b"}":
                at += 1
                break
            quoted = plain[at:at + 1] == b'"'
            close = plain.find(b'"', at + quoted)
            if close < 0 or at >= len(plain) or not (quoted or pieces):
                raise Unusable("%s is not closed" % label)
            text = plain[at + quoted:close]
            if quoted:
                pieces.append(text)
            else:
                pieces[-1] = pieces[-1].rstrip(space) + b" " + text
            at = close + 1
        records.append((label, pieces))


def format_book(records):
    out = []
    for label, pieces in records:
        out.append(label.encode("ascii") + b" {\r\n" + b"".join(b'   "' + piece + b'"\r\n' for piece in pieces) + b"}\r\n\r\n")
    return b"".join(out) + b"EOT\r\n"


def is_display(words):
    """Whether the word that follows `words` in a bracket command is shown to the player."""
    if len(words) < 3 or words[0] != "FUNCTION":
        return False
    return words[1] in MEMBER_FUNCTIONS or words[1] in LABEL_FUNCTIONS and len(words) == 3


def commands(pieces, word_of, rest_of, text_of):
    """The pieces with each display word of a command through word_of, what a command's end adds from rest_of(words), and the
    text outside the commands through text_of."""
    out, words, word, inside = [], [], "", False
    for piece in pieces:
        made, fragment = "", ""
        for char in piece:
            if not inside:
                if char == "[":
                    inside, words, word = True, [], ""
                made += char if char == "[" else text_of(char)
            elif char in " \t\r\n]":
                made += word_of(fragment) if is_display(words) else fragment
                word += fragment
                fragment = ""
                if word:
                    words.append(word)
                    word = ""
                if char == "]":
                    made += rest_of(words)
                    inside = False
                made += char
            else:
                fragment += char
        made += word_of(fragment) if inside and is_display(words) else fragment
        word += fragment
        out.append(made)
    return out


def correct_words(pieces):
    def rest(words):
        if words[:3] == ["FUNCTION", "28", "DOMBUR"] and len(words) == 10:
            return " etwas_flink flink sehr_flink"
        if words[:2] == ["FUNCTION", "31"] and len(words) == 7:
            return " " + words[-1]
        return ""

    return commands(pieces, lambda word: WORDS.get(word, word), rest, lambda char: char)


def to_slots(pieces):
    def slots(text):
        return "".join(SLOTS.get(char, char) for char in text)

    return commands(pieces, slots, lambda words: "", slots)


def read_font(data):
    count = struct.unpack_from("<I", data)[0] // 4
    offsets = list(struct.unpack_from("<%dI" % count, data)) + [len(data)]
    cells = []
    for start, end in zip(offsets, offsets[1:]):
        width, height = struct.unpack_from("<HH", data, start)
        if end - start != 4 + width * height:
            raise Unusable("a glyph's size does not match its pixels")
        cells.append((width, height, data[start + 4:end]))
    return cells


def format_font(cells):
    table, body = [], b""
    for width, height, pixels in cells:
        table.append(4 * len(cells) + len(body))
        body += struct.pack("<HH", width, height) + pixels
    return struct.pack("<%dI" % len(table), *table) + body


def correct_font(data, rows):
    cells = read_font(data)
    if len(cells) < len(ORDER):
        raise Unusable("the font lacks glyphs")
    original = list(cells)
    for slot, source in COPIED_CELLS.items():
        cells[ORDER.index(slot)] = original[ORDER.index(source)]
    for slot, count in rows.items():
        width, height, pixels = cells[ORDER.index(slot)]
        cells[ORDER.index(slot)] = (width, height + count, b"\x01" * (width * count) + pixels)
    made = format_font(cells)
    if len(made) > FONT_LIMIT:
        raise Unusable("the font is too large for the game")
    return made


def correct(files):
    """What sk::CorrectGermanFiles makes of the release's three resources."""
    plain = cipher(files[BOOK])
    records = parse_book(plain)
    if not any(byte >= 0x80 for _, pieces in records for piece in pieces for byte in piece):
        raise Unusable("the book has no accented letter")
    made = []
    for label, pieces in records:
        text = to_slots(correct_words([piece.decode("cp437") for piece in pieces]))
        made.append((label, [piece.encode("ascii") for piece in text]))
        if any(len(piece) + 7 > LINE_LIMIT for piece in made[-1][1]):
            raise Unusable("%s has a line the game cuts" % label)
    return {BOOK: cipher(format_book(made)), MENU_FONT: correct_font(files[MENU_FONT], MENU_ROWS),
            BOOK_FONT: correct_font(files[BOOK_FONT], {})}
