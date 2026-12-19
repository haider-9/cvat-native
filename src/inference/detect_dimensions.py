"""Detect axis-aligned dimension segments in an engineering drawing crop."""

import csv
import io
import json
import re
import shutil
import subprocess
import sys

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

    candidates = []
    for _, first, last in runs((score >= 0.65)[:, None]):
        best = score[first:last].max()
        peak = np.flatnonzero(score[first:last] == best)
        y = int(centers[first + peak[len(peak) // 2]])
        candidates.append((best, y))

    # When an extension line meets a slash, its narrow perpendicular
    # stroke locates the junction more precisely than a thick slash.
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

    ticks = []
    for confidence, y in sorted(candidates, reverse=True):
        spacing = 2.5 * outer if confidence <= 0.65 else 2 * outer
        if all(abs(y - other) > spacing for other in ticks):
            ticks.append(y)
    ticks.sort()
    return ticks, outer


def vertical_segments(ink):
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
    png = io.BytesIO()
    image.convert("RGB").save(png, format="PNG")
    try:
        result = subprocess.run(
            [tesseract, "stdin", "stdout", "--psm", "11", "-l", "eng", "tsv"],
            input=png.getvalue(), capture_output=True, check=True, timeout=20,
        )
    except (OSError, subprocess.SubprocessError):
        return []

    lines = {}
    for word in csv.DictReader(io.StringIO(result.stdout.decode()), delimiter="\t"):
        if word["level"] != "5" or not word["text"].strip():
            continue
        key = tuple(word[field] for field in ("block_num", "par_num", "line_num"))
        x, y, w, h = (int(word[field]) for field in ("left", "top", "width", "height"))
        lines.setdefault(key, []).append((x, y, x + w, y + h, word["text"].strip()))

    area = re.compile(r"\d[\d,.\s]*\s*(?:S\.?\s*F\.?|SQ\.?\s*FT\.?)", re.IGNORECASE)
    anchors, titles = [], []
    for words in lines.values():
        left, top = min(w[0] for w in words), min(w[1] for w in words)
        right, bottom = max(w[2] for w in words), max(w[3] for w in words)
        box = [left, top, right, bottom]
        text = " ".join(w[4] for w in sorted(words))
        if area.fullmatch(text):
            anchors.append(box)
        elif any(char.isalpha() for char in text):
            titles.append(box)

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


def detect_headings(image):
    ink = drawing_ink(image)
    components = text_components(ink)
    results = []
    for left, top, right, bottom in detect_rectangles(image):
        width, height = right - left, bottom - top
        center = (left + right) / 2
        candidates = [box for box in components if
                      center - width * 1.25 < box[0] < box[2] < center + width * 1.25
                      and top - height * 3 <= box[1] < box[3] < top
                      and height * 0.24 <= box[3] - box[1] <= height]
        lines = [line for line in text_lines(candidates)
                 if abs((line[0] + line[2]) / 2 - center) < width * 0.30
                 and ink[line[1]:line[3], line[0]:line[2]].mean() >= 0.19]
        edge = top
        bottom_line = None
        for line in sorted(lines, key=lambda box: box[3], reverse=True):
            if line[3] >= edge or edge - line[3] > height * 0.65:
                continue
            if bottom_line is None:
                bottom_line = line.copy()
            else:
                bottom_line[:3] = [min(bottom_line[0], line[0]), line[1], max(bottom_line[2], line[2])]
            edge = line[1]
        if bottom_line:
            results.append(bottom_line)
    for box in headings_above_floor_areas(image):
        results = [existing for existing in results
                   if not (min(box[2], existing[2]) > max(box[0], existing[0])
                           and min(box[3], existing[3]) > max(box[1], existing[1]))]
        results.append(box)
    return results


def dimension_text_rows(image, tesseract):
    ink = drawing_ink(image)
    gray = image.convert("L")
    pixels = np.asarray(gray)
    shaft_ink = pixels < min(175, np.percentile(pixels, 75) * 0.85)
    components = text_components(ink)
    results = []
    # Seed groups with glyph-height components, then include small
    # punctuation above and between their baselines.
    for x1, y1, x2, y2 in text_lines([c for c in components if c[3] - c[1] >= 9], gap=1.65):
        h, w = y2 - y1, x2 - x1
        if w < 0.55 * h or x1 == 0 or y1 == 0 or x2 == ink.shape[1] or y2 == ink.shape[0]:
            continue
        below = shaft_ink[y2 + 1:y2 + max(4, round(h * 1.15)),
                          max(0, x1 - h // 2):x2 + h // 2]
        has_shaft = below.size and below.mean(axis=1).max() >= 0.70
        # A tight selection can deliberately leave out the dimension line.
        # Only try that case when the text fills most of the selected area.
        if not has_shaft and (w < h or w < ink.shape[1] * 0.55 or h < ink.shape[0] * 0.35):
            continue

        for a, b, c, d in components:
            if d - b < h * 0.65 and y1 - 2 <= b <= d <= y2 + 1 and x1 - h * 0.3 <= a < c <= x2 + h * 0.5:
                x1, x2 = min(x1, a), max(x2, c)
        crop = gray.crop((x1, y1, x2, y2))
        crop = crop.resize((crop.width * 3, crop.height * 3))
        png = io.BytesIO()
        ImageOps.expand(crop, border=12, fill=255).save(png, format="PNG")
        command = [tesseract, "stdin", "stdout", "--psm", "7", "-l", "eng"]
        command.extend(["-c", "tessedit_char_whitelist=0123456789'\".,-/ "])
        response = subprocess.run(command, input=png.getvalue(), capture_output=True,
                                  check=True, timeout=10)
        text = response.stdout.decode().strip().replace("’", "'").replace("″", '"').replace("′", "'")
        if not has_shaft and not any(unit in text for unit in ("'", '"')):
            continue
        if len(text) == 1 and w >= 0.9 * h:
            continue
        if re.fullmatch(r"[0-9][0-9\s.'\"/,-]*", text):
            results.append([x1, y1, x2, y2])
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
                     "headings": detect_headings, "dimension-text": detect_dimension_text}
        boxes = detectors.get(kind, detect_dimensions)(image)
    print(json.dumps(boxes))
