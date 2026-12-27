"""Focused tests for MEP tag filtering, independent of the OCR installation."""
import importlib.util
from pathlib import Path
import sys
import types
import unittest
from unittest import mock

sys.dont_write_bytecode = True

# The classification functions do not need image libraries. Use lightweight
# stubs when running these tests without the optional detector environment.
try:
    import numpy  # noqa: F401
except ImportError:
    sys.modules["numpy"] = types.ModuleType("numpy")
try:
    from PIL import Image, ImageOps  # noqa: F401
except ImportError:
    pil = types.ModuleType("PIL")
    pil.Image = types.ModuleType("Image")
    pil.ImageOps = types.ModuleType("ImageOps")
    sys.modules["PIL"] = pil

path = Path(__file__).resolve().parents[1] / "src" / "inference" / "detect_dimensions.py"
spec = importlib.util.spec_from_file_location("detect_dimensions", path)
detector = importlib.util.module_from_spec(spec)
spec.loader.exec_module(detector)


def word(text, x, y, width=25, height=10, confidence=85):
    return {"text": text, "box": [x, y, x + width, y + height], "confidence": confidence}


class MepTextTests(unittest.TestCase):
    def test_combines_headings_and_tags_excludes_enclosed_text_and_adds_padding(self):
        tags = [[10, 10, 50, 30], [110, 110, 150, 130]]
        headings = [[100, 65, 160, 100], [100, 65, 160, 135]]
        rectangles = [[100, 105, 160, 140]]
        boxes = detector.combine_mep_text(tags, headings, rectangles, (200, 200))
        self.assertEqual(boxes, [[7, 7, 53, 33], [95, 60, 165, 105]])

    def test_padding_stays_inside_image(self):
        self.assertEqual(detector.combine_mep_text([[0, 0, 20, 20]], [], [], (20, 20)), [[0, 0, 20, 20]])

    def test_letter_hole_does_not_reject_heading(self):
        boxes = detector.combine_mep_text([], [[974, 207, 1013, 230]],
                                          [[982, 208, 996, 229], [967, 239, 1063, 287]], (1112, 382))
        self.assertEqual(boxes, [[971, 204, 1016, 233]])

    def test_full_heading_is_not_discarded_after_partial_heading(self):
        partial = [40, 20, 130, 40]
        complete = [40, 20, 170, 40]
        for headings in ([partial, complete], [complete, partial]):
            with self.subTest(headings=headings):
                self.assertEqual(detector.combine_mep_text([], headings, [], (200, 100)),
                                 [[37, 17, 173, 43]])

    @unittest.skipUnless(hasattr(detector.np, "zeros"), "Requires NumPy")
    def test_open_right_label_frame_is_still_an_enclosure(self):
        ink = detector.np.zeros((80, 120), dtype=bool)
        ink[20, 10:70] = True
        ink[50, 10:70] = True
        ink[20:51, 10] = True
        frame = detector.mep_label_frame([20, 28, 60, 42], ink)
        self.assertIsNotNone(frame)
        self.assertEqual(detector.combine_mep_text([[20, 28, 60, 42]], [], [frame], (120, 80)), [])
        ink[50, :] = False
        self.assertIsNone(detector.mep_label_frame([20, 28, 60, 42], ink))

    def test_ocr_heading_recovers_text_above_open_frame(self):
        words = [word("STAIR", 208, 62, width=45, height=14),
                 word("1SA1-1", 210, 88, width=48, height=14)]
        self.assertEqual(detector.mep_heading_words(words, [[205, 82, 262, 110]]), [[208, 62, 253, 76]])
    def test_mixed_letters_numbers_and_separators(self):
        for text in ("LG1", "PB-2", "LK2", "A1", "AHU-12A", "1A", "A_2.3"):
            with self.subTest(text=text):
                self.assertTrue(detector.is_mep_tag(text))
        for text in ("A", "1", "AB", "123", "ABC-DEF", "12-34", "A-", "A 1"):
            with self.subTest(text=text):
                self.assertFalse(detector.is_mep_tag(text))

    def test_standalone_tags_and_low_confidence(self):
        words = [word("LG1", 0, 0), word("PB-2", 100, 0), word("LK2", 200, 0),
                 word("ROOM", 0, 60), word("123", 100, 60), word("XX1", 200, 60, confidence=10)]
        self.assertEqual(detector.mep_tag_boxes(words), [[0, 0, 25, 10], [100, 0, 125, 10], [200, 0, 225, 10]])

    def test_tag_in_paragraph_is_excluded(self):
        words = [word("CONNECT", 0, 0), word("TO", 30, 0), word("PB-2", 60, 0),
                 word("BEFORE", 0, 13), word("TESTING", 30, 13), word("SYSTEM", 60, 13),
                 word("LK2", 180, 50)]
        self.assertEqual(detector.mep_tag_boxes(words), [[180, 50, 205, 60]])

    def test_tag_on_neighboring_prose_line_is_excluded(self):
        words = [word("REMOVE", 0, 0), word("ALL", 30, 0), word("WIRING", 60, 0),
                 word("FROM", 0, 13), word("LG1", 30, 13)]
        self.assertEqual(detector.mep_tag_boxes(words), [])

    def test_tag_alone_between_two_prose_lines_is_excluded(self):
        words = [word("CONNECT", 0, 0), word("TO", 30, 0),
                 word("PB-2", 30, 13), word("BEFORE", 0, 26), word("TESTING", 30, 26)]
        self.assertEqual(detector.mep_tag_boxes(words), [])

    def test_ocr_coordinates_rescale_and_bad_rows_are_ignored(self):
        tsv = ("level\tleft\ttop\twidth\theight\tconf\ttext\n"
               "5\t20\t40\t31\t20\t90\tPB-2\n"
               "5\tbad\t0\t10\t10\t90\tA1\n"
               "5\t0\t0\t10\t10\t-1\tB2\n")
        self.assertEqual(detector.parse_mep_ocr(tsv, 2, (100, 100)), [[10, 20, 26, 30]])

    def test_detection_sends_image_to_tesseract_and_reads_boxes(self):
        class FakeImage:
            size = (2000, 2000)
            def convert(self, mode):
                self.asserted_mode = mode
                return self
            def save(self, stream, format):
                stream.write(b"png")

        output = b"level\tleft\ttop\twidth\theight\tconf\ttext\n5\t20\t40\t30\t20\t90\tLG1\n"
        with mock.patch.object(detector.shutil, "which", return_value="tesseract"), \
             mock.patch.object(detector, "mep_text_regions", return_value=(FakeImage(), FakeImage(), [])), \
             mock.patch.object(detector.ImageOps, "autocontrast", side_effect=lambda img: img, create=True), \
             mock.patch.object(detector.subprocess, "run", return_value=types.SimpleNamespace(stdout=output)) as run:
            self.assertEqual(detector.detect_mep_tags(FakeImage()), [[20, 40, 50, 60]])
        self.assertEqual(run.call_args.args[0], ["tesseract", "stdin", "stdout", "--psm", "11", "-l", "eng", "tsv"])
        self.assertEqual(run.call_args.kwargs["input"], b"png")

    @unittest.skipUnless(hasattr(detector.np, "asarray") and hasattr(detector.Image, "new")
                         and detector.shutil.which("tesseract"), "Requires image libraries and Tesseract")
    def test_real_ocr_of_tags_on_grid_with_paragraph(self):
        from PIL import ImageDraw, ImageFont
        fonts = [Path("C:/Windows/Fonts/arial.ttf"),
                 Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")]
        font_path = next((path for path in fonts if path.exists()), None)
        if font_path is None:
            self.skipTest("No test font installed")
        image = detector.Image.new("RGB", (1200, 500), "#ebebeb")
        draw = ImageDraw.Draw(image)
        for x in range(0, 1200, 60):
            draw.line((x, 0, x, 500), fill="#888888")
        for y in range(0, 500, 60):
            draw.line((0, y, 1200, y), fill="#888888")
        font = ImageFont.truetype(str(font_path), 40)
        for x, text in ((50, "LA2"), (350, "PB-1"), (700, "LK2")):
            draw.text((x, 45), text, fill="black", font=font)
        draw.text((50, 280), "CONNECT THE PB-2 PANEL BEFORE TESTING", fill="black", font=font)
        boxes = detector.detect_mep_tags(image)
        self.assertEqual(len(boxes), 3, boxes)
        self.assertTrue(all(box[3] < 120 for box in boxes), boxes)


if __name__ == "__main__":
    unittest.main()
