"""Development tool: speech transcription of the Stonekeep MVE movies into the en/de video subtitle packs.

Needs FFmpeg on PATH and, for transcribe/probe, a separate Python environment with faster-whisper and the CUDA 12
libraries (never part of the program or the build). Reads the installations; writes only into --work and --out.

  inventory  <install> --work W/<lang>   frame timer, frame count, audio length, PCM hash and loudness per movie
  extract    <install> --work W/<lang>   16 kHz mono WAV of each movie's audio, raw and filtered
  transcribe --lang en|de|ru --work W/<lang> --models M   large-v3 passes (whole file, 20 s windows, filtered windows)
  probe      --lang en|de|ru --work W/<lang> --models M MOVIE:start-end...   re-run short slices with other beams
  build      --work W --script tools/movie_speech_script.txt --out assets/translations

The Russian dub is transcribed to time the other languages' text over it; there is no Russian text pack.
build also gives the French and Brazilian Portuguese packs already in --out (the releases' own subtitles, timed to the
English audio) their German- and Russian-audio timings, mapping each cue through the units' English and dubbed times;
run it again after tools/translation_pack.cpp rewrites those packs.

Set HF_HUB_DISABLE_IMPLICIT_TOKEN=1 for the first model download when a stale Hugging Face token is configured.
"""
import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

FRAME_SECONDS = 100096e-6
TEXT_LANGUAGES = ("en", "de")
AUDIO_LANGUAGES = ("en", "de", "ru")
RETIMED = ("fr", "pt-BR")


def movies(install):
    found = {}
    for path in Path(install).rglob("*"):
        if path.suffix.lower() == ".mve" and path.parent.name.lower() == "movies":
            found[path.stem.upper()] = path
    return dict(sorted(found.items()))


def run(*args):
    return subprocess.run(args, check=True, capture_output=True)


def probe(path):
    out = run("ffprobe", "-v", "error", "-count_packets", "-show_entries",
              "stream=codec_type,r_frame_rate,nb_read_packets", "-of", "json", str(path)).stdout
    info = json.loads(out)["streams"]
    video = next(s for s in info if s["codec_type"] == "video")
    num, den = map(int, video["r_frame_rate"].split("/"))
    return {"frames": int(video["nb_read_packets"]), "frameSeconds": den / num}


def pcm(path):
    return run("ffmpeg", "-v", "error", "-i", str(path), "-vn", "-f", "u8", "-").stdout


def loudness_profile(path, seconds=1.0):
    raw = run("ffmpeg", "-v", "error", "-i", str(path), "-vn", "-ac", "1", "-ar", "8000", "-f", "u8", "-").stdout
    step = int(8000 * seconds)
    profile = []
    for start in range(0, len(raw), step):
        block = raw[start:start + step]
        profile.append(round((sum((b - 128) ** 2 for b in block) / len(block)) ** 0.5, 1))
    return profile


def cmd_inventory(args):
    work = Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    rows = {}
    for name, path in movies(args.install).items():
        data = pcm(path)
        row = probe(path)
        row.update({"audioSeconds": round(len(data) / 2 / 22050, 3), "pcmSha256": hashlib.sha256(data).hexdigest(),
                    "fileSha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                    "loudness": loudness_profile(path)})
        rows[name] = row
        print(name, row["frames"], round(row["frameSeconds"] * 1e6), row["audioSeconds"], row["pcmSha256"][:12], flush=True)
    (work / "inventory.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")


def cmd_extract(args):
    out = Path(args.work) / "wav"
    clean = Path(args.work) / "wavclean"
    out.mkdir(parents=True, exist_ok=True)
    clean.mkdir(exist_ok=True)
    for name, path in movies(args.install).items():
        run("ffmpeg", "-v", "error", "-y", "-i", str(path), "-vn", "-ac", "1", "-ar", "16000", str(out / (name + ".wav")))
        run("ffmpeg", "-v", "error", "-y", "-i", str(out / (name + ".wav")), "-af",
            "highpass=f=120,lowpass=f=7500,dynaudnorm=f=150:g=15", str(clean / (name + ".wav")))
        print(name, flush=True)


def add_cuda_libraries():
    import os
    import site
    for root in site.getsitepackages():
        for sub in ("cublas", "cudnn", "cuda_nvrtc"):
            bin_dir = Path(root) / "nvidia" / sub / "bin"
            if bin_dir.is_dir():
                os.add_dll_directory(str(bin_dir))
                os.environ["PATH"] = str(bin_dir) + os.pathsep + os.environ["PATH"]


WINDOW_SECONDS, WINDOW_STEP = 20.0, 10.0

PASSES = {
    "vad": dict(beam_size=5, vad_filter=True, condition_on_previous_text=False),
    "novad": dict(beam_size=8, vad_filter=False, condition_on_previous_text=False, no_speech_threshold=0.6),
    "window": dict(beam_size=8, vad_filter=False, condition_on_previous_text=False, windows=True),
    "clean": dict(beam_size=8, vad_filter=False, condition_on_previous_text=False, windows=True, clean=True),
}


def unique_audio(work, names):
    inventory = json.loads((Path(work) / "inventory.json").read_text(encoding="utf-8"))
    seen, chosen = {}, []
    for name in names or inventory:
        digest = inventory[name]["pcmSha256"]
        if digest not in seen:
            seen[digest] = name
            chosen.append(name)
    return chosen


def read_wav(path):
    import wave
    import numpy
    with wave.open(str(path)) as wav:
        return numpy.frombuffer(wav.readframes(wav.getnframes()), dtype=numpy.int16).astype(numpy.float32) / 32768.0


def cmd_transcribe(args):
    add_cuda_libraries()
    from faster_whisper import WhisperModel
    work = Path(args.work)
    model = WhisperModel("large-v3", device="cuda", compute_type=args.compute, download_root=str(args.models))
    out = work / "transcripts"
    out.mkdir(exist_ok=True)
    for name in unique_audio(work, args.names):
        for pass_name in args.passes:
            target = out / ("%s.%s.json" % (name, pass_name))
            if target.exists():
                continue
            options = dict(PASSES[pass_name])
            windowed, clean = options.pop("windows", False), options.pop("clean", False)
            audio = read_wav(work / ("wavclean" if clean else "wav") / (name + ".wav"))
            spans = [(0, len(audio))]
            if windowed:
                size, step = int(WINDOW_SECONDS * 16000), int(WINDOW_STEP * 16000)
                spans = [(a, min(a + size, len(audio))) for a in range(0, max(len(audio) - size // 2, 1), step)]
            rows, duration = [], len(audio) / 16000
            for first, last in spans:
                segments, info = model.transcribe(audio[first:last], language=args.lang, task="transcribe",
                                                  temperature=0.0, word_timestamps=True, **options)
                shift = first / 16000
                rows += [{"start": s.start + shift, "end": s.end + shift, "text": s.text.strip(),
                          "avgLogprob": s.avg_logprob, "noSpeechProb": s.no_speech_prob,
                          "compressionRatio": s.compression_ratio, "window": shift,
                          "words": [{"start": w.start + shift, "end": w.end + shift, "word": w.word, "p": w.probability}
                                    for w in s.words or []]} for s in segments]
            info = type("Info", (), {"duration": duration})
            target.write_text(json.dumps({"movie": name, "language": args.lang, "pass": pass_name, "model": "large-v3",
                                          "compute": args.compute, "duration": info.duration, "segments": rows},
                                         ensure_ascii=False, indent=1), encoding="utf-8")
            print(name, pass_name, len(rows), flush=True)


def cmd_probe(args):
    add_cuda_libraries()
    from faster_whisper import WhisperModel
    work = Path(args.work)
    model = WhisperModel("large-v3", device="cuda", compute_type=args.compute, download_root=str(args.models))
    for spec in args.slices:
        name, span = spec.split(":")
        first, last = (float(x) for x in span.split("-"))
        for folder in ("wav", "wavclean"):
            audio = read_wav(work / folder / (name + ".wav"))
            clip = audio[int(max(first - 0.4, 0) * 16000):int((last + 0.4) * 16000)]
            for beam in (1, 5, 10):
                segments, _ = model.transcribe(clip, language=args.lang, task="transcribe", temperature=0.0,
                                               beam_size=beam, vad_filter=False, condition_on_previous_text=False)
                print("%s %s b%d: %s" % (spec, folder, beam, " / ".join(s.text.strip() for s in segments)), flush=True)


TRANSCRIPT_FILES = {"END1": "END1H", "END2": "END2H", "SKINTRO": "SKINTROH"}
LINE_LIMIT = 50
MIN_HOLD_FRAMES = 10
JOIN_FRAMES = 3


def normalize(word):
    import unicodedata
    word = word.lower().replace("ß", "ss")
    word = unicodedata.normalize("NFKD", word)
    return "".join(c for c in word if c.isalnum())


def similarity(a, b):
    from difflib import SequenceMatcher
    return 1.0 if a == b else SequenceMatcher(None, a, b).ratio()


def load_words(work, movie):
    name = TRANSCRIPT_FILES.get(movie, movie)
    merged = []
    for pass_name in ("novad", "window", "clean"):
        data = json.loads((Path(work) / "transcripts" / ("%s.%s.json" % (name, pass_name))).read_text(encoding="utf-8"))
        for segment in data["segments"]:
            if segment["noSpeechProb"] > 0.9 or segment["compressionRatio"] > 2.4:
                continue
            if segment["words"] and segment["end"] - segment["start"] < 0.1 * len(segment["words"]):
                continue
            shift = segment.get("window", 0.0)
            for w in segment["words"]:
                norm = normalize(w["word"])
                clipped = pass_name != "novad" and ((shift > 0 and w["start"] < shift + 0.35) or
                                                    (w["end"] > shift + WINDOW_SECONDS - 0.35 and shift + WINDOW_SECONDS < data["duration"]))
                if norm and not clipped:
                    merged.append({"n": norm, "start": w["start"], "end": w["end"], "p": w["p"], "word": w["word"].strip()})
    merged.sort(key=lambda w: (w["start"], -w["p"]))
    words = []
    for w in merged:
        if words and abs(words[-1]["start"] - w["start"]) < 0.5 and similarity(words[-1]["n"], w["n"]) > 0.6:
            if w["p"] > words[-1]["p"]:
                words[-1] = w
            continue
        words.append(w)
    return words


def align(tokens, words, first):
    last = min(len(words), first + len(tokens) * 3 + 40)
    window = words[first:last]
    rows, cols = len(tokens) + 1, len(window) + 1
    score = [[0.0] * cols for _ in range(rows)]
    back = [[0] * cols for _ in range(rows)]
    for a in range(1, rows):
        score[a][0] = score[a - 1][0] - 1.0
        back[a][0] = 1
        for b in range(1, cols):
            sim = similarity(tokens[a - 1], window[b - 1]["n"])
            diagonal = score[a - 1][b - 1] + ((2 * sim - 1) * (0.4 + 0.6 * window[b - 1]["p"]) if sim >= 0.5 else -1.0)
            skip_token = score[a - 1][b] - 1.0
            skip_word = score[a][b - 1] - 0.3 if a > 0 else 0
            best = max(diagonal, skip_token, skip_word)
            score[a][b] = best
            back[a][b] = 0 if best == diagonal else 1 if best == skip_token else 2
    end = max(range(cols), key=lambda b: score[len(tokens)][b] - 0.0 * b)
    a, b, matched = len(tokens), end, []
    while a > 0 and b > 0:
        move = back[a][b]
        if move == 0:
            sim = similarity(tokens[a - 1], window[b - 1]["n"])
            if sim >= 0.5:
                matched.append((a - 1, first + b - 1, sim))
            a, b = a - 1, b - 1
        elif move == 1:
            a -= 1
        else:
            b -= 1
    matched.reverse()
    return matched


def wrap(text):
    if len(text) <= LINE_LIMIT:
        return text
    best = None
    for i, c in enumerate(text):
        if c == " ":
            left, right = text[:i], text[i + 1:]
            if max(len(left), len(right)) <= LINE_LIMIT and (best is None or abs(len(left) - len(right)) < best[0]):
                best = (abs(len(left) - len(right)), left + "\n" + right)
    if best is None:
        raise ValueError("does not fit in two lines: " + text)
    return best[1]


def read_script(path):
    movies, current = {}, None
    unit = {}
    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            if unit:
                current.append(unit)
                unit = {}
            continue
        if line.startswith("["):
            if unit:
                current.append(unit)
                unit = {}
            current = movies.setdefault(line[1:-1], [])
            continue
        language, _, text = line.partition(" ")
        if language == "absent":
            unit["absent"] = set(text.split())
        else:
            unit[language] = text
    if unit:
        current.append(unit)
    return movies


def spoken(text):
    return text.split(": ", 1)[1] if text.startswith("Drake: ") else text


def align_movie(work, movie, units, language):
    words = load_words(work, movie)
    cursor, rows = 0, []
    for unit in units:
        if language in unit.get("absent", ()):
            rows.append(None)
            continue
        text = unit[language]
        tokens = [normalize(t) for t in spoken(text).replace("-", " ").replace("'", " ").split()]
        tokens = [t for t in tokens if t]
        matched = align(tokens, words, cursor)
        if len(matched) < max(1, len(tokens) * 0.6):
            raise ValueError("%s/%s: could not place \"%s\" (%d of %d words)" % (movie, language, text, len(matched), len(tokens)))
        first, last = matched[0][1], matched[-1][1]
        used = [words[i] for _, i, _ in matched]
        rows.append({"text": text, "start": words[first]["start"], "end": words[last]["end"], "matched": len(matched),
                     "tokens": len(tokens), "minProb": min(w["p"] for w in used),
                     "heard": " ".join(w["word"] for w in used)})
        cursor = last + 1
    return rows


def frame_of(seconds, frame_seconds):
    return int(seconds / frame_seconds) + 1


def schedule(rows, texts, frame_seconds, last_frame):
    spoken_rows = [(row, text) for row, text in zip(rows, texts) if row is not None]
    rows, texts = [row for row, _ in spoken_rows], [text for _, text in spoken_rows]
    cues = []
    for i, row in enumerate(rows):
        start = max(frame_of(row["start"], frame_seconds), cues[-1][0] + 1 if cues else 1)
        end = min(max(frame_of(row["end"], frame_seconds) + 1, start + MIN_HOLD_FRAMES), last_frame + 1)
        cues.append((start, wrap(texts[i])))
        following = frame_of(rows[i + 1]["start"], frame_seconds) if i + 1 < len(rows) else None
        if following is None or following > end + JOIN_FRAMES:
            cues.append((end, ""))
    return cues


def cmd_build(args):
    script = read_script(args.script)
    inventory = {lang: json.loads((Path(args.work) / lang / "inventory.json").read_text(encoding="utf-8")) for lang in AUDIO_LANGUAGES}
    report, packs = {}, {lang: {} for lang in TEXT_LANGUAGES}
    for movie, units in script.items():
        timing = {lang: align_movie(Path(args.work) / lang, movie, units, lang) for lang in AUDIO_LANGUAGES}
        source = TRANSCRIPT_FILES.get(movie, movie)
        for text_language in TEXT_LANGUAGES:
            for audio_language in AUDIO_LANGUAGES:
                info = inventory[audio_language][source]
                cues = schedule(timing[audio_language], [u[text_language] for u in units], info["frameSeconds"], info["frames"])
                packs[text_language][movie if audio_language == "en" else movie + "@" + audio_language] = cues
        report[movie] = timing
    (Path(args.work) / "build_report.json").write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    for language in RETIMED:
        target = Path(args.out) / ("%s.video.txt" % language)
        if target.exists():
            retime_pack(target, script, report, inventory)
    for language, pack in packs.items():
        out = ["# Stonekeep Recompiled video subtitles 1"]
        for name in sorted(pack):
            out.append("[%s]" % name)
            out += ["%d\t%s" % (frame, text.replace("\\", "\\\\").replace("\n", "\\n")) for frame, text in pack[name]]
        target = Path(args.out) / ("%s.video.txt" % language)
        target.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
        print(target, sum(len(c) for c in pack.values()), "rows")


def read_pack(path):
    pack, name = {}, None
    for line in path.read_text(encoding="utf-8").splitlines()[1:]:
        if line.startswith("["):
            name = line[1:-1]
            pack[name] = []
        elif line:
            frame, _, text = line.partition("\t")
            pack[name].append((int(frame), text))
    return pack


def warp(seconds, anchors):
    """Piecewise-linear map from English-audio time to dubbed-audio time through matching (English, dubbed) points."""
    if seconds <= anchors[0][0]:
        return anchors[0][1] + seconds - anchors[0][0]
    for (a0, b0), (a1, b1) in zip(anchors, anchors[1:]):
        if seconds <= a1:
            return b0 + (seconds - a0) * (b1 - b0) / (a1 - a0)
    return anchors[-1][1] + seconds - anchors[-1][0]


def retime_pack(path, script, report, inventory):
    pack = {name: cues for name, cues in read_pack(path).items() if "@" not in name}
    for movie in script:
        if movie not in pack:
            continue
        source = TRANSCRIPT_FILES.get(movie, movie)
        english = inventory["en"][source]
        for audio in AUDIO_LANGUAGES[1:]:
            info = inventory[audio][source]
            anchors = []
            for en_row, dub_row in zip(report[movie]["en"], report[movie][audio]):
                if en_row and dub_row:
                    for a, b in ((en_row["start"], dub_row["start"]), (en_row["end"], dub_row["end"])):
                        if not anchors or (a > anchors[-1][0] and b > anchors[-1][1]):
                            anchors.append((a, b))
            cues, last = [], 0
            for frame, text in pack[movie]:
                moved = frame_of(warp((frame - 1) * english["frameSeconds"], anchors), info["frameSeconds"])
                moved = min(max(moved, last + 1), info["frames"] + 1)
                cues.append((moved, text))
                last = moved
            pack[movie + "@" + audio] = cues
    out = ["# Stonekeep Recompiled video subtitles 1"]
    for name in sorted(pack):
        out.append("[%s]" % name)
        out += ["%d\t%s" % (frame, text) for frame, text in pack[name]]
    path.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print(path, sum(len(c) for c in pack.values()), "rows")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    for name, fn in (("inventory", cmd_inventory), ("extract", cmd_extract)):
        p = sub.add_parser(name)
        p.add_argument("install")
        p.add_argument("--work", required=True)
        p.set_defaults(fn=fn)
    p = sub.add_parser("transcribe")
    p.add_argument("--work", required=True)
    p.add_argument("--lang", required=True, choices=AUDIO_LANGUAGES)
    p.add_argument("--models", required=True)
    p.add_argument("--compute", default="float16")
    p.add_argument("--passes", nargs="+", default=["novad", "window", "clean"], choices=sorted(PASSES))
    p.add_argument("names", nargs="*")
    p.set_defaults(fn=cmd_transcribe)
    p = sub.add_parser("build")
    p.add_argument("--work", required=True)
    p.add_argument("--script", required=True)
    p.add_argument("--out", required=True)
    p.set_defaults(fn=cmd_build)
    p = sub.add_parser("probe")
    p.add_argument("--work", required=True)
    p.add_argument("--lang", required=True, choices=AUDIO_LANGUAGES)
    p.add_argument("--models", required=True)
    p.add_argument("--compute", default="float16")
    p.add_argument("slices", nargs="+")
    p.set_defaults(fn=cmd_probe)
    args = parser.parse_args()
    args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
