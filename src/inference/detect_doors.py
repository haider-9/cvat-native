"""Match the leaf and swing arc of single and unequal double doors."""

import base64
import io
from pathlib import Path
import json
import math
import sys

import numpy as np
from PIL import Image, ImageFilter


def stroke_strength(image):
    rgb = np.asarray(image.convert("RGB"))
    gray = image.convert("L")
    background = np.asarray(gray.filter(ImageFilter.MaxFilter(5)), dtype=np.float32)
    strength = np.clip(background - np.asarray(gray), 0, 42)
    strength[np.ptp(rgb, axis=2) > 45] = 0
    return Image.fromarray((strength * 6).astype("uint8")).filter(ImageFilter.GaussianBlur(0.65))


def match_scores(template, transformed, integral, squared, shape):
    height, width = template.shape
    kernel = template - template.mean()
    strength = np.linalg.norm(kernel)
    if strength == 0:
        return None

    def sums(table):
        return table[height:, width:] - table[:-height, width:] - table[height:, :-width] + table[:-height, :-width]

    total = sums(integral)
    deviation = np.sqrt(np.maximum(sums(squared) - total * total / template.size, 1))
    spectrum = np.fft.rfft2(kernel[::-1, ::-1], s=shape, axes=(0, 1))
    result = np.fft.irfft2(transformed * spectrum, s=shape, axes=(0, 1))
    return result[height - 1:integral.shape[0] - 1, width - 1:integral.shape[1] - 1] / (strength * deviation)


def detect_doors(image, exemplars):
    original = image.size
    scale = min(1.0, 670 / max(original))
    image = image.resize(tuple(max(1, round(n * scale)) for n in original), Image.Resampling.LANCZOS)
    signal = np.asarray(stroke_strength(image), dtype=np.float32)
    height, width = signal.shape
    # Valid windows exclude the wrapped part of the convolution.
    max_size = 100
    shape = tuple(1 << (n - 1).bit_length() for n in signal.shape)
    transformed = np.fft.rfft2(signal, s=shape, axes=(0, 1))
    integral = np.pad(signal, ((1, 0), (1, 0))).cumsum(axis=0, dtype=float).cumsum(axis=1)
    squared = np.pad(signal ** 2, ((1, 0), (1, 0))).cumsum(axis=0, dtype=float).cumsum(axis=1)
    matches = []
    for exemplar in exemplars:
        size = max(exemplar.size)
        double = size >= 60
        nominal = size * scale
        for target in sorted({max(11, round(nominal * factor))
                              for factor in (0.69, 0.81, 0.91, 1, 1.10, 1.23, 1.40, 1.63, 1.93)}):
            if target > max_size:
                continue
            factor = target / size
            resized = exemplar.resize(tuple(round(n * factor) for n in exemplar.size), Image.Resampling.LANCZOS)
            template = np.asarray(stroke_strength(resized), dtype=np.float32)
            for mirror in (template, template[:, ::-1]):
                for turns in range(4):
                    rotated = np.rot90(mirror, turns)
                    h, w = rotated.shape
                    if h > height or w > width:
                        continue
                    scores = match_scores(rotated, transformed, integral, squared, shape)
                    if scores is None:
                        continue
                    penalty = 0.22 * abs(math.log(target / nominal))
                    threshold = 0.69 if double else 0.78
                    rows, columns = np.nonzero(scores >= threshold + penalty)
                    # Favor a full two-leaf match when one of its leaves
                    # independently matches the single-door template.
                    double_bonus = 0.12 if double else 0
                    matches.extend((float(scores[y, x]) - penalty + double_bonus, x, y, x + w, y + h)
                                   for x, y in zip(columns.tolist(), rows.tolist()))
    boxes = []
    for _, x1, y1, x2, y2 in sorted(matches, reverse=True):
        area = (x2 - x1) * (y2 - y1)
        if any(max(0, min(x2, r) - max(x1, l)) * max(0, min(y2, b) - max(y1, t))
               > 0.43 * min(area, (r - l) * (b - t)) for l, t, r, b in boxes):
            continue
        pad = max(1, round(0.05 * max(x2 - x1, y2 - y1)))
        boxes.append((max(0, x1 - pad), max(0, y1 - pad),
                      min(width, x2 + pad), min(height, y2 + pad)))
    sx, sy = original[0] / width, original[1] / height
    return [[round(x1 * sx), round(y1 * sy), round(x2 * sx), round(y2 * sy)]
            for x1, y1, x2, y2 in sorted(boxes, key=lambda box: (box[1], box[0]))]


if __name__ == "__main__":
    image = Image.open(io.BytesIO(sys.stdin.buffer.read()))
    if sys.argv[1:]:
        exemplars = [Image.open(io.BytesIO(base64.b64decode(data))) for data in sys.argv[1:]]
    else:
        exemplars = [Image.open(path) for path in sorted(Path(__file__).with_name("door_templates").glob("*.png"))]
    print(json.dumps(detect_doors(image, exemplars)))
