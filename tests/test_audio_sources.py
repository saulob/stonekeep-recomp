"""What the game hands the sound driver, against the game's own files and an independent decoder.

Runs on a capture made with `stonekeep --audio-diag <folder>` (STONEKEEP_AUDIO_BLOCKS names its blocks.bin) and an installation
(STONEKEEP_GAME_DIR, the folder with CD\\DATA\\VOICES and CD\\MOVIES); skipped without them. FFmpeg, when on PATH, decodes the
movies' sound. Nothing is written."""
import os
import shutil
import struct
import subprocess
import unittest

try:
    import numpy as np
except ImportError:  # pragma: no cover
    np = None

BLOCKS = os.environ.get("STONEKEEP_AUDIO_BLOCKS", "")
GAME = os.environ.get("STONEKEEP_GAME_DIR", "")
SPEECH_SLOT, MOVIE_SLOT, CHUNK = 1, 0, 4096


def load_blocks(path):
    data = open(path, "rb").read()
    assert data[:8] == b"SKBLK001"
    at, blocks = 8, []
    while at + 20 <= len(data):
        sequence, slot, kind, guest, length = struct.unpack_from("<5I", data, at)
        at += 20
        blocks.append((slot, length, data[at:at + length]))
        at += length
    return blocks


def voices_directory(path):
    with open(path, "rb") as f:
        head = f.read(0x8000)
        count = struct.unpack_from("<I", head, 0)[0]
        names = [head[12 + 8 * i:20 + 8 * i].split(b"\0")[0].decode() for i in range(count)]
        offsets = struct.unpack("<%dI" % count, f.read(4 * count))
    return names, offsets


def locate_by_shape(path, block):
    """The file offset whose bytes rise and fall like the block's (a volume table keeps that order)."""
    signs = lambda b: (np.sign(b[2:] - b[:-2]) + 1).astype(np.uint8)
    shape = signs(np.frombuffer(block, np.uint8).astype(np.int16))
    start = next(i for i in range(256, len(shape) - 64) if (shape[i:i + 48] != 1).all())
    pattern = shape[start:start + 48].tobytes()
    with open(path, "rb") as f:
        position, previous = 0, b""
        while True:
            chunk = f.read(32 << 20)
            if not chunk:
                return -1
            data = np.frombuffer(previous + chunk, np.uint8).astype(np.int16)
            found = signs(data).tobytes().find(pattern)
            if found >= 0:
                return position - len(previous) + found - start
            previous, position = chunk[-64:], position + len(chunk)


@unittest.skipUnless(np is not None and os.path.isfile(BLOCKS) and os.path.isdir(GAME), "needs an --audio-diag capture and the game")
class AudioSourceTests(unittest.TestCase):
    def setUp(self):
        self.blocks = load_blocks(BLOCKS)
        self.voices = os.path.join(GAME, "CD", "DATA", "VOICES")

    def test_speech_blocks_are_the_voices_file_through_the_games_volume_table(self):
        names, offsets = voices_directory(self.voices)
        self.assertGreater(len(names), 1000)
        speech = [b for slot, length, b in self.blocks if slot == SPEECH_SLOT and length == CHUNK]
        loud = [b for b in speech if np.frombuffer(b, np.uint8).std() > 10]
        self.assertTrue(loud, "the capture holds speech")
        offset = locate_by_shape(self.voices, loud[0])
        self.assertGreaterEqual(offset, 0, "the speech is found in VOICES")
        with open(self.voices, "rb") as f:
            f.seek(offset)
            source = np.frombuffer(f.read(CHUNK), np.uint8)
        played = np.frombuffer(loud[0], np.uint8)
        for channel in (0, 1):
            table = {}
            conflicts = sum(table.setdefault(a, b) != b for a, b in zip(source[channel::2], played[channel::2]))
            self.assertEqual(conflicts, 0, "every byte is the file's byte through one table per channel")
            self.assertTrue(all(abs(int(a) - int(b)) <= 2 for a, b in table.items()), "and that table is the volume, not a decoder")

    @unittest.skipUnless(shutil.which("ffmpeg"), "FFmpeg is not on PATH")
    def test_movie_sound_equals_ffmpegs_decode(self):
        movie = [b for slot, length, b in self.blocks if slot == MOVIE_SLOT and length in (4398, 4410, 4416)]
        if not movie:
            self.skipTest("no movie sound in the capture")
        reference = b""
        for name in ("IPLOGOH", "SKINTROH"):
            pcm = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(GAME, "CD", "MOVIES", name + ".MVE"), "-map", "0:a",
                                  "-f", "u8", "-acodec", "pcm_u8", "-"], capture_output=True, check=True).stdout
            reference += pcm
        found = sum(reference.find(b) >= 0 for b in movie)
        self.assertEqual(found, len(movie), "every movie block is FFmpeg's PCM byte for byte")


if __name__ == "__main__":
    unittest.main()
