import math
import sys
import unittest
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src" / "inference"))
from detect_dimensions import detect_dimensions, drawing_ink, filled_arrows, vertical_segments


def contains(box, x, y):
    left, top, right, bottom, angle = box
    cx, cy = (left + right) / 2, (top + bottom) / 2
    radians = math.radians(angle)
    dx, dy = x - cx, y - cy
    local_x = dx * math.cos(radians) + dy * math.sin(radians) + cx
    local_y = -dx * math.sin(radians) + dy * math.cos(radians) + cy
    return left <= local_x <= right and top <= local_y <= bottom


class DimensionDetectorTests(unittest.TestCase):
    def test_ticks_and_arrowheads_at_various_angles(self):
        for angle in (0, 30, 45, 70, 90, 135):
            for mark in ("tick", "arrow"):
                with self.subTest(angle=angle, mark=mark):
                    image = Image.new("RGB", (240, 240), "white")
                    draw = ImageDraw.Draw(image)
                    radians = math.radians(angle)
                    along = (math.cos(radians), math.sin(radians))
                    across = (-along[1], along[0])
                    ends = [(120 + sign * 65 * along[0], 120 + sign * 65 * along[1])
                            for sign in (-1, 1)]
                    draw.line(ends, fill="black", width=2)
                    for index, (x, y) in enumerate(ends):
                        if mark == "tick":
                            draw.line([(x + sign * 6 * (along[0] + across[0]),
                                        y + sign * 6 * (along[1] + across[1]))
                                       for sign in (-1, 1)], fill="black", width=2)
                        else:
                            for sign in (-1, 1):
                                direction = 1 if index == 0 else -1
                                draw.line([(x, y), (x + direction * 10 * along[0] + sign * 5 * across[0],
                                                    y + direction * 10 * along[1] + sign * 5 * across[1])],
                                          fill="black", width=2)
                    boxes = detect_dimensions(image)
                    self.assertEqual(len(boxes), 1, boxes)
                    for x, y in ends:
                        self.assertTrue(contains(boxes[0], x, y), boxes)

    def test_filled_arrowheads_include_both_tips(self):
        for angle in (0, 30, 45, 70, 90, 135):
            with self.subTest(angle=angle):
                image = Image.new("RGB", (280, 280), "white")
                draw = ImageDraw.Draw(image)
                radians = math.radians(angle)
                along = (math.cos(radians), math.sin(radians))
                across = (-along[1], along[0])
                ends = [(140 + sign * 80 * along[0], 140 + sign * 80 * along[1])
                        for sign in (-1, 1)]
                draw.line(ends, fill="black", width=2)
                for index, (x, y) in enumerate(ends):
                    direction = 1 if index == 0 else -1
                    draw.polygon([(x, y)] + [
                        (x + direction * 22 * along[0] + sign * 5 * across[0],
                         y + direction * 22 * along[1] + sign * 5 * across[1])
                        for sign in (-1, 1)], fill="black")
                    draw.line([(x + sign * 25 * across[0], y + sign * 25 * across[1])
                               for sign in (-1, 1)], fill="black", width=2)
                boxes = detect_dimensions(image)
                self.assertEqual(len(boxes), 1, boxes)
                for x, y in ends:
                    self.assertTrue(contains(boxes[0], x, y), boxes)

    def test_large_filled_arrows_stop_at_their_tips(self):
        image = Image.new("RGB", (1100, 120), "white")
        draw = ImageDraw.Draw(image)
        draw.line((50, 60, 1050, 60), fill="black", width=5)
        for tip, direction in ((50, 1), (910, -1), (910, 1)):
            draw.polygon([(tip, 60), (tip + direction * 135, 42),
                          (tip + direction * 135, 78)], fill="black")
            draw.line((tip, 20, tip, 100), fill="black", width=5)
        boxes = vertical_segments(drawing_ink(image).T)
        self.assertEqual(len(boxes), 1, boxes)
        _, left, _, right = boxes[0]
        self.assertTrue(25 <= left <= 50, boxes)
        self.assertTrue(910 <= right <= 935, boxes)

    def test_filled_arrow_segments_sharing_endpoint(self):
        image = Image.new("RGB", (1100, 140), "white")
        draw = ImageDraw.Draw(image)
        draw.line((50, 70, 1050, 70), fill="black", width=5)
        for tip, direction in ((50, 1), (500, -1), (500, 1), (950, -1)):
            draw.polygon([(tip, 70), (tip + direction * 100, 55),
                          (tip + direction * 100, 85)], fill="black")
            draw.line((tip, 25, tip, 115), fill="black", width=5)
        boxes = detect_dimensions(image)
        self.assertEqual(len(boxes), 2, boxes)
        for box, ends in zip(boxes, ((50, 500), (500, 950))):
            self.assertLessEqual(abs(box[0] - ends[0]), 10, boxes)
            self.assertLessEqual(abs(box[2] - ends[1]), 10, boxes)
        self.assertEqual(boxes[1][0] - boxes[0][2], 2, boxes)
        self.assertLessEqual(abs(boxes[0][2] - 500), 1, boxes)

    def test_vertical_filled_arrows_meet_at_shared_tip(self):
        image = Image.new("RGB", (140, 1100), "white")
        draw = ImageDraw.Draw(image)
        draw.line((70, 50, 70, 1050), fill="black", width=5)
        for tip, direction in ((50, 1), (500, -1), (500, 1), (950, -1)):
            draw.polygon([(70, tip), (55, tip + direction * 100),
                          (85, tip + direction * 100)], fill="black")
            draw.line((25, tip, 115, tip), fill="black", width=5)
        boxes = detect_dimensions(image)
        self.assertEqual(len(boxes), 2, boxes)
        self.assertEqual(boxes[1][1] - boxes[0][3], 2, boxes)
        self.assertLessEqual(abs(boxes[0][3] - 500), 1, boxes)

    def test_misaligned_arrow_tips_snap_to_shared_crossing(self):
        image = Image.new("RGB", (1100, 140), "white")
        draw = ImageDraw.Draw(image)
        draw.line((50, 70, 950, 70), fill="black", width=2)
        for tip, direction in ((50, 1), (496, -1), (504, 1), (950, -1)):
            draw.polygon([(tip, 70), (tip + direction * 75, 60),
                          (tip + direction * 75, 80)], fill="black")
        for crossing in (50, 500, 950):
            draw.line((crossing, 25, crossing, 115), fill="black", width=2)
        boxes = vertical_segments(drawing_ink(image).T)
        self.assertEqual(len(boxes), 2, boxes)
        self.assertEqual(boxes[1][1] - boxes[0][3], 2, boxes)
        self.assertLessEqual(abs(boxes[0][3] - 500), 1, boxes)

    def test_angled_shaft_with_small_gap_still_connects_arrows(self):
        image = Image.new("RGB", (1000, 450), "white")
        draw = ImageDraw.Draw(image)
        angle = math.radians(17.1)
        along = (math.cos(angle), math.sin(angle))
        across = (-along[1], along[0])
        ends = [(150 + distance * along[0], 100 + distance * along[1])
                for distance in (0, 700)]
        draw.line(ends, fill="black", width=2)
        for index, (x, y) in enumerate(ends):
            direction = 1 if index == 0 else -1
            draw.polygon([(x, y)] + [
                (x + direction * 60 * along[0] + sign * 10 * across[0],
                 y + direction * 60 * along[1] + sign * 10 * across[1])
                for sign in (-1, 1)], fill="black")
            draw.line([(x + sign * 35 * across[0], y + sign * 35 * across[1])
                       for sign in (-1, 1)], fill="black", width=2)
        x = 150 + 220 * along[0]
        y = 100 + 220 * along[1]
        draw.ellipse((x - 2, y - 2, x + 2, y + 2), fill="white")
        boxes = detect_dimensions(image)
        matching = [box for box in boxes if all(contains(box, x, y) for x, y in ends)]
        self.assertEqual(len(matching), 1, boxes)
        left, top, right, bottom, rotation = matching[0]
        self.assertNotEqual(rotation, 0)
        self.assertLess(min(right - left, bottom - top), max(right - left, bottom - top) / 4)

    def test_short_arrow_segments_after_long_segment(self):
        image = Image.new("RGB", (120, 800), "white")
        draw = ImageDraw.Draw(image)
        draw.line((60, 30, 60, 760), fill="black", width=2)
        for tip, direction in ((40, 1), (540, -1), (540, 1),
                               (620, -1), (620, 1), (700, -1)):
            draw.polygon([(60, tip), (55, tip + direction * 16),
                          (65, tip + direction * 16)], fill="black")
            draw.line((35, tip, 85, tip), fill="black", width=2)
        boxes = detect_dimensions(image)
        self.assertEqual(len(boxes), 3, boxes)
        for first, last in ((40, 540), (540, 620), (620, 700)):
            self.assertTrue(any(contains(box, 60, first + 1) and contains(box, 60, last - 1)
                                for box in boxes), boxes)

    def test_thick_slash_marks_fit_inside_box(self):
        image = Image.new("RGB", (800, 120), "white")
        draw = ImageDraw.Draw(image)
        draw.line((20, 60, 780, 60), fill="black", width=3)
        for x in (70, 730):
            draw.line((x, 15, x, 105), fill="black", width=3)
            draw.line((x - 25, 85, x + 25, 35), fill="black", width=8)
        boxes = detect_dimensions(image)
        self.assertEqual(len(boxes), 1, boxes)
        for x in (70, 730):
            self.assertTrue(contains(boxes[0], x - 25, 85), boxes)
            self.assertTrue(contains(boxes[0], x + 25, 35), boxes)

    def test_thick_arrow_tip_uses_extension_line_center(self):
        image = Image.new("RGB", (600, 1100), "white")
        draw = ImageDraw.Draw(image)
        draw.line((300, 200, 300, 1099), fill="black", width=52)
        draw.polygon([(300, 200), (200, 950), (400, 950)], fill="black")
        draw.line((155, 200, 445, 200), fill="black", width=28)
        arrows = filled_arrows(drawing_ink(image), 300, 180, 1100, 52)
        self.assertEqual(len(arrows), 1, arrows)
        self.assertEqual(arrows[0][1], 1)
        self.assertLessEqual(abs(arrows[0][0] - 200), 3, arrows)

    def test_plain_line_is_not_a_dimension(self):
        image = Image.new("RGB", (240, 240), "white")
        ImageDraw.Draw(image).line((40, 40, 200, 200), fill="black", width=2)
        self.assertEqual(detect_dimensions(image), [])


if __name__ == "__main__":
    unittest.main()
