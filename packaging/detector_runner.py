"""Frozen release helper: private Python packages and OCR, no host setup needed."""
import base64
import csv
import io
import json
import os
import math
from pathlib import Path
import subprocess
import re
import shutil
import sys
import time

# Explicit imports let PyInstaller discover packages used by the embedded scripts.
import numpy
from PIL import Image, ImageFont, ImageDraw, ImageOps, ImageFilter  # noqa: F401


def main():
    root = Path(sys.executable).resolve().parent if getattr(sys, "frozen", False) else Path(__file__).resolve().parent
    ocr = root / "ocr"
    os.environ["PATH"] = str(ocr) + os.pathsep + os.environ.get("PATH", "")
    os.environ["TESSDATA_PREFIX"] = str(ocr / "tessdata")
    if sys.platform != "win32":
        os.environ["LD_LIBRARY_PATH"] = str(ocr / "lib") + os.pathsep + os.environ.get("LD_LIBRARY_PATH_ORIG", "")
    if sys.argv[1:] == ["--self-test"]:
        image = Image.new("RGB", (400, 100), "white")
        ImageDraw.Draw(image).text((20, 20), "TEST123", fill="black", font=ImageFont.load_default(size=36))
        png = io.BytesIO()
        image.save(png, format="PNG")
        result = subprocess.run([str(ocr / ("tesseract.exe" if sys.platform == "win32" else "tesseract")),
                                 "stdin", "stdout", "-l", "eng", "--psm", "7"],
                                input=png.getvalue(), capture_output=True, check=True, timeout=30)
        if "TEST123" not in result.stdout.decode("utf-8", errors="replace").upper():
            raise RuntimeError("Bundled OCR failed its recognition test: " + repr(result.stdout))
        print("Bundled Python, NumPy, Pillow and English OCR passed")
        return
    # Read the whole request once: on Windows a second read from the pipe after
    # readline() can lose or corrupt the binary PNG payload.
    request = sys.stdin.buffer.read()
    header, separator, payload = request.partition(b"\n")
    if not separator:
        raise RuntimeError("Missing detector request header")
    metadata = json.loads(header)
    sys.argv = ["detector"] + metadata["args"]
    sys.stdin = io.TextIOWrapper(io.BytesIO(payload), encoding="utf-8", errors="replace", newline="")
    exec(compile(base64.b64decode(metadata["script"]), "<detector>", "exec"), {"__name__": "__main__"})


if __name__ == "__main__":
    main()
