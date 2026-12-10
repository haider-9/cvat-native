"""Detect axis-aligned dimension segments in an engineering drawing crop."""

import io
import json
import sys

import numpy as np
from PIL import Image


def runs(mask):
    """Yield half-open vertical runs as (column, start, end)."""
    changes = np.diff(mask, axis=0, prepend=False, append=False)
    columns, rows = np.nonzero(changes.T)
    return zip(columns[::2], rows[::2], rows[1::2])


def ticks_on_line(ink, x, start, end, width):
    # At a slash both diagonal arms have ink. At a plain crossing, the
    # samples away from the center row and column land on blank paper.
    inner = max(2, width)
    outer = max(inner + 3, round(2.3 * width))
    distances = np.arange(inner, outer + 1)
    centers = np.arange(max(start, outer), min(end, ink.shape[0] - outer))
    if centers.size == 0 or x < outer or x + outer >= ink.shape[1]:
        return [], outer

    above = centers[:, None] - distances
    below = centers[:, None] + distances
    down_right = ink[above, x - distances] & ink[below, x + distances]
    down_left = ink[above, x + distances] & ink[below, x - distances]
    score = np.maximum(down_right.mean(axis=1), down_left.mean(axis=1))

    ticks = []
    for _, first, last in runs((score >= 0.65)[:, None]):
        peak = np.flatnonzero(score[first:last] == score[first:last].max())
        y = int(centers[first + peak[len(peak) // 2]])
        if ticks and y - ticks[-1] <= 2 * outer:
            continue
        ticks.append(y)
    return ticks, outer


def vertical_segments(ink):
    # Bridge one or two missing pixels along the shaft, for example where
    # a colored annotation overlay obscures the underlying line.
    shaft = ink.copy()
    shaft[1:-1] |= ink[:-2] & ink[2:]
    shaft[1:-2] |= ink[:-3] & ink[3:]
    shaft[2:-1] |= ink[:-3] & ink[3:]
    boxes = []
    accepted = []
    candidates = sorted(
        ((x, start, end) for x, start, end in runs(shaft) if end - start >= 24),
        key=lambda run: run[2] - run[1],
        reverse=True,
    )
    for x, start, end in candidates:
        if any(left <= x < right and start < bottom and end > top
               for left, top, right, bottom in accepted):
            continue

        # Group the parallel pixel columns of the same printed stroke.
        left, right = x, x + 1
        required_ink = (end - start) * 0.85
        while left > 0 and np.count_nonzero(shaft[start:end, left - 1]) >= required_ink:
            left -= 1
        while right < ink.shape[1] and np.count_nonzero(shaft[start:end, right]) >= required_ink:
            right += 1
        width = right - left
        if width * 8 > end - start:
            continue

        center = int((left + right) // 2)
        ticks, outer = ticks_on_line(ink, center, start, end, width)
        padding = max(outer + 2, round(3.25 * int(width)))
        accepted.append((left, start, right, end))
        for first, last in zip(ticks, ticks[1:]):
            boxes.append([center - padding, first - padding,
                          center + padding + 1, last + padding + 1])
    return boxes


def drawing_ink(image):
    rgb = np.asarray(image.convert("RGB"))
    gray = np.asarray(image.convert("L"))
    paper = np.percentile(gray, 75)
    # Saturated markup colors are excluded when analyzing a marked-up drawing.
    return (gray < min(175, paper * 0.72)) & (np.ptp(rgb, axis=2) < 85)


def detect_dimensions(image):
    ink = drawing_ink(image)
    boxes = vertical_segments(ink)
    boxes.extend([top, left, bottom, right]
                 for left, top, right, bottom in vertical_segments(ink.T))
    return sorted(boxes, key=lambda box: (box[1], box[0]))


if __name__ == "__main__":
    image = Image.open(io.BytesIO(sys.stdin.buffer.read()))
    print(json.dumps(detect_dimensions(image)))
