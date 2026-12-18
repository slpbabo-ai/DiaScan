#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "${SCRIPT_DIR}"

./setup_env.sh

if [ ! -f /usr/x86_64-w64-mingw32/include/zlib.h ]; then
    sudo apt-get update -qq && sudo apt-get install -y -qq libz-mingw-w64-dev
fi

python3 generate_icon.py src/app.ico

# ---- 자동 버전 생성 ----
./generate_version.sh

OBJ_DIR="/var/tmp/winbuild/objs"
mkdir -p "${OBJ_DIR}"

echo "[make_exe] Compiling Win32 resources (icon + DPI manifest + OCR/ADB payload)..."
(cd src && x86_64-w64-mingw32-windres app.rc -O coff -o "${OBJ_DIR}/app_res.o")

echo "[make_exe] Compiling C++17 native Win32 application -> /home/user/DiaScan.exe ..."
OUT_EXE="/home/user/DiaScan.exe"

x86_64-w64-mingw32-g++-posix \
    -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type \
    -municode -mwindows -Wl,-s \
    -static -static-libgcc -static-libstdc++ \
    src/common.cpp \
    src/runtime_extractor.cpp \
    src/adb_scrcpy.cpp \
    src/image_proc.cpp \
    src/ocr_engine.cpp \
    src/gui_stage1.cpp \
    src/main.cpp \
    "${OBJ_DIR}/app_res.o" \
    -o "${OUT_EXE}" \
    -lgdiplus -lshlwapi -lcomctl32 -lcomdlg32 -luuid -lole32 -lgdi32 -luser32 -lshell32 -lwinhttp -lz

echo "[make_exe] Build complete!"
ls -lh "${OUT_EXE}"
echo "[make_exe] Imported DLLs check:"
x86_64-w64-mingw32-objdump -p "${OUT_EXE}" | grep "DLL Name:"
