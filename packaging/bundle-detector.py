"""Build the frozen detector and copy the platform's OCR dependency closure."""
import argparse
import importlib.metadata
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def run(*args, **kwargs):
    return subprocess.check_output(list(map(str, args)), text=True, **kwargs)


def bundle_ocr(root, target):
    windows = sys.platform == "win32"
    executable = root / "bin" / ("tesseract.exe" if windows else "tesseract")
    target.mkdir(parents=True)
    shutil.copy2(executable, target / executable.name)
    library_dir = target if windows else target / "lib"
    library_dir.mkdir(exist_ok=True)
    queue, seen = [executable], set()
    environment = os.environ.copy()
    environment["PATH"] = str(root / "bin") + os.pathsep + environment.get("PATH", "")
    while queue:
        binary = queue.pop()
        if windows:
            output = run(root / "bin" / "objdump.exe", "-p", binary, env=environment)
            imports = re.findall(r"DLL Name:\s*(\S+)", output)
            dependencies = []
            for name in imports:
                path = root / "bin" / name
                if path.exists():
                    dependencies.append(path)
                elif not (name.lower().startswith(("api-ms-", "ext-ms-")) or
                          (Path(os.environ["SystemRoot"]) / "System32" / name).exists()):
                    raise RuntimeError(f"Missing OCR dependency: {name}")
        else:
            output = run("ldd", binary)
            if "not found" in output:
                raise RuntimeError(output)
            # Use the host's glibc and loader; ship the other transitive libraries.
            core = re.compile(r"^(?:libc|libm|libpthread|libdl|librt|libutil|libresolv|libanl)\.so")
            dependencies = [Path(path) for name, path in re.findall(r"(\S+)\s+=>\s+(/\S+)", output)
                            if not core.match(name)]
        for dependency in dependencies:
            key = dependency.name.lower() if windows else dependency.name
            if key in seen:
                continue
            seen.add(key)
            shutil.copy2(dependency, library_dir / dependency.name, follow_symlinks=True)
            queue.append(dependency)
    if not windows:
        subprocess.check_call(["patchelf", "--set-rpath", "$ORIGIN/lib", str(target / executable.name)])
        for library in library_dir.iterdir():
            subprocess.check_call(["patchelf", "--set-rpath", "$ORIGIN", str(library)])
    data = root / "share" / "tessdata" if windows else root / "share" / "tesseract-ocr" / "5" / "tessdata"
    (target / "tessdata").mkdir()
    shutil.copy2(data / "eng.traineddata", target / "tessdata" / "eng.traineddata")
    return [executable] + [library_dir / name for name in seen]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--ocr-root", type=Path, required=True)
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[1]
    build = repo / "build-detector"
    subprocess.check_call([sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--onedir",
                           "--name", "cvat-detector", "--distpath", str(build / "dist"),
                           "--workpath", str(build / "work"), "--specpath", str(build),
                           str(repo / "packaging" / "detector_runner.py")])
    destination = args.stage.resolve() / "detector"
    shutil.copytree(build / "dist" / "cvat-detector", destination)
    bundle_ocr(args.ocr_root.resolve(), destination / "ocr")
    notices = destination / "licenses"
    notices.mkdir()
    for distribution in importlib.metadata.distributions():
        if distribution.metadata["Name"].lower() not in {"numpy", "pillow", "pyinstaller", "pyinstaller-hooks-contrib"}:
            continue
        for file in distribution.files or []:
            if any(part.lower().startswith(("license", "copying", "notice")) for part in file.parts):
                source = Path(distribution.locate_file(file))
                if source.is_file():
                    target = notices / distribution.metadata["Name"] / str(file)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(source, target)
    if sys.platform == "win32":
        shutil.copytree(args.ocr_root / "share" / "licenses", notices / "msys2")
    else:
        # Include distro-provided copyright and license notices for OCR libraries.
        for directory in Path("/usr/share/doc").iterdir():
            if (directory / "copyright").is_file():
                target = notices / "linux" / directory.name
                target.mkdir(parents=True, exist_ok=True)
                shutil.copy2(directory / "copyright", target / "copyright")
    manifest = {"python": sys.version, "packages": {name: importlib.metadata.version(name)
                for name in ("numpy", "Pillow", "PyInstaller")},
                "ocr": run(args.ocr_root / "bin" / ("tesseract.exe" if sys.platform == "win32" else "tesseract"), "--version").splitlines()[0]}
    (destination / "runtime-versions.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
