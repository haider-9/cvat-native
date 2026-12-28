"""Exercise a relocated release ZIP with no host Python/OCR on PATH."""
import base64
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile
from PIL import Image


def main():
    with tempfile.TemporaryDirectory(prefix="cvat release check ") as temporary:
        root = Path(temporary)
        with zipfile.ZipFile(sys.argv[1]) as archive:
            archive.extractall(root)
            if sys.platform != "win32":
                for info in archive.infolist():
                    mode = (info.external_attr >> 16) & 0o777
                    if mode:
                        (root / info.filename).chmod(mode)
        helper = root / "detector" / ("cvat-detector.exe" if sys.platform == "win32" else "cvat-detector")
        environment = os.environ.copy()
        # Git Bash on Windows runners may expose SYSTEMROOT (or omit it) instead
        # of SystemRoot; fall back to the standard Windows directory.
        system_root = (environment.get("SystemRoot")
                       or environment.get("SYSTEMROOT")
                       or r"C:\Windows")
        environment["PATH"] = str(Path(system_root) / "System32") if sys.platform == "win32" else "/nonexistent"
        for name in ("PYTHONHOME", "PYTHONPATH", "TESSDATA_PREFIX", "LD_LIBRARY_PATH", "LD_LIBRARY_PATH_ORIG"):
            environment.pop(name, None)
        subprocess.run([str(helper), "--self-test"], env=environment, cwd=root, check=True, timeout=60)
        script = b"import sys,json,numpy; from PIL import Image; print(json.dumps(list(Image.open(sys.stdin.buffer).size)))"
        png = io.BytesIO()
        Image.new("RGB", (37, 19), "white").save(png, format="PNG")
        metadata = json.dumps({"script": base64.b64encode(script).decode(), "args": []}).encode() + b"\n"
        def run_helper(data, timeout):
            result = subprocess.run([str(helper)], input=data, env=environment, cwd=root,
                                    capture_output=True, timeout=timeout)
            if result.returncode != 0:
                raise RuntimeError(
                    f"Detector helper failed (exit {result.returncode}):\n"
                    f"stdout: {result.stdout.decode('utf-8', 'replace')}\n"
                    f"stderr: {result.stderr.decode('utf-8', 'replace')}")
            return result

        result = run_helper(metadata + png.getvalue(), 60)
        assert json.loads(result.stdout) == [37, 19], result.stdout
        # Also launch the actual detector script used by the application.
        script = (Path(__file__).resolve().parents[1] / "src/inference/detect_dimensions.py").read_bytes()
        metadata = json.dumps({"script": base64.b64encode(script).decode(), "args": ["mep-text"]}).encode() + b"\n"
        result = run_helper(metadata + png.getvalue(), 120)
        assert json.loads(result.stdout) == [], result.stdout
        print("Relocated archive detector, OCR and application protocol passed without host tools")


if __name__ == "__main__":
    main()
