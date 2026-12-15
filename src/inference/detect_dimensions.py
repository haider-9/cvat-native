"""Detect dimension segments in an engineering drawing crop."""

import io
import json
import sys

import cv2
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
    arrow_outer = max(8, 4 * width)
    arrow_centers = np.arange(max(start, arrow_outer), min(end, ink.shape[0] - arrow_outer))
    if x >= arrow_outer + 2 and x + arrow_outer + 2 < ink.shape[1] and arrow_centers.size:
        distances = np.arange(max(3, width + 1), arrow_outer + 1)
        arrow_score = np.zeros(arrow_centers.size)
        for direction in (-1, 1):
            for slope in (0.5, 1.0):
                offsets = np.maximum(width + 1, np.rint(distances * slope).astype(int))
                rows = arrow_centers[:, None] + direction * distances
                for shift in (-1, 0, 1):
                    left = ink[rows, x + shift - offsets] | ink[rows, x + shift - offsets - 1] | ink[rows, x + shift - offsets + 1]
                    right = ink[rows, x + shift + offsets] | ink[rows, x + shift + offsets - 1] | ink[rows, x + shift + offsets + 1]
                    arrow_score = np.maximum(arrow_score, (left & right).mean(axis=1))
        for _, first, last in runs((arrow_score >= 0.6)[:, None]):
            peak = np.flatnonzero(arrow_score[first:last] == arrow_score[first:last].max())
            ticks.append(int(arrow_centers[first + peak[len(peak) // 2]]))
    ticks.sort()
    merged = []
    for tick in ticks:
        if not merged or tick - merged[-1] > 2 * max(outer, arrow_outer):
            merged.append(tick)
    return merged, outer


def filled_arrows(ink, x, start, end, width):
    # Find tapered ink beside the shaft, then pair oppositely facing tips.
    offset = width + 1
    radius = min(max(8, 10 * width), x, ink.shape[1] - x - 1)
    if radius <= offset:
        return []
    broad = ink[start:end, x - offset] & ink[start:end, x + offset]
    arrows = []
    for _, first, last in runs(broad[:, None]):
        first, last = int(first + start), int(last + start)
        if last - first < max(4, 2 * width):
            continue
        section = ink[first:last, x - radius:x + radius + 1]
        left = np.cumprod(section[:, :radius + 1][:, ::-1], axis=1).sum(axis=1)
        right = np.cumprod(section[:, radius:], axis=1).sum(axis=1)
        widths = left + right - 1
        positions = np.arange(first, last)
        slope, intercept = np.polyfit(positions, widths, 1)
        if abs(slope) < 0.04 or np.std(widths) == 0 or abs(np.corrcoef(positions, widths)[0, 1]) < 0.8:
            continue
        direction = 1 if slope > 0 else -1
        tip = int(round(-intercept / slope))
        edge = first if direction > 0 else last
        if abs(tip - edge) > 3 * (last - first) or direction * (edge - tip) < 0:
            continue
        # An extension line crossing the shaft gives a sharper tip location.
        baseline = int(round((width - intercept) / slope))
        lo = max(start, min(tip, baseline) - 2 * width)
        hi = min(end, max(tip, baseline) + 2 * width + 1)
        if hi > lo:
            cross_section = ink[lo:hi, x - radius:x + radius + 1]
            left_cross = np.cumprod(cross_section[:, :radius + 1][:, ::-1], axis=1).sum(axis=1)
            right_cross = np.cumprod(cross_section[:, radius:], axis=1).sum(axis=1)
            crossing = left_cross + right_cross - 1 > max(3 * width, 1.1 * widths.max())
            crossings = [(int(lo + first), int(lo + last)) for _, first, last in runs(crossing[:, None])]
            if crossings:
                first, last = min(crossings, key=lambda run: abs((run[0] + run[1]) / 2 - baseline))
                tip = (first + last - 1) // 2
            else:
                tip = baseline
        else:
            tip = baseline
        arrows.append((tip, direction))
    return sorted(arrows)


def witness_lines(ink, x, start, end, width):
    length = max(9, 6 * width + 1)
    window = ink[start:end, max(0, x - length):min(ink.shape[1], x + length + 1)]
    opened = cv2.morphologyEx(window.astype(np.uint8), cv2.MORPH_OPEN,
                              np.ones((1, length), np.uint8))
    center = x - max(0, x - length)
    hits = opened[:, max(0, center - width):center + width + 1].any(axis=1)
    groups = []
    for _, first, last in runs(hits[:, None]):
        first, last = int(first + start), int(last + start)
        if groups and first - groups[-1][1] <= max(16, 3 * width):
            groups[-1] = (groups[-1][0], last)
        else:
            groups.append((first, last))
    return [(first + last - 1) // 2 for first, last in groups]


def tick_padding(ink, x, tick, width):
    limit = min(max(20, 12 * width), x, ink.shape[1] - x - 1,
                tick, ink.shape[0] - tick - 1)
    if limit < 2:
        return 0
    distances = np.arange(1, limit + 1)
    diagonal = ((ink[tick - distances, x - distances] & ink[tick + distances, x + distances]) |
                (ink[tick - distances, x + distances] & ink[tick + distances, x - distances]))
    matches = distances[diagonal]
    return int(matches.max()) + 4 if matches.size >= 3 else 0


def vertical_segments(ink):
    # Bridge one or two missing pixels along the shaft, for example where
    # a colored annotation overlay obscures the underlying line.
    shaft = ink.copy()
    shaft[1:-1] |= ink[:-2] & ink[2:]
    shaft[1:-2] |= ink[:-3] & ink[3:]
    shaft[2:-1] |= ink[:-3] & ink[3:]
    tracking = cv2.dilate(shaft.astype(np.uint8), np.ones((1, 3), np.uint8))
    tracking = cv2.morphologyEx(tracking, cv2.MORPH_CLOSE, np.ones((8, 1), np.uint8)).astype(bool)
    boxes = []
    accepted = []
    candidates = sorted(
        ((x, start, end) for x, start, end in runs(tracking) if end - start >= 24),
        key=lambda run: run[2] - run[1],
        reverse=True,
    )
    for x, start, end in candidates:
        if any(left <= x < right and start < bottom and end > top
               for left, top, right, bottom in accepted):
            continue

        # Choose the ink column near the tracked shaft before measuring its width.
        nearby = np.arange(max(0, x - 1), min(ink.shape[1], x + 2))
        x = int(nearby[np.argmax(np.count_nonzero(shaft[start:end, nearby], axis=0))])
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
        if any(old_left <= center < old_right and start < bottom and end > top
               for old_left, top, old_right, bottom in accepted):
            continue
        ticks, outer = ticks_on_line(ink, center, start, end, width)
        padding = max(outer + 2, 2 * width + 2, 6)
        accepted.append((left, start, right, end))
        arrows = filled_arrows(ink, center, int(start), int(end), int(width))
        witnesses = witness_lines(ink, center, int(start), int(end), int(width))
        if witnesses:
            arrows = [(nearest if abs(nearest - tip) <= max(12, 4 * width) else tip, direction)
                      for tip, direction in arrows
                      for nearest in [min(witnesses, key=lambda point: abs(point - tip))]]
        pairs = []
        for tip, direction in arrows:
            if direction == 1:
                following = [other for other, side in arrows if side == -1 and other - tip >= max(24, 8 * width)]
                if following:
                    pairs.append((tip, min(following)))
        paired_witnesses = False
        if pairs and len(witnesses) >= 4:
            first, last = max(pairs, key=lambda pair: pair[1] - pair[0])
            margin = max(25, 8 * width)
            inner = [point for point in witnesses if first + margin < point < last - margin]
            if (len(inner) >= 2 and inner[0] > (first + last) / 2 and
                    all(b - a <= max(110, 20 * width) for a, b in zip(inner, inner[1:] + [witnesses[-1]])) and
                    abs(witnesses[0] - first) <= margin and
                    abs(witnesses[-1] - last) <= margin):
                points = [witnesses[0], *inner, witnesses[-1]]
                pairs = list(zip(points, points[1:]))
                paired_witnesses = True
        arrow_pairs = bool(pairs)
        if pairs:
            end_padding = max(2, width)
        else:
            ticks = [min(witnesses, key=lambda point: abs(point - tick))
                     if len(witnesses) == 2 and min(abs(point - tick) for point in witnesses) <= max(20, 4 * width)
                     else tick for tick in ticks]
            pairs = list(zip(ticks, ticks[1:]))
            end_padding = max(padding, 20)
            padding = max(padding, max((tick_padding(ink, center, tick, width) for tick in ticks), default=0))
            end_padding = max(end_padding, padding)
        for first, last in pairs:
            supported = paired_witnesses or (bool(arrows) and
                any(abs(first - point) <= max(8, 4 * width) for point in witnesses) and
                any(abs(last - point) <= max(8, 4 * width) for point in witnesses))
            minimum = max(12, 4 * width) if supported else max(24, 8 * width, int(max(ink.shape) * 0.1))
            if last - first >= minimum:
                half = max(12, 5 * width)
                patch = ink[first:last, max(0, center - half):min(ink.shape[1], center + half + 1)]
                if patch.size == 0 or patch.mean() > (0.32 if supported else 0.28):
                    continue
                half = max(40, 15 * width)
                surroundings = ink[first:last, max(0, center - half):min(ink.shape[1], center + half + 1)]
                if surroundings.mean() > (0.2 if supported else 0.14):
                    continue
                start_padding = -1 if arrow_pairs and any(other_last == first for _, other_last in pairs) else end_padding
                finish_padding = -1 if arrow_pairs and any(other_first == last for other_first, _ in pairs) else end_padding
                boxes.append([int(center - padding), int(first - start_padding),
                              int(center + padding + 1), int(last + finish_padding)])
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

    axis_boxes = list(boxes)
    oriented = {}

    # Projection peaks identify likely shaft angles without rotating the image
    # at every possible angle. Sample large crops to bound the work.
    ys, xs = np.nonzero(ink)
    if len(xs) > 40000:
        indices = np.linspace(0, len(xs) - 1, 40000, dtype=int)
        xs, ys = xs[indices], ys[indices]
    peaks = []
    if len(xs):
        for angle in range(1, 180):
            if abs(angle - 90) <= 2:
                continue
            radians = np.deg2rad(angle)
            projection = np.rint(xs * np.cos(radians) + ys * np.sin(radians)).astype(int)
            counts = np.bincount(projection - projection.min())
            peaks.append((counts.max(), angle))
    angles = []
    for strength, angle in sorted(peaks, reverse=True):
        if strength < max(peaks)[0] * 0.6:
            break
        if all(min(abs(angle - other), 180 - abs(angle - other)) > 3 for other in angles):
            angles.append(angle)
        if len(angles) == 8:
            break

    mask = Image.fromarray(ink)
    height, width = ink.shape
    for angle in angles:
        for offset in (-0.5, 0, 0.5):
            rotation = angle + offset
            rotated = np.asarray(mask.rotate(rotation, resample=Image.Resampling.NEAREST, expand=True))
            radians = np.deg2rad(rotation)
            cosine, sine = np.cos(radians), np.sin(radians)
            for left, top, right, bottom in vertical_segments(rotated):
                corners = np.array([[left, top], [right, top], [left, bottom], [right, bottom]], dtype=float)
                corners -= [rotated.shape[1] / 2, rotated.shape[0] / 2]
                x = corners[:, 0] * cosine - corners[:, 1] * sine + width / 2
                y = corners[:, 0] * sine + corners[:, 1] * cosine + height / 2
                box = [int(np.floor(x.min())), int(np.floor(y.min())),
                       int(np.ceil(x.max())), int(np.ceil(y.max()))]
                center_x, center_y = float(x.mean()), float(y.mean())
                near_vertical = min(rotation % 180, 180 - rotation % 180) <= 25
                duplicate_axis = any(
                    near_vertical and axis[3] - axis[1] > 2 * (axis[2] - axis[0]) and
                    right - left <= 3 * (axis[2] - axis[0]) and
                    axis[0] - (axis[2] - axis[0]) <= center_x <= axis[2] + (axis[2] - axis[0]) and
                    axis[1] <= center_y <= axis[3]
                    for axis in axis_boxes)
                if not duplicate_axis and not any(same_axis_segment(box, existing) for existing in axis_boxes) and not any(
                        overlap(box, existing) > 0.6 for existing in boxes):
                    boxes.append(box)
                    half_width = (right - left) / 2 + 4
                    half_height = (bottom - top) / 2 + max(16, (bottom - top) * 0.02)
                    oriented[tuple(box)] = [center_x - half_width, center_y - half_height,
                                            center_x + half_width, center_y + half_height, rotation]
    # Different rotations can rediscover part of the same line.
    unique = []
    for box in sorted(boxes, key=lambda b: (b[2] - b[0]) * (b[3] - b[1]), reverse=True):
        if not any(overlap(box, existing) > 0.6 or contained(box, existing) > 0.45 for existing in unique):
            unique.append(box)
    return [oriented.get(tuple(box), box + [0])
            for box in sorted(unique, key=lambda box: (box[1], box[0]))]


def same_axis_segment(box, axis):
    width, height = box[2] - box[0], box[3] - box[1]
    axis_width, axis_height = axis[2] - axis[0], axis[3] - axis[1]
    if axis_width > axis_height * 2 and height <= axis_height * 2:
        return (axis[1] <= (box[1] + box[3]) / 2 <= axis[3] and
                max(0, min(box[2], axis[2] + 4 * axis_height) - max(box[0], axis[0] - 4 * axis_height)) >= width / 2)
    if axis_height > axis_width * 2 and width <= axis_width * 3:
        return (axis[0] - axis_width <= (box[0] + box[2]) / 2 <= axis[2] + axis_width and
                max(0, min(box[3], axis[3] + 4 * axis_width) - max(box[1], axis[1] - 4 * axis_width)) >= height / 2)
    return False


def contained(first, second):
    width = max(0, min(first[2], second[2]) - max(first[0], second[0]))
    height = max(0, min(first[3], second[3]) - max(first[1], second[1]))
    return width * height / ((first[2] - first[0]) * (first[3] - first[1]))


def overlap(first, second):
    width = max(0, min(first[2], second[2]) - max(first[0], second[0]))
    height = max(0, min(first[3], second[3]) - max(first[1], second[1]))
    intersection = width * height
    area1 = (first[2] - first[0]) * (first[3] - first[1])
    area2 = (second[2] - second[0]) * (second[3] - second[1])
    return intersection / (area1 + area2 - intersection)


if __name__ == "__main__":
    image = Image.open(io.BytesIO(sys.stdin.buffer.read()))
    print(json.dumps(detect_dimensions(image)))
