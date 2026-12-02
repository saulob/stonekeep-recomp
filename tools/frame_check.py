import glob
import os
import sys

from PIL import Image


def lit_pixels(path):
    image = Image.open(path).convert("RGB")
    data = image.tobytes()
    lit = (len(data) - data.count(0)) // 3
    return lit, image.size


def main(argv):
    frames = sorted(glob.glob(os.path.join(argv[1], "*.bmp")))
    minimum = int(argv[2]) if len(argv) > 2 else 1000
    if not frames:
        print("no frames captured")
        return 1
    best = max(lit_pixels(path)[0] for path in frames)
    print("frames=%d most_lit_pixels=%d" % (len(frames), best))
    return 0 if best >= minimum else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
