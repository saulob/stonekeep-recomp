"""Compares the game's movie frames with FFmpeg's decode of the same Interplay MVE file.

The reference is only a validation tool: ffmpeg decodes the file to RGB (bilinear to the 576x320
picture the game shows), and each captured guest frame is matched to its nearest reference frame.
Block artifacts from a wrong decode push the error far above the stretch-filter difference.
"""
import glob
import os
import subprocess
import sys

import numpy as np
from PIL import Image

PICTURE = (32, 15, 608, 335)
THUMBNAIL = (72, 40)


def decode_reference(movie, directory):
    os.makedirs(directory, exist_ok=True)
    subprocess.run(["ffmpeg", "-v", "error", "-i", movie, "-f", "image2", "-pix_fmt", "rgb24", "-vf",
                    "scale=576:320:flags=bilinear", os.path.join(directory, "%04d.png")], check=True)
    return sorted(glob.glob(os.path.join(directory, "*.png")))


def compare(reference_paths, guest_paths):
    references = [np.asarray(Image.open(p).convert("RGB"), dtype=np.int16) for p in reference_paths]
    thumbnails = np.stack([np.asarray(Image.fromarray(r.astype(np.uint8)).resize(THUMBNAIL, Image.BILINEAR),
                                      dtype=np.float32) for r in references])
    errors = []
    for path in guest_paths:
        image = Image.open(path).convert("RGB")
        picture = np.asarray(image, dtype=np.int16)[PICTURE[1]:PICTURE[3], PICTURE[0]:PICTURE[2]]
        if picture.sum() == 0:
            continue
        thumbnail = np.asarray(image.crop(PICTURE).resize(THUMBNAIL, Image.BILINEAR), dtype=np.float32)
        best = int(np.argmin(np.abs(thumbnails - thumbnail).mean(axis=(1, 2, 3))))
        errors.append(float(np.abs(picture - references[best]).mean()))
    return np.array(errors)


def main(argv):
    movie, frames_directory, work = argv[1], argv[2], argv[3]
    median_limit = float(argv[4]) if len(argv) > 4 else 4.0
    guest = sorted(glob.glob(os.path.join(frames_directory, "*_640x480.bmp")))
    reference = decode_reference(movie, os.path.join(work, "mve_reference"))
    errors = compare(reference, guest[:len(reference) + 5])
    if not len(errors):
        print("no movie frames were captured")
        return 1
    print("mve frames=%d reference=%d median error %.2f p95 %.2f" % (len(errors), len(reference),
                                                                    np.median(errors), np.percentile(errors, 95)))
    return 0 if np.median(errors) <= median_limit else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
