#!/usr/bin/env bash
set -euo pipefail

CACHE_ROOT="/var/tmp/winbuild"
PAYLOAD_ZIP="${CACHE_ROOT}/diascan_payload_v2.zip"

if ! command -v x86_64-w64-mingw32-g++-posix >/dev/null 2>&1; then
    echo "[setup_env] Installing MinGW-w64 cross-compiler & archive tools..."
    sudo apt-get update -qq
    sudo apt-get install -y -qq g++-mingw-w64-x86-64 binutils-mingw-w64-x86-64 libz-mingw-w64-dev p7zip-full unzip zip python3-pil
fi

if [ -f "${PAYLOAD_ZIP}" ]; then
    echo "[setup_env] Reusing verified runtime payload: ${PAYLOAD_ZIP}"
    exit 0
fi

sudo mkdir -p "${CACHE_ROOT}" && sudo chown -R "$(id -u):$(id -g)" "${CACHE_ROOT}"
SRC_DIR="${CACHE_ROOT}/win_bundle_src"
mkdir -p "${SRC_DIR}/tess_raw" "${SRC_DIR}/pt_raw"

if [ ! -f "${SRC_DIR}/tesseract-setup.exe" ]; then
    curl -sL -o "${SRC_DIR}/tesseract-setup.exe" "https://github.com/UB-Mannheim/tesseract/releases/download/v5.4.0.20240606/tesseract-ocr-w64-setup-5.4.0.20240606.exe"
fi
if [ ! -f "${SRC_DIR}/eng.traineddata" ]; then
    curl -sL -o "${SRC_DIR}/eng.traineddata" "https://github.com/tesseract-ocr/tessdata_best/raw/main/eng.traineddata"
fi
if [ ! -f "${SRC_DIR}/platform-tools-win.zip" ]; then
    curl -sL -o "${SRC_DIR}/platform-tools-win.zip" "https://dl.google.com/android/repository/platform-tools-latest-windows.zip"
fi

if [ ! -f "${SRC_DIR}/tess_raw/libtesseract-5.dll" ]; then
    7z x -y "${SRC_DIR}/tesseract-setup.exe" -o"${SRC_DIR}/tess_raw" >/dev/null
fi
if [ ! -f "${SRC_DIR}/pt_raw/platform-tools/adb.exe" ]; then
    unzip -q -o "${SRC_DIR}/platform-tools-win.zip" -d "${SRC_DIR}/pt_raw"
fi

STAGE_DIR="${CACHE_ROOT}/diascan_stage_v2"
rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}/adb" "${STAGE_DIR}/ocr/tessdata"

python3 - << 'PYEOF'
import os, subprocess, shutil

tess_dir  = "/var/tmp/winbuild/win_bundle_src/tess_raw"
pt_dir    = "/var/tmp/winbuild/win_bundle_src/pt_raw/platform-tools"
stage_dir = "/var/tmp/winbuild/diascan_stage_v2"
adb_out   = os.path.join(stage_dir, "adb")
ocr_out   = os.path.join(stage_dir, "ocr")

# 1. Copy official Google adb files 100% UNTOUCHED (never run strip on 32-bit MSVC signed binaries!)
for f in ["adb.exe", "AdbWinApi.dll", "AdbWinUsbApi.dll"]:
    shutil.copy2(os.path.join(pt_dir, f), os.path.join(adb_out, f))

# 2. Trace exact x64 MinGW DLL dependencies of libtesseract-5.dll + tesseract.exe
file_map = {f.lower(): os.path.join(tess_dir, f) for f in os.listdir(tess_dir) if os.path.isfile(os.path.join(tess_dir, f))}

def get_dlls(pe_path):
    out = subprocess.check_output(["x86_64-w64-mingw32-objdump", "-p", pe_path], text=True, errors="ignore")
    return [line.split("DLL Name:")[1].strip() for line in out.splitlines() if "DLL Name:" in line]

needed, queue, visited = set(), ["tesseract.exe", "libtesseract-5.dll"], set()
while queue:
    cur = queue.pop(0)
    cl = cur.lower()
    if cl in visited:
        continue
    visited.add(cl)
    if cl in file_map:
        needed.add(file_map[cl])
        for d in get_dlls(file_map[cl]):
            if d.lower() not in visited and d.lower() in file_map:
                queue.append(d)

for p in sorted(needed):
    shutil.copy2(p, os.path.join(ocr_out, os.path.basename(p)))

# Strip ONLY 64-bit MinGW DWARF debug info from libtesseract-5.dll and tesseract.exe
subprocess.check_call([
    "x86_64-w64-mingw32-strip", "--strip-debug",
    os.path.join(ocr_out, "libtesseract-5.dll"),
    os.path.join(ocr_out, "tesseract.exe")
])

# 3. Copy eng traineddata (numeric diamond OCR)
shutil.copy2("/var/tmp/winbuild/win_bundle_src/eng.traineddata", os.path.join(ocr_out, "tessdata", "eng.traineddata"))
PYEOF

# Automated PE & .reloc validation gate on EVERY bundled .exe and .dll
python3 - << 'PYEOF'
import struct, os, sys

def verify_pe(path):
    data = open(path, "rb").read()
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    sig, mach, nsec, _, _, _, opt_sz, chars = struct.unpack_from("<4sHHIIIHH", data, pe_off)
    assert sig == b"PE\x00\x00", f"Bad PE sig in {path}"
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (96 if magic == 0x10b else 112)
    reloc_rva, reloc_sz = struct.unpack_from("<II", data, dd_off + 5*8)
    sec_off = opt_off + opt_sz
    reloc_sec = None
    for i in range(nsec):
        name, vsz, rva, rawsz, rawptr = struct.unpack_from("<8sIIII", data, sec_off + i*40)
        if reloc_rva > 0 and rva <= reloc_rva < rva + max(vsz, rawsz):
            reloc_sec = (rva, vsz, rawptr, rawsz)
    if reloc_rva > 0 and reloc_sz > 0:
        assert reloc_sec is not None, f"Missing reloc section in {path}"
        srva, svsz, srawptr, srawsz = reloc_sec
        off = srawptr + (reloc_rva - srva)
        end = off + reloc_sz
        pos = off
        while pos + 8 <= end:
            page_rva, blk_sz = struct.unpack_from("<II", data, pos)
            if blk_sz < 8 or pos + blk_sz > end:
                raise RuntimeError(f"Corrupt .reloc block in {path} at +{hex(pos-off)}")
            pos += blk_sz
        if pos != end:
            raise RuntimeError(f".reloc size mismatch in {path}")

count = 0
for root, _, files in os.walk("/var/tmp/winbuild/diascan_stage_v2"):
    for f in files:
        if f.lower().endswith((".exe", ".dll")):
            verify_pe(os.path.join(root, f))
            count += 1
print(f"[setup_env] Verified PE & ASLR .reloc integrity of all {count} binaries (100% clean).")
PYEOF

(cd "${STAGE_DIR}" && zip -9 -r -q "${PAYLOAD_ZIP}" .)
echo "[setup_env] Payload ready: $(ls -lh "${PAYLOAD_ZIP}")"
