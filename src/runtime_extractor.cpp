#include "runtime_extractor.h"
#include "resource.h"
#include <tlhelp32.h>
#include <zlib.h>
#include <cstring>
#include <algorithm>

namespace {

#pragma pack(push, 1)
struct ZipEocd {
    uint32_t sig;            // 0x06054b50
    uint16_t diskNum;
    uint16_t cdStartDisk;
    uint16_t diskEntries;
    uint16_t totalEntries;
    uint32_t cdSize;
    uint32_t cdOffset;
    uint16_t commentLen;
};

struct ZipCdHeader {
    uint32_t sig;            // 0x02014b50
    uint16_t verMade;
    uint16_t verNeed;
    uint16_t flags;
    uint16_t method;
    uint16_t modTime;
    uint16_t modDate;
    uint32_t crc32;
    uint32_t compSize;
    uint32_t uncompSize;
    uint16_t nameLen;
    uint16_t extraLen;
    uint16_t commentLen;
    uint16_t diskStart;
    uint16_t intAttr;
    uint32_t extAttr;
    uint32_t localHeaderOffset;
};

struct ZipLocalHeader {
    uint32_t sig;            // 0x04034b50
    uint16_t verNeed;
    uint16_t flags;
    uint16_t method;
    uint16_t modTime;
    uint16_t modDate;
    uint32_t crc32;
    uint32_t compSize;
    uint32_t uncompSize;
    uint16_t nameLen;
    uint16_t extraLen;
};
#pragma pack(pop)

bool CanWriteDir(const std::wstring& dir) {
    if (!EnsureDirRecursiveW(dir)) return false;
    std::wstring probe = dir + L"\\.__write_probe.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    DeleteFileW(probe.c_str());
    return true;
}

std::wstring ChooseRuntimeDir() {
    // 1. Prefer %PUBLIC%\DiaScan_Runtime_v2 (pure ASCII on Korean Windows 10/11, no UAC needed)
    wchar_t pubBuf[MAX_PATH * 2] = {0};
    DWORD n = GetEnvironmentVariableW(L"PUBLIC", pubBuf, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) {
        std::wstring cand = std::wstring(pubBuf, n) + L"\\DiaScan_Runtime_v2";
        if (CanWriteDir(cand)) return cand;
    }

    // 2. Fallback: C:\Users\Public\DiaScan_Runtime_v2 directly
    {
        std::wstring cand = L"C:\\Users\\Public\\DiaScan_Runtime_v2";
        if (CanWriteDir(cand)) return cand;
    }

    // 3. Fallback: %TEMP%\DiaScan_Runtime_v2
    wchar_t tmpBuf[MAX_PATH * 2] = {0};
    n = GetTempPathW(MAX_PATH * 2, tmpBuf);
    if (n > 0 && n < MAX_PATH * 2) {
        std::wstring base(tmpBuf, n);
        while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
        std::wstring cand = base + L"\\DiaScan_Runtime_v2";
        if (CanWriteDir(cand)) {
            wchar_t shortBuf[MAX_PATH * 2] = {0};
            DWORD sn = GetShortPathNameW(cand.c_str(), shortBuf, MAX_PATH * 2);
            if (sn > 0 && sn < MAX_PATH * 2) return std::wstring(shortBuf, sn);
            return cand;
        }
    }

    // 4. Last fallback: <exe_dir>\DiaScan_Runtime_v2
    std::wstring exeCand = GetExeDir() + L"\\DiaScan_Runtime_v2";
    EnsureDirRecursiveW(exeCand);
    return exeCand;
}

bool FileMatchesSizeAndCrc(const std::wstring& path, uint32_t expectedSize, uint32_t expectedCrc) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li = {};
    if (!GetFileSizeEx(hf, &li) || (uint64_t)li.QuadPart != (uint64_t)expectedSize) {
        CloseHandle(hf);
        return false;
    }
    // For small/medium executables & DLLs (< 16 MB), verify exact CRC32 too so corrupted files are always self-healed!
    if (expectedSize > 0 && expectedSize <= 16 * 1024 * 1024) {
        uLong crc = crc32(0L, Z_NULL, 0);
        uint8_t buf[65536];
        DWORD rem = expectedSize;
        while (rem > 0) {
            DWORD chunk = std::min<DWORD>(rem, sizeof(buf));
            DWORD rd = 0;
            if (!ReadFile(hf, buf, chunk, &rd, nullptr) || rd == 0) {
                CloseHandle(hf);
                return false;
            }
            crc = crc32(crc, buf, rd);
            rem -= rd;
        }
        CloseHandle(hf);
        return (uint32_t)crc == expectedCrc;
    }
    CloseHandle(hf);
    return true;
}

bool ExtractEntryToFile(
    const uint8_t* compData,
    uint32_t compSize,
    uint32_t uncompSize,
    uint16_t method,
    const std::wstring& destPath
) {
    size_t slash = destPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirRecursiveW(destPath.substr(0, slash));
    }

    HANDLE hf = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (GetFileAttributesExW(destPath.c_str(), GetFileExInfoStandard, &fad) &&
            !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            fad.nFileSizeLow == uncompSize) {
            return true;
        }
        return false;
    }

    if (method == 0) {
        if (compSize != uncompSize) { CloseHandle(hf); return false; }
        DWORD wr = 0;
        BOOL ok = (uncompSize == 0) ? TRUE : WriteFile(hf, compData, uncompSize, &wr, nullptr);
        CloseHandle(hf);
        return ok && wr == uncompSize;
    } else if (method == 8) {
        z_stream strm;
        std::memset(&strm, 0, sizeof(strm));
        strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(compData));
        strm.avail_in = compSize;
        if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) {
            CloseHandle(hf);
            return false;
        }
        std::vector<uint8_t> outChunk(256 * 1024);
        bool ok = true;
        uint64_t totalWritten = 0;
        int ret = Z_OK;
        while (ret != Z_STREAM_END) {
            strm.next_out = outChunk.data();
            strm.avail_out = (uInt)outChunk.size();
            ret = inflate(&strm, Z_NO_FLUSH);
            if (ret != Z_OK && ret != Z_STREAM_END) {
                ok = false;
                break;
            }
            size_t have = outChunk.size() - strm.avail_out;
            if (have > 0) {
                DWORD wr = 0;
                if (!WriteFile(hf, outChunk.data(), (DWORD)have, &wr, nullptr) || wr != have) {
                    ok = false;
                    break;
                }
                totalWritten += wr;
            }
            if (strm.avail_in == 0 && ret != Z_STREAM_END && have == 0) {
                ok = false;
                break;
            }
        }
        inflateEnd(&strm);
        CloseHandle(hf);
        return ok && (totalWritten == uncompSize);
    }

    CloseHandle(hf);
    return false;
}

std::wstring FindProcessImageByName(const wchar_t* targetExeLower) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";
    PROCESSENTRY32W pe;
    std::memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);
    std::wstring found;
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring exeName = pe.szExeFile;
            std::transform(exeName.begin(), exeName.end(), exeName.begin(), ::towlower);
            if (exeName == targetExeLower) {
                HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (hp) {
                    wchar_t fullBuf[MAX_PATH * 4] = {0};
                    DWORD sz = (DWORD)(sizeof(fullBuf) / sizeof(wchar_t));
                    if (QueryFullProcessImageNameW(hp, 0, fullBuf, &sz) && sz > 0) {
                        found.assign(fullBuf, sz);
                    }
                    CloseHandle(hp);
                }
                if (!found.empty()) break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

} // namespace

std::wstring GetBundledAdbPath(const std::wstring& runtimeDir) {
    return runtimeDir + L"\\adb\\adb.exe";
}

std::wstring GetBundledOcrDir(const std::wstring& runtimeDir) {
    return runtimeDir + L"\\ocr";
}

bool EnsureRuntimeExtracted(std::wstring& outRuntimeDir, std::string& errOut) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_RUNTIME_ZIP), (LPCWSTR)RT_RCDATA);
    if (!hRes) {
        errOut = "내장 OCR/ADB 리소스를 찾을 수 없습니다 (IDR_RUNTIME_ZIP).";
        return false;
    }
    DWORD resSize = SizeofResource(nullptr, hRes);
    HGLOBAL hGlob = LoadResource(nullptr, hRes);
    const uint8_t* zipBuf = hGlob ? static_cast<const uint8_t*>(LockResource(hGlob)) : nullptr;
    if (!zipBuf || resSize < sizeof(ZipEocd)) {
        errOut = "내장 리소스 데이터를 읽을 수 없습니다.";
        return false;
    }

    int64_t eocdPos = -1;
    int64_t minPos = std::max<int64_t>(0, (int64_t)resSize - 65557);
    for (int64_t p = (int64_t)resSize - (int64_t)sizeof(ZipEocd); p >= minPos; --p) {
        uint32_t sig = 0;
        std::memcpy(&sig, zipBuf + p, 4);
        if (sig == 0x06054b50u) {
            eocdPos = p;
            break;
        }
    }
    if (eocdPos < 0) {
        errOut = "내장 런타임 압축 헤더(EOCD)가 손상되었습니다.";
        return false;
    }

    ZipEocd eocd;
    std::memcpy(&eocd, zipBuf + eocdPos, sizeof(ZipEocd));
    if ((uint64_t)eocd.cdOffset + (uint64_t)eocd.cdSize > resSize) {
        errOut = "내장 런타임 디렉터리 오프셋 범위 오류입니다.";
        return false;
    }

    outRuntimeDir = ChooseRuntimeDir();
    if (!EnsureDirRecursiveW(outRuntimeDir)) {
        errOut = "런타임 추출 폴더를 생성할 수 없습니다.";
        return false;
    }

    size_t cdCur = eocd.cdOffset;
    size_t cdEnd = eocd.cdOffset + eocd.cdSize;
    for (uint16_t idx = 0; idx < eocd.totalEntries && cdCur + sizeof(ZipCdHeader) <= cdEnd; ++idx) {
        ZipCdHeader cd;
        std::memcpy(&cd, zipBuf + cdCur, sizeof(ZipCdHeader));
        if (cd.sig != 0x02014b50u) break;

        size_t nameOff = cdCur + sizeof(ZipCdHeader);
        if (nameOff + cd.nameLen > cdEnd) break;
        std::string relUtf8(reinterpret_cast<const char*>(zipBuf + nameOff), cd.nameLen);
        cdCur = nameOff + cd.nameLen + cd.extraLen + cd.commentLen;

        for (char& ch : relUtf8) {
            if (ch == '/') ch = '\\';
        }
        while (!relUtf8.empty() && (relUtf8.front() == '.' || relUtf8.front() == '\\')) {
            if (relUtf8.rfind(".\\", 0) == 0) relUtf8.erase(0, 2);
            else if (relUtf8.front() == '\\') relUtf8.erase(0, 1);
            else break;
        }
        if (relUtf8.empty()) continue;

        std::wstring dest = outRuntimeDir + L"\\" + Utf8ToWide(relUtf8);
        if (relUtf8.back() == '\\') {
            EnsureDirRecursiveW(dest);
            continue;
        }

        if (FileMatchesSizeAndCrc(dest, cd.uncompSize, cd.crc32)) {
            continue;
        }

        if ((uint64_t)cd.localHeaderOffset + sizeof(ZipLocalHeader) > resSize) {
            errOut = "압축 로컬 헤더 오프셋 오류: " + relUtf8;
            return false;
        }
        ZipLocalHeader lh;
        std::memcpy(&lh, zipBuf + cd.localHeaderOffset, sizeof(ZipLocalHeader));
        if (lh.sig != 0x04034b50u) {
            errOut = "압축 로컬 시그니처 오류: " + relUtf8;
            return false;
        }
        uint64_t dataOff = (uint64_t)cd.localHeaderOffset + sizeof(ZipLocalHeader) + lh.nameLen + lh.extraLen;
        if (dataOff + cd.compSize > resSize) {
            errOut = "압축 데이터 범위 초과: " + relUtf8;
            return false;
        }

        if (!ExtractEntryToFile(zipBuf + dataOff, cd.compSize, cd.uncompSize, cd.method, dest)) {
            errOut = "런타임 파일 추출 실패: " + relUtf8;
            return false;
        }
    }

    return true;
}

std::wstring ResolveBestAdbPath(
    const AppConfig& cfg,
    const std::wstring& runtimeDir,
    std::string& outSourceDesc
) {
    std::wstring bundledAdb = GetBundledAdbPath(runtimeDir);

    if (cfg.adb_mode == "custom" && !cfg.custom_adb_path.empty()) {
        std::wstring customW = Utf8ToWide(cfg.custom_adb_path);
        if (FileExistsW(customW)) {
            outSourceDesc = "직접 지정 경로 (" + cfg.custom_adb_path + ")";
            return customW;
        }
    }

    if (cfg.adb_mode == "bundled") {
        outSourceDesc = "프로그램 내장 adb.exe";
        return bundledAdb;
    }

    // Auto mode:
    // 1) Same folder as DiaScan.exe
    std::wstring localAdb = GetExeDir() + L"\\adb.exe";
    if (FileExistsW(localAdb)) {
        outSourceDesc = "실행파일 폴더 내 adb.exe";
        return localAdb;
    }

    // 2) Already-running adb.exe process (prevents killing scrcpy's ADB server!)
    std::wstring runningAdb = FindProcessImageByName(L"adb.exe");
    if (!runningAdb.empty() && FileExistsW(runningAdb)) {
        outSourceDesc = "실행중인 adb.exe 연동 (scrcpy 호환)";
        return runningAdb;
    }

    // 3) Already-running scrcpy.exe sibling adb.exe
    std::wstring runningScrcpy = FindProcessImageByName(L"scrcpy.exe");
    if (!runningScrcpy.empty()) {
        size_t pos = runningScrcpy.find_last_of(L"\\/");
        if (pos != std::wstring::npos) {
            std::wstring scrcpyAdb = runningScrcpy.substr(0, pos) + L"\\adb.exe";
            if (FileExistsW(scrcpyAdb)) {
                outSourceDesc = "scrcpy 폴더 내 adb.exe 자동 감지";
                return scrcpyAdb;
            }
        }
    }

    // 4) Bundled untouched official Google adb.exe
    outSourceDesc = "내장 공식 adb.exe";
    return bundledAdb;
}
