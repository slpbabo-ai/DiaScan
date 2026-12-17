#include "adb_scrcpy.h"
#include <sstream>
#include <algorithm>
#include <cstring>

namespace {

bool RunProcessCapture(
    const std::wstring& exePath,
    const std::wstring& args,
    DWORD timeoutMs,
    std::vector<uint8_t>& stdOutBytes,
    std::string& stdErrUtf8,
    DWORD& exitCodeOut,
    std::string& errOut
) {
    stdOutBytes.clear();
    stdErrUtf8.clear();
    exitCodeOut = 0;

    if (!FileExistsW(exePath)) {
        errOut = "adb.exe 파일을 찾을 수 없습니다: " + WideToUtf8(exePath);
        return false;
    }

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        errOut = "출력 파이프 생성에 실패했습니다.";
        return false;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&errRead, &errWrite, &sa, 0)) {
        CloseHandle(outRead);
        CloseHandle(outWrite);
        errOut = "에러 파이프 생성에 실패했습니다.";
        return false;
    }
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulIn = CreateFileW(
        L"NUL",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    si.hStdInput = (nulIn != INVALID_HANDLE_VALUE) ? nulIn : nullptr;

    PROCESS_INFORMATION pi = {};
    std::wstring cmdLine = L"\"" + exePath + L"\" " + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    std::wstring workDir = exePath;
    size_t pos = workDir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) workDir = workDir.substr(0, pos);

    BOOL ok = CreateProcessW(
        exePath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi
    );

    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (nulIn != INVALID_HANDLE_VALUE) CloseHandle(nulIn);

    if (!ok) {
        CloseHandle(outRead);
        CloseHandle(errRead);
        errOut = "adb.exe 실행에 실패했습니다 (오류 코드: " + std::to_string(GetLastError()) + ").";
        return false;
    }

    std::vector<uint8_t> errBytes;
    uint8_t chunk[32768];
    ULONGLONG startTick = GetTickCount64();
    bool timedOut = false;

    auto drainPipe = [&](HANDLE hPipe, std::vector<uint8_t>& dest) {
        DWORD avail = 0;
        while (PeekNamedPipe(hPipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD toRead = std::min<DWORD>(avail, sizeof(chunk));
            DWORD rd = 0;
            if (!ReadFile(hPipe, chunk, toRead, &rd, nullptr) || rd == 0) break;
            dest.insert(dest.end(), chunk, chunk + rd);
        }
    };

    for (;;) {
        drainPipe(outRead, stdOutBytes);
        drainPipe(errRead, errBytes);

        DWORD waitRes = WaitForSingleObject(pi.hProcess, 12);
        if (waitRes == WAIT_OBJECT_0) {
            drainPipe(outRead, stdOutBytes);
            drainPipe(errRead, errBytes);
            break;
        }
        if (GetTickCount64() - startTick > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 500);
            timedOut = true;
            break;
        }
    }

    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(outRead);
    CloseHandle(errRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    stdErrUtf8.assign(reinterpret_cast<const char*>(errBytes.data()), errBytes.size());
    stdErrUtf8 = TrimUtf8(stdErrUtf8);

    if (timedOut) {
        errOut = "adb 응답 시간이 초과되었습니다 (케이블 연결 또는 기기 상태 확인).";
        return false;
    }
    return true;
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return s;
}

bool IsSerialCharW(wchar_t c) {
    return (c >= L'a' && c <= L'z') ||
           (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') ||
           c == L'.' || c == L':' || c == L'_' || c == L'-';
}

bool ContainsBoundedTokenI(const std::string& haystackUtf8, const std::string& tokenUtf8) {
    if (haystackUtf8.empty() || tokenUtf8.empty()) return false;
    std::wstring hay = Utf8ToWide(haystackUtf8);
    std::wstring tok = Utf8ToWide(tokenUtf8);
    std::transform(hay.begin(), hay.end(), hay.begin(), ::towlower);
    std::transform(tok.begin(), tok.end(), tok.begin(), ::towlower);

    size_t pos = 0;
    while ((pos = hay.find(tok, pos)) != std::wstring::npos) {
        bool leftOk  = (pos == 0) || !IsSerialCharW(hay[pos - 1]);
        size_t end   = pos + tok.size();
        bool rightOk = (end >= hay.size()) || !IsSerialCharW(hay[end]);
        if (leftOk && rightOk) return true;
        pos += 1;
    }
    return false;
}

bool ContainsSubstrI(const std::string& haystackUtf8, const std::string& subUtf8) {
    if (haystackUtf8.empty() || subUtf8.empty()) return false;
    std::wstring hay = Utf8ToWide(haystackUtf8);
    std::wstring sub = Utf8ToWide(subUtf8);
    std::transform(hay.begin(), hay.end(), hay.begin(), ::towlower);
    std::transform(sub.begin(), sub.end(), sub.begin(), ::towlower);
    return hay.find(sub) != std::wstring::npos;
}

// Safely query process image basename and (only for scrcpy) command line via NtQueryInformationProcess(60)
void QueryProcessExeAndScrcpyCmdLine(DWORD pid, std::string& outExeBase, std::string& outCmdLine) {
    outExeBase.clear();
    outCmdLine.clear();
    if (pid == 0) return;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return;

    wchar_t imgBuf[MAX_PATH * 2] = {0};
    DWORD imgLen = (DWORD)(sizeof(imgBuf) / sizeof(wchar_t));
    if (QueryFullProcessImageNameW(hProc, 0, imgBuf, &imgLen) && imgLen > 0) {
        std::wstring full(imgBuf, imgLen);
        size_t sl = full.find_last_of(L"\\/");
        std::wstring base = (sl == std::wstring::npos) ? full : full.substr(sl + 1);
        outExeBase = WideToUtf8(base);
    }

    std::string lowExe = ToLowerAscii(outExeBase);
    if (lowExe.find("scrcpy") != std::string::npos) {
        struct NtUnicodeStr {
            USHORT Length;
            USHORT MaximumLength;
            PWSTR  Buffer;
        };
        using NtQueryInfoProcFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
        static NtQueryInfoProcFn fnNtQuery = reinterpret_cast<NtQueryInfoProcFn>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")
        );
        if (fnNtQuery) {
            // ProcessCommandLineInformation = 60 (Windows 8.1 / 10 / 11)
            ULONG needed = 0;
            fnNtQuery(hProc, 60, nullptr, 0, &needed);
            if (needed > sizeof(NtUnicodeStr) && needed <= 65536) {
                std::vector<uint8_t> buf(needed + 8, 0);
                ULONG retLen = 0;
                LONG st = fnNtQuery(hProc, 60, buf.data(), needed, &retLen);
                if (st >= 0) {
                    const auto* us = reinterpret_cast<const NtUnicodeStr*>(buf.data());
                    if (us->Buffer && us->Length > 0 && us->Length <= needed) {
                        std::wstring wcmd(us->Buffer, us->Length / sizeof(wchar_t));
                        outCmdLine = WideToUtf8(wcmd);
                    }
                }
            }
        }
    }

    CloseHandle(hProc);
}

} // namespace

bool ListAdbDevices(
    const std::wstring& adbExePath,
    std::vector<AdbDeviceInfo>& outDevices,
    std::string& errOut
) {
    outDevices.clear();
    std::vector<uint8_t> outBytes;
    std::string errText;
    DWORD exitCode = 0;
    if (!RunProcessCapture(adbExePath, L"devices -l", 8000, outBytes, errText, exitCode, errOut)) {
        return false;
    }
    std::string text(reinterpret_cast<const char*>(outBytes.data()), outBytes.size());
    if (exitCode != 0 && text.empty()) {
        // Fallback to plain `devices` if a custom adb wrapper dislikes `-l`
        if (!RunProcessCapture(adbExePath, L"devices", 8000, outBytes, errText, exitCode, errOut)) {
            return false;
        }
        text.assign(reinterpret_cast<const char*>(outBytes.data()), outBytes.size());
        if (exitCode != 0 && text.empty()) {
            errOut = errText.empty() ? "adb devices 실행 오류" : errText;
            return false;
        }
    }

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        line = TrimUtf8(line);
        if (line.empty()) continue;
        if (line.rfind("List of devices", 0) == 0) continue;
        if (line.front() == '*') continue; // "* daemon started successfully"

        std::istringstream ls(line);
        std::string serial, state;
        if (!(ls >> serial >> state)) continue;

        AdbDeviceInfo info;
        info.serial = serial;
        info.state = state;

        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0 && tok.size() > 6) {
                std::string m = tok.substr(6);
                for (char& c : m) {
                    if (c == '_') c = '-';
                }
                info.model = m;
            } else if (tok.rfind("transport_id:", 0) == 0 && tok.size() > 13) {
                info.transport_id = tok.substr(13);
            } else if (info.model.empty() && tok.rfind("device:", 0) == 0 && tok.size() > 7) {
                info.model = tok.substr(7);
            }
        }
        outDevices.push_back(std::move(info));
    }
    return true;
}

bool CaptureScreenPngViaAdb(
    const std::wstring& adbExePath,
    const std::string& serial,
    std::vector<uint8_t>& outPngBytes,
    bool& outCaptureBlocked,
    std::string& errOut
) {
    outPngBytes.clear();
    outCaptureBlocked = false;

    std::string cleanSerial = TrimUtf8(serial);
    if (cleanSerial.empty()) {
        errOut = "캡처할 ADB 기기 시리얼을 입력하거나 선택해 주세요.";
        return false;
    }
    // Reject shell metacharacters in serial for strict safety
    for (char c : cleanSerial) {
        if (c == '"' || c == '&' || c == '|' || c == ';' || c == '<' || c == '>') {
            errOut = "유효하지 않은 시리얼 문자입니다.";
            return false;
        }
    }

    // Strictly read-only screen capture: NO touch/input commands ever sent
    std::wstring args = L"-s \"" + Utf8ToWide(cleanSerial) + L"\" exec-out screencap -p";
    std::string stdErr;
    DWORD exitCode = 0;
    if (!RunProcessCapture(adbExePath, args, 12000, outPngBytes, stdErr, exitCode, errOut)) {
        return false;
    }

    static const uint8_t kPngMagic[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
    static const uint8_t kPngCrlf[9]  = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0D, 0x0A, 0x1A, 0x0D };

    if (outPngBytes.size() >= 10 && std::memcmp(outPngBytes.data(), kPngCrlf, 9) == 0) {
        std::vector<uint8_t> fixed;
        fixed.reserve(outPngBytes.size());
        for (size_t i = 0; i < outPngBytes.size(); ++i) {
            if (outPngBytes[i] == 0x0D && i + 1 < outPngBytes.size() && outPngBytes[i + 1] == 0x0A) {
                continue;
            }
            fixed.push_back(outPngBytes[i]);
        }
        outPngBytes.swap(fixed);
    }

    if (outPngBytes.size() < 64 || std::memcmp(outPngBytes.data(), kPngMagic, 8) != 0) {
        std::string outAsText;
        if (!outPngBytes.empty() && outPngBytes.size() < 512) {
            outAsText.assign(reinterpret_cast<const char*>(outPngBytes.data()), outPngBytes.size());
            outAsText = TrimUtf8(outAsText);
        }
        std::string combined = stdErr.empty() ? outAsText : stdErr;
        std::string low = ToLowerAscii(combined);

        if (low.find("unauthorized") != std::string::npos) {
            errOut = "폰에서 'USB 디버깅 허용' 팝업을 승인해 주세요 (unauthorized).";
            return false;
        }
        if (low.find("not found") != std::string::npos || low.find("offline") != std::string::npos) {
            errOut = "해당 시리얼(" + cleanSerial + ")의 기기가 연결되어 있지 않거나 오프라인입니다.";
            return false;
        }
        if (outPngBytes.empty() || low.find("failed") != std::string::npos || low.find("status:") != std::string::npos) {
            outCaptureBlocked = true;
            errOut = "게임 보안 정책(FLAG_SECURE) 등으로 인해 화면 캡처가 차단되었습니다.";
            return false;
        }
        errOut = combined.empty() ? "화면 캡처 데이터가 올바른 PNG 이미지가 아닙니다." : ("캡처 오류: " + combined);
        return false;
    }

    return true;
}

namespace {
struct EnumWinCtx {
    DWORD selfPid = 0;
    std::vector<WindowEntry> list;
};

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->selfPid) return TRUE; // Never match our own DiaScan / overlay windows

    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return TRUE;

    std::wstring wtitle(len + 1, L'\0');
    int got = GetWindowTextW(hwnd, &wtitle[0], len + 1);
    if (got <= 0) return TRUE;
    wtitle.resize(got);

    std::string titleUtf8 = TrimUtf8(WideToUtf8(wtitle));
    if (titleUtf8.empty()) return TRUE;

    WindowEntry e;
    e.hwnd = hwnd;
    e.pid = pid;
    e.title = titleUtf8;
    e.minimized = (IsIconic(hwnd) != FALSE);
    if (!e.minimized) {
        RECT rc = {};
        if (GetWindowRect(hwnd, &rc)) {
            e.rect = rc;
            e.width = rc.right - rc.left;
            e.height = rc.bottom - rc.top;
        }
    }
    QueryProcessExeAndScrcpyCmdLine(pid, e.exe_name, e.cmd_line);
    ctx->list.push_back(std::move(e));
    return TRUE;
}

void FillCheckFromWindow(
    ScrcpyWindowCheck& res,
    const WindowEntry& w,
    const std::string& how,
    int minHeightPx
) {
    res.found = true;
    res.hwnd = w.hwnd;
    res.rect = w.rect;
    res.matched_title = w.title;
    res.match_how = how;
    res.minimized = w.minimized;
    res.width = w.width;
    res.height = w.height;

    std::string howTag = (how == "창제목") ? "" : (" [" + how + "]");
    if (w.minimized) {
        res.meets_size = false;
        res.summary_ko = "대기중 (창 최소화됨: \"" + w.title + "\"" + howTag + ")";
    } else if (w.height >= minHeightPx) {
        res.meets_size = true;
        res.summary_ko = "인식 조건 충족 (\"" + w.title + "\"" + howTag + ", " +
                         std::to_string(w.width) + "x" + std::to_string(w.height) + "px)";
    } else {
        res.meets_size = false;
        res.summary_ko = "대기중 (창 높이 " + std::to_string(w.height) + "px < 기준 " +
                         std::to_string(minHeightPx) + "px: \"" + w.title + "\"" + howTag + ")";
    }
}

bool ModelMatchesTitle(const std::string& title, const std::string& model) {
    if (model.empty() || title.empty()) return false;
    if (ContainsSubstrI(title, model)) return true;
    std::string alt = model;
    for (char& c : alt) {
        if (c == '-') c = '_';
    }
    return ContainsSubstrI(title, alt);
}

} // namespace

std::vector<WindowEntry> ListAllTitledWindows() {
    EnumWinCtx ctx;
    ctx.selfPid = GetCurrentProcessId();
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.list;
}

ScrcpyWindowCheck CheckScrcpyWindowForSerial(
    const std::string& serial,
    int minHeightPx,
    const std::string& optionalModel,
    const std::vector<WindowEntry>* preloadedWins
) {
    ScrcpyWindowCheck res;
    std::string cleanSerial = TrimUtf8(serial);
    if (cleanSerial.empty()) {
        res.summary_ko = "시리얼 미입력 (창 확인 대기)";
        return res;
    }

    std::vector<WindowEntry> localWins;
    const std::vector<WindowEntry>& wins = preloadedWins ? *preloadedWins : (localWins = ListAllTitledWindows());

    // Tier 1: Window title contains the ADB serial (prefer scrcpy.exe first if multiple windows mention it)
    for (const auto& w : wins) {
        if (ToLowerAscii(w.exe_name).find("scrcpy") != std::string::npos && ContainsSubstrI(w.title, cleanSerial)) {
            FillCheckFromWindow(res, w, "창제목", minHeightPx);
            return res;
        }
    }
    for (const auto& w : wins) {
        if (ContainsSubstrI(w.title, cleanSerial)) {
            FillCheckFromWindow(res, w, "창제목", minHeightPx);
            return res;
        }
    }

    // Tier 2: scrcpy.exe process command line contains `-s <serial>` / `--serial <serial>`
    for (const auto& w : wins) {
        if (!w.cmd_line.empty() && ContainsBoundedTokenI(w.cmd_line, cleanSerial)) {
            FillCheckFromWindow(res, w, "scrcpy(-s)", minHeightPx);
            return res;
        }
    }

    // Tier 3: Unique model match among scrcpy windows (when user ran scrcpy without --window-title on distinct models)
    if (!optionalModel.empty()) {
        const WindowEntry* uniqueMatch = nullptr;
        int matchCount = 0;
        for (const auto& w : wins) {
            bool isScrcpy = (ToLowerAscii(w.exe_name).find("scrcpy") != std::string::npos);
            if (isScrcpy && ModelMatchesTitle(w.title, optionalModel)) {
                uniqueMatch = &w;
                ++matchCount;
            }
        }
        if (matchCount == 1 && uniqueMatch) {
            FillCheckFromWindow(res, *uniqueMatch, "기종모델명", minHeightPx);
            return res;
        }
    }

    res.summary_ko = "대기중 ('" + cleanSerial + "' 매칭 scrcpy 창 없음)";
    return res;
}

std::string MatchWindowToAdbSerial(
    HWND targetRootHwnd,
    const std::vector<AdbDeviceInfo>& devices,
    WindowEntry& outWin,
    std::string& outMatchHow
) {
    outWin = {};
    outMatchHow.clear();
    if (!targetRootHwnd || !IsWindow(targetRootHwnd)) return "";

    auto wins = ListAllTitledWindows();
    bool foundWin = false;
    for (const auto& w : wins) {
        if (w.hwnd == targetRootHwnd) {
            outWin = w;
            foundWin = true;
            break;
        }
    }
    if (!foundWin) {
        DWORD pid = 0;
        GetWindowThreadProcessId(targetRootHwnd, &pid);
        if (pid == GetCurrentProcessId()) return "";
        outWin.hwnd = targetRootHwnd;
        outWin.pid = pid;
        int len = GetWindowTextLengthW(targetRootHwnd);
        if (len > 0) {
            std::wstring wt(len + 1, L'\0');
            int got = GetWindowTextW(targetRootHwnd, &wt[0], len + 1);
            if (got > 0) {
                wt.resize(got);
                outWin.title = TrimUtf8(WideToUtf8(wt));
            }
        }
        outWin.minimized = (IsIconic(targetRootHwnd) != FALSE);
        if (!outWin.minimized) {
            GetWindowRect(targetRootHwnd, &outWin.rect);
            outWin.width = outWin.rect.right - outWin.rect.left;
            outWin.height = outWin.rect.bottom - outWin.rect.top;
        }
        QueryProcessExeAndScrcpyCmdLine(pid, outWin.exe_name, outWin.cmd_line);
    }

    // 1. Check if window title contains any connected ADB serial (longest serial match first)
    std::string bestSerial;
    for (const auto& d : devices) {
        if (!d.serial.empty() && ContainsSubstrI(outWin.title, d.serial)) {
            if (d.serial.size() > bestSerial.size()) {
                bestSerial = d.serial;
                outMatchHow = "창 제목 일치";
            }
        }
    }
    if (!bestSerial.empty()) return bestSerial;

    // 2. Check if scrcpy command line contains `-s <serial>`
    if (!outWin.cmd_line.empty()) {
        for (const auto& d : devices) {
            if (!d.serial.empty() && ContainsBoundedTokenI(outWin.cmd_line, d.serial)) {
                outMatchHow = "scrcpy 실행 옵션(-s) 일치";
                return d.serial;
            }
        }
    }

    // 3. If single connected device and clicked window is scrcpy.exe
    bool isScrcpy = (ToLowerAscii(outWin.exe_name).find("scrcpy") != std::string::npos);
    if (isScrcpy && devices.size() == 1) {
        outMatchHow = "단일 연결 scrcpy 창";
        return devices[0].serial;
    }

    // 4. Unique model name match among connected devices
    if (!outWin.title.empty()) {
        std::string modelSerial;
        int modelHits = 0;
        for (const auto& d : devices) {
            if (!d.model.empty() && ModelMatchesTitle(outWin.title, d.model)) {
                modelSerial = d.serial;
                ++modelHits;
            }
        }
        if (modelHits == 1) {
            outMatchHow = "기종 모델명 일치";
            return modelSerial;
        }
    }

    return "";
}
