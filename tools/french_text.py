"""The text of the original French release, for the checks of its correction: where a local copy of the release is, and a second
implementation of sk::CorrectFrenchFiles (src/core/french_text.cpp). Both must give the same bytes: tests/test_french_text.py
proves these against the original executables, tests/french_text_tests.cpp compares the SHA-256 of what the C++ code makes.
Reads only; nothing of the release is kept in the repository."""
import hashlib
import os

import german_text as book
import sk_maps

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOK, MENU_FONT, BOOK_FONT, RESOURCES, ORDER = book.BOOK, book.MENU_FONT, book.BOOK_FONT, book.RESOURCES, book.ORDER
EXE_SHA256 = "61fb6be3ddcc812eb263721031658949605cd64ea36c5a11dac426a4483dcb09"
CORRECTED_SHA256 = {
    BOOK: "f56a7ec191d9794628ea0b72fa092f3edf7500fbc84b9931e067dbe543def407",
    MENU_FONT: "efc6efba42ffd260f5b1a20dfa8dd0a5f858392af5c36afa7f222effafb3f304",
    BOOK_FONT: "459c1d4974306345aad433d2ee0417c23e8e5ac2e027afca350025957215b89b",
}

# What the release's own program makes of each character of the text (0x49A757), and so where its fonts keep the glyphs.
RELEASE_SLOTS = {"1": "!", "2": "@", "3": "#", "4": "$", "5": "%", "6": "^", "7": "&", "8": "*", "9": "(", "0": ")", "a": "q", "q": "a",
                 "w": "z", "z": "w", "m": ";", "A": "Q", "Q": "A", "W": "Z", "Z": "W", "M": ":", "?": "M", ":": ".", ".": "<", "-": "6",
                 ",": "m", "'": "4", "%": '"', "!": "/", "é": "2", "è": "7", "ê": "[", "ç": "9", "Ç": "9", "à": "0", "â": "}", "î": "?",
                 "ï": "i", "ô": "{", "ù": "'", "û": "]"}
SLOTS = {"é": "{", "è": "}", "ê": "^", "à": "\\", "â": "|", "ç": "#", "Ç": "#", "î": "<", "ô": "$", "ù": "@", "û": ">", "ï": "i"}
PUNCTUATION_CELLS = {"&": "1", "*": "\\", "(": "5", ")": "-", ";": ",", '"': "3", "/": ">"}
MENU_CELLS = {"^": "e", ">": "u", "_": "8"}
WORDS = {"Ivre": "Inconscient", "Inconscient": "Ivre"}


def release_exe():
    """The SK.EXE of the French release: in a folder of STONEKEEP_EDITIONS (or that folder itself), or an imported French edition."""
    folders = []
    root = os.environ.get("STONEKEEP_EDITIONS")
    if root and os.path.isdir(root):
        folders = [root] + sorted(os.path.join(root, name) for name in os.listdir(root))
    folders.append(os.path.join(ROOT, "game", "prepared", "gog-fr"))
    for folder in folders:
        for parts in (("CD", "DATA"), ("DATA",)):
            try:
                exe = sk_maps._find(folder, *parts, "SK.EXE")
                sk_maps._find(folder, *parts, "GROUP24")
            except (OSError, NotADirectoryError):
                continue
            with open(exe, "rb") as stream:
                if hashlib.sha256(stream.read()).hexdigest() == EXE_SHA256:
                    return exe
    return None


def cd_folder(exe):
    """The CD the executable stands on: DATA beside MOVIES."""
    return os.path.dirname(os.path.dirname(exe))


def read_release(exe):
    with open(sk_maps._find(os.path.dirname(exe), "GROUP24"), "rb") as stream:
        group = stream.read()
    places = sk_maps.group_directory(group)
    return {name: group[places[name][0]:sum(places[name])] for name in RESOURCES}


def decode(piece):
    return "".join(chr(ord("0") + byte - 0xE0) if 0xE0 <= byte <= 0xE9 else bytes([byte]).decode("cp437") for byte in piece)


def correct_words(pieces):
    def rest(words):
        return (" " + words[-1]) * 2 if words[:2] == ["FUNCTION", "31"] and len(words) == 6 else ""

    return book.commands(pieces, lambda word: WORDS.get(word, word), rest, lambda char: char)


def to_slots(pieces):
    def slots(text):
        return "".join(SLOTS.get(char, char) for char in text)

    return book.commands(pieces, slots, lambda words: "", slots)


def correct_font(data, menu):
    cells = book.read_font(data)
    if len(cells) < len(ORDER):
        raise book.Unusable("the font lacks glyphs")
    sources = {char: slot for char, slot in RELEASE_SLOTS.items() if char in ORDER}
    sources.update(PUNCTUATION_CELLS)
    sources.update({slot: RELEASE_SLOTS[letter] for letter, slot in SLOTS.items() if slot != "i"})
    if menu:
        sources.update(MENU_CELLS)
    made = list(cells)
    for slot, source in sources.items():
        made[ORDER.index(slot)] = cells[ORDER.index(source)]
    font = book.format_font(made)
    if len(font) > book.FONT_LIMIT:
        raise book.Unusable("the font is too large for the game")
    return font


def correct(files):
    """What sk::CorrectFrenchFiles makes of the release's three resources."""
    records = book.parse_book(book.cipher(files[BOOK]))
    if not any(byte >= 0x80 for _, pieces in records for piece in pieces for byte in piece):
        raise book.Unusable("the book has no accented letter")
    made = []
    for label, pieces in records:
        text = to_slots(correct_words([decode(piece) for piece in pieces]))
        made.append((label, [piece.encode("ascii") for piece in text]))
        if any(len(piece) + 7 > book.LINE_LIMIT for piece in made[-1][1]):
            raise book.Unusable("%s has a line the game cuts" % label)
    return {BOOK: book.cipher(book.format_book(made)), MENU_FONT: correct_font(files[MENU_FONT], True),
            BOOK_FONT: correct_font(files[BOOK_FONT], False)}
