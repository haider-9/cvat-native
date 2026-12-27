# CVAT Native

CVAT Native is a Qt 6 Widgets client for an existing CVAT server. It is a
native desktop application for Linux and Windows, not a replacement CVAT
backend and not an embedded browser. The current implementation provides a modular API client, local
SQLite storage, recovery snapshots, bounded frame caching, annotation models,
and an annotation-focused dashboard and workspace.

The dashboard opens on a **Home** landing page with a local history of
recently opened projects, tasks and jobs. The workspace supports rectangle
annotation editing plus **multi-label area copy/paste**: enable the toolbar's
**Selection box** (**E**, mirrored by *Multi-label* in the job footer), drag a
rectangle fully around several labels, press **C**, then **V** to reproduce
them with their original classes, attributes and relative positions.
Ctrl+click or area-select several labels and use
**Bridge tools → Change class of selected labels** (Shift+L) to change only
their class. Double-click an object in the right sidebar (or navigate it with the arrow
keys), or double-click a class in the Labels list, to zoom the canvas tightly
around that annotation. Number hotkeys follow CVAT: **Ctrl+1…9** (and
**Ctrl+0** for the tenth class) relabels the selected object(s), or sets the
active drawing class when nothing is selected; **Alt+1…9 / Alt+0** adds a tag
of that class to the current frame. Use **Bind keys…** in the job footer to
assign any job label to any number; Ctrl and Alt have two independent sets of
ten bindings that persist across jobs and restarts. In the sidebar's **Labels**
list, Ctrl/Shift-click several classes and use **Hide**, **Show**, or **Show all**
to bulk-hide or reveal their objects and tags on every frame; hidden classes are
shown in italics with `(hidden)` and are excluded from selection and the object
list. The toolbar's **sidebar** button collapses the right panel, and the frame
slider previews the target page while it is dragged and navigates only on
release.

The sidebar's **Auto actions** card, directly under **Labels** (also in
**Settings**), can repeat the last annotation step: after each shape is created
it optionally dispatches **N** to return to rectangle drawing or **V** to start
placing the copied label again.
Each action has its own delay in milliseconds, so rapid drawing or pasting does
not require pressing the same key for every object.

The native UI is intentionally non-administrative: projects, tasks, and jobs
are fetched and browsed read-only; users open existing jobs, select existing
CVAT label classes, draw rectangle annotations, edit or delete selected
annotations, and save changes through CVAT's annotation API. Project/task/job/
label creation, mutation, deletion, and task upload controls are not part of the
application build. An export dialog source file contains annotation and dataset
export flows, but it is excluded from the CMake target and has no UI entry point;
dataset export is therefore not reachable in the application.

Saving is scoped to the open job, not the whole project: the client compares
the job's annotation document with the last synced copy and sends only the
changed objects as create, update, and delete patches. The document covers every
frame in that job, so a save can include work from frames other than the one
currently displayed.

## Auto Annotate

### Door detector suggestions

In a job, press **Ctrl+Shift+Y** (Auto Annotate) and choose **Door detector suggestions…**. Choose a compatible
rectangle label, select the whole frame or draw an area, then run detection.
The list shows confidence and thumbnails; dashed boxes on the canvas are
pending suggestions. Adjust confidence without rerunning the detector, then
accept or reject individual selected suggestions or all shown suggestions.
Accepted boxes use the normal undo and save workflow. Changing frames closes
the review session. The existing template-based Door option in Auto Annotate
remains available separately.

Cloud mode uses the Roboflow model `floor-plans-500-jbmh9/1` and requires a
Roboflow API key. Enter the key and press **Save**; use **Change** to replace or
remove it. The frame or crop is sent to Roboflow, and its service limits and
pricing apply. The key is stored using the app's credential store.

Local mode uses the CVAT Bridge extension's `detector_server/server.py` and a
separately trained YOLO weights file. Follow the extension's detector setup
instructions to install dependencies, train or obtain compatible weights, and
start `python server.py --weights <path-to-best.pt>`; the default address is
`http://localhost:9001`. Only localhost and 127.0.0.1 addresses are accepted
in local mode. The locally trained model can produce different results from
the Roboflow hosted model.

### Template-based auto annotation

Auto Annotate offers **Circle**, **Dimension Line**, **Rectangle**,
**Hexagon**, **Triangle**, **Oval**, **Type 1 Callout**, and **Type 2 Callout**.
Drag an area around the complete shapes. Circle uses Tag 5, and Rectangle
uses Tag 2 for closed rectangular borders, including divided boxes. Hexagon uses Tag 3, Triangle uses Tag 9, and Oval uses Tag 1.
Dimension Line adds one box between consecutive ticks or paired endpoint marks
on a vertical or horizontal line, including filled arrowheads and chains of solid dots. Callouts use their Type 1 or Type 2 label.
Type 1 boxes include the filled pointer, and Type 2 boxes enclose the divided
circle. The dialog shows the resolved CVAT label for the selected detector.
Detected boxes keep their original bounds. Check **Keep drawing after detection** to reuse the selected
class for another region, and press Esc to stop. Each region is one undo step.
Detection uses Pillow and NumPy locally. **Text** uses Tag 4 and looks for
bold headings above rectangles or floor-area values such as `1,836 SF`.
Include the full heading and the rectangle or area value below it. Floor-area
detection uses Tesseract OCR with English language data. For equipment labels
such as `LG1`, `PB-2`, and `LK2`, select **Text** and check **MEP sheet: detect
equipment tags**. Draw around the tags; they do not need a rectangle beneath
them. This mode also keeps normal headings above rectangles, skips text inside
compact label rectangles, and adds padding around the text boxes. It requires
Tesseract with English language data on PATH. Standalone tags must contain both
letters and numbers; likely paragraph text is excluded.
OCR and paragraph filtering are heuristic, so review the resulting boxes.
**Dimension Text** uses the Dimension Text class and looks for a
measurement above a horizontal line or beside a vertical line. Include the
measurement and its line. **Room Label** uses Tag 4, detects alphabetic room
labels with Tesseract OCR, and joins nearby lines such as `SCN PATIENT` and
`ROOM 1` into one box. Known room-related words help recover low-confidence
OCR; unfamiliar labels are still kept when recognized confidently. Room Label
also requires Tesseract OCR on PATH with the English language data installed.

GitHub release archives include a private detector runtime, NumPy, Pillow,
Tesseract and English OCR data. Extract the entire archive, including its
`detector/` directory. Detection works offline without Python, MSYS2 or OCR
installed separately. The Linux release targets Ubuntu 24.04 or a compatible
system; other distributions still need compatible system libraries.

For source builds, create a Python virtual environment. On Linux:

```sh
python3 -m venv ~/.local/share/cvat-native/detector
~/.local/share/cvat-native/detector/bin/python -m pip install pillow numpy
```

CVAT Native uses the bundled release helper when available, then checks for a
detector environment under its standard user data directory. Set
`CVAT_NATIVE_DETECTOR_PYTHON` to explicitly override the bundled helper with a
Python interpreter. Source builds also need Tesseract and English data on PATH.

On Windows, use `py -3 -m venv detector`, install the same packages using
`detector\Scripts\python.exe`, and set `CVAT_NATIVE_DETECTOR_PYTHON` to
that executable's full path before starting CVAT Native. The fallback is
`python3` on Linux or `python` on Windows.

## Current status

The project builds as C++20 with Qt 6.12 and CMake 4.5 on the target Arch
Linux workstation (CMake 4.4+ works). A Windows build recipe using MSYS2 UCRT64
is in `BUILD.md`. The source tree contains API modules for
authentication, users, projects, tasks, jobs, annotations, labels, media and
server information, plus the native annotation canvas, settings UI and the
recent-activity landing page.

The CTest suite covers result handling, API request behavior, annotation
serialization, geometry, local storage, frame caching and update version/asset
parsing. Network-facing tests require the local test server to finish before
their result can be assessed; see `BUILD.md`.

## Installation

### Linux

Install a C++20 compiler, CMake, Ninja, Qt 6 development packages, SQLite and
GoogleTest (GoogleTest is optional if you build without tests):

```sh
# Arch Linux
sudo pacman -S --needed base-devel cmake ninja qt6-base gtest sqlite desktop-file-utils

# Debian / Ubuntu
sudo apt install build-essential cmake ninja-build qt6-base-dev libgtest-dev libsqlite3-dev desktop-file-utils

# Fedora
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel gtest sqlite-devel desktop-file-utils
```

Qt 6.5 or newer with the Core, Gui, Widgets, Network, Sql and Concurrent
modules is required. Then clone, build, test and install into your user account:

```sh
git clone https://github.com/haider-9/cvat-native.git
cd cvat-native
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
  -DCVATNATIVE_BUILD_TESTS=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
cmake --install build
```

Make sure `~/.local/bin` is on your `PATH`; add this to your shell profile if
it is not:

```sh
export PATH="$HOME/.local/bin:$PATH"
```

Refresh desktop launcher caches, then launch **CVAT Native** from your app
menu or run `~/.local/bin/cvat-native` directly:

```sh
update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
kbuildsycoca6 2>/dev/null || true
```

The installed `.desktop` entry is generated with the configured install
prefix, so its `Exec=` line points at the binary you just installed. For a
system-wide install, configure with `-DCMAKE_INSTALL_PREFIX=/usr/local` and run
`sudo cmake --install build`; the launcher, icon and binary are then installed
under `/usr/local`.

If GoogleTest is not available, configure with
`-DCVATNATIVE_BUILD_TESTS=OFF` to build the application without the test suite.

### Windows

Use the MSYS2 **UCRT64** terminal. Do not mix packages from MSYS, MINGW64,
CLANG64 or a separate Qt installation.

Install MSYS2 from [msys2.org](https://www.msys2.org/) (default
`C:\msys64`), open **MSYS2 UCRT64**, and update it:

```bash
pacman -Syu
```

If the terminal asks to close, reopen **MSYS2 UCRT64** and repeat the update
until it completes. Then install the toolchain and dependencies:

```bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-gtest \
  mingw-w64-ucrt-x86_64-pkgconf
```

Configure, build and test from the repository checkout:

```bash
git clone https://github.com/haider-9/cvat-native.git
cd cvat-native
cmake -S . -B build-windows -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCVATNATIVE_BUILD_TESTS=ON
cmake --build build-windows
ctest --test-dir build-windows --output-on-failure
```

Run the app from the same UCRT64 shell:

```bash
./build-windows/cvat-native.exe
```

To copy the executable to a prefix of your choosing:

```bash
cmake --install build-windows --prefix "$HOME/.local"
```

On Windows the install rule places `cvat-native.exe` at the root of the
prefix. It does **not** create a self-contained installer. For a portable
distribution, bundle Qt's Windows platform and SQL plugins together with the
required Qt and MinGW runtime DLLs (for example with `windeployqt`) and test
the result on a clean machine. Saved CVAT tokens use Windows Credential
Manager; if it is unavailable, the application warns that its fallback token
file is unencrypted.

Use a distinct `build-windows` directory; CMake build directories are tied to
their compiler and platform and cannot be shared with Linux builds. The
sanitizer option is not supported by MSVC and is left disabled in the
documented MinGW-w64 build.

## Automatic updates

Pushing a version tag (for example `git tag v0.2.0 && git push origin v0.2.0`)
runs `.github/workflows/release.yml`. It builds on Linux and Windows,
bundles the Qt runtime with `windeployqt` (Windows) or by copying Qt libraries
and plugins (Linux), and attaches `cvat-native-<tag>-linux-x86_64.zip` and
`cvat-native-<tag>-windows-x86_64.zip` to the GitHub Release. Both archives also
include a frozen detector helper and its OCR dependencies. The workflow tests
each archive after extraction into a different directory with host tools removed
from PATH, including real English OCR and the application's detector protocol.
Publishing waits until both platforms pass. Package versions and bundled license
notices are recorded inside `detector/`. Updates replace this directory together
with the application, so users do not need to repeat dependency installation.

The application uses `QNetworkAccessManager` to check
`https://api.github.com/repos/haider-9/cvat-native/releases/latest` on startup
and when you choose **Help → Check for Updates…**. A startup check only writes a
status-bar notice; the manual check offers **Update Now**, **Skip this version**
and **Later**. The selected platform ZIP is downloaded to the system temp
folder, then a detached helper takes over:

- Linux: `bin/cvat-native-updater.sh`
- Windows: `updater.ps1` beside `cvat-native.exe`

The helper waits for the application to exit, extracts the new archive over the
existing installation and restarts it. Unsaved job changes are kept as recovery
snapshots. The update target is the parent of `bin/` on Linux (so `~/.local`
and extracted release archives update in place) or the executable's folder on
Windows; set `updates/installDirectory` in the settings INI to override it.
Updating a system-wide prefix requires administrator rights, so a per-user
install is recommended.

For a Linux release ZIP, extract it over `~/.local` with
`unzip cvat-native-*-linux-x86_64.zip -d ~/.local`, keep `~/.local/bin` on
`PATH`, and refresh the desktop database as described above. On Windows, extract
the ZIP into a folder you can write to and run `cvat-native.exe` from there.

## Documents

- `ARCHITECTURE.md` describes the module boundaries and data flow.
- `API_REFERENCE.md` records the verified CVAT contract and native mapping.
- `CVAT_BRIDGE_INVENTORY.md` classifies every reusable bridge component.
- `BUILD.md` contains Arch Linux and Windows setup and validation commands.
- `ROADMAP.md` separates implemented work from the next buildable milestones.

## Scope

The client connects to a CVAT deployment configured by the user. It does not
start or modify CVAT services. The checked-out CVAT repository used during the
initial audit is documented in `API_REFERENCE.md`; endpoint behavior must be
rechecked against the server's generated schema when upgrading CVAT.
