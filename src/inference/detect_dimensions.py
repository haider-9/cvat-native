"""Detect axis-aligned dimension segments in an engineering drawing crop."""

import csv
import io
import json
import re
import shutil
import subprocess
import sys
import time

import numpy as np
from PIL import Image, ImageOps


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
    centers = np.arange(start, end)
    height, columns = ink.shape
    top, bottom = start - outer, end + outer
    left_edge, right_edge = x - outer, x + outer + 1
    strip = ink[max(0, top):bottom, max(0, left_edge):right_edge]
    padded = np.pad(strip, ((max(0, -top), max(0, bottom - height)),
                            (max(0, -left_edge), max(0, right_edge - columns))))
    rows = np.arange(end - start)[:, None] + outer
    above, below = rows - distances, rows + distances
    left, right = outer - distances, outer + distances
    upper_left = padded[above, left]
    upper_right = padded[above, right]
    lower_left = padded[below, left]
    lower_right = padded[below, right]

    down_right = (upper_left & lower_right).mean(axis=1)
    down_left = (upper_right & lower_left).mean(axis=1)
    solid = (upper_left & upper_right & lower_left & lower_right).mean(axis=1) >= 0.65
    score = np.where(solid, 0, np.maximum(down_right, down_left))

    # An isolated half tick can anchor a segment when its other end
    # has a full tick, or when a crop edge explains the missing arm.
    arms = (upper_left, upper_right, lower_left, lower_right)
    counts = np.stack([arm.mean(axis=1) for arm in arms])
    isolated = (counts.max(axis=0) == 1) & (np.sort(counts, axis=0)[-2] <= 0.25)
    at_crop_edge = ((centers < outer) | (centers >= ink.shape[0] - outer)
                    | (x < outer) | (x >= ink.shape[1] - outer))
    full_tick_runs = list(runs((score >= 0.65)[:, None]))
    near_shaft_end = (centers - start <= 4 * outer) | (end - 1 - centers <= 4 * outer)
    half_tick = isolated & (at_crop_edge | (near_shaft_end & (len(full_tick_runs) == 1)))
    score = np.where(half_tick, np.maximum(score, 0.65), score)

    crossing = ((padded[rows, left].mean(axis=1) >= 0.65) &
                (padded[rows, right].mean(axis=1) >= 0.65))
    crossing_runs = list(runs(crossing[:, None]))
    wide_crossings = [run for run in crossing_runs if run[2] - run[1] > 4 * outer]
    mark_runs = wide_crossings if len(wide_crossings) >= 2 else crossing_runs
    endpoint_ticks = []
    endpoint_padding = 0
    multiple_crossing_ticks = False
    paired_crossing_marks = False
    if end - start > 8 * outer and len(mark_runs) >= 2:
        first_crossing = mark_runs[0]
        last_crossing = mark_runs[-1]
        endpoint_window = max(4 * outer, round((end - start) * 0.25))
        first_near_end = first_crossing[1] <= endpoint_window
        last_near_end = end - centers[last_crossing[2] - 1] <= endpoint_window
        crossings_are_separate = last_crossing[1] - first_crossing[2] > 4 * outer
        if first_near_end and last_near_end and crossings_are_separate:
            paired_crossing_marks = True
            interior_window = max(8 * outer, round((end - start) * 0.08))
            has_interior_mark = any(
                centers[(first + last - 1) // 2] - start > interior_window
                and end - 1 - centers[(first + last - 1) // 2] > interior_window
                for _, first, last in mark_runs
            )
            if len(mark_runs) >= 3 and has_interior_mark:
                endpoint_ticks = [int(centers[(first + last - 1) // 2])
                                  for _, first, last in mark_runs]
                multiple_crossing_ticks = True
            else:
                endpoint_ticks = [start, end - 1]
            for _, first, last in mark_runs:
                if multiple_crossing_ticks:
                    center = centers[(first + last - 1) // 2]
                else:
                    first_center, last_center = centers[first], centers[last - 1]
                    if first_center - start <= endpoint_window:
                        center = last_center
                    elif end - 1 - last_center <= endpoint_window:
                        center = first_center
                    else:
                        continue
                if multiple_crossing_ticks:
                    endpoint_padding = max(
                        endpoint_padding,
                        min((last - first) // 2 + width, 4 * outer),
                    )
                    continue
                radius = min(round((end - start) * 0.1), 64)
                left_edge, right_edge = max(0, x - radius), min(columns, x + radius + 1)
                occupied = np.flatnonzero(ink[center, left_edge:right_edge]) + left_edge
                if occupied.size:
                    endpoint_padding = max(endpoint_padding, int(np.max(np.abs(occupied - x))))

    candidates = []
    if not paired_crossing_marks:
        for _, first, last in runs((score >= 0.65)[:, None]):
            best = score[first:last].max()
            peak = np.flatnonzero(score[first:last] == best)
            y = int(centers[first + peak[len(peak) // 2]])
            candidates.append((best, y))

    # When an extension line meets a slash, its narrow perpendicular
    # stroke locates the junction more precisely than a thick slash.
    if not paired_crossing_marks:
        wing_size = max(3, outer)
        for left, right in ((max(0, x - 3 * outer), x - 2 * outer),
                            (x + 2 * outer + 1, min(columns, x + 3 * outer + 1))):
            if right - left < wing_size // 2:
                continue
            wing = ink[:, left:right].mean(axis=1)
            flank = max(2, width)
            earlier = np.maximum(centers - flank, 0)
            later = np.minimum(centers + flank, height - 1)
            junction = ((score >= 0.65) & (wing[centers] >= 0.65)
                        & (wing[earlier] <= 0.35) & (wing[later] <= 0.35))
            for _, first, last in runs(junction[:, None]):
                center = (first + last - 1) // 2
                candidates.append((1.0 + score[center], int(centers[center])))

    candidates.extend((3.0, tick) for tick in endpoint_ticks)
    ticks = []
    for confidence, y in sorted(candidates, reverse=True):
        spacing = 2.5 * outer if confidence <= 0.65 else 2 * outer
        if all(abs(y - other) > spacing for other in ticks):
            ticks.append(y)
    ticks.sort()
    return ticks, outer, endpoint_padding


def filled_mark_segments(ink, x, start, end, width):
    """Measure the connected stroke profile on both sides of the shaft."""
    w = int(width)
    if end - start < 6 * w or min(x, ink.shape[1] - x - 1) < 4 * w:
        return []
    strip = ink[start:end]
    left = x - w // 2
    right = left + w
    # Count contiguous ink beyond each edge. A nearby leader separated by
    # white space must not increase the apparent diameter of a bead.
    depth = 3 * w
    a = np.logical_and.accumulate(strip[:, left-depth:left][:, ::-1], axis=1).sum(1)
    b = np.logical_and.accumulate(strip[:, right:right+depth], axis=1).sum(1)
    broad = (a > 0) & (b > 0) & (a + b >= max(2, 0.6 * w))
    # Sample the extension independently, beyond the body of a small bead.
    through = ((strip[:, x-4*w:x-2*w].mean(1) > 0.5) &
               (strip[:, x+2*w:x+4*w].mean(1) > 0.5))
    crossings = [(int(i), int(j)) for _, i, j in runs(through[:, None])
                 if j - i <= 2 * w]
    if len(crossings) < 2:
        return []

    start = int(start)
    beads, starts, stops = [], set(), set()
    radii = {}
    nearest = 0
    for _, lo, hi in runs(broad[:, None]):
        lo, hi = int(lo), int(hi)
        length = hi - lo
        if not max(4, 1.5 * w) <= length <= 8 * w:
            continue
        mid = (lo + hi - 1) // 2
        while nearest + 1 < len(crossings):
            if abs(sum(crossings[nearest]) - 1 - 2 * mid) <= abs(
                    sum(crossings[nearest + 1]) - 1 - 2 * mid):
                break
            nearest += 1
        i, j = crossings[nearest]
        joint = (i + j - 1) // 2
        # A bead has visible shoulders before AND after the extension.
        # Keep neighboring marks separate even when only a few pixels apart.
        if min(i - lo, hi - j) >= max(1, w // 3) and abs(joint - mid) <= length / 4:
            beads.append(start + mid)
            radii[start + mid] = (length + 2) // 2
            continue

        # An arrow has a broad base facing away from the extension and
        # narrows toward its tip. Track each direction independently so
        # two opposing heads can share the same extension.
        if length < 2 * w or not 2 * w <= abs(joint - mid) <= 9 * w:
            continue
        profile = (a + b)[lo:hi]
        if joint > mid:
            profile = profile[::-1]
        third = max(1, length // 3)
        if profile[-third:].mean() > profile[:third].mean():
            (starts if joint < mid else stops).add(start + joint)

    pairs = list(zip(beads, beads[1:]))
    pending = None
    for joint in sorted(starts | stops):
        if joint in stops and pending is not None:
            pairs.append((pending, joint))
            pending = None
        if joint in starts:
            pending = joint
    return [(first, last, max(radii.get(first, w + 1), radii.get(last, w + 1)))
            for first, last in sorted(pairs)]


def vertical_segments(ink, filled=None):
    # Bridge short breaks between visible pixels in the same shaft column.
    shaft = ink.copy()
    for gap in range(1, 5):
        if gap + 1 >= ink.shape[0]:
            break
        ends = ink[:-gap - 1] & ink[gap + 1:]
        for offset in range(1, gap + 1):
            shaft[offset:offset + len(ends)] |= ends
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
        pairs = filled_mark_segments(ink, center, start, end, width)
        if pairs:
            accepted.append((left, start, right, end))
            for first, last, padding in pairs:
                if filled is not None:
                    filled.append((center, first, last, padding))
                boxes.append([center - padding, first - padding,
                              center + padding + 1, last + padding + 1])
            continue
        ticks, outer, endpoint_padding = ticks_on_line(ink, center, start, end, width)
        padding = max(outer + 2, round(3.25 * int(width)), endpoint_padding)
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
    vertical, horizontal = [], []
    boxes = vertical_segments(ink, vertical)
    boxes.extend([top, left, bottom, right]
                 for left, top, right, bottom in vertical_segments(ink.T, horizontal))
    if vertical or horizontal:
        # In a filled-mark crop, reject compact glyph fragments and weak
        # extension-line candidates that run through a confirmed junction.
        confirmed = {(x-p, a-p, x+p+1, b+p+1) for x, a, b, p in vertical}
        confirmed.update((a-p, x-p, b+p+1, x+p+1) for x, a, b, p in horizontal)
        junctions = [(x, y, p) for x, a, b, p in vertical for y in (a, b)]
        junctions += [(x, y, p) for y, a, b, p in horizontal for x in (a, b)]
        scale = min(p for _, _, p in junctions)
        def plausible(box):
            if tuple(box) in confirmed:
                return True
            l, t, r, b = box
            if max(r - l, b - t) < 4 * scale:
                return False
            return not any(l - 2*p <= x <= r + 2*p and t - 2*p <= y <= b + 2*p
                           for x, y, p in junctions)
        boxes = [box for box in boxes if plausible(box)]
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def connected_regions(mask):
    """Group horizontal runs that overlap on consecutive rows."""
    spans = list(runs(mask.T))
    parents = list(range(len(spans)))

    def root(index):
        while parents[index] != index:
            parents[index] = parents[parents[index]]
            index = parents[index]
        return index

    previous = 0
    for index, (row, left, right) in enumerate(spans):
        while previous < index:
            other_row, _, other_right = spans[previous]
            if other_row == row or (other_row == row - 1 and other_right > left):
                break
            previous += 1
        for neighbor in range(previous, index):
            other_row, other_left, _ = spans[neighbor]
            if other_row == row or other_left >= right:
                break
            parents[root(neighbor)] = root(index)

    regions = {}
    for index, span in enumerate(spans):
        regions.setdefault(root(index), []).append(span)
    return regions.values()


def detect_circles(image):
    ink = drawing_ink(image)
    height, width = ink.shape
    boxes = []
    for outlined in (True, False):
        for region in connected_regions(~ink if outlined else ink):
            spans = np.asarray(region)
            rows, left, right = spans.T
            x1, x2 = int(left.min()), int(right.max())
            y1, y2 = int(rows.min()), int(rows.max()) + 1
            w, h = x2 - x1, y2 - y1
            if min(w, h) < 12 or min(w, h) < 0.87 * max(w, h):
                continue
            if x1 == 0 or y1 == 0 or x2 == width or y2 == height:
                continue
            # Use the outer span of each row so numbers printed inside a
            # circle do not become part of its boundary.
            row_left = np.full(h, width)
            row_right = np.zeros(h, dtype=int)
            np.minimum.at(row_left, rows - y1, left)
            np.maximum.at(row_right, rows - y1, right)
            area = (row_right - row_left).sum() if outlined else (right - left).sum()
            if not 0.68 <= area / (w * h) <= 0.86:
                continue

            x, y = (x1 + x2 - 1) / 2, (y1 + y2 - 1) / 2
            boundary_x = np.concatenate((row_left, row_right - 1))
            boundary_y = np.tile(np.arange(y1, y2), 2)
            radii = np.hypot(boundary_x - x, boundary_y - y)
            radius = (w + h) / 4
            if np.percentile(np.abs(radii - radius), 90) > max(1.6, 0.08 * radius):
                continue

            if outlined:
                # Extend the interior bounds through the stroke at each axis.
                cx, cy = int(round(x)), int(round(y))
                limit = max(2, round(radius * 0.25))
                for _ in range(limit):
                    if x1 > 0 and ink[cy, x1 - 1]:
                        x1 -= 1
                    if x2 < width and ink[cy, x2]:
                        x2 += 1
                    if y1 > 0 and ink[y1 - 1, cx]:
                        y1 -= 1
                    if y2 < height and ink[y2, cx]:
                        y2 += 1
            if x1 > 0 and y1 > 0 and x2 < width and y2 < height:
                boxes.append([x1, y1, x2, y2])
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def join_rectangle_cells(boxes, ink):
    """Join side-by-side cells whose expanded boxes share a printed divider."""
    labels = []
    for left, top, right, bottom in sorted(boxes):
        for box in reversed(labels):
            _, prev_top, prev_right, prev_bottom = box
            overlap = prev_right - left
            if not (0 < overlap <= max(2, (bottom - top) // 4) and right > prev_right):
                continue
            if abs(top - prev_top) > 1 or abs(bottom - prev_bottom) > 1:
                continue

            # Both outer borders must cross the divider, including the
            # pixels directly on each side of the seam.
            seam = ink[top:bottom, left - 1:prev_right + 1]
            if not seam[:2].any(axis=0).all() or not seam[-2:].any(axis=0).all():
                continue
            box[1:] = [min(top, prev_top), right, max(bottom, prev_bottom)]
            break
        else:
            labels.append([left, top, right, bottom])
    return sorted(labels, key=lambda box: (box[1], box[0]))


def detect_rectangles(image):
    ink = drawing_ink(image)
    height, width = ink.shape
    boxes = []
    for region in connected_regions(~ink):
        rows, left, right = np.asarray(region).T
        x1, x2 = int(left.min()), int(right.max())
        y1, y2 = int(rows.min()), int(rows.max()) + 1
        w, h = x2 - x1, y2 - y1
        if min(w, h) < 8 or not 0.125 <= w / h <= 8:
            continue
        if x1 == 0 or y1 == 0 or x2 == width or y2 == height:
            continue

        row_left = np.full(h, width)
        row_right = np.zeros(h, dtype=int)
        np.minimum.at(row_left, rows - y1, left)
        np.maximum.at(row_right, rows - y1, right)
        if (row_right - row_left).sum() < 0.93 * w * h:
            continue

        # Check all four edges and include the thickness of the border.
        ys = slice(y1 + h // 5, y2 - h // 5)
        xs = slice(x1 + w // 5, x2 - w // 5)
        if min(ink[ys, x1 - 1].mean(), ink[ys, x2].mean(),
               ink[y1 - 1, xs].mean(), ink[y2, xs].mean()) < 0.6:
            continue
        for _ in range(max(2, h // 5)):
            if x1 > 0 and ink[ys, x1 - 1].mean() >= 0.6:
                x1 -= 1
            if x2 < width and ink[ys, x2].mean() >= 0.6:
                x2 += 1
            if y1 > 0 and ink[y1 - 1, xs].mean() >= 0.6:
                y1 -= 1
            if y2 < height and ink[y2, xs].mean() >= 0.6:
                y2 += 1
        if x1 > 0 and y1 > 0 and x2 < width and y2 < height:
            boxes.append([x1, y1, x2, y2])
    return join_rectangle_cells(boxes, ink)


def outline_hull(region):
    """Convex hull of the outer run endpoints, ignoring holes from lettering."""
    points = sorted({(int(column), int(row)) for row, left, right in region
                     for column in (left, right - 1)})

    def half(sequence):
        hull = []
        for x, y in sequence:
            while len(hull) >= 2:
                ax, ay = hull[-2]
                bx, by = hull[-1]
                if (bx - ax) * (y - ay) > (by - ay) * (x - ax):
                    break
                hull.pop()
            hull.append((x, y))
        return hull

    return np.asarray(half(points)[:-1] + half(reversed(points))[:-1], dtype=float)


def polygon_vertices(hull, tolerance):
    vertices = hull.copy()
    while len(vertices) > 3:
        start = np.roll(vertices, 1, axis=0)
        end = np.roll(vertices, -1, axis=0)
        chord = end - start
        offset = vertices - start
        errors = np.abs(chord[:, 0] * offset[:, 1] - chord[:, 1] * offset[:, 0])
        errors /= np.linalg.norm(chord, axis=1)
        index = int(errors.argmin())
        if errors[index] > tolerance:
            break
        vertices = np.delete(vertices, index, axis=0)
    return vertices


def is_oval(hull):
    # Align to the longest and shortest axes and compare against both
    # common drafting shapes: an ellipse and a rounded-end capsule.
    _, _, axes = np.linalg.svd(hull - hull.mean(axis=0), full_matrices=False)
    points = hull @ axes.T
    low, high = points.min(axis=0), points.max(axis=0)
    x, y = ((points - (low + high) / 2).T)
    long, short = (high - low) / 2
    if short <= 0 or not 1.75 <= long / short <= 5:
        return False

    ellipse_error = np.abs(np.hypot(x / long, y / short) - 1)
    capsule_error = np.abs(np.hypot(np.maximum(np.abs(x) - (long - short), 0), y) / short - 1)
    return min(ellipse_error.max(), capsule_error.max()) <= 0.14


def detect_outlined_symbols(image, kind):
    ink = drawing_ink(image)
    height, width = ink.shape
    boxes = []
    for region in connected_regions(~ink):
        rows, left, right = np.asarray(region).T
        x1, x2 = int(left.min()), int(right.max())
        y1, y2 = int(rows.min()), int(rows.max()) + 1
        w, h = x2 - x1, y2 - y1
        if min(w, h) < 16 or not (0 < x1 < x2 < width and 0 < y1 < y2 < height):
            continue

        hull = outline_hull(region)
        if len(hull) < 3:
            continue
        center = ink[y1 + h // 3:y2 - h // 3, x1 + w // 3:x2 - w // 3]
        if np.count_nonzero(center) < max(3, 0.04 * center.size):
            continue
        if kind == "oval":
            if not is_oval(hull):
                continue
        else:
            vertices = polygon_vertices(hull, max(1.25, 0.035 * min(w, h)))
            sides = np.linalg.norm(vertices - np.roll(vertices, 1, axis=0), axis=1)
            if len(vertices) != (3 if kind == "triangle" else 6) or sides.min() < 0.30 * sides.max():
                continue

        # Include the outline beyond the measured enclosed region.
        padding = max(1, round(0.045 * min(w, h)))
        boxes.append([max(0, x1 - padding), max(0, y1 - padding),
                      min(width, x2 + padding), min(height, y2 + padding)])
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def callout_regions(ink):
    height, width = ink.shape
    halves = []
    for region in connected_regions(~ink):
        rows, starts, ends = np.asarray(region).T
        left, right = int(starts.min()), int(ends.max())
        top, bottom = int(rows.min()), int(rows.max()) + 1
        w, h = right - left, bottom - top
        if w < 18 or not (0 < left < right < width and 0 < top < bottom < height):
            continue
        if 0.85 <= h / w <= 1.15:
            yield region
        elif 0.37 <= h / w <= 0.63:
            halves.append((left, top, right, bottom, region))

    for left, top, right, bottom, upper in halves:
        w = right - left
        for next_left, next_top, next_right, _, lower in halves:
            if not 0 <= next_top - bottom <= max(2, w * 0.09):
                continue
            if max(abs(next_left - left), abs(next_right - right)) <= max(2, w * 0.07):
                yield upper + lower


def detect_callouts(image, with_pointer):
    ink = drawing_ink(image)
    gray = np.asarray(image.convert("L"), dtype=np.float32)
    height, width = ink.shape
    boxes = set()
    for region in callout_regions(ink):
        hull = outline_hull(region)
        if len(hull) < 6:
            continue
        left, top = hull.min(axis=0)
        right, bottom = hull.max(axis=0)
        cx, cy = (left + right) / 2, (top + bottom) / 2
        rx, ry = (right - left) / 2, (bottom - top) / 2
        if not 0.88 <= rx / ry <= 1.12:
            continue
        radius = (rx + ry) / 2
        distances = np.hypot(hull[:, 0] - cx, hull[:, 1] - cy)
        if np.max(np.abs(distances - radius)) > max(1.8, radius * 0.12):
            continue

        # Check for a horizontal line through the middle even if it was
        # too faint to split the enclosed region at the ink threshold.
        x1, x2 = round(cx - rx * 0.86), round(cx + rx * 0.86)
        band = max(1, round(ry * 0.1))
        middle = round(cy)
        strip = gray[middle - 2 * band:middle + 2 * band + 1, x1:x2]
        reference = np.percentile(strip, 80, axis=0)
        divider = (reference - strip[band:3 * band + 1] >= 5).mean(axis=1).max()
        if divider < 0.72:
            continue

        # The pointer is a filled wedge on both sides of one axis,
        # outside the rim but within a circumscribed triangle.
        y, x = np.mgrid[max(0, round(cy - 1.6 * radius)):min(height, round(cy + 1.6 * radius + 1)),
                        max(0, round(cx - 1.6 * radius)):min(width, round(cx + 1.6 * radius + 1))]
        dx, dy = (x - cx) / radius, (y - cy) / radius
        patch = ink[y, x]
        outside = np.hypot(dx, dy) >= 1.09
        scores = []
        for forward, across in ((dx, dy), (-dx, dy), (dy, dx), (-dy, dx)):
            wing = outside & (forward >= 0.04) & (forward + np.abs(across) <= 1.38)
            scores.append(min(patch[wing & (across > 0)].mean() if (wing & (across > 0)).any() else 0,
                              patch[wing & (across < 0)].mean() if (wing & (across < 0)).any() else 0))
        direction = int(np.argmax(scores))
        has_pointer = scores[direction] >= 0.68
        if has_pointer != with_pointer:
            continue

        pad = max(1, radius * 0.055)
        x1, y1, x2, y2 = left - pad, top - pad, right + pad + 1, bottom + pad + 1
        if with_pointer:
            extent = radius * 1.49
            if direction < 2:
                y1, y2 = cy - extent, cy + extent + 1
                if direction == 0:
                    x2 = cx + extent + 1
                else:
                    x1 = cx - extent
            else:
                x1, x2 = cx - extent, cx + extent + 1
                if direction == 2:
                    y2 = cy + extent + 1
                else:
                    y1 = cy - extent
        box = (max(0, round(x1)), max(0, round(y1)), min(width, round(x2)), min(height, round(y2)))
        boxes.add(box)
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def text_components(ink):
    boxes = []
    for runs_ in connected_regions(ink):
        rows, left, right = np.asarray(runs_).T
        x1, x2 = int(left.min()), int(right.max())
        y1, y2 = int(rows.min()), int(rows.max()) + 1
        w, h = x2 - x1, y2 - y1
        if 2 <= w <= 2 * h and h >= 3:
            boxes.append((x1, y1, x2, y2))
    return boxes


def text_lines(components, gap=0.8):
    groups = []
    for box in sorted(components):
        x1, y1, x2, y2 = box
        h = y2 - y1
        match = next((group for group in groups
                      if 0.62 <= h / (group[3] - group[1]) <= 1.6
                      and abs(y2 - group[3]) <= max(2, (group[3] - group[1]) * 0.20)
                      and min(y2, group[3]) - max(y1, group[1]) >= h * 0.55
                      and max(group[0] - x2, x1 - group[2]) <= max(h, group[3] - group[1]) * gap), None)
        if match is None:
            groups.append(list(box))
        else:
            match[:] = [min(x1, match[0]), min(y1, match[1]), max(x2, match[2]), max(y2, match[3])]
    return groups


def headings_above_floor_areas(image):
    tesseract = shutil.which("tesseract")
    if not tesseract:
        return []

    def ocr_words(source, psm):
        png = io.BytesIO()
        source.convert("RGB").save(png, format="PNG")
        try:
            result = subprocess.run(
                [tesseract, "stdin", "stdout", "--psm", str(psm), "-l", "eng", "tsv"],
                input=png.getvalue(), capture_output=True, check=True, timeout=20,
            )
        except (OSError, subprocess.SubprocessError):
            return []
        return list(csv.DictReader(io.StringIO(result.stdout.decode()), delimiter="\t"))

    def clean_for_ocr(source):
        gray = np.asarray(source.convert("L"), dtype=np.uint8)
        # High-contrast binarization keeps text strokes while dropping faint hatch lines.
        paper = float(np.percentile(gray, 80))
        threshold = min(185.0, paper * 0.82)
        dark = gray < threshold

        # Remove obvious long hatch/background lines by keeping pixels that have
        # local support in more than one direction (glyph-like), not just a thin run.
        padded = np.pad(dark, 1)
        neighbors = sum(
            padded[1 + dy:1 + dy + dark.shape[0], 1 + dx:1 + dx + dark.shape[1]].astype(np.uint8)
            for dy in (-1, 0, 1) for dx in (-1, 0, 1) if (dy, dx) != (0, 0)
        )
        dense = dark & (neighbors >= 2)

        # Suppress thin diagonal hatch lines that survive the neighbor filter.
        # A pixel on a 1px diagonal hatch tends to have few axis-aligned neighbors
        # and forms long sparse runs; text has denser local mass.
        axis_neighbors = (
            padded[1:-1, :-2].astype(np.uint8) + padded[1:-1, 2:].astype(np.uint8) +
            padded[:-2, 1:-1].astype(np.uint8) + padded[2:, 1:-1].astype(np.uint8)
        )
        diag_neighbors = (
            padded[:-2, :-2].astype(np.uint8) + padded[:-2, 2:].astype(np.uint8) +
            padded[2:, :-2].astype(np.uint8) + padded[2:, 2:].astype(np.uint8)
        )
        hatch_like = dark & (axis_neighbors <= 1) & (diag_neighbors >= 1) & (neighbors <= 3)
        dense &= ~hatch_like

        # Reconnect glyph strokes slightly after thinning background lines.
        expanded = dense.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (-1, -1), (1, -1), (-1, 1)):
            shifted = np.zeros_like(dense)
            ys = slice(max(0, dy), dark.shape[0] + min(0, dy))
            xs = slice(max(0, dx), dark.shape[1] + min(0, dx))
            y2 = slice(max(0, -dy), dark.shape[0] + min(0, -dy))
            x2 = slice(max(0, -dx), dark.shape[1] + min(0, -dx))
            shifted[ys, xs] = dense[y2, x2]
            expanded |= shifted
        cleaned = np.where(expanded, 0, 255).astype(np.uint8)
        out = Image.fromarray(cleaned)
        # Upscale to help OCR read text crossed by thin lines.
        if max(out.size) < 1200:
            out = out.resize((out.width * 2, out.height * 2), Image.Resampling.LANCZOS)
        return out

    # Try original first, then cleaned/upscaled images. Hatch lines behind "123 SF"
    # can hide the anchor from OCR on the raw crop.
    variants = [image.convert("RGB")]
    cleaned = clean_for_ocr(image)
    variants.append(cleaned)

    upscaled = image.convert("RGB")
    if max(upscaled.size) < 1200:
        upscaled = upscaled.resize((upscaled.width * 2, upscaled.height * 2), Image.Resampling.LANCZOS)
        variants.append(upscaled)
        # Also upscale before cleaning so thin hatch lines are easier to separate.
        pre_up = image.convert("RGB").resize((image.width * 2, image.height * 2), Image.Resampling.LANCZOS)
        variants.append(clean_for_ocr(pre_up))

    area = re.compile(r"\d[\d,.\s]*\s*(?:S\.?\s*F\.?|SQ\.?\s*F?T?\.?)", re.IGNORECASE)
    area_loose = re.compile(r"\d[\d,.\s]*\s*(?:S|5|8).{0,2}(?:F|E|P).?|.*\bSQ\b.*", re.IGNORECASE)

    def normalize_ocr_text(text):
        return (text.replace("’", "'").replace("`", "'")
                .replace("O", "0").replace("o", "0")
                .replace("I", "1").replace("l", "1").replace("|", "1"))

    for variant in variants:
        for psm in (11, 6, 4):
            words = ocr_words(variant, psm)
            if not words:
                continue
            scale_x = image.width / variant.width
            scale_y = image.height / variant.height
            lines = {}
            raw_words = []
            for word in words:
                if word.get("level") != "5" or not word.get("text", "").strip():
                    continue
                try:
                    x, y, w, h = (int(word[field]) for field in ("left", "top", "width", "height"))
                    conf = float(word.get("conf", "-1"))
                except (KeyError, ValueError):
                    continue
                if conf != -1 and conf < 20:
                    # Keep low-confidence words only when they look numeric/unit-like.
                    if not re.search(r"\d|S\.?F\.?|SQ|FT", word.get("text", ""), re.IGNORECASE):
                        continue
                x = round(x * scale_x)
                y = round(y * scale_y)
                w = round(w * scale_x)
                h = round(h * scale_y)
                key = tuple(word.get(field, "0") for field in ("block_num", "par_num", "line_num"))
                entry = (x, y, x + w, y + h, word["text"].strip())
                lines.setdefault(key, []).append(entry)
                raw_words.append(entry)

            anchors, titles = [], []
            for words_in_line in lines.values():
                left, top = min(w[0] for w in words_in_line), min(w[1] for w in words_in_line)
                right, bottom = max(w[2] for w in words_in_line), max(w[3] for w in sorted(words_in_line))
                box = [left, top, right, bottom]
                text = " ".join(w[4] for w in sorted(words_in_line)).strip()
                normalized = normalize_ocr_text(text)
                if (area.fullmatch(text) or area.fullmatch(normalized)
                        or (re.search(r"\d", text) and (area_loose.fullmatch(text) or area_loose.fullmatch(normalized)))):
                    anchors.append(box)
                elif any(char.isalpha() for char in text):
                    titles.append(box)

            # Fallback: compose anchors from nearby word tokens when line grouping fails.
            if not anchors and raw_words:
                numeric = [w for w in raw_words if re.search(r"\d", w[4])]
                units = [w for w in raw_words if re.search(r"S\.?F\.?|SQ\.?\s*F?T?", w[4], re.IGNORECASE)]
                for n in numeric:
                    for u in units:
                        same_line = abs((n[1] + n[3]) / 2 - (u[1] + u[3]) / 2) <= max(6, (n[3] - n[1]) * 0.8)
                        close = 0 <= u[0] - n[2] <= max(40, (n[3] - n[1]) * 4)
                        if same_line and close:
                            anchors.append([min(n[0], u[0]), min(n[1], u[1]), max(n[2], u[2]), max(n[3], u[3])])

            if anchors:
                # Keep the first successful OCR variant; it already found the area anchor.
                found_anchors, found_titles = anchors, titles
                break
        else:
            continue
        anchors, titles = found_anchors, found_titles
        break
    else:
        return []

    boxes = []
    for left, top, right, bottom in anchors:
        height, width = bottom - top, right - left
        center = (left + right) / 2
        edge = top
        heading = None
        for line in sorted(titles, key=lambda box: box[3], reverse=True):
            x1, y1, x2, y2 = line
            if not 0 <= edge - y2 <= height * (2.1 if heading is None else 0.9):
                continue
            if not height * 0.55 <= y2 - y1 <= height * 1.65:
                continue
            if abs((x1 + x2) / 2 - center) > max(height, width * 0.28):
                continue
            heading = line.copy() if heading is None else [
                min(x1, heading[0]), y1, max(x2, heading[2]), heading[3]]
            edge = y1
        if heading:
            boxes.append(heading)
    return boxes


def heading_boxes_above_rectangles(ink, rectangles, relaxed=False):
    components = text_components(ink)
    results = []
    for left, top, right, bottom in rectangles:
        width, height = right - left, bottom - top
        center = (left + right) / 2
        candidates = [box for box in components if
                      center - width * (2.5 if relaxed else 1.25) < box[0] < box[2] < center + width * (2.5 if relaxed else 1.25)
                      and top - height * 3 <= box[1] < box[3] < top
                      and height * 0.24 <= box[3] - box[1] <= height]
        lines = [line for line in text_lines(candidates)
                 if abs((line[0] + line[2]) / 2 - center) < width * (0.50 if relaxed else 0.30)
                 and ink[line[1]:line[3], line[0]:line[2]].mean() >= 0.19]
        edge = top
        bottom_line = None
        for line in sorted(lines, key=lambda box: box[3], reverse=True):
            if line[3] >= edge or edge - line[3] > height * (0.80 if relaxed else 0.65):
                continue
            if bottom_line is None:
                bottom_line = line.copy()
            else:
                bottom_line[:3] = [min(bottom_line[0], line[0]), line[1], max(bottom_line[2], line[2])]
            edge = line[1]
        if bottom_line:
            results.append(bottom_line)
    return results


def detect_headings(image, relaxed=False):
    results = heading_boxes_above_rectangles(drawing_ink(image), detect_rectangles(image), relaxed)
    for box in headings_above_floor_areas(image):
        results = [existing for existing in results
                   if not (min(box[2], existing[2]) > max(box[0], existing[0])
                           and min(box[3], existing[3]) > max(box[1], existing[1]))]
        results.append(box)
    return results


def imperial_measurements(components, ink):
    """Join architectural feet and inches separated by a spaced dash."""
    rows = text_lines([c for c in components if c[3] - c[1] >= 9], gap=0.65)
    units = []
    for x, y, r, bottom in rows:
        h = bottom - y
        if not 0.15 * h <= r - x <= 6 * h:
            continue
        primes = sorted((a, b, c, d) for a, b, c, d in components
                        if r <= a <= r + 0.55 * h and abs(b - y) <= 0.15 * h
                        and 0.18 * h <= d - b <= 0.58 * h and c - a <= 0.2 * h)
        if not primes or primes[0][0] - r > 0.32 * h:
            continue
        double = len(primes) >= 2 and primes[1][0] - primes[0][2] <= 0.2 * h
        units.append(([x, y, primes[int(double)][2], bottom], double))

    found = []
    for (x, y, r, bottom), double in units:
        if not double:
            continue
        h = bottom - y
        for (a, b, c, d), inches in reversed(units):
            if inches or not 0.25 * h < x - c <= 2.5 * h:
                continue
            if max(abs(b - y), abs(d - bottom)) > 0.18 * h:
                continue
            gap = ink[y + h // 3:bottom - h // 6, c:x]
            if gap.size and gap.sum(axis=1).max() >= 0.18 * h and gap.mean() < 0.25:
                x, y, bottom = a, min(y, b), max(bottom, d)
                break
        # A short leader label can sit below the dimension shaft.
        for band in (ink[max(0, y - 2*h):y, x:r], ink[bottom:bottom + 2*h, x:r]):
            if band.size and band.mean(axis=1).max() >= 0.7:
                found.append([x, y, r, bottom])
                break
    return found


def dimension_text_rows(image, tesseract):
    ink = drawing_ink(image)
    gray = image.convert("L")
    pixels = np.asarray(gray)
    shaft_ink = pixels < min(175, np.percentile(pixels, 75) * 0.85)
    components = text_components(ink)
    results = imperial_measurements(components, shaft_ink)

    def clean_crop_for_ocr(crop_image):
        arr = np.asarray(crop_image.convert("L"), dtype=np.uint8)
        paper = float(np.percentile(arr, 85))
        threshold = min(190.0, paper * 0.84)
        dark = arr < threshold
        padded = np.pad(dark, 1)
        neighbors = sum(
            padded[1 + dy:1 + dy + dark.shape[0], 1 + dx:1 + dx + dark.shape[1]].astype(np.uint8)
            for dy in (-1, 0, 1) for dx in (-1, 0, 1) if (dy, dx) != (0, 0)
        )
        axis_neighbors = (
            padded[1:-1, :-2].astype(np.uint8) + padded[1:-1, 2:].astype(np.uint8) +
            padded[:-2, 1:-1].astype(np.uint8) + padded[2:, 1:-1].astype(np.uint8)
        )
        diag_neighbors = (
            padded[:-2, :-2].astype(np.uint8) + padded[:-2, 2:].astype(np.uint8) +
            padded[2:, :-2].astype(np.uint8) + padded[2:, 2:].astype(np.uint8)
        )
        hatch_like = dark & (axis_neighbors <= 1) & (diag_neighbors >= 1) & (neighbors <= 3)
        dense = dark & (neighbors >= 2) & ~hatch_like
        expanded = dense.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (-1, -1), (1, -1), (-1, 1)):
            shifted = np.zeros_like(dense)
            ys = slice(max(0, dy), dark.shape[0] + min(0, dy))
            xs = slice(max(0, dx), dark.shape[1] + min(0, dx))
            y2 = slice(max(0, -dy), dark.shape[0] + min(0, -dy))
            x2 = slice(max(0, -dx), dark.shape[1] + min(0, -dx))
            shifted[ys, xs] = dense[y2, x2]
            expanded |= shifted
        return Image.fromarray(np.where(expanded, 0, 255).astype(np.uint8))

    def ocr_crop(crop_image):
        variants = [crop_image]
        cleaned = clean_crop_for_ocr(crop_image)
        variants.append(cleaned)
        for variant in variants:
            scaled = variant.resize((variant.width * 3, variant.height * 3), Image.Resampling.LANCZOS)
            png = io.BytesIO()
            ImageOps.expand(scaled, border=12, fill=255).save(png, format="PNG")
            command = [tesseract, "stdin", "stdout", "--psm", "7", "-l", "eng"]
            command.extend(["-c", "tessedit_char_whitelist=0123456789'\".,-/ "])
            try:
                response = subprocess.run(command, input=png.getvalue(), capture_output=True,
                                          check=True, timeout=10)
            except (OSError, subprocess.SubprocessError):
                continue
            text = response.stdout.decode().strip().replace("’", "'").replace("″", '"').replace("′", "'")
            if text:
                yield text

    # Seed groups with glyph-height components, then include small
    # punctuation above and between their baselines.
    for x1, y1, x2, y2 in text_lines([c for c in components if c[3] - c[1] >= 9], gap=1.65):
        h, w = y2 - y1, x2 - x1
        if w < 0.55 * h or x1 == 0 or y1 == 0 or x2 == ink.shape[1] or y2 == ink.shape[0]:
            continue
        if any(l <= x1 and x2 <= r and t <= y1 and y2 <= b for l, t, r, b in results):
            continue
        below = shaft_ink[y2 + 1:y2 + max(4, round(h * 1.15)),
                          max(0, x1 - h // 2):x2 + h // 2]
        above = shaft_ink[max(0, y1 - round(h * 1.15)):y1,
                          max(0, x1 - h // 2):x2 + h // 2]
        has_shaft = any(band.size and band.mean(axis=1).max() >= 0.70
                        for band in (above, below))
        # A tight selection can deliberately leave out the dimension line.
        # Only try that case when the text fills most of the selected area.
        if not has_shaft and (w < h or w < ink.shape[1] * 0.55 or h < ink.shape[0] * 0.35):
            continue

        for a, b, c, d in components:
            if d - b < h * 0.65 and y1 - 2 <= b <= d <= y2 + 1 and x1 - h * 0.3 <= a < c <= x2 + h * 0.5:
                x1, x2 = min(x1, a), max(x2, c)
        crop = gray.crop((x1, y1, x2, y2))

        matched = False
        for text in ocr_crop(crop):
            if not has_shaft and not any(unit in text for unit in ("'", '"')):
                continue
            if len(text) == 1 and w >= 0.9 * h:
                continue
            if re.fullmatch(r"[0-9][0-9\s.'\"/,-]*", text):
                results.append([x1, y1, x2, y2])
                matched = True
                break
        if matched:
            continue
    return results


def detect_dimension_text(image):
    tesseract = shutil.which("tesseract")
    if tesseract is None:
        raise SystemExit("Dimension Text requires Tesseract OCR with English language data.")
    def scan(crop):
        boxes = dimension_text_rows(crop, tesseract)
        vertical = crop.transpose(Image.Transpose.ROTATE_270)
        boxes.extend([top, crop.height - right, bottom, crop.height - left]
                     for left, top, right, bottom in dimension_text_rows(vertical, tesseract))
        return boxes

    boxes = scan(image)
    if not boxes and max(image.size) <= 700:
        enlarged = image.resize((image.width * 2, image.height * 2), Image.Resampling.LANCZOS)
        boxes = [[left // 2, top // 2, (right + 1) // 2, (bottom + 1) // 2]
                 for left, top, right, bottom in scan(enlarged)]
    # The perpendicular OCR pass can recognize a single digit inside
    # an already complete measurement. Keep only the enclosing label.
    unique = sorted(set(map(tuple, boxes)), key=lambda box: (box[1], box[0]))
    return [list(box) for box in unique if not any(
        other != box and other[0] <= box[0] and other[1] <= box[1]
        and other[2] >= box[2] and other[3] >= box[3] for other in unique)]


def is_mep_tag(text):
    """Accept mixed letter/digit equipment identifiers, including common separators."""
    return (len(text) >= 2 and re.fullmatch(r"[A-Za-z0-9]+(?:[-_./][A-Za-z0-9]+)*", text) is not None
            and re.search(r"[A-Za-z]", text) is not None and re.search(r"[0-9]", text) is not None)


def mep_tag_boxes(words):
    """Filter OCR words using nearby text to exclude likely prose, not just token content.

    OCR page-segmentation can split a paragraph into several blocks, so group by
    geometry rather than depending on Tesseract's block identifiers.
    """
    if not words:
        return []
    lines = []
    for word in sorted(words, key=lambda item: (item["box"][1], item["box"][0])):
        left, top, right, bottom = word["box"]
        height = bottom - top
        matches = []
        for line in lines:
            overlap = max(0, min(bottom, line["bottom"]) - max(top, line["top"]))
            min_height = min(height, line["bottom"] - line["top"])
            gap = max(0, left - line["right"], line["left"] - right)
            if overlap >= min_height * 0.5 and gap <= max(height, line["bottom"] - line["top"]) * 2.5:
                matches.append((gap, line))
        if matches:
            line = min(matches, key=lambda item: item[0])[1]
            line["words"].append(word)
            line["left"] = min(line["left"], left)
            line["right"] = max(line["right"], right)
            line["top"] = min(line["top"], top)
            line["bottom"] = max(line["bottom"], bottom)
        else:
            lines.append({"left": left, "top": top, "right": right, "bottom": bottom, "words": [word]})

    def prose_words(line):
        return sum(bool(re.fullmatch(r"[A-Za-z]{2,}", word["text"].strip(".,:;()[]")))
                   for word in line["words"])

    boxes = []
    for line in lines:
        plain = prose_words(line)
        # Sentences containing one tag on the same line should not yield a box.
        paragraph = plain >= 2
        if not paragraph:
            prose_above = prose_below = False
            for other in lines:
                if other is line or prose_words(other) < 2:
                    continue
                height = max(line["bottom"] - line["top"], other["bottom"] - other["top"])
                gap = max(0, line["top"] - other["bottom"], other["top"] - line["bottom"])
                overlap = max(0, min(line["right"], other["right"]) - max(line["left"], other["left"]))
                min_width = min(line["right"] - line["left"], other["right"] - other["left"])
                if gap <= height * 1.5 and overlap >= min_width * 0.5:
                    if plain or len(line["words"]) > 1:
                        paragraph = True
                        break
                    prose_above |= other["bottom"] <= line["top"]
                    prose_below |= other["top"] >= line["bottom"]
            paragraph |= prose_above and prose_below
        if paragraph:
            continue
        for word in line["words"]:
            if word["confidence"] >= 25 and is_mep_tag(word["text"]):
                boxes.append(word["box"])
    return sorted(boxes, key=lambda box: (box[1], box[0]))


def mep_ocr_words(tsv, scale, image_size):
    words = []
    for row in csv.DictReader(io.StringIO(tsv), delimiter="\t"):
        if row.get("level") != "5" or not row.get("text", "").strip():
            continue
        try:
            confidence = float(row["conf"])
            left, top, width, height = (int(row[key]) for key in ("left", "top", "width", "height"))
        except (KeyError, TypeError, ValueError):
            continue
        if confidence < 0 or width <= 0 or height <= 0:
            continue
        box = [max(0, left // scale), max(0, top // scale),
               min(image_size[0], (left + width + scale - 1) // scale),
               min(image_size[1], (top + height + scale - 1) // scale)]
        if box[0] < box[2] and box[1] < box[3]:
            words.append({"text": row["text"].strip(), "confidence": confidence, "box": box})
    return words


def parse_mep_ocr(tsv, scale, image_size):
    return mep_tag_boxes(mep_ocr_words(tsv, scale, image_size))


def mep_text_regions(image):
    gray = np.asarray(image.convert("L"))
    neutral = np.ptp(np.asarray(image.convert("RGB")), axis=2) < 85

    def clean(threshold):
        ink = (gray < threshold) & neutral
        lines = np.zeros_like(ink)
        long_vertical = max(40, round(min(image.size) * 0.25))
        long_horizontal = max(65, round(min(image.size) * 0.25))
        for column, start, end in runs(ink):
            if end - start >= long_vertical:
                lines[start:end, column] = True
        for row, start, end in runs(ink.T):
            if end - start >= long_horizontal:
                lines[row, start:end] = True
        return ink & ~lines

    paper = float(np.percentile(gray, 80))
    broad = clean(min(160, paper * 0.75))
    tight = clean(min(110, paper * 0.5))
    regions = [box for box in text_lines(text_components(tight), gap=1.0)
               if box[3] - box[1] >= 8 and box[2] - box[0] >= box[3] - box[1]
               and box[1] > 1 and box[3] < image.height - 1]
    return (Image.fromarray(np.where(broad, 0, 255).astype(np.uint8)),
            Image.fromarray(np.where(tight, 0, 255).astype(np.uint8)), regions)


def detect_mep_tags(image, with_words=False):
    tesseract = shutil.which("tesseract")
    if tesseract is None:
        raise SystemExit("MEP text detection requires Tesseract OCR with English language data.")
    scale = 2 if max(image.size) <= 1600 else 1
    source, tight, regions = mep_text_regions(image)
    if scale != 1:
        source = source.resize((image.width * scale, image.height * scale), Image.Resampling.LANCZOS)
    png = io.BytesIO()
    source.save(png, format="PNG")
    try:
        result = subprocess.run([tesseract, "stdin", "stdout", "--psm", "11", "-l", "eng", "tsv"],
                                input=png.getvalue(), capture_output=True, check=True, timeout=120)
    except (OSError, subprocess.SubprocessError) as exc:
        raise SystemExit(f"MEP OCR failed. Check Tesseract and its English language data: {exc}") from exc
    words = mep_ocr_words(result.stdout.decode("utf-8", errors="replace"), scale, image.size)

    def overlaps(a, b):
        intersection = max(0, min(a[2], b[2]) - max(a[0], b[0])) * max(0, min(a[3], b[3]) - max(a[1], b[1]))
        area = min((a[2] - a[0]) * (a[3] - a[1]), (b[2] - b[0]) * (b[3] - b[1]))
        return intersection >= area * 0.7

    # Only retry plausible text regions that the page pass did not recognize.
    # Keep page context so isolated OCR crops cannot bypass paragraph filtering.
    deadline = time.monotonic() + 45
    for box in regions[:120]:
        if time.monotonic() >= deadline:
            break
        if any(is_mep_tag(w["text"]) and w["confidence"] >= 25 and overlaps(box, w["box"]) for w in words):
            continue
        left, top, right, bottom = box
        padding = 3
        x, y = max(0, left - padding), max(0, top - padding)
        crop = tight.crop((x, y, min(image.width, right + padding), min(image.height, bottom + padding)))
        crop = crop.resize((crop.width * 3, crop.height * 3), Image.Resampling.LANCZOS)
        crop = ImageOps.expand(crop, border=12, fill=255)
        png = io.BytesIO()
        crop.save(png, format="PNG")
        try:
            result = subprocess.run([tesseract, "stdin", "stdout", "--psm", "7", "-l", "eng", "tsv"],
                                    input=png.getvalue(), capture_output=True, check=True, timeout=5)
        except (OSError, subprocess.SubprocessError):
            continue
        found = mep_ocr_words(result.stdout.decode("utf-8", errors="replace"), 1, crop.size)
        for word in found:
            if not is_mep_tag(word["text"]) or word["confidence"] < 25:
                continue
            word["box"] = [max(0, x + (word["box"][0] - 12) // 3), max(0, y + (word["box"][1] - 12) // 3),
                           min(image.width, x + (word["box"][2] - 12 + 2) // 3),
                           min(image.height, y + (word["box"][3] - 12 + 2) // 3)]
            words = [old for old in words if not overlaps(old["box"], word["box"])]
            words.append(word)
    boxes = mep_tag_boxes(words)
    return (boxes, words) if with_words else boxes


def mep_label_frame(box, ink):
    """Find compact label borders, including a frame with one missing side."""
    left, top, right, bottom = box
    height = bottom - top
    reach = max(3, round(height * 0.85))
    upper = [y for y in range(max(0, top - reach), top)
             if ink[y, left:right].mean() >= 0.7]
    lower = [y for y in range(bottom, min(ink.shape[0], bottom + reach + 1))
             if ink[y, left:right].mean() >= 0.7]
    if not upper or not lower:
        return None
    y1, y2 = max(upper), min(lower)
    sides = [x for x in range(max(0, left - reach), min(ink.shape[1], right + reach + 1))
             if (x <= left or x >= right) and ink[y1:y2 + 1, x].mean() >= 0.6]
    if not sides:
        return None
    x1 = max((x for x in sides if x <= left), default=left - 3)
    x2 = min((x for x in sides if x >= right), default=right + 3)
    return [max(0, x1), y1, min(ink.shape[1], x2 + 1), y2 + 1]


def mep_heading_words(words, rectangles):
    headings = []
    for left, top, right, bottom in rectangles:
        width, height = right - left, bottom - top
        center = (left + right) / 2
        candidates = [word["box"] for word in words if word["confidence"] >= 35
                      and re.fullmatch(r"[A-Za-z][A-Za-z'’ -]+", word["text"])
                      and top - height * 3 <= word["box"][1]
                      and word["box"][3] <= top + 2
                      and 6 <= word["box"][3] - word["box"][1] <= height * 1.5
                      and abs((word["box"][0] + word["box"][2]) / 2 - center) <= width * 0.5]
        edge, heading = top, None
        for line in sorted(text_lines(candidates, gap=0.8), key=lambda b: b[3], reverse=True):
            if not -2 <= edge - line[3] <= height * 0.8:
                continue
            heading = line.copy() if heading is None else [min(heading[0], line[0]), line[1],
                                                            max(heading[2], line[2]), heading[3]]
            edge = line[1]
        if heading:
            headings.append(heading)
    return headings


def combine_mep_text(tags, headings, rectangles, image_size):
    def enclosed(box):
        x, y, r, b = box
        width, height = r - x, b - y
        # Only compact label enclosures count, not rooms or ceiling grid cells.
        return any(left <= x and top <= y and right >= r and bottom >= b
                   and right - left <= width * 4 and bottom - top <= height * 4
                   for left, top, right, bottom in rectangles)

    selected = [box for box in tags if not enclosed(box)]
    for box in headings:
        x, y, r, b = box
        area = (r - x) * (b - y)
        # Reject symbol outlines and headings that accidentally include their
        # rectangular anchor; retain the actual text above the anchor.
        # Holes inside glyphs (D, O, B...) can look like tiny rectangles.
        # Such rectangles lie inside the heading; they do not enclose it.
        covered = sum(max(0, min(r, right) - max(x, left)) * max(0, min(b, bottom) - max(y, top))
                      for left, top, right, bottom in rectangles
                      if not (x < left and y <= top and right < r and bottom <= b))
        if covered > area * 0.15:
            continue
        overlaps = [old for old in selected
                    if max(0, min(r, old[2]) - max(x, old[0])) * max(0, min(b, old[3]) - max(y, old[1]))
                    >= min(area, (old[2] - old[0]) * (old[3] - old[1])) * 0.8]
        # A partial first pass must not suppress a later, complete heading.
        # Both candidates have already passed the enclosure checks above.
        if overlaps:
            box = [min([x] + [old[0] for old in overlaps]), min([y] + [old[1] for old in overlaps]),
                   max([r] + [old[2] for old in overlaps]), max([b] + [old[3] for old in overlaps])]
            selected = [old for old in selected if old not in overlaps]
        selected.append(box)
    result = []
    for left, top, right, bottom in selected:
        padding = max(3, round((bottom - top) * 0.15))
        result.append([max(0, left - padding), max(0, top - padding),
                       min(image_size[0], right + padding), min(image_size[1], bottom + padding)])
    return sorted(result, key=lambda box: (box[1], box[0]))


def detect_mep_text(image):
    gray = np.asarray(image.convert("L"))
    threshold = min(110, float(np.percentile(gray, 80)) * 0.5)
    # Ignore faint grid lines when finding label rectangles and their headings.
    neutral = np.ptp(np.asarray(image.convert("RGB")), axis=2) < 85
    source = Image.fromarray(np.where((gray < threshold) & neutral, 0, 255).astype(np.uint8)).convert("RGB")
    rectangles = detect_rectangles(source)
    tags, words = detect_mep_tags(image, with_words=True)
    ink = drawing_ink(image)
    for box in tags:
        frame = mep_label_frame(box, ink)
        if frame and frame not in rectangles:
            rectangles.append(frame)
    # Preserve the original Text detector, then recover off-center headings
    # using the grid-free image. Filtering below removes enclosed label text.
    clean, _, _ = mep_text_regions(image)
    # A long drawing line can connect to a glyph such as G and make its
    # component look too tall. Reuse known frames after removing those lines.
    recovered = heading_boxes_above_rectangles(np.asarray(clean) < 128, rectangles, relaxed=True)
    headings = detect_headings(image) + detect_headings(source, relaxed=True) + recovered + mep_heading_words(words, rectangles)
    return combine_mep_text(tags, headings, rectangles, image.size)


def detect_room_labels(image):
    tesseract = shutil.which("tesseract")
    if tesseract is None:
        raise SystemExit("Room Label requires Tesseract OCR with English language data.")

    rgb = np.asarray(image.convert("RGB"))
    gray = np.asarray(image.convert("L"), dtype=np.uint8)
    paper = float(np.percentile(gray, 75))
    ink = (gray < min(150.0, paper * 0.72)) & (np.ptp(rgb, axis=2) < 85)
    max_component_height = max(28, round(image.height * 0.07))
    max_component_width = max(180, round(image.width * 0.28))
    components = [box for box in text_components(ink)
                  if box[3] - box[1] <= max_component_height
                  and box[2] - box[0] <= max_component_width]
    text_rows = text_lines(components, gap=3.5)
    source = Image.fromarray(np.where(ink, 0, 255).astype(np.uint8))
    room_hints = ("room", "office", "station", "supply", "utility", "storage", "toilet",
                  "patient", "nurse", "staff", "clean", "nutrition", "common", "meds",
                  "parent", "overnight", "bed", "soil", "scn", "mgr", "md", "jc")

    candidates = []
    for left, top, right, bottom in text_rows:
        height = bottom - top
        padding = max(2, round(height * 0.35))
        crop = source.crop((max(0, left - padding), max(0, top - padding),
                            min(image.width, right + padding), min(image.height, bottom + padding)))
        scale = max(2, min(5, round(28 / height)))
        crop = crop.resize((crop.width * scale, crop.height * scale), Image.Resampling.LANCZOS)
        crop = ImageOps.expand(crop, border=16, fill=255)
        png = io.BytesIO()
        crop.save(png, format="PNG")
        try:
            result = subprocess.run(
                [tesseract, "stdin", "stdout", "--psm", "7", "-l", "eng", "tsv"],
                input=png.getvalue(), capture_output=True, check=True, timeout=10,
            )
        except (OSError, subprocess.SubprocessError):
            continue
        words = []
        confidences = []
        for word in csv.DictReader(io.StringIO(result.stdout.decode()), delimiter="\t"):
            if word.get("level") != "5" or not word.get("text", "").strip():
                continue
            words.append(word["text"].strip())
            try:
                confidence = float(word.get("conf", "-1"))
            except ValueError:
                continue
            if confidence >= 0:
                confidences.append(confidence)
        text = " ".join(words)
        normalized = re.sub(r"[^a-z]", "", text.casefold())
        confidence = sum(confidences) / len(confidences) if confidences else 0
        if len(re.findall(r"[A-Za-z]", text)) < 2:
            continue
        if confidence < 18 and not any(hint in normalized for hint in room_hints):
            continue
        candidates.append([left, top, right, bottom, text])

    groups = []
    for line in sorted(candidates, key=lambda box: (box[1], box[0])):
        left, top, right, bottom = line[:4]
        height = bottom - top
        matches = []
        for group in groups:
            group_left = min(item[0] for item in group)
            group_top = min(item[1] for item in group)
            group_right = max(item[2] for item in group)
            group_bottom = max(item[3] for item in group)
            group_height = group_bottom - group_top
            gap = top - group_bottom
            max_height = max(height, group_height)
            overlap = max(0, min(right, group_right) - max(left, group_left))
            centers_aligned = abs((left + right - group_left - group_right) / 2) <= max_height * 1.5
            if -0.2 * max_height <= gap <= 1.35 * max_height and (
                    overlap >= min(right - left, group_right - group_left) * 0.15 or centers_aligned):
                matches.append((gap, group))
        if matches:
            min(matches, key=lambda match: match[0])[1].append(line)
        else:
            groups.append([line])

    boxes = []
    for group in groups:
        left = min(line[0] for line in group)
        top = min(line[1] for line in group)
        right = max(line[2] for line in group)
        bottom = max(line[3] for line in group)
        boxes.append([max(0, left), max(0, top), min(image.width, right), min(image.height, bottom)])
    return sorted(boxes, key=lambda box: (box[1], box[0]))


if __name__ == "__main__":
    image = Image.open(io.BytesIO(sys.stdin.buffer.read()))
    kind = sys.argv[1] if len(sys.argv) > 1 else ""
    if kind in ("hexagon", "triangle", "oval"):
        boxes = detect_outlined_symbols(image, kind)
    elif kind in ("type1", "type2"):
        boxes = detect_callouts(image, with_pointer=(kind == "type1"))
    else:
        detectors = {"circles": detect_circles, "rectangles": detect_rectangles,
                 "headings": detect_headings, "dimension-text": detect_dimension_text,
                 "room-text": detect_room_labels, "mep-text": detect_mep_text}
        boxes = detectors.get(kind, detect_dimensions)(image)
    print(json.dumps([[int(value) for value in box] for box in boxes]))
