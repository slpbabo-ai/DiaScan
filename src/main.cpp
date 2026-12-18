#include "common.h"
#include "runtime_extractor.h"
#include "image_proc.h"
#include "ocr_engine.h"
#include "gui_stage1.h"

#include <shellapi.h>
#include <sstream>
#include <vector>
#include <algorithm>
#include <climits>
#include <cctype>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

#include "version_auto.h"

namespace {

constexpr const char* kGitHubOwner = "slpbabo-ai";
constexpr const char* kGitHubRepo = "DiaScan";

// assets 섹션 내에서 특정 키 이후의 값을 찾는 헬퍼
static std::string findJsonValue(const std::string& section, const std::string& key, size_t fromPos) {
    size_t pos = section.find(key, fromPos);
    if (pos == std::string::npos) return "";
    size_t start = section.find('"', pos + key.size() + 1);
    if (start == std::string::npos) return "";
    start++;
    size_t end = section.find('"', start);
    if (end == std::string::npos) return "";
    return section.substr(start, end - start);
}

// GitHub 릴리스에서 최신 버전 정보를 가져옴
std::string FetchLatestReleaseInfo(std::string& outTagName, std::string& outDownloadUrl, std::string& outErr) {
    outErr.clear();
    outTagName.clear();
    outDownloadUrl.clear();

    // 프록시 우회하여 직접 연결 (브라우저는 열리지만 WinHTTP가 프록시로 DNS 실패할 때 대비)
    HINTERNET hSession = WinHttpOpen(APP_USER_AGENT, WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outErr = "WinHttpOpen 실패";
        return "";
    }

    // TLS 1.2 이상만 사용 (GitHub API 접속 필수)
    DWORD dwProtocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS,
                     &dwProtocols, sizeof(dwProtocols));

    std::wstring apiHost = L"api.github.com";
    std::wstring apiPath =
        L"/repos/" + Utf8ToWide(kGitHubOwner) +
        L"/" + Utf8ToWide(kGitHubRepo) +
        L"/releases/latest";

    // WinHTTP 디버그: 전달되는 호스트 주소 확인
    {
        std::wstring debugMsg = L"WinHTTP 디버그\n";
        debugMsg += L"접속 호스트: [" + apiHost + L"]\n";
        debugMsg += L"접속 경로: [" + apiPath + L"]";
        MessageBoxW(nullptr, debugMsg.c_str(), L"DiaScan 업데이트 디버그", MB_OK | MB_ICONINFORMATION);
    }

    HINTERNET hConnect = WinHttpConnect(
        hSession,
        apiHost.c_str(),
        INTERNET_DEFAULT_HTTPS_PORT,
        0
    );
    if (!hConnect) {
        DWORD errCode = GetLastError();

        wchar_t msg[256];
        swprintf_s(msg, L"WinHttpConnect 실패\n오류 코드: %lu\n호스트: %s", errCode, apiHost.c_str());

        MessageBoxW(nullptr, msg, L"DiaScan 업데이트 오류", MB_ICONERROR);

        WinHttpCloseHandle(hSession);
        outErr = "WinHttpConnect 실패 (코드 " + std::to_string(errCode) + ")";
        return "";
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",
        apiPath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hRequest) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpOpenRequest 실패 (코드 " + std::to_string(errCode) + ")";
        return "";
    }

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpSendRequest 실패 (코드 " + std::to_string(errCode) + ")";
        return "";
    }

    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpReceiveResponse 실패 (코드 " + std::to_string(errCode) + ")";
        return "";
    }

    // HTTP 상태 코드 확인 (문자열 버퍼 사용)
    wchar_t szStatusCode[16] = {0};
    DWORD dwStatusSize = sizeof(szStatusCode) / sizeof(szStatusCode[0]);
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             szStatusCode, &dwStatusSize, WINHTTP_NO_HEADER_INDEX)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpQueryHeaders 실패 (코드 " + std::to_string(errCode) + ")";
        return "";
    }

    int statusCode = _wtoi(szStatusCode);
    if (statusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "GitHub API HTTP 상태 코드: " + std::to_string(statusCode);
        return "";
    }

    DWORD dwSize = 0, dwDownloaded = 0;
    std::string body;
    do {
        dwSize = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) break;
        if (dwSize == 0) break;
        std::vector<char> buf(dwSize + 1);
        if (!WinHttpReadData(hRequest, buf.data(), dwSize, &dwDownloaded)) break;
        body.append(buf.data(), dwDownloaded);
    } while (dwSize > 0);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    // 간단한 JSON 파싱 (tag_name 추출)
    outTagName = findJsonValue(body, "\"tag_name\"", 0);

    // assets 중 .exe 다운로드 URL 찾기
    size_t assetsPos = body.find("\"assets\"");
    if (assetsPos != std::string::npos) {
        std::string assetsSection = body.substr(assetsPos);
        size_t namePos = 0;
        while ((namePos = assetsSection.find("\"name\"", namePos)) != std::string::npos) {
            std::string name = findJsonValue(assetsSection, "\"name\"", namePos);
            if (name.find(".exe") != std::string::npos) {
                size_t urlPos = assetsSection.find("\"browser_download_url\"", namePos);
                if (urlPos != std::string::npos) {
                    outDownloadUrl = findJsonValue(assetsSection, "\"browser_download_url\"", urlPos);
                    break;
                }
            }
            namePos++;
        }
    }

    return body;
}

// 버전 문자열을 숫자 부분으로 분해 (예: "1.23.1" -> [1, 23, 1])
static bool ParseVersion(
    const std::string& version,
    std::vector<unsigned long long>& parts
) {
    parts.clear();

    std::string v = version;

    if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
        v.erase(0, 1);

    if (v.empty()) return false;

    size_t start = 0;

    while (start < v.size()) {
        size_t end = v.find('.', start);

        std::string part = v.substr(
            start,
            end == std::string::npos
                ? std::string::npos
                : end - start
        );

        if (part.empty()) return false;

        unsigned long long value = 0;

        for (unsigned char c : part) {
            if (!std::isdigit(c)) return false;

            unsigned digit = c - '0';

            if (value > (ULLONG_MAX - digit) / 10)
                return false;

            value = value * 10 + digit;
        }

        parts.push_back(value);

        if (end == std::string::npos)
            break;

        start = end + 1;
    }

    return true;
}

bool IsNewerVersion(const std::string& remote, const std::string& local) {
    std::vector<unsigned long long> r, l;

    if (!ParseVersion(remote, r) ||
        !ParseVersion(local, l))
        return false;

    size_t count = (std::max)(r.size(), l.size());

    for (size_t i = 0; i < count; ++i) {
        unsigned long long rv = i < r.size() ? r[i] : 0;
        unsigned long long lv = i < l.size() ? l[i] : 0;

        if (rv != lv)
            return rv > lv;
    }

    return false;  // 동일한 버전
}

// PE 파일 유효성 검사 (MZ 시그니처)
static bool IsValidPeFile(const std::wstring& filePath) {
    HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;

    DWORD dwRead = 0;
    char header[2] = {0};
    if (!ReadFile(hFile, header, 2, &dwRead, nullptr) || dwRead != 2) {
        CloseHandle(hFile);
        return false;
    }

    CloseHandle(hFile);
    return header[0] == 'M' && header[1] == 'Z';
}

// 최신 .exe를 다운로드해 현재 실행파일을 교체
bool DownloadAndInstallUpdate(const std::string& downloadUrl, std::string& errOut) {
    errOut.clear();

    // 프록시 우회하여 직접 연결
    HINTERNET hSession = WinHttpOpen(APP_USER_AGENT, WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        errOut = "WinHttpOpen 실패";
        return false;
    }

    // TLS 1.2 이상만 사용
    DWORD dwProtocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS,
                     &dwProtocols, sizeof(dwProtocols));

    // URL 파싱
    URL_COMPONENTSW urlComp = {};
    urlComp.dwStructSize = sizeof(urlComp);
    urlComp.dwSchemeLength = -1;
    urlComp.dwHostNameLength = -1;
    urlComp.dwUrlPathLength = -1;
    std::wstring wUrl = Utf8ToWide(downloadUrl);
    if (!WinHttpCrackUrl(wUrl.c_str(), (DWORD)wUrl.size(), 0, &urlComp)) {
        WinHttpCloseHandle(hSession);
        errOut = "URL 파싱 실패";
        return false;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, urlComp.lpszHostName, urlComp.nPort, 0);
    if (!hConnect) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hSession);
        errOut = "WinHttpConnect 실패 (코드 " + std::to_string(errCode) + ")";
        return false;
    }

    std::wstring path(urlComp.lpszUrlPath, urlComp.dwUrlPathLength);
    if (urlComp.dwExtraInfoLength > 0) {
        // WinHttpCrackUrl이 반환하는 extra info에는 이미 '?'가 포함됨
        path += std::wstring(urlComp.lpszExtraInfo, urlComp.dwExtraInfoLength);
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(),
                                            nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "WinHttpOpenRequest 실패 (코드 " + std::to_string(errCode) + ")";
        return false;
    }

    WinHttpAddRequestHeaders(hRequest, L"User-Agent: DiaScan", -1L, WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "WinHttpSendRequest 실패 (코드 " + std::to_string(errCode) + ")";
        return false;
    }

    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "WinHttpReceiveResponse 실패 (코드 " + std::to_string(errCode) + ")";
        return false;
    }

    // HTTP 상태 코드 확인 (문자열 버퍼 사용)
    wchar_t szStatusCode[16] = {0};
    DWORD dwStatusSize = sizeof(szStatusCode) / sizeof(szStatusCode[0]);
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             szStatusCode, &dwStatusSize, WINHTTP_NO_HEADER_INDEX)) {
        DWORD errCode = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "WinHttpQueryHeaders 실패 (코드 " + std::to_string(errCode) + ")";
        return false;
    }

    int statusCode = _wtoi(szStatusCode);
    if (statusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "다운로드 HTTP 상태 코드: " + std::to_string(statusCode);
        return false;
    }

    // 현재 실행파일 경로
    wchar_t exePath[MAX_PATH * 4] = {0};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH * 4);
    std::wstring tmpPath = std::wstring(exePath) + L".new";

    // 임시 파일이 이미 있으면 삭제
    DeleteFileW(tmpPath.c_str());

    HANDLE hFile = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        errOut = "임시 파일 생성 실패";
        return false;
    }

    DWORD dwSize = 0, dwDownloaded = 0;
    bool readOk = true;
    do {
        dwSize = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
            readOk = false;
            break;
        }
        if (dwSize == 0) break;
        std::vector<char> buf(dwSize);
        if (!WinHttpReadData(hRequest, buf.data(), dwSize, &dwDownloaded)) {
            readOk = false;
            break;
        }
        DWORD wr = 0;
        if (!WriteFile(hFile, buf.data(), dwDownloaded, &wr, nullptr) || wr != dwDownloaded) {
            readOk = false;
            break;
        }
    } while (dwSize > 0);

    CloseHandle(hFile);
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (!readOk) {
        DeleteFileW(tmpPath.c_str());
        errOut = "다운로드 도중 데이터 읽기/쓰기 실패";
        return false;
    }

    // 다운로드된 파일 크기 확인
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(tmpPath.c_str(), GetFileExInfoStandard, &fad)) {
        DeleteFileW(tmpPath.c_str());
        errOut = "다운로드 파일 속성 확인 실패";
        return false;
    }
    if (fad.nFileSizeLow == 0 && fad.nFileSizeHigh == 0) {
        DeleteFileW(tmpPath.c_str());
        errOut = "다운로드 파일이 비어있음";
        return false;
    }

    // PE 헤더 검증 (MZ)
    if (!IsValidPeFile(tmpPath)) {
        DeleteFileW(tmpPath.c_str());
        errOut = "다운로드 파일 PE 헤더 검증 실패 (손상된 파일)";
        return false;
    }

    // 현재 exe를 .old로 옮기고 새 파일을 교체
    std::wstring oldPath = std::wstring(exePath) + L".old";
    DeleteFileW(oldPath.c_str());

    if (!MoveFileW(exePath, oldPath.c_str())) {
        errOut = "기존 exe 이동 실패";
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    if (!MoveFileW(tmpPath.c_str(), exePath)) {
        // 복구 시도
        MoveFileW(oldPath.c_str(), exePath);
        DeleteFileW(tmpPath.c_str());
        errOut = "새 exe 교체 실패";
        return false;
    }

    DeleteFileW(oldPath.c_str());

    return true;
}

void EnablePerMonitorDpi() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (!hUser32) return;
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
    if (fn) {
        if (fn(reinterpret_cast<HANDLE>((INT_PTR)-4))) return;
    }
    using SetDpiAwareFn = BOOL(WINAPI*)();
    auto fnLegacy = reinterpret_cast<SetDpiAwareFn>(GetProcAddress(hUser32, "SetProcessDPIAware"));
    if (fnLegacy) fnLegacy();
}

int RunSelfTestCli(
    const std::wstring& runtimeDir,
    const std::wstring& imgPath,
    const std::wstring& reportPath
) {
    AppConfig cfg;
    std::string cfgErr;
    LoadAppConfig(GetConfigFilePath(), cfg, cfgErr);

    OcrEngine ocr;
    std::string err;
    if (!ocr.Init(runtimeDir, err)) {
        std::string msg = "INIT_FAIL: " + err + "\n";
        HANDLE h = CreateFileW(reportPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD wr = 0; WriteFile(h, msg.data(), (DWORD)msg.size(), &wr, nullptr); CloseHandle(h); }
        return 2;
    }

    ImageBuffer img;
    if (!LoadImageFromFile(imgPath, img, err)) {
        std::string msg = "IMG_FAIL: " + err + "\n";
        HANDLE h = CreateFileW(reportPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD wr = 0; WriteFile(h, msg.data(), (DWORD)msg.size(), &wr, nullptr); CloseHandle(h); }
        return 3;
    }

    std::ostringstream rep;
    rep << "RESOLUTION=" << img.width << "x" << img.height << " (" << ComputeAspectLabel(img.width, img.height) << ")\n";

    if (IsBlackScreenCapture(img)) {
        rep << "STATUS=캡처불가\n";
    } else {
        RectPct diaRoi;
        std::string profSrc;
        ResolveActiveDiaRoi(cfg, "", img.width, img.height, diaRoi, profSrc);
        rep << "PROFILE=" << profSrc << "\n";

        ImageBuffer cDia = CropByPct(img, diaRoi, cfg.trim_black_bars);
        GrayImage gDia;
        ImageBuffer prevDia;
        DiaOcrResult dRes = ocr.RecognizeDiamond(
            cDia, cfg.upscale_factor, (PreprocMode)cfg.dia_preproc_mode,
            cfg.dia_threshold, cfg.dia_multipass, gDia, prevDia
        );

        rep << "DIA_OK=" << (dRes.ok ? 1 : 0)
            << " DIA_FMT=" << dRes.formatted_number
            << " DIA_VAL=" << dRes.numeric_value
            << " DIA_CONF=" << dRes.confidence << "%\n";
    }

    std::string outStr = rep.str();
    HANDLE h = CreateFileW(reportPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, outStr.data(), (DWORD)outStr.size(), &wr, nullptr);
        CloseHandle(h);
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    EnablePerMonitorDpi();
    GdiPlusSession gdiPlus;

    std::wstring runtimeDir;
    std::string extErr;
    if (!EnsureRuntimeExtracted(runtimeDir, extErr)) {
        MessageBoxW(
            nullptr,
            Utf8ToWide("내장 OCR/ADB 엔진 준비 중 오류가 발생했습니다:\n" + extErr).c_str(),
            L"DiaScan 초기화 오류",
            MB_OK | MB_ICONERROR
        );
        return 1;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 4 && std::wstring(argv[1]) == L"--selftest") {
        std::wstring imgP = argv[2];
        std::wstring repP = argv[3];
        LocalFree(argv);
        return RunSelfTestCli(runtimeDir, imgP, repP);
    }
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--guishot-main") {
        std::wstring outP = argv[2];
        LocalFree(argv);
        return RunDiaScanGui(hInstance, nCmdShow, runtimeDir, GuiShotMode::MainTableDemo, L"", outP);
    }
    if (argv && argc >= 4 && std::wstring(argv[1]) == L"--guishot-detail") {
        std::wstring imgP = argv[2];
        std::wstring outP = argv[3];
        LocalFree(argv);
        return RunDiaScanGui(hInstance, nCmdShow, runtimeDir, GuiShotMode::DetailPageDemo, imgP, outP);
    }
    if (argv) LocalFree(argv);

    // ---- 자동업데이트 확인 ----
    std::string tagName, downloadUrl, err;
    bool checkForUpdate = false;
    std::string latestVersion;
    FetchLatestReleaseInfo(tagName, downloadUrl, err);
    if (!tagName.empty() && !downloadUrl.empty() && IsNewerVersion(tagName, APP_VERSION_STRING)) {
        checkForUpdate = true;
        latestVersion = tagName;

        int choice = MessageBoxW(nullptr,
            Utf8ToWide(std::string("새 버전(" + tagName + ")이(가) 있습니다.\n"
                                   "현재 버전: " + std::string(APP_VERSION_STRING) + "\n\n"
                                   "지금 다운로드하여 업데이트하시겠습니까?")).c_str(),
            L"DiaScan 업데이트", MB_YESNO | MB_ICONINFORMATION);
        if (choice == IDYES) {
            std::string dlErr;
            if (DownloadAndInstallUpdate(downloadUrl, dlErr)) {
                MessageBoxW(nullptr, L"업데이트가 완료되었습니다. 프로그램을 다시 시작해 주세요.",
                            L"DiaScan 업데이트", MB_OK | MB_ICONINFORMATION);
                return 0;
            } else {
                MessageBoxW(nullptr,
                    Utf8ToWide("업데이트 실패: " + dlErr).c_str(),
                    L"DiaScan 업데이트", MB_OK | MB_ICONWARNING);
            }
        }
    } else if (!err.empty()) {
        MessageBoxW(nullptr,
            Utf8ToWide("자동업데이트 확인 실패: " + err).c_str(),
            L"DiaScan 업데이트", MB_OK | MB_ICONWARNING);
    }

    return RunDiaScanGui(hInstance, nCmdShow, runtimeDir, GuiShotMode::None, L"", L"", checkForUpdate, latestVersion);
}
