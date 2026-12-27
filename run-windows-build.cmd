@echo off
setlocal
rem Keep the UCRT64 Qt and compiler runtimes together; do not load MINGW64 DLLs.
set "PATH=C:\msys64\ucrt64\bin;%SystemRoot%\System32;%SystemRoot%"
set "QT_PLUGIN_PATH="
set "QT_QPA_PLATFORM_PLUGIN_PATH="
if not defined CVAT_NATIVE_DETECTOR_PYTHON if exist "C:\msys64\ucrt64\bin\python.exe" set "CVAT_NATIVE_DETECTOR_PYTHON=C:\msys64\ucrt64\bin\python.exe"
if not exist "%~dp0build-windows\cvat-native.exe" (
    echo The Windows build was not found in build-windows.
    pause
    exit /b 1
)
start "" /D "%~dp0build-windows" "%~dp0build-windows\cvat-native.exe"
