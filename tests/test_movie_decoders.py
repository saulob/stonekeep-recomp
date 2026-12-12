"""The movies of the installed game: the video decoders and the sound feed, original against lifted
(tools/unicorn/mve_diff.py), and the subtitle cues against the frames each movie shows. The first is skipped without the game,
the research packages, the lifted source or a C compiler; the second only needs the game."""
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools"),
                os.path.join(ROOT, "third_party", "pcrecomp", "tools", "le")]

try:
    import mve_diff
    import sk_diff
    import sk_maps
except ImportError as error:
    raise unittest.SkipTest("use the research environment (tools/setup.ps1 -Research): %s" % error)

GAME = os.environ.get("STONEKEEP_GAME") or sk_maps.default_game_dir()
MOVIES = mve_diff.movie_files(GAME)


@unittest.skipUnless(MOVIES and os.path.isfile(sk_maps.game_exe(GAME)), "needs the installed game's movies")
@unittest.skipUnless(os.path.isdir(sk_diff.GENERATED) and sk_diff.find_compiler(), "needs lifted source and clang")
class MovieDecoderTests(unittest.TestCase):
    def test_every_movie_decodes_like_the_original(self):
        summary = mve_diff.differential(GAME)
        self.assertEqual([], summary["failures"])
        self.assertEqual([], summary["warnings"])
        self.assertFalse(summary["over_budget"], "%s seconds" % summary["seconds"])
        self.assertEqual(len(MOVIES), summary["movies"])
        for function in (mve_diff.DECODE_FULL, mve_diff.DECODE_HALF_HEIGHT, mve_diff.DECODE_SKIP_MAP, mve_diff.AUDIO_FEED):
            self.assertIn("0x%08X" % function, summary["cases"])
        self.assertGreater(summary["cases_writing_memory"], 0.9 * sum(summary["cases"].values()))


def subtitle_pack(path):
    cues, movie = {}, None
    with open(path, encoding="utf-8") as stream:
        for line in stream.read().splitlines():
            if line.startswith("[") and line.endswith("]"):
                movie = line[1:-1]
            elif movie and "\t" in line:
                frame, text = line.split("\t", 1)
                cues.setdefault(movie, []).append((int(frame), text))
    return cues


def subtitle_name(file):
    """sk::VideoMovieName for a .MVE: the high and low versions share a name."""
    name = os.path.splitext(os.path.basename(file))[0].upper()
    if name.startswith("SKINT"):
        return "SKINTRO"
    return name[:-1] if name[-1] in "HL" and name[-2:-1].isdigit() else name


@unittest.skipUnless(MOVIES, "needs the installed game's movies")
class MovieSubtitleTests(unittest.TestCase):
    def test_every_cue_falls_inside_its_movie(self):
        shown = {}
        for path in MOVIES:
            with open(path, "rb") as stream:
                frames = mve_diff.shown_frames(stream.read())
            name = subtitle_name(path)
            shown[name] = min(frames, shown.get(name, frames))
        german = os.environ.get("STONEKEEP_VOICES_EDITION") == "gog-de"
        for language in ("en", "fr", "de", "pt-BR"):
            pack = subtitle_pack(os.path.join(ROOT, "assets", "translations", language + ".video.txt"))
            names = {name.split("@")[0] for name in pack}
            self.assertLessEqual(names, set(shown), language)
            for name in names:
                cues = pack.get(name + "@de" if german else name) or pack[name]
                late = [frame for frame, text in cues if text and frame >= shown[name]]
                self.assertEqual([], late, "%s %s: the movie shows %d frames" % (language, name, shown[name]))


if __name__ == "__main__":
    unittest.main()
