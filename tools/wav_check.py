import array
import sys
import wave


def main(argv):
    minimum = int(argv[2]) if len(argv) > 2 else 4000
    minimum_seconds = int(argv[3]) if len(argv) > 3 else 5
    with wave.open(argv[1], "rb") as w:
        channels, rate, frames = w.getnchannels(), w.getframerate(), w.getnframes()
        samples = array.array("h", w.readframes(frames))
    peak = max((abs(s) for s in samples), default=0)
    loud_seconds = 0
    for start in range(0, frames, rate):
        block = samples[start * channels:(start + rate) * channels]
        if block and max(abs(s) for s in block) >= minimum:
            loud_seconds += 1
    print("wav channels=%d rate=%d seconds=%.1f peak=%d seconds_with_sound=%d"
          % (channels, rate, frames / rate if rate else 0, peak, loud_seconds))
    return 0 if peak >= minimum and loud_seconds >= minimum_seconds else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
