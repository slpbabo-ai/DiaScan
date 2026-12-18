#include "gui_stage1.h"
#include "runtime_extractor.h"
#include "image_proc.h"
#include "ocr_engine.h"
#include "adb_scrcpy.h"
#include "version_auto.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <map>
#include <winhttp.h>

namespace {

// ============================================================================
// Control & Message IDs
// ============================================================================
enum MainCtrlId : int {
    IDC_MAIN_LIST = 1001,
    IDC_ED_INTERVAL,
    IDC_CHK_HILITE_SEL,
    IDC_CHK_MIN_HEIGHT,
    IDC_ED_MIN_HEIGHT,

    IDC_BTN_ADB_LOAD,
    IDC_BTN_PICK_WIN,
    IDC_BTN_MAXIMIZE,
    IDC_BTN_EDIT_CHAR,
    IDC_BTN_EDIT_SERVER,
    IDC_BTN_ADD_DEV,
    IDC_BTN_DEL_DEV,

    IDC_BTN_SCAN_SEL,
    IDC_BTN_SCAN_ALL,
    IDC_BTN_OPEN_DETAIL,
    IDC_BTN_SHEET,

    IDC_INLINE_EDIT = 1090,
    IDC_INLINE_SERVER_EDIT = 1091,

    IDT_HILITE_OFF  = 1201,
    IDT_GUISHOT     = 1202,

    IDM_CTX_DETAIL  = 1301,
    IDM_CTX_CHAR    = 1302,
    IDM_CTX_SERVER  = 1303,
    IDM_CTX_SCAN    = 1304,
    IDM_CTX_BRING   = 1305,

    ID_HOTKEY_FULLSCREEN = 1401,  // NumPad '+' 키 → 선택된 기기 전체화면
    IDM_CTX_DEL     = 1306
};

enum DetailCtrlId : int {
    IDC_DET_ED_CHAR = 2001,
    IDC_DET_BTN_CHAR_SAVE,
    IDC_DET_BTN_LOCATE,
    IDC_DET_BTN_CAPTURE,
    IDC_DET_BTN_OPEN_IMG,
    IDC_DET_CB_ADB_MODE,
    IDC_DET_BTN_ADB_BROWSE,

    IDC_DET_ED_X,
    IDC_DET_ED_Y,
    IDC_DET_ED_W,
    IDC_DET_ED_H,
    IDC_DET_BTN_APPLY_ROI,
    IDC_DET_CHK_TRIM_BARS,

    IDC_DET_CB_UPSCALE,
    IDC_DET_CB_PREPROC,
    IDC_DET_ED_THRESH,
    IDC_DET_CHK_MULTIPASS,
    IDC_DET_BTN_REOCR,

    IDC_DET_BTN_SAVE_GLOBAL,
    IDC_DET_BTN_SAVE_RES,
    IDC_DET_BTN_SAVE_SERIAL,
    IDC_DET_BTN_RESET_PROF,
    IDC_DET_BTN_CLOSE,

    // 템플릿 생성
    IDC_DET_BTN_TMPL_MODE = 2100,
    IDC_DET_CB_TMPL_LABEL,
    IDC_DET_BTN_TMPL_SAVE,
    IDC_DET_BTN_TMPL_CLEAR
};

constexpr UINT WM_APP_SCAN_ROW_DONE = WM_APP + 41;
constexpr UINT WM_APP_SCAN_ALL_DONE = WM_APP + 42;
constexpr UINT WM_APP_SHEET_DONE = WM_APP + 43;

struct ScanRowMsg {
    std::string serial;
    bool ok = false;
    bool skippedSmallWin = false;
    bool blackScreen = false;
    bool diaValid = false;      // OCR 신뢰도/형식 검증 결과 (기본 false, 스캔에서 계산)
    int64_t val = 0;
    std::string fmt;
    std::string err;
};

// 쉼표 형식 숫자 검증: "12,345" 또는 "999" (쉼표 없으면 3자리 이하만 허용)
static bool IsGroupedNumber(const std::string& s) {
    if (s.empty()) return false;
    size_t c = s.find(',');
    if (c == std::string::npos) {
        if (s.size() > 3) return false;
        for (unsigned char ch : s) if (!isdigit(ch)) return false;
        return true;
    }
    if (c == 0 || c > 3) return false;
    for (size_t k = 0; k < c; ++k) if (!isdigit((unsigned char)s[k])) return false;
    for (size_t pos = c; pos < s.size(); pos += 4) {
        if (s[pos] != ',' || pos + 4 > s.size()) return false;
        for (size_t k = 1; k <= 3; ++k) if (!isdigit((unsigned char)s[pos + k])) return false;
    }
    return true;
}

// ============================================================================
// Global App State
// ============================================================================
struct SheetSyncCfg {
    std::wstring url;
    std::wstring token;
    bool autoSend = false;
};

struct DiaScanApp {
    HINSTANCE hInst = nullptr;
    HWND hwndMain = nullptr;
    HWND hwndDetail = nullptr;
    HWND hwndHighlight = nullptr;

    std::wstring runtimeDir;
    AppConfig cfg;
    OcrEngine ocr;
    std::string ocrInitErr;

    HFONT fUi = nullptr;
    HFONT fUiBold = nullptr;
    HFONT fSmall = nullptr;
    HFONT fBigDia = nullptr;
    HBRUSH brBg = nullptr;
    HBRUSH brWhite = nullptr;

    HWND lvPhones = nullptr;
    HWND lblInterval = nullptr;
    HWND edInterval = nullptr;
    HWND lblSec = nullptr;
    HWND chkHiliteSel = nullptr;
    HWND chkMinHeight = nullptr;
    HWND edMinHeight = nullptr;
    HWND lblPx = nullptr;
    HWND lblStatus = nullptr;

    HWND btnAdbLoad = nullptr;
    HWND btnPickWin = nullptr;
    HWND btnMaximize = nullptr;
    HWND btnEditChar = nullptr;
    HWND btnEditServer = nullptr;
    HWND btnAddDev = nullptr;
    HWND btnDelDev = nullptr;
    HWND btnSheet = nullptr;
    SheetSyncCfg sheetCfg;
    std::atomic<bool> sheetSending{false};



    HWND btnScanSel = nullptr;
    HWND btnScanAll = nullptr;
    HWND btnOpenDetail = nullptr;

    HWND hwndInlineEdit = nullptr;
    HWND hwndInlineServerEdit = nullptr;
    int inlineEditRow = -1;
    WNDPROC origEditProc = nullptr;
    WNDPROC origServerEditProc = nullptr;

    bool pickingScrcpyWin = false;
    COLORREF highlightColor = RGB(0, 229, 255);

    int sortCol = -1;      // -1=미정렬, 3=서버명, 4=다이아
    bool sortAscending = true;
    std::atomic<bool> scanRunning{false};
    std::atomic<bool> scanStopReq{false};
    int scanDoneCount = 0;
    int scanTotalCount = 0;
    int scanSuccessCount = 0;

    // 자동업데이트 상태
    bool updateAvailable = false;
    std::string latestVersion;

    int detailRowIdx = -1;
    std::string detailSerial;
    ImageBuffer detailImg;
    ImageBuffer detailCropRaw;
    ImageBuffer detailCropPrev;
    DiaOcrResult detailRes;
    bool detailBlackScreen = false;
    RectPct detailRoi = { 4.35, 1.80, 11.50, 5.00 };
    std::string detailProfSource = "전체 기기 기본값";
    std::string detailInfoLine = "화면을 캡처하거나 마우스로 [다이아 숫자 영역]을 드래그하세요.";

    // 템플릿 생성 상태
    bool tmplMode = false;
    std::vector<GrayImage> tmplDigits;        // 분할된 개별 숫자 이미지 (이진화)
    std::vector<GrayImage> tmplDigitPreviews; // 미리보기용 (원본 그레이)
    std::vector<char> tmplLabels;             // 각 숫자에 할당된 라벨 ('0'..'9', ',')
    int tmplEditIdx = -1;                     // 현재 편집 중인 숫자 인덱스
    std::string tmplInfo;                     // 템플릿 생성 정보 메시지

    RECT rcDetCanvas = {0, 0, 0, 0};
    RECT rcDetImgDraw = {0, 0, 0, 0};
    RECT rcDetRight = {0, 0, 0, 0};
    RECT rcDetTmpl = {0, 0, 0, 0};
    bool detDragging = false;
    POINT detDragStart = {0, 0};
    POINT detDragCur = {0, 0};

    HWND detLblSerial = nullptr;
    HWND detEdChar = nullptr;
    HWND detBtnCharSave = nullptr;
    HWND detBtnLocate = nullptr;
    HWND detBtnCapture = nullptr;
    HWND detBtnTmplMode = nullptr;
    HWND detCbTmplLabel = nullptr;
    HWND detBtnTmplSave = nullptr;
    HWND detBtnTmplClear = nullptr;
    HWND detBtnOpenImg = nullptr;
    HWND detCbAdbMode = nullptr;
    HWND detBtnAdbBrowse = nullptr;

    HWND detEdX = nullptr, detEdY = nullptr, detEdW = nullptr, detEdH = nullptr;
    HWND detBtnApplyRoi = nullptr;
    HWND detChkTrimBars = nullptr;

    HWND detCbUpscale = nullptr;
    HWND detCbPreproc = nullptr;
    HWND detEdThresh = nullptr;
    HWND detChkMultipass = nullptr;
    HWND detBtnReOcr = nullptr;

    HWND detBtnSaveGlobal = nullptr;
    HWND detBtnSaveRes = nullptr;
    HWND detBtnSaveSerial = nullptr;
    HWND detBtnResetProf = nullptr;
    HWND detBtnClose = nullptr;

    GuiShotMode shotMode = GuiShotMode::None;
    std::wstring demoImgPath;
    std::wstring outShotPath;
};

DiaScanApp* g_app = nullptr;

// Forward declarations (정렬 함수에서 사용)
void RebuildMainListView(int keepSelRow);
void UpdateHeaderTitles();

// ============================================================================
// Small Win32 & ListView Helpers
// ============================================================================
std::wstring GetWndTextWStr(HWND h) {
    if (!h) return L"";
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring s(len + 1, L'\0');
    int r = GetWindowTextW(h, s.data(), len + 1);
    s.resize(r > 0 ? r : 0);
    return s;
}

std::string GetWndTextUtf8(HWND h) {
    return TrimUtf8(WideToUtf8(GetWndTextWStr(h)));
}

std::string MakeResKeyStr(int w, int h) {
    return std::to_string(w) + "x" + std::to_string(h);
}

int AdbModeToIndex(const std::string& m) {
    if (m == "bundled") return 1;
    if (m == "custom")  return 2;
    return 0;
}

std::string IndexToAdbMode(int idx) {
    if (idx == 1) return "bundled";
    if (idx == 2) return "custom";
    return "auto";
}

void LvSetText(HWND lv, int row, int col, const std::wstring& text) {
    LVITEMW lvi{};
    lvi.mask = LVIF_TEXT;
    lvi.iItem = row;
    lvi.iSubItem = col;
    lvi.pszText = const_cast<LPWSTR>(text.c_str());
    SendMessageW(lv, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&lvi);
}

int LvGetSelectedRow(HWND lv) {
    return (int)SendMessageW(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

void LvSelectSingleRow(HWND lv, int row) {
    int count = (int)SendMessageW(lv, LVM_GETITEMCOUNT, 0, 0);
    for (int i = 0; i < count; ++i) {
        LVITEMW lvi{};
        lvi.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        lvi.state = (i == row) ? (LVIS_SELECTED | LVIS_FOCUSED) : 0;
        SendMessageW(lv, LVM_SETITEMSTATE, (WPARAM)i, (LPARAM)&lvi);
    }
    if (row >= 0 && row < count) {
        SendMessageW(lv, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
    }
}

void SaveConfigSilent() {
    if (!g_app) return;
    std::string err;
    SaveAppConfig(GetConfigFilePath(), g_app->cfg, err);
}

int FindPhoneIndexBySerial(const std::string& serial) {
    if (!g_app || serial.empty()) return -1;
    for (size_t i = 0; i < g_app->cfg.phones.size(); ++i) {
        if (_stricmp(g_app->cfg.phones[i].serial.c_str(), serial.c_str()) == 0) {
            return (int)i;
        }
    }
    return -1;
}

// 값 확정은 항상 이 함수로 (보류 표시도 함께 해제)
inline void CommitDia(PhoneEntry& p, int64_t v, const std::string& fmt) {
    p.last_dia = v;
    p.last_dia_str = fmt;
    p.last_ok_epoch = NowUnixSeconds();
    p.last_scan_failed = false;
    p.diaPending = false;
    p.diaPendingValue = -1;
    p.diaBigChange = false;
    p.last_scan_err.clear();
}

// 보류 표시가 실제로 의미 있는지 (현재 값과 다를 때만)
inline bool IsPendingActive(const PhoneEntry& p) {
    return p.diaPending && p.diaPendingValue >= 0 && p.diaPendingValue != p.last_dia;
}

void SetMainStatus(const std::string& utf8Msg) {
    if (g_app && g_app->lblStatus) {
        SetWindowTextW(g_app->lblStatus, Utf8ToWide(utf8Msg).c_str());
    }
}

std::string GetServerDiaSummary() {
    if (!g_app) return "총계: 0";
    std::map<std::string, int64_t> serverSum;
    int64_t grandTotal = 0;
    for (const auto& p : g_app->cfg.phones) {
        if (p.last_dia > 0) {
            serverSum[p.server_name] += p.last_dia;
            grandTotal += p.last_dia;
        }
    }
    std::string result;
    for (const auto& [svr, sum] : serverSum) {
        if (!result.empty()) result += "  |  ";
        result += svr.empty() ? "(서버미지정): " + FormatInt64WithCommas(sum)
                              : svr + ": " + FormatInt64WithCommas(sum);
    }
    result += "  |  총계: " + FormatInt64WithCommas(grandTotal);
    return result;
}

void UpdateServerDiaStatus() {
    if (!g_app || !g_app->lblStatus) return;
    if (g_app->scanRunning.load()) return; // Don't overwrite scan progress
    std::string serverSummary = GetServerDiaSummary();
    SetMainStatus(serverSummary);
}

// ============================================================================
// ListView Column Sort (서버명 / 다이아 헤더 클릭)
// ============================================================================
void SortPhonesAndRebuild() {
    if (!g_app || g_app->sortCol < 0) return;

    // 선택 상태 보존
    int keepSel = LvGetSelectedRow(g_app->lvPhones);
    std::string keepSerial;
    if (keepSel >= 0 && keepSel < (int)g_app->cfg.phones.size()) {
        keepSerial = g_app->cfg.phones[keepSel].serial;
    }

    std::sort(g_app->cfg.phones.begin(), g_app->cfg.phones.end(),
        [col = g_app->sortCol, asc = g_app->sortAscending](const PhoneEntry& a, const PhoneEntry& b) -> bool {
            int cmp = 0;
            if (col == 3) { // 서버명
                cmp = _stricmp(a.server_name.c_str(), b.server_name.c_str());
                if (cmp == 0) cmp = _stricmp(a.serial.c_str(), b.serial.c_str()); // 안정적 정렬
            } else if (col == 4) { // 다이아
                if (a.last_dia != b.last_dia) cmp = (a.last_dia < b.last_dia) ? -1 : 1;
                else cmp = _stricmp(a.serial.c_str(), b.serial.c_str());
            }
            return asc ? (cmp < 0) : (cmp > 0);
        });

    int newSel = -1;
    if (!keepSerial.empty()) {
        newSel = FindPhoneIndexBySerial(keepSerial);
    }
    RebuildMainListView(newSel);

    // 정렬 피드백 상태 메시지 (스캔 중이 아닐 때만)
    if (!g_app->scanRunning.load()) {
        const char* colName = (g_app->sortCol == 3) ? "서버명" : "다이아";
        const char* dir = g_app->sortAscending ? "오름차순" : "내림차순";
        SetMainStatus(std::string("[정렬] ") + colName + " " + dir + "  |  " + GetServerDiaSummary());
    }
}

void UpdateHeaderTitles() {
    if (!g_app || !g_app->lvPhones) return;

    int64_t sum = 0;
    for (const auto& p : g_app->cfg.phones) {
        if (p.last_dia > 0) sum += p.last_dia;
    }

    auto arrow = [&](int col) -> std::wstring {
        if (g_app->sortCol != col) return L"";
        return g_app->sortAscending ? L" ▲" : L" ▼";
    };
    auto setTitle = [&](int col, const std::wstring& t) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT;
        c.pszText = const_cast<LPWSTR>(t.c_str());
        SendMessageW(g_app->lvPhones, LVM_SETCOLUMNW, col, (LPARAM)&c);
    };

    setTitle(3, L"서버명" + arrow(3));
    setTitle(4, L"다이아 : " + Utf8ToWide(FormatInt64WithCommas(sum)) + arrow(4));
}

void UpdateDiamondHeaderSum() {      // 기존 호출부와 호환 유지
    UpdateHeaderTitles();
}

void RefreshMainListRow(int row) {
    if (!g_app || !g_app->lvPhones) return;
    if (row < 0 || row >= (int)g_app->cfg.phones.size()) return;
    const auto& p = g_app->cfg.phones[row];

    LvSetText(g_app->lvPhones, row, 0, std::to_wstring(row + 1));
    LvSetText(g_app->lvPhones, row, 1, Utf8ToWide(p.serial));
    LvSetText(g_app->lvPhones, row, 2, Utf8ToWide(p.char_name));
    LvSetText(g_app->lvPhones, row, 3, Utf8ToWide(p.server_name));
    {
        std::wstring diaText = Utf8ToWide(p.last_dia_str.empty() ? (p.last_dia >= 0 ? FormatInt64WithCommas(p.last_dia) : "-") : p.last_dia_str);
        if (IsPendingActive(p)) {
            diaText += L"  → " + Utf8ToWide(FormatInt64WithCommas(p.diaPendingValue)) + L" ?";
        }
        LvSetText(g_app->lvPhones, row, 4, diaText);
    }
}

void RebuildMainListView(int keepSelRow = -1) {
    if (!g_app || !g_app->lvPhones) return;
    SendMessageW(g_app->lvPhones, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_app->lvPhones, LVM_DELETEALLITEMS, 0, 0);

    for (int i = 0; i < (int)g_app->cfg.phones.size(); ++i) {
        std::wstring noStr = std::to_wstring(i + 1);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = i;
        lvi.iSubItem = 0;
        lvi.pszText = const_cast<LPWSTR>(noStr.c_str());
        SendMessageW(g_app->lvPhones, LVM_INSERTITEMW, 0, (LPARAM)&lvi);
        RefreshMainListRow(i);
    }

    UpdateDiamondHeaderSum();
    if (keepSelRow >= 0 && keepSelRow < (int)g_app->cfg.phones.size()) {
        LvSelectSingleRow(g_app->lvPhones, keepSelRow);
    }
    SendMessageW(g_app->lvPhones, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_app->lvPhones, nullptr, TRUE);

    // 목록 재구성 후 서버별 다이아 합계 표시 (스캔 중이 아닐 때)
    UpdateServerDiaStatus();
}

void ResizeMainListColumns() {
    if (!g_app || !g_app->lvPhones) return;
    RECT rc{};
    GetClientRect(g_app->lvPhones, &rc);
    int totalW = rc.right - rc.left;
    if (totalW <= 100) return;

    int wNo = 52;
    int wSerial = 155;
    int wChar = 155;
    int wServer = 155;
    int wDia = std::max(145, totalW - (wNo + wSerial + wChar + wServer) - 4);

    SendMessageW(g_app->lvPhones, LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(wNo, 0));
    SendMessageW(g_app->lvPhones, LVM_SETCOLUMNWIDTH, 1, MAKELPARAM(wSerial, 0));
    SendMessageW(g_app->lvPhones, LVM_SETCOLUMNWIDTH, 2, MAKELPARAM(wChar, 0));
    SendMessageW(g_app->lvPhones, LVM_SETCOLUMNWIDTH, 3, MAKELPARAM(wServer, 0));
    SendMessageW(g_app->lvPhones, LVM_SETCOLUMNWIDTH, 4, MAKELPARAM(wDia, 0));
}

// ============================================================================
// Neon Desktop Border Highlight for Selected scrcpy Window
// ============================================================================
LRESULT CALLBACK HighlightOverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH brKey = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(hdc, &rc, brKey);
        DeleteObject(brKey);

        COLORREF c = g_app ? g_app->highlightColor : RGB(0, 229, 255);
        HBRUSH brBorder = CreateSolidBrush(c);
        const int th = 5;
        RECT rTop = { 0, 0, rc.right, th };
        RECT rBot = { 0, rc.bottom - th, rc.right, rc.bottom };
        RECT rLft = { 0, 0, th, rc.bottom };
        RECT rRgt = { rc.right - th, 0, rc.right, rc.bottom };
        FillRect(hdc, &rTop, brBorder);
        FillRect(hdc, &rBot, brBorder);
        FillRect(hdc, &rLft, brBorder);
        FillRect(hdc, &rRgt, brBorder);
        DeleteObject(brBorder);
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HideDesktopHighlight() {
    if (!g_app || !g_app->hwndHighlight) return;
    if (g_app->hwndMain) KillTimer(g_app->hwndMain, IDT_HILITE_OFF);
    ShowWindow(g_app->hwndHighlight, SW_HIDE);
}

void FlashScrcpyWindowForSerial(const std::string& serial, bool bringFront, DWORD durationMs = 2200) {
    if (!g_app || serial.empty()) return;

    ScrcpyWindowCheck chk = CheckScrcpyWindowForSerial(serial, 0);
    if (!chk.found || !chk.hwnd || !IsWindow(chk.hwnd)) {
        HideDesktopHighlight();
        if (bringFront) {
            SetMainStatus("[" + serial + "] 기기에 매칭되는 실행 중 scrcpy 창을 찾지 못했습니다.");
        }
        return;
    }

    if (bringFront) {
        if (IsIconic(chk.hwnd)) ShowWindow(chk.hwnd, SW_RESTORE);
        SetWindowPos(chk.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    RECT wr{};
    if (!GetWindowRect(chk.hwnd, &wr)) return;

    if (!g_app->hwndHighlight) {
        g_app->hwndHighlight = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
            L"DiaScanHighlightCls", L"", WS_POPUP,
            0, 0, 10, 10, nullptr, nullptr, g_app->hInst, nullptr
        );
        if (g_app->hwndHighlight) {
            SetLayeredWindowAttributes(g_app->hwndHighlight, RGB(255, 0, 255), 0, LWA_COLORKEY);
        }
    }
    if (!g_app->hwndHighlight) return;

    g_app->highlightColor = bringFront ? RGB(255, 196, 0) : RGB(0, 212, 255);
    const int pad = 4;
    SetWindowPos(
        g_app->hwndHighlight, HWND_TOPMOST,
        wr.left - pad, wr.top - pad,
        (wr.right - wr.left) + pad * 2,
        (wr.bottom - wr.top) + pad * 2,
        SWP_NOACTIVATE | SWP_SHOWWINDOW
    );
    InvalidateRect(g_app->hwndHighlight, nullptr, TRUE);
    SetTimer(g_app->hwndMain, IDT_HILITE_OFF, durationMs, nullptr);

    char msg[256];
    std::snprintf(msg, sizeof(msg), "[%s] scrcpy 창 위치 표시: \"%s\" (X:%d, Y:%d, %dx%d)",
        serial.c_str(), chk.matched_title.c_str(),
        (int)wr.left, (int)wr.top, (int)(wr.right - wr.left), (int)(wr.bottom - wr.top));
    SetMainStatus(msg);
}

// 제목줄의 최대화/복원 버튼을 누른 것과 같은 메시지를 보낸다.
bool SendSysCommandToWindow(HWND hw, WPARAM cmd, DWORD& lastErr) {
    DWORD_PTR r = 0;
    SetLastError(0);
    LRESULT ok = SendMessageTimeoutW(hw, WM_SYSCOMMAND, cmd, 0,
                                     SMTO_ABORTIFHUNG | SMTO_NORMAL, 1500, &r);
    lastErr = GetLastError();
    return ok != 0;
}

// ============================================================================
// 선택한 기기의 scrcpy 창 최대화 / 복원 토글
// ============================================================================
void ToggleMaximizeScrcpyWindow(int row) {
    if (!g_app) return;
    if (row < 0 || row >= (int)g_app->cfg.phones.size()) {
        SetMainStatus("창을 최대화할 기기를 목록에서 먼저 선택해 주세요.");
        return;
    }
    const std::string serial = g_app->cfg.phones[row].serial;

    ScrcpyWindowCheck chk = CheckScrcpyWindowForSerial(serial, 0);
    if (!chk.found || !chk.hwnd || !IsWindow(chk.hwnd)) {
        SetMainStatus("[" + serial + "] 기기에 매칭되는 실행 중 scrcpy 창을 찾지 못했습니다.");
        return;
    }

    HWND hw = chk.hwnd;
    DWORD err = 0;

    // 최소화 상태면 먼저 복원 후 바로 최대화 시도
    bool wasIconic = IsIconic(hw) != FALSE;
    if (wasIconic) {
        if (!SendSysCommandToWindow(hw, SC_RESTORE, err)) ShowWindow(hw, SW_RESTORE);
    }

    // 이미 최대화 상태면 원래 크기로 되돌림 (방금 최소화에서 복원한 경우는 제외)
    if (!wasIconic && IsZoomed(hw)) {
        if (!SendSysCommandToWindow(hw, SC_RESTORE, err)) ShowWindow(hw, SW_RESTORE);
        SetMainStatus("[" + serial + "] scrcpy 창을 원래 크기로 되돌렸습니다.");
        return;
    }

    if (!IsZoomed(hw)) {
        bool sent = SendSysCommandToWindow(hw, SC_MAXIMIZE, err);
        if (!sent && err == ERROR_ACCESS_DENIED) {
            SetMainStatus("[" + serial + "] 최대화 실패: scrcpy 창이 관리자 권한으로 실행 중입니다. DiaScan도 '관리자 권한으로 실행'해 주세요.");
            return;
        }
        if (!IsZoomed(hw)) {
            // SC_MAXIMIZE가 먹히지 않으면 ShowWindow로 재시도 (최소화→최대화 직전 케이스)
            ShowWindow(hw, SW_MAXIMIZE);
        }
        if (!IsZoomed(hw)) {
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (GetWindowPlacement(hw, &wp)) {
                wp.showCmd = SW_SHOWMAXIMIZED;
                SetWindowPlacement(hw, &wp);
            }
        }
    }

    SetWindowPos(hw, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    if (IsZoomed(hw)) {
        SetMainStatus("[" + serial + "] scrcpy 창을 최대화했습니다.");
    } else {
        SetMainStatus("[" + serial + "] 최대화 요청을 보냈지만 창이 최대화되지 않았습니다. (오류 코드 " + std::to_string(err) + ")");
    }
}

// ============================================================================
// Inline Character Name & Server Name Editor
// ============================================================================
void BeginInlineCharEdit(int row);
void BeginInlineServerEdit(int row);

void EndInlineCharEdit(bool save, bool moveNext = false) {
    if (!g_app || !g_app->hwndInlineEdit) return;
    HWND hEd = g_app->hwndInlineEdit;
    int row = g_app->inlineEditRow;
    g_app->hwndInlineEdit = nullptr;
    g_app->inlineEditRow = -1;

    std::string newName = GetWndTextUtf8(hEd);
    DestroyWindow(hEd);

    if (save && row >= 0 && row < (int)g_app->cfg.phones.size()) {
        g_app->cfg.phones[row].char_name = newName;
        RefreshMainListRow(row);
        SaveConfigSilent();
        if (g_app->hwndDetail && g_app->detailRowIdx == row && g_app->detEdChar) {
            SetWindowTextW(g_app->detEdChar, Utf8ToWide(newName).c_str());
        }
        SetMainStatus("[" + g_app->cfg.phones[row].serial + "] 캐릭명 저장됨: " +
                      (newName.empty() ? "(비움)" : newName));
    }

    if (moveNext && row + 1 < (int)g_app->cfg.phones.size()) {
        LvSelectSingleRow(g_app->lvPhones, row + 1);
        BeginInlineCharEdit(row + 1);
    }
}

void EndInlineServerEdit(bool save) {
    if (!g_app || !g_app->hwndInlineServerEdit) return;
    HWND hEd = g_app->hwndInlineServerEdit;
    int row = g_app->inlineEditRow;
    g_app->hwndInlineServerEdit = nullptr;
    g_app->inlineEditRow = -1;

    std::string newServer = GetWndTextUtf8(hEd);
    DestroyWindow(hEd);

    if (save && row >= 0 && row < (int)g_app->cfg.phones.size()) {
        g_app->cfg.phones[row].server_name = newServer;
        RefreshMainListRow(row);
        SaveConfigSilent();
        SetMainStatus("[" + g_app->cfg.phones[row].serial + "] 서버명 저장됨: " +
                      (newServer.empty() ? "(비움)" : newServer));
        if (!g_app->scanRunning.load()) {
            UpdateServerDiaStatus();
        }
    }
}

LRESULT CALLBACK InlineEditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            EndInlineCharEdit(true, true);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            EndInlineCharEdit(false, false);
            return 0;
        }
    } else if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n' || wParam == 27)) {
        return 0;
    } else if (msg == WM_KILLFOCUS) {
        EndInlineCharEdit(true, false);
        return 0;
    }
    return CallWindowProcW(g_app->origEditProc, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK InlineServerEditSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            EndInlineServerEdit(true);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            EndInlineServerEdit(false);
            return 0;
        }
    } else if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n' || wParam == 27)) {
        return 0;
    } else if (msg == WM_KILLFOCUS) {
        EndInlineServerEdit(true);
        return 0;
    }
    return CallWindowProcW(g_app->origServerEditProc, hwnd, msg, wParam, lParam);
}

void BeginInlineCharEdit(int row) {
    if (!g_app || !g_app->lvPhones) return;
    if (row < 0 || row >= (int)g_app->cfg.phones.size()) return;
    if (g_app->hwndInlineEdit) EndInlineCharEdit(true, false);

    SendMessageW(g_app->lvPhones, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
    RECT subRc{};
    subRc.top = 2; // subitem index 2 = 캐릭명
    subRc.left = LVIR_BOUNDS;
    if (!SendMessageW(g_app->lvPhones, LVM_GETSUBITEMRECT, (WPARAM)row, (LPARAM)&subRc)) return;

    int w = std::max(80, (int)(subRc.right - subRc.left));
    int h = std::max(22, (int)(subRc.bottom - subRc.top));

    std::wstring curText = Utf8ToWide(g_app->cfg.phones[row].char_name);
    HWND hEd = CreateWindowExW(
        0, L"EDIT", curText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        subRc.left, subRc.top, w, h,
        g_app->lvPhones, (HMENU)IDC_INLINE_EDIT, g_app->hInst, nullptr
    );
    if (!hEd) return;

    SendMessageW(hEd, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
    g_app->hwndInlineEdit = hEd;
    g_app->inlineEditRow = row;
    g_app->origEditProc = (WNDPROC)SetWindowLongPtrW(hEd, GWLP_WNDPROC, (LONG_PTR)InlineEditSubProc);

    SetFocus(hEd);
    SendMessageW(hEd, EM_SETSEL, 0, -1);

    if (SendMessageW(g_app->chkHiliteSel, BM_GETCHECK, 0, 0) == BST_CHECKED &&
        g_app->shotMode == GuiShotMode::None) {
        FlashScrcpyWindowForSerial(g_app->cfg.phones[row].serial, false, 3000);
    }
}

void BeginInlineServerEdit(int row) {
    if (!g_app || !g_app->lvPhones) return;
    if (row < 0 || row >= (int)g_app->cfg.phones.size()) return;
    if (g_app->hwndInlineServerEdit) EndInlineServerEdit(true);

    SendMessageW(g_app->lvPhones, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
    RECT subRc{};
    subRc.top = 3; // subitem index 3 = 서버명
    subRc.left = LVIR_BOUNDS;
    if (!SendMessageW(g_app->lvPhones, LVM_GETSUBITEMRECT, (WPARAM)row, (LPARAM)&subRc)) return;

    int w = std::max(80, (int)(subRc.right - subRc.left));
    int h = std::max(22, (int)(subRc.bottom - subRc.top));

    std::wstring curText = Utf8ToWide(g_app->cfg.phones[row].server_name);
    HWND hEd = CreateWindowExW(
        0, L"EDIT", curText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        subRc.left, subRc.top, w, h,
        g_app->lvPhones, (HMENU)IDC_INLINE_SERVER_EDIT, g_app->hInst, nullptr
    );
    if (!hEd) return;

    SendMessageW(hEd, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
    g_app->hwndInlineServerEdit = hEd;
    g_app->inlineEditRow = row;
    g_app->origServerEditProc = (WNDPROC)SetWindowLongPtrW(hEd, GWLP_WNDPROC, (LONG_PTR)InlineServerEditSubProc);

    SetFocus(hEd);
    SendMessageW(hEd, EM_SETSEL, 0, -1);

    if (SendMessageW(g_app->chkHiliteSel, BM_GETCHECK, 0, 0) == BST_CHECKED &&
        g_app->shotMode == GuiShotMode::None) {
        FlashScrcpyWindowForSerial(g_app->cfg.phones[row].serial, false, 3000);
    }
}

// ============================================================================
// Small Modal Popup: Add Device Manually ([기기추가])
// ============================================================================
struct AddPhoneModalState {
    bool accepted = false;
    std::string serial;
    std::string charName;
    std::string serverName;
    HWND edSerial = nullptr;
    HWND edChar = nullptr;
    HWND edServer = nullptr;
};

LRESULT CALLBACK AddPhoneModalProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AddPhoneModalState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<AddPhoneModalState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id) {
            HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, (HMENU)(INT_PTR)id, g_app->hInst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
            return c;
        };
        mk(L"STATIC", L"휴대폰 시리얼 (또는 IP:포트):", 0, 16, 12, 260, 20, 0);
        st->edSerial = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            16, 34, 300, 26, hwnd, (HMENU)101, g_app->hInst, nullptr);
        SendMessageW(st->edSerial, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);

        mk(L"STATIC", L"캐릭명 (수동 입력 · 선택사항):", 0, 16, 70, 260, 20, 0);
        st->edChar = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            16, 92, 300, 26, hwnd, (HMENU)102, g_app->hInst, nullptr);
        SendMessageW(st->edChar, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);

        mk(L"STATIC", L"서버명 (수동 입력 · 선택사항):", 0, 16, 128, 260, 20, 0);
        st->edServer = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            16, 150, 300, 26, hwnd, (HMENU)103, g_app->hInst, nullptr);
        SendMessageW(st->edServer, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);

        mk(L"BUTTON", L"추가", BS_DEFPUSHBUTTON | WS_TABSTOP, 152, 190, 80, 30, IDOK);
        mk(L"BUTTON", L"취소", BS_PUSHBUTTON | WS_TABSTOP, 236, 190, 80, 30, IDCANCEL);
        SetFocus(st->edSerial);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDOK && st) {
            st->serial = GetWndTextUtf8(st->edSerial);
            st->charName = GetWndTextUtf8(st->edChar);
            st->serverName = GetWndTextUtf8(st->edServer);
            if (st->serial.empty()) {
                MessageBoxW(hwnd, L"휴대폰 시리얼 번호를 입력해 주세요.", L"기기 추가", MB_OK | MB_ICONWARNING);
                return 0;
            }
            st->accepted = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void OpenAddPhoneModal() {
    if (!g_app || !g_app->hwndMain) return;
    AddPhoneModalState st;

    RECT pr{};
    GetWindowRect(g_app->hwndMain, &pr);
    int w = 360, h = 255;
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    EnableWindow(g_app->hwndMain, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, L"DiaScanAddModalCls", L"기기 수동 추가",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, g_app->hwndMain, nullptr, g_app->hInst, &st
    );

    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(g_app->hwndMain, TRUE);
    SetForegroundWindow(g_app->hwndMain);

    if (st.accepted) {
        int existing = FindPhoneIndexBySerial(st.serial);
        if (existing >= 0) {
            if (!st.charName.empty()) g_app->cfg.phones[existing].char_name = st.charName;
            if (!st.serverName.empty()) g_app->cfg.phones[existing].server_name = st.serverName;
            RefreshMainListRow(existing);
            LvSelectSingleRow(g_app->lvPhones, existing);
            SaveConfigSilent();
            SetMainStatus("이미 등록된 시리얼입니다: " + st.serial);
        } else {
            PhoneEntry pe;
            pe.serial = st.serial;
            pe.char_name = st.charName;
            pe.server_name = st.serverName;
            g_app->cfg.phones.push_back(pe);
            int newIdx = (int)g_app->cfg.phones.size() - 1;
            RebuildMainListView(newIdx);
            SaveConfigSilent();
            SetMainStatus("기기 추가 완료: " + st.serial);
        }
    }
}

// ============================================================================
// Google Sheets Sync (Apps Script 웹앱으로 JSON POST)
// ============================================================================
std::wstring SheetIniPath() {
    wchar_t p[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p);
    size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos ? L"" : s.substr(0, pos + 1)) + L"sheet_sync.ini";
}

void LoadSheetCfg(SheetSyncCfg& c) {
    std::wstring ini = SheetIniPath();
    wchar_t buf[2048];
    GetPrivateProfileStringW(L"sheet", L"url", L"", buf, 2048, ini.c_str());
    c.url = buf;
    GetPrivateProfileStringW(L"sheet", L"token", L"", buf, 2048, ini.c_str());
    c.token = buf;
    c.autoSend = GetPrivateProfileIntW(L"sheet", L"auto", 0, ini.c_str()) != 0;
}

void SaveSheetCfg(const SheetSyncCfg& c) {
    std::wstring ini = SheetIniPath();
    WritePrivateProfileStringW(L"sheet", L"url", c.url.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"sheet", L"token", c.token.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"sheet", L"auto", c.autoSend ? L"1" : L"0", ini.c_str());
}

std::string JsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n";  break;
        case '\r': o += "\\r";  break;
        case '\t': o += "\\t";  break;
        default:
            if (c < 0x20) {
                char b[8];
                std::snprintf(b, sizeof(b), "\\u%04x", c);
                o += b;
            } else {
                o += (char)c;
            }
        }
    }
    return o;
}

std::string FormatLocalTime(time_t t, const char* fmt) {
    std::tm tmv{};
    localtime_s(&tmv, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), fmt, &tmv);
    return buf;
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() { if (h) WinHttpCloseHandle(h); }
};

bool HttpOnce(const wchar_t* method, const std::wstring& url, const std::string* body,
              std::string& respBody, DWORD& status, std::wstring& loc, std::string& err) {
    respBody.clear();
    status = 0;
    loc.clear();

    wchar_t host[256] = {0};
    wchar_t path[1024] = {0};
    wchar_t extra[4096] = {0};
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;   uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;    uc.dwUrlPathLength = 1024;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        err = "웹앱 주소 형식이 올바르지 않습니다.";
        return false;
    }
    std::wstring fullPath = std::wstring(path) + extra;

    WinHttpHandle ses;
    ses.h = WinHttpOpen(L"DiaScan/1.10", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses.h) { err = "WinHTTP 초기화 실패"; return false; }

    WinHttpHandle con;
    con.h = WinHttpConnect(ses.h, host, uc.nPort, 0);
    if (!con.h) { err = "서버에 연결할 수 없습니다."; return false; }

    WinHttpHandle req;
    req.h = WinHttpOpenRequest(con.h, method, fullPath.c_str(), nullptr,
                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                               uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!req.h) { err = "요청 생성 실패"; return false; }

    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    WinHttpSetTimeouts(req.h, 10000, 10000, 30000, 60000);

    static const wchar_t kHdr[] = L"Content-Type: application/json; charset=utf-8\r\n";
    LPCWSTR hdr   = body ? kHdr : WINHTTP_NO_ADDITIONAL_HEADERS;
    DWORD hdrLen  = body ? (DWORD)-1 : 0;
    LPVOID data   = body ? (LPVOID)body->data() : WINHTTP_NO_REQUEST_DATA;
    DWORD dataLen = body ? (DWORD)body->size() : 0;

    if (!WinHttpSendRequest(req.h, hdr, hdrLen, data, dataLen, dataLen, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        err = "전송 실패 (인터넷 연결을 확인하세요, 오류 코드 " + std::to_string(GetLastError()) + ")";
        return false;
    }

    DWORD sz = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);

    if (status == 301 || status == 302 || status == 303) {
        std::wstring buf(4096, L'\0');
        DWORD len = (DWORD)(buf.size() * sizeof(wchar_t));
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                buf.data(), &len, WINHTTP_NO_HEADER_INDEX)) {
            buf.resize(len / sizeof(wchar_t));
            loc = buf;
        }
    }

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD rd = 0;
        if (!WinHttpReadData(req.h, chunk.data(), avail, &rd) || rd == 0) break;
        respBody.append(chunk.data(), rd);
        if (respBody.size() > 65536) break;
    }
    return true;
}

bool HttpPostJson(const std::wstring& url, const std::string& body,
                  std::string& resp, DWORD& status, std::string& err) {
    std::wstring cur = url;
    bool isPost = true;
    for (int hop = 0; hop < 4; ++hop) {
        std::wstring loc;
        if (!HttpOnce(isPost ? L"POST" : L"GET", cur, isPost ? &body : nullptr,
                      resp, status, loc, err)) return false;
        if ((status == 301 || status == 302 || status == 303) && !loc.empty()) {
            cur = loc;
            isPost = false;
            continue;
        }
        return true;
    }
    err = "리다이렉트가 너무 많습니다.";
    return false;
}

std::string BuildSheetJson(const std::string& tokenUtf8, int& rowCount) {
    std::string j = "{\"token\":\"" + JsonEscape(tokenUtf8) + "\",\"rows\":[";
    rowCount = 0;
    bool first = true;
    for (const auto& p : g_app->cfg.phones) {
        if (!first) j += ",";
        first = false;
        j += "{\"serial\":\"" + JsonEscape(p.serial) + "\"";
        j += ",\"server\":\"" + JsonEscape(p.server_name) + "\"";
        j += ",\"char\":\"" + JsonEscape(p.char_name) + "\"";
        if (p.last_ok_epoch > 0) {
            j += ",\"dia\":" + std::to_string((long long)p.last_dia);
            j += ",\"checked\":\"" + FormatLocalTime((time_t)p.last_ok_epoch, "%Y-%m-%d %H:%M:%S") + "\"";
        } else {
            j += ",\"dia\":null,\"checked\":\"\"";
        }
        j += "}";
        ++rowCount;
    }
    j += "]}";
    return j;
}

void SendToSheetAsync(bool manual) {
    if (!g_app) return;
    const SheetSyncCfg& sc = g_app->sheetCfg;
    if (sc.url.empty() || sc.token.empty()) {
        if (manual) SetMainStatus("시트 연동 주소/토큰이 비어 있습니다. [시트연동] 버튼에서 입력해 주세요.");
        return;
    }
    if (g_app->cfg.phones.empty()) {
        if (manual) SetMainStatus("전송할 기기 목록이 없습니다.");
        return;
    }
    if (g_app->sheetSending.exchange(true)) {
        if (manual) SetMainStatus("이미 시트로 전송 중입니다.");
        return;
    }

    int rowCount = 0;
    std::string body = BuildSheetJson(WideToUtf8(sc.token), rowCount);
    std::wstring url = sc.url;
    HWND hwndNotify = g_app->hwndMain;
    SetMainStatus("시트로 전송 중... (" + std::to_string(rowCount) + "대)");

    std::thread([hwndNotify, url, body, rowCount]() {
        std::string resp, err;
        DWORD status = 0;
        bool ok = HttpPostJson(url, body, resp, status, err);

        auto* msg = new std::string();
        if (!ok) {
            *msg = "시트 전송 실패: " + err;
        } else if (resp.compare(0, 2, "ok") == 0) {
            *msg = "시트 전송 완료: " + std::to_string(rowCount) + "대 (" +
                   FormatLocalTime(time(nullptr), "%H:%M:%S") + ")";
        } else if (resp.find("forbidden") != std::string::npos) {
            *msg = "시트 전송 거부됨: 토큰이 Apps Script의 TOKEN과 다릅니다.";
        } else {
            std::string head = resp.substr(0, 120);
            for (char& ch : head) if (ch == '\n' || ch == '\r') ch = ' ';
            *msg = "시트 응답 이상 (HTTP " + std::to_string(status) + "): " + head +
                   " (웹앱 배포 주소와 접근 권한(모든 사용자)을 확인하세요.)";
        }
        PostMessageW(hwndNotify, WM_APP_SHEET_DONE, ok ? 1 : 0, (LPARAM)msg);
    }).detach();
}

struct SheetModalState {
    bool accepted = false;
    bool sendNow = false;
    std::wstring url;
    std::wstring token;
    bool autoSend = false;
    HWND edUrl = nullptr;
    HWND edToken = nullptr;
    HWND chkAuto = nullptr;
};

LRESULT CALLBACK SheetModalProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<SheetModalState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<SheetModalState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id) {
            HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                     hwnd, (HMENU)(INT_PTR)id, g_app->hInst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
            return c;
        };

        mk(L"STATIC", L"Apps Script 웹앱 주소 (https://script.google.com/macros/s/.../exec):", 0, 16, 12, 480, 20, 0);
        st->edUrl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->url.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 16, 34, 480, 26, hwnd, (HMENU)201, g_app->hInst, nullptr);
        SendMessageW(st->edUrl, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);

        mk(L"STATIC", L"토큰 (Apps Script의 TOKEN 값과 똑같이):", 0, 16, 70, 480, 20, 0);
        st->edToken = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->token.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 16, 92, 480, 26, hwnd, (HMENU)202, g_app->hInst, nullptr);
        SendMessageW(st->edToken, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);

        st->chkAuto = mk(L"BUTTON", L"스캔이 끝나면 자동으로 시트에 전송", BS_AUTOCHECKBOX | WS_TABSTOP, 16, 128, 330, 22, 203);
        SendMessageW(st->chkAuto, BM_SETCHECK, st->autoSend ? BST_CHECKED : BST_UNCHECKED, 0);

        mk(L"BUTTON", L"저장", BS_DEFPUSHBUTTON | WS_TABSTOP, 188, 168, 90, 30, IDOK);
        mk(L"BUTTON", L"저장 후 지금 전송", BS_PUSHBUTTON | WS_TABSTOP, 282, 168, 132, 30, 301);
        mk(L"BUTTON", L"취소", BS_PUSHBUTTON | WS_TABSTOP, 418, 168, 78, 30, IDCANCEL);
        SetFocus(st->edUrl);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if ((id == IDOK || id == 301) && st) {
            st->url = Utf8ToWide(GetWndTextUtf8(st->edUrl));
            st->token = Utf8ToWide(GetWndTextUtf8(st->edToken));
            st->autoSend = (SendMessageW(st->chkAuto, BM_GETCHECK, 0, 0) == BST_CHECKED);

            if (!st->url.empty()) {
                if (st->url.rfind(L"https://", 0) != 0) {
                    MessageBoxW(hwnd, L"웹앱 주소는 https:// 로 시작해야 합니다.", L"시트 연동", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                if (st->token.empty()) {
                    MessageBoxW(hwnd, L"토큰을 입력해 주세요.", L"시트 연동", MB_OK | MB_ICONWARNING);
                    return 0;
                }
            }
            st->accepted = true;
            st->sendNow = (id == 301);
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void OpenSheetModal() {
    if (!g_app || !g_app->hwndMain) return;
    SheetModalState st;
    st.url = g_app->sheetCfg.url;
    st.token = g_app->sheetCfg.token;
    st.autoSend = g_app->sheetCfg.autoSend;

    RECT pr{};
    GetWindowRect(g_app->hwndMain, &pr);
    int w = 530, h = 250;
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    EnableWindow(g_app->hwndMain, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, L"DiaScanSheetModalCls", L"구글 시트 연동 설정",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, g_app->hwndMain, nullptr, g_app->hInst, &st
    );

    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(g_app->hwndMain, TRUE);
    SetForegroundWindow(g_app->hwndMain);

    if (st.accepted) {
        g_app->sheetCfg.url = st.url;
        g_app->sheetCfg.token = st.token;
        g_app->sheetCfg.autoSend = st.autoSend;
        SaveSheetCfg(g_app->sheetCfg);
        SetMainStatus("시트 연동 설정이 저장되었습니다.");
        if (st.sendNow) SendToSheetAsync(true);
    }
}



// ============================================================================
// ADB Device Import & Parallel Diamond Scanning
// ============================================================================
void SyncMainControlsToConfig() {
    if (!g_app) return;
    int iv = std::atoi(GetWndTextUtf8(g_app->edInterval).c_str());
    if (iv >= 5 && iv <= 86400) g_app->cfg.auto_interval_sec = iv;

    g_app->cfg.highlight_on_select = (SendMessageW(g_app->chkHiliteSel, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app->cfg.use_min_win_height = (SendMessageW(g_app->chkMinHeight, BM_GETCHECK, 0, 0) == BST_CHECKED);
    int mh = std::atoi(GetWndTextUtf8(g_app->edMinHeight).c_str());
    if (mh >= 100 && mh <= 4000) g_app->cfg.scrcpy_min_height = mh;
}

void UpdateScanButtonsState() {
    if (!g_app) return;
    bool busy = g_app->scanRunning.load();
    EnableWindow(g_app->btnAdbLoad, !busy);
    EnableWindow(g_app->btnAddDev, !busy);
    EnableWindow(g_app->btnDelDev, !busy);
    EnableWindow(g_app->btnMaximize, !busy);
    EnableWindow(g_app->btnScanSel, !busy);
    EnableWindow(g_app->btnScanAll, !busy);
}

void LoadAdbDevicesIntoList() {
    if (!g_app) return;
    std::string resolveDesc;
    std::wstring adbExe = ResolveBestAdbPath(g_app->cfg, g_app->runtimeDir, resolveDesc);
    if (adbExe.empty()) {
        SetMainStatus("adb.exe를 찾을 수 없습니다. 상세 설정에서 ADB 경로를 확인해 주세요.");
        return;
    }

    SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::vector<AdbDeviceInfo> devs;
    std::string err;
    bool ok = ListAdbDevices(adbExe, devs, err);
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));

    if (!ok) {
        SetMainStatus("ADB 기기 조회 실패: " + err);
        return;
    }

    int added = 0;
    int online = 0;
    for (const auto& d : devs) {
        if (d.state == "device") online++;
        if (FindPhoneIndexBySerial(d.serial) < 0) {
            PhoneEntry pe;
            pe.serial = d.serial;
            g_app->cfg.phones.push_back(pe);
            added++;
        }
    }

    int sel = LvGetSelectedRow(g_app->lvPhones);
    if (sel < 0 && !g_app->cfg.phones.empty()) sel = 0;
    RebuildMainListView(sel);
    SaveConfigSilent();

    char buf[256];
    std::snprintf(buf, sizeof(buf), "ADB 기기 불러오기 완료: 연결 %d대 (신규 %d대 추가, 총 목록 %d대)",
        online, added, (int)g_app->cfg.phones.size());
    SetMainStatus(buf);
}

void StartScanAsync(const std::vector<int>& targetRows) {
    if (!g_app || g_app->scanRunning.load()) return;
    if (targetRows.empty()) {
        SetMainStatus("스캔할 휴대폰이 없습니다. 먼저 [ADB 불러오기]를 눌러주세요.");
        return;
    }
    if (!g_app->ocr.IsReady()) {
        SetMainStatus("OCR 엔진 초기화 실패: " + g_app->ocrInitErr);
        return;
    }

    SyncMainControlsToConfig();
    SaveConfigSilent();

    std::string adbDesc;
    std::wstring adbExe = ResolveBestAdbPath(g_app->cfg, g_app->runtimeDir, adbDesc);
    if (adbExe.empty()) {
        SetMainStatus("adb.exe 경로를 찾을 수 없습니다.");
        return;
    }

    std::vector<WindowEntry> winSnap;
    if (g_app->cfg.use_min_win_height) {
        winSnap = ListAllTitledWindows();
    }

    struct JobItem {
        std::string serial;
    };
    std::vector<JobItem> jobs;
    for (int r : targetRows) {
        if (r >= 0 && r < (int)g_app->cfg.phones.size()) {
            jobs.push_back({ g_app->cfg.phones[r].serial });
        }
    }
    if (jobs.empty()) return;

    AppConfig cfgSnap = g_app->cfg;
    HWND hwndNotify = g_app->hwndMain;

    g_app->scanRunning.store(true);
    g_app->scanStopReq.store(false);
    g_app->scanDoneCount = 0;
    g_app->scanTotalCount = (int)jobs.size();
    g_app->scanSuccessCount = 0;
    UpdateScanButtonsState();

    char startMsg[160];
    std::snprintf(startMsg, sizeof(startMsg), "다이아 스캔 진행 중... (0 / %d)", (int)jobs.size());
    SetMainStatus(startMsg);

    std::thread([adbExe, cfgSnap, winSnap, jobs, hwndNotify]() {
        std::atomic<size_t> nextIdx{0};
        size_t numWorkers = std::min<size_t>(4, jobs.size());
        std::vector<std::thread> pool;
        pool.reserve(numWorkers);

        for (size_t w = 0; w < numWorkers; ++w) {
            pool.emplace_back([&]() {
                while (!g_app->scanStopReq.load()) {
                    size_t idx = nextIdx.fetch_add(1);
                    if (idx >= jobs.size()) break;

                    const std::string& serial = jobs[idx].serial;
                    auto* msg = new ScanRowMsg();
                    msg->serial = serial;

                    if (cfgSnap.use_min_win_height) {
                        ScrcpyWindowCheck chk = CheckScrcpyWindowForSerial(
                            serial, cfgSnap.scrcpy_min_height, "", &winSnap);
                        if (!chk.found || chk.minimized || !chk.meets_size) {
                            msg->skippedSmallWin = true;
                            PostMessageW(hwndNotify, WM_APP_SCAN_ROW_DONE, 0, (LPARAM)msg);
                            continue;
                        }
                    }

                    std::vector<uint8_t> pngBytes;
                    bool capBlocked = false;
                    std::string capErr;
                    if (!CaptureScreenPngViaAdb(adbExe, serial, pngBytes, capBlocked, capErr)) {
                        msg->blackScreen = capBlocked;
                        msg->err = capErr;
                        PostMessageW(hwndNotify, WM_APP_SCAN_ROW_DONE, 0, (LPARAM)msg);
                        continue;
                    }

                    ImageBuffer img;
                    std::string decErr;
                    if (!LoadImageFromMemory(pngBytes.data(), pngBytes.size(), img, decErr)) {
                        msg->err = decErr;
                        PostMessageW(hwndNotify, WM_APP_SCAN_ROW_DONE, 0, (LPARAM)msg);
                        continue;
                    }

                    if (IsBlackScreenCapture(img)) {
                        msg->blackScreen = true;
                        PostMessageW(hwndNotify, WM_APP_SCAN_ROW_DONE, 0, (LPARAM)msg);
                        continue;
                    }

                    RectPct roi;
                    std::string profSrc;
                    ResolveActiveDiaRoi(cfgSnap, serial, img.width, img.height, roi, profSrc);

                    ImageBuffer crop = CropByPct(img, roi, cfgSnap.trim_black_bars);
                    GrayImage usedGray;
                    ImageBuffer usedPrev;
                    DiaOcrResult dRes = g_app->ocr.RecognizeDiamond(
                        crop, cfgSnap.upscale_factor, (PreprocMode)cfgSnap.dia_preproc_mode,
                        cfgSnap.dia_threshold, cfgSnap.dia_multipass, usedGray, usedPrev
                    );

                    if (dRes.ok) {
                        msg->ok = true;
                        msg->val = dRes.numeric_value;
                        msg->fmt = dRes.formatted_number;
                        // 신뢰도 60 이상이고 쉼표 형식이 맞아야 유효로 간주
                        msg->diaValid = (dRes.confidence >= 60) && IsGroupedNumber(dRes.raw_text);
                    } else {
                        msg->err = "다이아 미검출";
                    }
                    PostMessageW(hwndNotify, WM_APP_SCAN_ROW_DONE, 0, (LPARAM)msg);
                }
            });
        }

        for (auto& t : pool) {
            if (t.joinable()) t.join();
        }
        PostMessageW(hwndNotify, WM_APP_SCAN_ALL_DONE, 0, 0);
    }).detach();
}

// ============================================================================
// Detail Settings Window (다이아 인식 상세 설정)
// ============================================================================
void BlitImageFit(HDC hdc, const RECT& box, const ImageBuffer& img, RECT* outDrawnRect = nullptr) {
    HBRUSH bgBr = CreateSolidBrush(RGB(22, 26, 33));
    FillRect(hdc, &box, bgBr);
    DeleteObject(bgBr);

    if (img.empty()) {
        if (outDrawnRect) *outDrawnRect = {0, 0, 0, 0};
        return;
    }

    int bw = box.right - box.left;
    int bh = box.bottom - box.top;
    if (bw <= 4 || bh <= 4) return;

    double sx = (double)(bw - 4) / (double)img.width;
    double sy = (double)(bh - 4) / (double)img.height;
    double scale = std::min(sx, sy);

    int dw = std::max(1, (int)std::round(img.width * scale));
    int dh = std::max(1, (int)std::round(img.height * scale));
    int dx = box.left + (bw - dw) / 2;
    int dy = box.top + (bh - dh) / 2;

    if (outDrawnRect) *outDrawnRect = { dx, dy, dx + dw, dy + dh };

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = img.width;
    bmi.bmiHeader.biHeight = -img.height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(hdc, HALFTONE);
    SetBrushOrgEx(hdc, 0, 0, nullptr);
    StretchDIBits(hdc, dx, dy, dw, dh, 0, 0, img.width, img.height,
                  img.bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
}

// GrayImage를 박스 안에 비율 유지 축소하여 그리는 헬퍼
void BlitGrayFit(HDC hdc, const RECT& box, const GrayImage& g) {
    if (g.empty()) return;
    ImageBuffer ib;
    ib.width = g.width; ib.height = g.height;
    ib.bgra.resize((size_t)g.width * g.height * 4);
    for (size_t k = 0; k < (size_t)g.width * g.height; ++k) {
        uint8_t v = g.data[k];
        ib.bgra[k * 4 + 0] = v; // B
        ib.bgra[k * 4 + 1] = v; // G
        ib.bgra[k * 4 + 2] = v; // R
        ib.bgra[k * 4 + 3] = 255; // A
    }
    BlitImageFit(hdc, box, ib);
}

void SyncDetailRoiEdits() {
    if (!g_app || !g_app->hwndDetail) return;
    auto setF = [](HWND h, double v) {
        char b[32];
        std::snprintf(b, sizeof(b), "%.2f", v);
        SetWindowTextW(h, Utf8ToWide(b).c_str());
    };
    setF(g_app->detEdX, g_app->detailRoi.x);
    setF(g_app->detEdY, g_app->detailRoi.y);
    setF(g_app->detEdW, g_app->detailRoi.w);
    setF(g_app->detEdH, g_app->detailRoi.h);
}

void ReadDetailPreprocControls() {
    if (!g_app || !g_app->hwndDetail) return;
    int upSel = (int)SendMessageW(g_app->detCbUpscale, CB_GETCURSEL, 0, 0);
    g_app->cfg.upscale_factor = (upSel == 0) ? 2 : ((upSel == 2) ? 4 : 3);

    int pmSel = (int)SendMessageW(g_app->detCbPreproc, CB_GETCURSEL, 0, 0);
    if (pmSel >= 0 && pmSel <= 3) g_app->cfg.dia_preproc_mode = pmSel;

    int th = std::atoi(GetWndTextUtf8(g_app->detEdThresh).c_str());
    g_app->cfg.dia_threshold = std::clamp(th, 40, 245);

    g_app->cfg.dia_multipass = (SendMessageW(g_app->detChkMultipass, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app->cfg.trim_black_bars = (SendMessageW(g_app->detChkTrimBars, BM_GETCHECK, 0, 0) == BST_CHECKED);
}

void RunDetailOcrAndPreview() {
    if (!g_app || !g_app->hwndDetail) return;
    ReadDetailPreprocControls();

    if (g_app->detailImg.empty()) {
        g_app->detailRes = DiaOcrResult{};
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    g_app->detailBlackScreen = IsBlackScreenCapture(g_app->detailImg);
    if (g_app->detailBlackScreen) {
        g_app->detailRes = DiaOcrResult{};
        g_app->detailInfoLine = "절전모드 또는 보안(검은) 화면입니다. 휴대폰 화면을 켜고 다시 캡처하세요.";
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    g_app->detailCropRaw = CropByPct(g_app->detailImg, g_app->detailRoi, g_app->cfg.trim_black_bars);
    GrayImage gDia;
    g_app->detailRes = g_app->ocr.RecognizeDiamond(
        g_app->detailCropRaw,
        g_app->cfg.upscale_factor,
        (PreprocMode)g_app->cfg.dia_preproc_mode,
        g_app->cfg.dia_threshold,
        g_app->cfg.dia_multipass,
        gDia,
        g_app->detailCropPrev
    );

    if (g_app->detailRes.ok) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "인식 성공: %s 다이아 (신뢰도 %d%%, %.0fms) | 해상도 %dx%d | 프로필: %s",
            g_app->detailRes.formatted_number.c_str(),
            g_app->detailRes.confidence,
            g_app->detailRes.elapsed_ms,
            g_app->detailImg.width, g_app->detailImg.height,
            g_app->detailProfSource.c_str());
        g_app->detailInfoLine = buf;

        int idx = FindPhoneIndexBySerial(g_app->detailSerial);
        if (idx >= 0) {
            auto& p = g_app->cfg.phones[idx];
            CommitDia(p, g_app->detailRes.numeric_value, g_app->detailRes.formatted_number);
            RefreshMainListRow(idx);
            UpdateDiamondHeaderSum();
            UpdateServerDiaStatus();
            SaveConfigSilent();
        }
    } else {
        g_app->detailInfoLine = "다이아 숫자를 읽지 못했습니다. 초록색 박스를 숫자에만 딱 맞게 드래그하거나 임계값을 조절하세요.";
    }

    InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
}

void CapturePhoneIntoDetail() {
    if (!g_app || !g_app->hwndDetail) return;
    if (g_app->detailSerial.empty()) {
        g_app->detailInfoLine = "선택된 휴대폰 시리얼이 없습니다.";
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    std::string adbDesc;
    std::wstring adbExe = ResolveBestAdbPath(g_app->cfg, g_app->runtimeDir, adbDesc);
    if (adbExe.empty()) {
        g_app->detailInfoLine = "adb.exe를 찾을 수 없습니다. 우측 상단 [ADB경로...]로 지정하세요.";
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::vector<uint8_t> png;
    bool capBlocked = false;
    std::string err;
    bool ok = CaptureScreenPngViaAdb(adbExe, g_app->detailSerial, png, capBlocked, err);
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));

    if (!ok) {
        g_app->detailInfoLine = "ADB 화면 캡처 실패 (" + g_app->detailSerial + "): " + err;
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    ImageBuffer img;
    if (!LoadImageFromMemory(png.data(), png.size(), img, err)) {
        g_app->detailInfoLine = "캡처 이미지 디코딩 실패: " + err;
        InvalidateRect(g_app->hwndDetail, nullptr, FALSE);
        return;
    }

    g_app->detailImg = std::move(img);
    ResolveActiveDiaRoi(g_app->cfg, g_app->detailSerial,
                        g_app->detailImg.width, g_app->detailImg.height,
                        g_app->detailRoi, g_app->detailProfSource);
    SyncDetailRoiEdits();
    RunDetailOcrAndPreview();
}

void LoadPhoneIntoDetail(int rowIdx, bool autoCapture = true) {
    if (!g_app || !g_app->hwndDetail) return;
    if (rowIdx < 0 || rowIdx >= (int)g_app->cfg.phones.size()) return;

    g_app->detailRowIdx = rowIdx;
    const auto& p = g_app->cfg.phones[rowIdx];
    g_app->detailSerial = p.serial;

    std::string titleUtf8 = "다이아 인식 상세 설정 — #" + std::to_string(rowIdx + 1) + "  " + p.serial;
    SetWindowTextW(g_app->hwndDetail, Utf8ToWide(titleUtf8).c_str());

    std::string badge = "No." + std::to_string(rowIdx + 1) + "   시리얼: " + p.serial;
    SetWindowTextW(g_app->detLblSerial, Utf8ToWide(badge).c_str());
    SetWindowTextW(g_app->detEdChar, Utf8ToWide(p.char_name).c_str());

    int w = g_app->detailImg.empty() ? 1920 : g_app->detailImg.width;
    int h = g_app->detailImg.empty() ? 1080 : g_app->detailImg.height;
    ResolveActiveDiaRoi(g_app->cfg, g_app->detailSerial, w, h, g_app->detailRoi, g_app->detailProfSource);
    SyncDetailRoiEdits();

    if (autoCapture) {
        CapturePhoneIntoDetail();
    } else {
        InvalidateRect(g_app->hwndDetail, nullptr, TRUE);
    }
}

void LayoutDetailControls(HWND hwnd) {
    if (!g_app) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;
    if (W < 400 || H < 300) return;

    const int pad = 10;
    const int topBarH = 44;
    const int rightW = 392;
    const int coordH = 30;     // X/Y/W/H 입력 행 높이
    const int tmplH  = 124;    // 템플릿 띠 높이

    // ---- 상단 바 (기존 그대로) ----
    MoveWindow(g_app->detLblSerial, pad, 12, 224, 24, TRUE);
    MoveWindow(g_app->detEdChar, 290, 9, 138, 26, TRUE);
    MoveWindow(g_app->detBtnCharSave, 432, 8, 50, 28, TRUE);
    MoveWindow(g_app->detBtnLocate, 488, 8, 96, 28, TRUE);
    MoveWindow(g_app->detBtnCapture, 590, 8, 148, 28, TRUE);
    MoveWindow(g_app->detBtnOpenImg, 744, 8, 88, 28, TRUE);
    int adbX = std::max(838, W - 268);
    MoveWindow(g_app->detCbAdbMode, adbX, 9, 178, 180, TRUE);
    MoveWindow(g_app->detBtnAdbBrowse, adbX + 182, 8, 76, 28, TRUE);

    // ---- 왼쪽 열: 아래에서 위로 쌓기 ----
    int leftW        = std::max(320, W - rightW - pad * 3);
    int canvasTop    = topBarH + 6;
    int tmplTop      = H - pad - tmplH;        // 템플릿 띠 맨 위
    int coordTop     = tmplTop - 8 - coordH;   // 좌표 입력 행 맨 위
    int canvasBottom = coordTop - 8;           // 캔버스 맨 아래

    g_app->rcDetCanvas = { pad, canvasTop, pad + leftW, canvasBottom };
    g_app->rcDetTmpl   = { pad, tmplTop, pad + leftW, H - pad };
    g_app->rcDetRight  = { pad + leftW + pad, canvasTop, W - pad, H - pad };

    // 좌표 입력 행 (컨트롤 y = canvasBottom + 8 = coordTop)
    int cy = canvasBottom + 8;
    int cx = pad + 92;
    MoveWindow(g_app->detEdX, cx,       cy, 52, 24, TRUE);
    MoveWindow(g_app->detEdY, cx + 72,  cy, 52, 24, TRUE);
    MoveWindow(g_app->detEdW, cx + 144, cy, 52, 24, TRUE);
    MoveWindow(g_app->detEdH, cx + 216, cy, 52, 24, TRUE);
    MoveWindow(g_app->detBtnApplyRoi, cx + 274, cy - 1, 64, 26, TRUE);
    MoveWindow(g_app->detChkTrimBars, cx + 346, cy + 2, 185, 22, TRUE);

    // 템플릿 띠 컨트롤
    int tx = g_app->rcDetTmpl.left + 12;
    int ty = g_app->rcDetTmpl.top + 30;
    MoveWindow(g_app->detBtnTmplMode,  tx,       ty, 150, 28, TRUE);
    MoveWindow(g_app->detCbTmplLabel,  tx + 158, ty, 110, 220, TRUE);  // 콤보 높이 = 드롭다운 목록 높이
    MoveWindow(g_app->detBtnTmplSave,  tx + 276, ty, 130, 28, TRUE);
    MoveWindow(g_app->detBtnTmplClear, tx + 412, ty, 110, 28, TRUE);

    // ---- 오른쪽 열 (템플릿 카드 없음) ----
    int rx = g_app->rcDetRight.left + 12;
    int rw = rightW - 24;
    int ry = g_app->rcDetRight.top;

    int preTop = ry + 226;
    MoveWindow(g_app->detCbUpscale, rx + 74, preTop + 28, 128, 160, TRUE);
    MoveWindow(g_app->detEdThresh,  rx + 266, preTop + 28, 52, 24, TRUE);
    MoveWindow(g_app->detCbPreproc, rx + 74, preTop + 60, rw - 74, 180, TRUE);
    MoveWindow(g_app->detChkMultipass, rx, preTop + 92, 195, 22, TRUE);
    MoveWindow(g_app->detBtnReOcr, rx + rw - 132, preTop + 89, 132, 28, TRUE);

    int saveTop = preTop + 134;
    int halfW = (rw - 8) / 2;
    MoveWindow(g_app->detBtnSaveGlobal, rx, saveTop + 48, rw, 30, TRUE);
    MoveWindow(g_app->detBtnSaveRes,    rx, saveTop + 84, halfW, 30, TRUE);
    MoveWindow(g_app->detBtnSaveSerial, rx + halfW + 8, saveTop + 84, halfW, 30, TRUE);
    MoveWindow(g_app->detBtnResetProf,  rx, saveTop + 120, 170, 26, TRUE);

    MoveWindow(g_app->detBtnClose, rx + rw - 148, H - pad - 36, 148, 34, TRUE);
}

void PaintDetailWindow(HWND hwnd, HDC hdcWin) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;

    HDC hdc = CreateCompatibleDC(hdcWin);
    HBITMAP hbm = CreateCompatibleBitmap(hdcWin, W, H);
    HGDIOBJ oldBm = SelectObject(hdc, hbm);

    FillRect(hdc, &rc, g_app->brBg);
    SetBkMode(hdc, TRANSPARENT);

    SelectObject(hdc, g_app->fUiBold);
    SetTextColor(hdc, RGB(35, 42, 52));
    RECT rcCharLbl = { 238, 12, 288, 34 };
    DrawTextW(hdc, L"캐릭명:", -1, &rcCharLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    int cy = g_app->rcDetCanvas.bottom + 11;
    int cx = g_app->rcDetCanvas.left;
    SelectObject(hdc, g_app->fSmall);
    SetTextColor(hdc, RGB(45, 55, 68));
    TextOutW(hdc, cx, cy, L"다이아 영역(%)", 9);
    TextOutW(hdc, cx + 78,  cy, L"X", 1);
    TextOutW(hdc, cx + 150, cy, L"Y", 1);
    TextOutW(hdc, cx + 220, cy, L"W", 1);
    TextOutW(hdc, cx + 294, cy, L"H", 1);

    BlitImageFit(hdc, g_app->rcDetCanvas, g_app->detailImg, &g_app->rcDetImgDraw);

    if (g_app->detailImg.empty()) {
        SelectObject(hdc, g_app->fUiBold);
        SetTextColor(hdc, RGB(210, 218, 230));
        DrawTextW(hdc,
            L"상단 [▶ 지금 캡처 + 인식] 버튼을 누르거나 이미지를 열어주세요.\n"
            L"화면 위에서 마우스로 다이아 숫자 영역을 드래그하면 즉시 인식됩니다.",
            -1, &g_app->rcDetCanvas, DT_CENTER | DT_VCENTER);
    } else {
        RECT pxRoi{};
        CropByPct(g_app->detailImg, g_app->detailRoi, g_app->cfg.trim_black_bars, &pxRoi);

        const RECT& ir = g_app->rcDetImgDraw;
        int iw = ir.right - ir.left;
        int ih = ir.bottom - ir.top;
        if (iw > 4 && ih > 4 && g_app->detailImg.width > 0 && g_app->detailImg.height > 0) {
            int rx1 = ir.left + (int)std::round((double)pxRoi.left   * iw / g_app->detailImg.width);
            int ry1 = ir.top  + (int)std::round((double)pxRoi.top    * ih / g_app->detailImg.height);
            int rx2 = ir.left + (int)std::round((double)pxRoi.right  * iw / g_app->detailImg.width);
            int ry2 = ir.top  + (int)std::round((double)pxRoi.bottom * ih / g_app->detailImg.height);

            HPEN penGreen = CreatePen(PS_SOLID, 2, RGB(0, 235, 118));
            HGDIOBJ oldPen = SelectObject(hdc, penGreen);
            HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, rx1, ry1, rx2, ry2);
            SelectObject(hdc, oldBr);
            SelectObject(hdc, oldPen);
            DeleteObject(penGreen);

            int tagTop = (ry1 - ir.top >= 20) ? (ry1 - 20) : (ry2 + 2);
            RECT tagRc = { rx1, tagTop, rx1 + 88, tagTop + 19 };
            HBRUSH tagBr = CreateSolidBrush(RGB(0, 168, 84));
            FillRect(hdc, &tagRc, tagBr);
            DeleteObject(tagBr);
            SelectObject(hdc, g_app->fSmall);
            SetTextColor(hdc, RGB(255, 255, 255));
            DrawTextW(hdc, L"다이아 영역", -1, &tagRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        if (g_app->detDragging) {
            HPEN penDash = CreatePen(PS_DOT, 1, RGB(255, 230, 0));
            HGDIOBJ op = SelectObject(hdc, penDash);
            HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc,
                std::min(g_app->detDragStart.x, g_app->detDragCur.x),
                std::min(g_app->detDragStart.y, g_app->detDragCur.y),
                std::max(g_app->detDragStart.x, g_app->detDragCur.x),
                std::max(g_app->detDragStart.y, g_app->detDragCur.y));
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(penDash);
        }

        RECT bar = { g_app->rcDetCanvas.left, g_app->rcDetCanvas.bottom - 26, g_app->rcDetCanvas.right, g_app->rcDetCanvas.bottom };
        HBRUSH barBr = CreateSolidBrush(RGB(15, 20, 28));
        FillRect(hdc, &bar, barBr);
        DeleteObject(barBr);
        SelectObject(hdc, g_app->fSmall);
        SetTextColor(hdc, RGB(225, 235, 245));
        RECT barTxt = { bar.left + 8, bar.top, bar.right - 8, bar.bottom };
        DrawTextW(hdc, Utf8ToWide(g_app->detailInfoLine).c_str(), -1, &barTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    auto drawCard = [&](int x, int y, int w, int h, const wchar_t* title) {
        RECT c = { x, y, x + w, y + h };
        FillRect(hdc, &c, g_app->brWhite);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(214, 220, 228));
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, c.left, c.top, c.right, c.bottom);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(pen);

        SelectObject(hdc, g_app->fUiBold);
        SetTextColor(hdc, RGB(30, 41, 59));
        TextOutW(hdc, x + 12, y + 8, title, (int)wcslen(title));
    };

    int rx = g_app->rcDetRight.left;
    int rw = g_app->rcDetRight.right - g_app->rcDetRight.left;
    int ry = g_app->rcDetRight.top;

    drawCard(rx, ry, rw, 218, L"1. 다이아 인식 결과 (좌측 화면 마우스 드래그)");

    RECT rcVal = { rx + 14, ry + 32, rx + rw - 14, ry + 78 };
    SelectObject(hdc, g_app->fBigDia);
    if (g_app->detailBlackScreen) {
        SetTextColor(hdc, RGB(217, 119, 6));
        DrawTextW(hdc, L"캡처불가 (검은화면)", -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else if (g_app->detailRes.ok) {
        SetTextColor(hdc, RGB(13, 148, 72));
        std::wstring v = Utf8ToWide(g_app->detailRes.formatted_number);
        DrawTextW(hdc, v.c_str(), -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(hdc, g_app->fSmall);
        SetTextColor(hdc, RGB(90, 102, 118));
        char meta[128];
        std::snprintf(meta, sizeof(meta), "신뢰도 %d%%  |  %.0f ms", g_app->detailRes.confidence, g_app->detailRes.elapsed_ms);
        RECT rcMeta = { rx + 14, ry + 36, rx + rw - 14, ry + 74 };
        DrawTextW(hdc, Utf8ToWide(meta).c_str(), -1, &rcMeta, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    } else {
        SetTextColor(hdc, RGB(210, 45, 45));
        DrawTextW(hdc, g_app->detailImg.empty() ? L"대기중" : L"인식실패 (영역 재조정)", -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    int pvW = (rw - 34) / 2;
    SelectObject(hdc, g_app->fSmall);
    SetTextColor(hdc, RGB(75, 85, 99));
    std::wstring lbl1 = L"① 원본 크롭 이미지";
    std::wstring lbl2 = L"② 확대 + 흑백 전처리 (OCR 입력)";
    TextOutW(hdc, rx + 12, ry + 84, lbl1.c_str(), (int)lbl1.size());
    TextOutW(hdc, rx + 22 + pvW, ry + 84, lbl2.c_str(), (int)lbl2.size());

    RECT boxRaw  = { rx + 12, ry + 104, rx + 12 + pvW, ry + 206 };
    RECT boxPrev = { rx + 22 + pvW, ry + 104, rx + 22 + pvW * 2, ry + 206 };
    BlitImageFit(hdc, boxRaw, g_app->detailCropRaw);
    BlitImageFit(hdc, boxPrev, g_app->detailCropPrev);

    int preTop = ry + 226;
    drawCard(rx, preTop, rw, 126, L"2. 숫자 전처리 조율");
    SelectObject(hdc, g_app->fSmall);
    SetTextColor(hdc, RGB(55, 65, 81));
    TextOutW(hdc, rx + 12, preTop + 33, L"확대 배율:", 6);
    TextOutW(hdc, rx + 222, preTop + 33, L"임계값:", 4);
    TextOutW(hdc, rx + 12, preTop + 64, L"흑백 모드:", 6);

    int saveTop = preTop + 134;
    drawCard(rx, saveTop, rw, 158, L"3. 다이아 영역 저장 범위 (해상도별·기기별 지원)");
    SelectObject(hdc, g_app->fSmall);
    SetTextColor(hdc, RGB(15, 118, 110));
    std::string resTag = g_app->detailImg.empty()
        ? "미캡처"
        : MakeResKeyStr(g_app->detailImg.width, g_app->detailImg.height);
    std::string curProfLine = "적용 중: " + g_app->detailProfSource + "  (해상도: " + resTag + ")";
    RECT rcProf = { rx + 12, saveTop + 28, rx + rw - 12, saveTop + 46 };
    DrawTextW(hdc, Utf8ToWide(curProfLine).c_str(), -1, &rcProf, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // ---- 4. 템플릿 생성 섹션: 캔버스 아래 가로 띠 ----
    {
        const RECT& tr = g_app->rcDetTmpl;
        int tw = tr.right - tr.left;
        drawCard(tr.left, tr.top, tw, tr.bottom - tr.top, L"4. 폰트 템플릿 만들기");

        SelectObject(hdc, g_app->fSmall);
        SetTextColor(hdc, RGB(90, 102, 118));
        std::wstring info = Utf8ToWide(g_app->tmplInfo.empty()
            ? "템플릿 모드를 켜면 캡처한 숫자 영역이 글자별로 분할됩니다." : g_app->tmplInfo);
        RECT rcInfo = { tr.left + 190, tr.top + 8, tr.right - 12, tr.top + 26 };
        DrawTextW(hdc, info.c_str(), -1, &rcInfo, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        if (g_app->tmplMode) {
            const int box = 40, gap = 6;
            int x0 = tr.left + 12, y0 = tr.top + 64;
            int perRow = std::max(1, (tw - 24) / (box + gap));
            for (size_t i = 0; i < g_app->tmplDigits.size() && (int)i < perRow; ++i) {
                const auto& d = g_app->tmplDigits[i];
                if (d.empty()) continue;
                int col = (int)i % perRow;
                int px = x0 + col * (box + gap);
                int py = y0;

                // 테두리 (편집 중인 것은 빨강, 라벨 할당된 것은 초록)
                HPEN pen = CreatePen(PS_SOLID, 2,
                    (int)i == g_app->tmplEditIdx ? RGB(220, 50, 50) :
                    (i < g_app->tmplLabels.size() && g_app->tmplLabels[i] != 0) ? RGB(60, 180, 75) :
                    RGB(150, 150, 150));
                HGDIOBJ oldPen = SelectObject(hdc, pen);
                HBRUSH nullBr = (HBRUSH)GetStockObject(NULL_BRUSH);
                HGDIOBJ oldBr = SelectObject(hdc, nullBr);
                Rectangle(hdc, px, py, px + box, py + box);
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
                DeleteObject(pen);

                // 숫자 이미지 그리기 (비율 유지 축소)
                BlitGrayFit(hdc, { px, py, px + box, py + box }, d);

                // 라벨 문자
                if (i < g_app->tmplLabels.size() && g_app->tmplLabels[i] != 0) {
                    wchar_t lbl[2] = { (wchar_t)g_app->tmplLabels[i], 0 };
                    if (g_app->tmplLabels[i] == ',') lbl[0] = L',';
                    SetTextColor(hdc, RGB(60, 180, 75));
                    RECT rl = { px, py + box + 2, px + box, py + box + 14 };
                    DrawTextW(hdc, lbl, -1, &rl, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
        } else {
            SetTextColor(hdc, RGB(120, 60, 10));
            RECT rcHint = { tr.left + 12, tr.top + 64, tr.right - 12, tr.top + 82 };
            DrawTextW(hdc, L"템플릿 모드를 켜고 캡처한 화면에서 숫자를 분할하세요.", -1, &rcHint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }

    BitBlt(hdcWin, 0, 0, W, H, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, oldBm);
    DeleteObject(hbm);
    DeleteDC(hdc);
}

LRESULT CALLBACK DetailWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int id, DWORD exStyle = 0) {
            HWND c = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)id, g_app->hInst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
            return c;
        };

        g_app->detLblSerial = mk(L"STATIC", L"시리얼: -", SS_CENTERIMAGE, 0);
        SendMessageW(g_app->detLblSerial, WM_SETFONT, (WPARAM)g_app->fUiBold, TRUE);

        g_app->detEdChar = mk(L"EDIT", L"", ES_AUTOHSCROLL, IDC_DET_ED_CHAR, WS_EX_CLIENTEDGE);
        g_app->detBtnCharSave = mk(L"BUTTON", L"저장", BS_PUSHBUTTON, IDC_DET_BTN_CHAR_SAVE);
        g_app->detBtnLocate = mk(L"BUTTON", L"창 표시/앞으로", BS_PUSHBUTTON, IDC_DET_BTN_LOCATE);
        g_app->detBtnCapture = mk(L"BUTTON", L"▶ 지금 캡처 + 인식", BS_DEFPUSHBUTTON, IDC_DET_BTN_CAPTURE);
        g_app->detBtnOpenImg = mk(L"BUTTON", L"이미지 열기", BS_PUSHBUTTON, IDC_DET_BTN_OPEN_IMG);

        g_app->detCbAdbMode = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, IDC_DET_CB_ADB_MODE);
        SendMessageW(g_app->detCbAdbMode, CB_ADDSTRING, 0, (LPARAM)L"ADB: 자동(scrcpy 우선)");
        SendMessageW(g_app->detCbAdbMode, CB_ADDSTRING, 0, (LPARAM)L"ADB: 내장 adb 강제");
        SendMessageW(g_app->detCbAdbMode, CB_ADDSTRING, 0, (LPARAM)L"ADB: 수동 경로 지정");
        SendMessageW(g_app->detCbAdbMode, CB_SETCURSEL, AdbModeToIndex(g_app->cfg.adb_mode), 0);
        g_app->detBtnAdbBrowse = mk(L"BUTTON", L"ADB경로...", BS_PUSHBUTTON, IDC_DET_BTN_ADB_BROWSE);

        g_app->detEdX = mk(L"EDIT", L"4.35", ES_AUTOHSCROLL, IDC_DET_ED_X, WS_EX_CLIENTEDGE);
        g_app->detEdY = mk(L"EDIT", L"1.80", ES_AUTOHSCROLL, IDC_DET_ED_Y, WS_EX_CLIENTEDGE);
        g_app->detEdW = mk(L"EDIT", L"11.50", ES_AUTOHSCROLL, IDC_DET_ED_W, WS_EX_CLIENTEDGE);
        g_app->detEdH = mk(L"EDIT", L"5.00", ES_AUTOHSCROLL, IDC_DET_ED_H, WS_EX_CLIENTEDGE);
        g_app->detBtnApplyRoi = mk(L"BUTTON", L"수치적용", BS_PUSHBUTTON, IDC_DET_BTN_APPLY_ROI);
        g_app->detChkTrimBars = mk(L"BUTTON", L"노치 검은여백 자동제외", BS_AUTOCHECKBOX, IDC_DET_CHK_TRIM_BARS);
        SendMessageW(g_app->detChkTrimBars, BM_SETCHECK, g_app->cfg.trim_black_bars ? BST_CHECKED : BST_UNCHECKED, 0);

        g_app->detCbUpscale = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, IDC_DET_CB_UPSCALE);
        SendMessageW(g_app->detCbUpscale, CB_ADDSTRING, 0, (LPARAM)L"2배 확대");
        SendMessageW(g_app->detCbUpscale, CB_ADDSTRING, 0, (LPARAM)L"3배 확대 (권장)");
        SendMessageW(g_app->detCbUpscale, CB_ADDSTRING, 0, (LPARAM)L"4배 확대");
        int upIdx = (g_app->cfg.upscale_factor == 2) ? 0 : ((g_app->cfg.upscale_factor == 4) ? 2 : 1);
        SendMessageW(g_app->detCbUpscale, CB_SETCURSEL, upIdx, 0);

        g_app->detCbPreproc = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, IDC_DET_CB_PREPROC);
        SendMessageW(g_app->detCbPreproc, CB_ADDSTRING, 0, (LPARAM)L"자동 반전 + 대비강화");
        SendMessageW(g_app->detCbPreproc, CB_ADDSTRING, 0, (LPARAM)L"Otsu 자동 이진화");
        SendMessageW(g_app->detCbPreproc, CB_ADDSTRING, 0, (LPARAM)L"밝은 글씨 추출 (배경 제거 · 권장)");
        SendMessageW(g_app->detCbPreproc, CB_ADDSTRING, 0, (LPARAM)L"원본 명암 (반전없음)");
        SendMessageW(g_app->detCbPreproc, CB_SETCURSEL, std::clamp(g_app->cfg.dia_preproc_mode, 0, 3), 0);

        g_app->detEdThresh = mk(L"EDIT", Utf8ToWide(std::to_string(g_app->cfg.dia_threshold)).c_str(),
            ES_NUMBER | ES_AUTOHSCROLL, IDC_DET_ED_THRESH, WS_EX_CLIENTEDGE);
        g_app->detChkMultipass = mk(L"BUTTON", L"보조 전처리 자동 교차확인", BS_AUTOCHECKBOX, IDC_DET_CHK_MULTIPASS);
        SendMessageW(g_app->detChkMultipass, BM_SETCHECK, g_app->cfg.dia_multipass ? BST_CHECKED : BST_UNCHECKED, 0);
        g_app->detBtnReOcr = mk(L"BUTTON", L"전처리 다시 적용", BS_PUSHBUTTON, IDC_DET_BTN_REOCR);

        g_app->detBtnSaveGlobal = mk(L"BUTTON", L"전체 기기 기본값으로 저장 (공통 적용)", BS_PUSHBUTTON, IDC_DET_BTN_SAVE_GLOBAL);
        g_app->detBtnSaveRes    = mk(L"BUTTON", L"현재 해상도(WxH) 전용 저장", BS_PUSHBUTTON, IDC_DET_BTN_SAVE_RES);
        g_app->detBtnSaveSerial = mk(L"BUTTON", L"이 기기(시리얼) 전용 저장", BS_PUSHBUTTON, IDC_DET_BTN_SAVE_SERIAL);
        g_app->detBtnResetProf  = mk(L"BUTTON", L"전용 설정 해제(기본값 복귀)", BS_PUSHBUTTON, IDC_DET_BTN_RESET_PROF);
        g_app->detBtnClose      = mk(L"BUTTON", L"저장 후 닫기", BS_DEFPUSHBUTTON, IDC_DET_BTN_CLOSE);

        // 템플릿 생성 섹션
        g_app->detBtnTmplMode = mk(L"BUTTON", L"템플릿 모드 시작", BS_PUSHBUTTON, IDC_DET_BTN_TMPL_MODE);
        g_app->detCbTmplLabel = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, IDC_DET_CB_TMPL_LABEL);
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"0");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"1");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"2");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"3");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"4");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"5");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"6");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"7");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"8");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L"9");
        SendMessageW(g_app->detCbTmplLabel, CB_ADDSTRING, 0, (LPARAM)L", (쉼표)");
        SendMessageW(g_app->detCbTmplLabel, CB_SETCURSEL, 0, 0);
        g_app->detBtnTmplSave = mk(L"BUTTON", L"템플릿 저장 (.png)", BS_PUSHBUTTON, IDC_DET_BTN_TMPL_SAVE);
        g_app->detBtnTmplClear = mk(L"BUTTON", L"템플릿 초기화", BS_PUSHBUTTON, IDC_DET_BTN_TMPL_CLEAR);

        LayoutDetailControls(hwnd);
        return 0;
    }
    case WM_SIZE:
        LayoutDetailControls(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 960;
        mmi->ptMinTrackSize.y = 620;
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_CTLCOLORSTATIC: {
        HDC hdcStatic = (HDC)wParam;
        SetBkMode(hdcStatic, TRANSPARENT);
        SetTextColor(hdcStatic, RGB(30, 41, 59));
        return (LRESULT)g_app->brBg;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        PaintDetailWindow(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (!g_app->detailImg.empty() && PtInRect(&g_app->rcDetImgDraw, pt)) {
            g_app->detDragging = true;
            g_app->detDragStart = pt;
            g_app->detDragCur = pt;
            SetCapture(hwnd);
            InvalidateRect(hwnd, &g_app->rcDetCanvas, FALSE);
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (g_app->detDragging) {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            const RECT& ir = g_app->rcDetImgDraw;
            pt.x = std::clamp<LONG>(pt.x, ir.left, ir.right);
            pt.y = std::clamp<LONG>(pt.y, ir.top, ir.bottom);
            g_app->detDragCur = pt;
            InvalidateRect(hwnd, &g_app->rcDetCanvas, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (g_app->detDragging) {
            g_app->detDragging = false;
            ReleaseCapture();
            const RECT& ir = g_app->rcDetImgDraw;
            int iw = ir.right - ir.left;
            int ih = ir.bottom - ir.top;
            int x1 = std::min(g_app->detDragStart.x, g_app->detDragCur.x);
            int y1 = std::min(g_app->detDragStart.y, g_app->detDragCur.y);
            int x2 = std::max(g_app->detDragStart.x, g_app->detDragCur.x);
            int y2 = std::max(g_app->detDragStart.y, g_app->detDragCur.y);
            if (iw > 10 && ih > 10 && (x2 - x1) >= 4 && (y2 - y1) >= 4 && !g_app->detailImg.empty()) {
                RECT pxRect{};
                pxRect.left   = (LONG)std::round((double)(x1 - ir.left) * g_app->detailImg.width  / iw);
                pxRect.top    = (LONG)std::round((double)(y1 - ir.top)  * g_app->detailImg.height / ih);
                pxRect.right  = (LONG)std::round((double)(x2 - ir.left) * g_app->detailImg.width  / iw);
                pxRect.bottom = (LONG)std::round((double)(y2 - ir.top)  * g_app->detailImg.height / ih);
                g_app->detailRoi = PixelRectToPct(g_app->detailImg, pxRect, g_app->cfg.trim_black_bars);
                SyncDetailRoiEdits();
                RunDetailOcrAndPreview();
            } else {
                InvalidateRect(hwnd, &g_app->rcDetCanvas, FALSE);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        auto saveCharFromDetail = [&]() {
            int idx = FindPhoneIndexBySerial(g_app->detailSerial);
            if (idx >= 0) {
                g_app->cfg.phones[idx].char_name = GetWndTextUtf8(g_app->detEdChar);
                RefreshMainListRow(idx);
                SaveConfigSilent();
            }
        };

        if (id == IDC_DET_BTN_CHAR_SAVE) {
            saveCharFromDetail();
            g_app->detailInfoLine = "캐릭명이 저장되었습니다.";
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_LOCATE) {
            FlashScrcpyWindowForSerial(g_app->detailSerial, true, 3000);
            return 0;
        }
        if (id == IDC_DET_BTN_CAPTURE) {
            CapturePhoneIntoDetail();
            return 0;
        }
        if (id == IDC_DET_BTN_OPEN_IMG) {
            wchar_t fileBuf[MAX_PATH] = {0};
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"이미지 파일 (*.png;*.jpg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0모든 파일 (*.*)\0*.*\0";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                ImageBuffer img;
                std::string err;
                if (LoadImageFromFile(fileBuf, img, err)) {
                    g_app->detailImg = std::move(img);
                    ResolveActiveDiaRoi(g_app->cfg, g_app->detailSerial,
                        g_app->detailImg.width, g_app->detailImg.height,
                        g_app->detailRoi, g_app->detailProfSource);
                    SyncDetailRoiEdits();
                    RunDetailOcrAndPreview();
                }
            }
            return 0;
        }
        if (id == IDC_DET_CB_ADB_MODE && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageW(g_app->detCbAdbMode, CB_GETCURSEL, 0, 0);
            g_app->cfg.adb_mode = IndexToAdbMode(sel);
            SaveConfigSilent();
            return 0;
        }
        if (id == IDC_DET_BTN_ADB_BROWSE) {
            wchar_t fileBuf[MAX_PATH] = {0};
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"adb.exe\0adb.exe\0실행 파일 (*.exe)\0*.exe\0";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                g_app->cfg.custom_adb_path = WideToUtf8(fileBuf);
                g_app->cfg.adb_mode = "custom";
                SendMessageW(g_app->detCbAdbMode, CB_SETCURSEL, 2, 0);
                SaveConfigSilent();
                g_app->detailInfoLine = "수동 ADB 경로 지정됨: " + g_app->cfg.custom_adb_path;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (id == IDC_DET_BTN_APPLY_ROI) {
            g_app->detailRoi.x = std::clamp(std::atof(GetWndTextUtf8(g_app->detEdX).c_str()), 0.0, 99.0);
            g_app->detailRoi.y = std::clamp(std::atof(GetWndTextUtf8(g_app->detEdY).c_str()), 0.0, 99.0);
            g_app->detailRoi.w = std::clamp(std::atof(GetWndTextUtf8(g_app->detEdW).c_str()), 0.5, 100.0 - g_app->detailRoi.x);
            g_app->detailRoi.h = std::clamp(std::atof(GetWndTextUtf8(g_app->detEdH).c_str()), 0.5, 100.0 - g_app->detailRoi.y);
            SyncDetailRoiEdits();
            RunDetailOcrAndPreview();
            return 0;
        }
        if (id == IDC_DET_BTN_REOCR ||
            (id == IDC_DET_CB_UPSCALE && code == CBN_SELCHANGE) ||
            (id == IDC_DET_CB_PREPROC && code == CBN_SELCHANGE) ||
            id == IDC_DET_CHK_MULTIPASS ||
            id == IDC_DET_CHK_TRIM_BARS) {
            RunDetailOcrAndPreview();
            SaveConfigSilent();
            return 0;
        }
        if (id == IDC_DET_BTN_SAVE_GLOBAL) {
            saveCharFromDetail();
            ReadDetailPreprocControls();
            g_app->cfg.default_dia_roi = g_app->detailRoi;
            g_app->detailProfSource = "전체 기본값";
            SaveConfigSilent();
            g_app->detailInfoLine = "✓ 현재 다이아 영역을 [전체 기기 기본값]으로 저장했습니다.";
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_SAVE_RES) {
            saveCharFromDetail();
            ReadDetailPreprocControls();
            if (g_app->detailImg.empty()) {
                MessageBoxW(hwnd, L"먼저 화면을 캡처한 뒤 해상도 전용 저장을 눌러주세요.", L"안내", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            std::string key = MakeResKeyStr(g_app->detailImg.width, g_app->detailImg.height);
            UpsertDiaProfile(g_app->cfg, key, g_app->detailRoi);
            g_app->detailProfSource = "해상도 프로필 (" + key + ")";
            SaveConfigSilent();
            g_app->detailInfoLine = "✓ 현재 다이아 영역을 [" + key + " 해상도 전용]으로 저장했습니다.";
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_SAVE_SERIAL) {
            saveCharFromDetail();
            ReadDetailPreprocControls();
            if (g_app->detailSerial.empty()) return 0;
            UpsertDiaProfile(g_app->cfg, "serial:" + g_app->detailSerial, g_app->detailRoi);
            g_app->detailProfSource = "기기 전용 (" + g_app->detailSerial + ")";
            SaveConfigSilent();
            g_app->detailInfoLine = "✓ 현재 다이아 영역을 [" + g_app->detailSerial + " 기기 전용]으로 저장했습니다.";
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_RESET_PROF) {
            RemoveDiaProfile(g_app->cfg, "serial:" + g_app->detailSerial);
            if (!g_app->detailImg.empty()) {
                RemoveDiaProfile(g_app->cfg, MakeResKeyStr(g_app->detailImg.width, g_app->detailImg.height));
            }
            g_app->detailRoi = g_app->cfg.default_dia_roi;
            g_app->detailProfSource = "전체 기본값";
            SyncDetailRoiEdits();
            SaveConfigSilent();
            RunDetailOcrAndPreview();
            return 0;
        }
        if (id == IDC_DET_BTN_CLOSE) {
            saveCharFromDetail();
            ReadDetailPreprocControls();

            // 각 휴대폰(시리얼)마다 다이아 영역을 따로 저장: 기본적으로 시리얼 전용 프로필 저장
            if (!g_app->detailSerial.empty()) {
                UpsertDiaProfile(g_app->cfg, "serial:" + g_app->detailSerial, g_app->detailRoi);
                g_app->detailProfSource = "기기 전용 (" + g_app->detailSerial + ")";
            } else if (!g_app->detailImg.empty()) {
                UpsertDiaProfile(g_app->cfg, MakeResKeyStr(g_app->detailImg.width, g_app->detailImg.height), g_app->detailRoi);
                g_app->detailProfSource = "해상도 프로필 (" + MakeResKeyStr(g_app->detailImg.width, g_app->detailImg.height) + ")";
            } else {
                g_app->cfg.default_dia_roi = g_app->detailRoi;
                g_app->detailProfSource = "전체 기본값";
            }
            SaveConfigSilent();
            DestroyWindow(hwnd);
            return 0;
        }

        // ---- 템플릿 생성 이벤트 ----
        if (id == IDC_DET_BTN_TMPL_MODE) {
            g_app->tmplMode = !g_app->tmplMode;
            if (g_app->tmplMode) {
                // 템플릿 모드 켜기: 캡처된 숫자 영역을 분할
                if (g_app->detailCropRaw.empty()) {
                    g_app->tmplInfo = "먼저 [지금 캡처 + 인식]로 화면을 캡처하세요.";
                    g_app->tmplMode = false;
                } else {
                    // 전처리 후 숫자 분할
                    int up = g_app->cfg.upscale_factor;
                    int thr = g_app->cfg.dia_threshold;
                    PreprocMode pm = (PreprocMode)std::clamp(g_app->cfg.dia_preproc_mode, 0, 3);
                    GrayImage g;
                    ImageBuffer prev;
                    PreprocessForOcr(g_app->detailCropRaw, up, pm, thr, g, prev);
                    auto digits = OcrEngine::SplitDigitsForTemplate(g);

                    // 노이즈 제거: 가장 큰 덩어리 면적의 1/150 미만은 버림 (쉼표는 남김)
                    int maxH = 0;
                    for (auto& d : digits) maxH = std::max(maxH, d.height);
                    int minArea = maxH * maxH / 150;
                    digits.erase(std::remove_if(digits.begin(), digits.end(),
                        [&](const GrayImage& d) { return (int)(d.width * d.height) < minArea; }),
                        digits.end());

                    g_app->tmplDigits = std::move(digits);
                    g_app->tmplDigitPreviews.clear();
                    g_app->tmplLabels.assign(g_app->tmplDigits.size(), 0);
                    g_app->tmplEditIdx = g_app->tmplDigits.empty() ? -1 : 0;
                    char msg[128];
                    std::snprintf(msg, sizeof(msg), "숫자 %d개 분할됨 (노이즈 제거 후). 각 숫자에 라벨(0-9, comma) 할당 후 [템플릿 저장] 누르세요.",
                        (int)g_app->tmplDigits.size());
                    g_app->tmplInfo = msg;
                    SendMessageW(g_app->detCbTmplLabel, CB_SETCURSEL, 0, 0);
                }
            } else {
                g_app->tmplInfo = "템플릿 모드 종료.";
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_CB_TMPL_LABEL && code == CBN_SELCHANGE) {
            if (g_app->tmplEditIdx >= 0 && g_app->tmplEditIdx < (int)g_app->tmplDigits.size()) {
                int sel = (int)SendMessageW(g_app->detCbTmplLabel, CB_GETCURSEL, 0, 0);
                char label = 0;
                if (sel >= 0 && sel <= 9) label = (char)('0' + sel);
                else if (sel == 10) label = ',';
                g_app->tmplLabels[g_app->tmplEditIdx] = label;
                SendMessageW(g_app->detCbTmplLabel, CB_SETCURSEL, (WPARAM)-1, 0);  // 같은 라벨 연속 할당 허용

                // 다음 편집 인덱스로 이동
                int nextIdx = g_app->tmplEditIdx + 1;
                while (nextIdx < (int)g_app->tmplDigits.size() && g_app->tmplLabels[nextIdx] != 0) nextIdx++;
                if (nextIdx >= (int)g_app->tmplDigits.size()) {
                    g_app->tmplEditIdx = -1;
                    g_app->tmplInfo = "모든 숫자에 라벨 할당 완료. [템플릿 저장]을 누르세요.";
                } else {
                    g_app->tmplEditIdx = nextIdx;
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "%d번 숫자 라벨 할당. 다음 숫자를 선택하세요.", g_app->tmplEditIdx + 1);
                    g_app->tmplInfo = msg;
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_TMPL_SAVE) {
            if (g_app->tmplDigits.empty()) {
                g_app->tmplInfo = "저장할 템플릿이 없습니다. [템플릿 모드 시작]을 누르세요.";
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            // templates/ 폴더 생성
            std::wstring tmplDir = g_app->runtimeDir + L"\\templates";
            if (!DirExistsW(tmplDir)) {
                if (!CreateDirectoryW(tmplDir.c_str(), nullptr)) {
                    g_app->tmplInfo = "templates/ 폴더 생성 실패.";
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            int saved = 0;
            for (size_t i = 0; i < g_app->tmplDigits.size(); ++i) {
                if (g_app->tmplLabels[i] == 0) continue; // 라벨 미할당 스킵
                const auto& d = g_app->tmplDigits[i];
                if (d.empty()) continue;

                // 고정 높이(32px)로 정규화 (해상도 독립성 확보)
                const int kNormH = 32;
                GrayImage norm = OcrEngine::NormalizeTemplateHeight(d, kNormH);

                // 파일명 결정
                std::wstring fname;
                if (g_app->tmplLabels[i] == ',') fname = tmplDir + L"\\comma.png";
                else fname = tmplDir + L"\\" + std::wstring(1, g_app->tmplLabels[i]) + L".png";

                // ImageBuffer로 변환 (이진화된 그레이 -> BGRA)
                ImageBuffer ib;
                ib.width = norm.width;
                ib.height = norm.height;
                ib.bgra.assign((size_t)norm.width * (size_t)norm.height * 4, 0);
                for (size_t k = 0; k < (size_t)norm.width * (size_t)norm.height; ++k) {
                    uint8_t v = norm.data[k];
                    uint8_t px = (v < 128) ? 0 : 255;
                    ib.bgra[k * 4 + 0] = px; // B
                    ib.bgra[k * 4 + 1] = px; // G
                    ib.bgra[k * 4 + 2] = px; // R
                    ib.bgra[k * 4 + 3] = 255; // A
                }
                std::string err;
                if (SaveImageToPngFile(ib, fname, err)) saved++;
            }
            char msg[128];
            std::snprintf(msg, sizeof(msg), "템플릿 %d개 저장 완료 (templates/ 폴더).", saved);
            g_app->tmplInfo = msg;
            g_app->tmplMode = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_DET_BTN_TMPL_CLEAR) {
            g_app->tmplMode = false;
            g_app->tmplDigits.clear();
            g_app->tmplDigitPreviews.clear();
            g_app->tmplLabels.clear();
            g_app->tmplEditIdx = -1;

            // 템플릿 파일도 디스크에서 삭제
            std::wstring tmplDir = g_app->runtimeDir + L"\\templates";
            for (int d = 0; d <= 9; ++d) {
                DeleteFileW((tmplDir + L"\\" + std::to_wstring(d) + L".png").c_str());
            }
            DeleteFileW((tmplDir + L"\\comma.png").c_str());

            g_app->tmplInfo = "템플릿 초기화됨 (파일 삭제).";
            SendMessageW(g_app->detCbTmplLabel, CB_SETCURSEL, 0, 0);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }

    case WM_DESTROY:
        g_app->hwndDetail = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void OpenDetailSettingsWindow(int rowIdx, bool autoCapture = true) {
    if (!g_app) return;
    if (rowIdx < 0 || rowIdx >= (int)g_app->cfg.phones.size()) {
        SetMainStatus("상세 설정을 열 기기를 먼저 목록에서 선택해 주세요.");
        return;
    }

    if (!g_app->hwndDetail || !IsWindow(g_app->hwndDetail)) {
        RECT mr{};
        GetWindowRect(g_app->hwndMain, &mr);
        int w = 1120, h = 680;
        int x = std::max(20, (int)mr.left + 30);
        int y = std::max(20, (int)mr.top + 30);

        g_app->hwndDetail = CreateWindowExW(
            0, L"DiaScanDetailWndCls", L"다이아 인식 상세 설정",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            x, y, w, h, g_app->hwndMain, nullptr, g_app->hInst, nullptr
        );
    } else {
        if (IsIconic(g_app->hwndDetail)) ShowWindow(g_app->hwndDetail, SW_RESTORE);
        SetForegroundWindow(g_app->hwndDetail);
    }

    LoadPhoneIntoDetail(rowIdx, autoCapture);
}

// ============================================================================
// Main Window Layout & Procedure
// ============================================================================
void LayoutMainControls(HWND hwnd) {
    if (!g_app) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;
    if (W < 300 || H < 200) return;

    const int pad = 8;
    const int botBarH = 74;
    int lvH = std::max(120, H - botBarH - pad * 2);

    MoveWindow(g_app->lvPhones, pad, pad, W - pad * 2, lvH, TRUE);
    ResizeMainListColumns();

    int row1Y = pad + lvH + 7;
    int row2Y = row1Y + 32;

    MoveWindow(g_app->lblInterval,  pad + 2,   row1Y + 4, 36, 20, TRUE);
    MoveWindow(g_app->edInterval,   pad + 40,  row1Y + 1, 48, 23, TRUE);
    MoveWindow(g_app->lblSec,       pad + 91,  row1Y + 4, 16, 20, TRUE);
    MoveWindow(g_app->chkHiliteSel, pad + 118, row1Y + 2, 128, 22, TRUE);
    MoveWindow(g_app->chkMinHeight, pad + 254, row1Y + 2, 118, 22, TRUE);
    MoveWindow(g_app->edMinHeight,  pad + 374, row1Y + 1, 44, 23, TRUE);
    MoveWindow(g_app->lblPx,        pad + 421, row1Y + 4, 28, 20, TRUE);

    int statusX = pad + 456;
    MoveWindow(g_app->lblStatus, statusX, row1Y + 4, std::max(100, W - statusX - pad), 20, TRUE);

    int x = pad;
    MoveWindow(g_app->btnAdbLoad,  x, row2Y, 94, 30, TRUE); x += 98;
    MoveWindow(g_app->btnPickWin,  x, row2Y, 68, 30, TRUE); x += 72;
    MoveWindow(g_app->btnMaximize, x, row2Y, 80, 30, TRUE); x += 84;
    MoveWindow(g_app->btnEditChar, x, row2Y, 82, 30, TRUE); x += 86;
    MoveWindow(g_app->btnEditServer, x, row2Y, 82, 30, TRUE); x += 86;
    MoveWindow(g_app->btnAddDev,   x, row2Y, 70, 30, TRUE); x += 74;
    MoveWindow(g_app->btnDelDev,   x, row2Y, 70, 30, TRUE); x += 82;
    MoveWindow(g_app->btnSheet,    x, row2Y, 80, 30, TRUE);

    int rx = W - pad;
    rx -= 76; MoveWindow(g_app->btnOpenDetail, rx, row2Y, 76, 30, TRUE);
    rx -= 80; MoveWindow(g_app->btnScanAll,    rx, row2Y, 76, 30, TRUE);
    rx -= 80; MoveWindow(g_app->btnScanSel,    rx, row2Y, 76, 30, TRUE);
}

bool CaptureWindowToPngFile(HWND hwnd, const std::wstring& outPath) {
    RECT cr{};
    if (!GetClientRect(hwnd, &cr)) return false;
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) return false;

    POINT org = { 0, 0 };
    ClientToScreen(hwnd, &org);

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbm = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbm || !bits) {
        if (hbm) DeleteObject(hbm);
        DeleteDC(hdcMem);
        ReleaseDC(nullptr, hdcScreen);
        return false;
    }

    HGDIOBJ old = SelectObject(hdcMem, hbm);
    BitBlt(hdcMem, 0, 0, w, h, hdcScreen, org.x, org.y, SRCCOPY);
    GdiFlush();

    ImageBuffer out;
    out.width = w;
    out.height = h;
    out.bgra.resize((size_t)w * (size_t)h * 4);
    std::memcpy(out.bgra.data(), bits, out.bgra.size());
    for (size_t i = 3; i < out.bgra.size(); i += 4) out.bgra[i] = 255;

    SelectObject(hdcMem, old);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);

    std::string err;
    return SaveImageToPngFile(out, outPath, err);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int id, DWORD exStyle = 0) {
            HWND c = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)id, g_app->hInst, nullptr);
            SendMessageW(c, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
            return c;
        };

        g_app->lvPhones = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0, 0, 100, 100, hwnd, (HMENU)IDC_MAIN_LIST, g_app->hInst, nullptr
        );
        SendMessageW(g_app->lvPhones, WM_SETFONT, (WPARAM)g_app->fUi, TRUE);
        DWORD exLv = LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER;
        SendMessageW(g_app->lvPhones, LVM_SETEXTENDEDLISTVIEWSTYLE, exLv, exLv);

        auto addCol = [&](int idx, const wchar_t* title, int width) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = width;
            col.pszText = const_cast<LPWSTR>(title);
            SendMessageW(g_app->lvPhones, LVM_INSERTCOLUMNW, idx, (LPARAM)&col);
        };
        addCol(0, L"No", 52);
        addCol(1, L"휴대폰 시리얼", 155);
        addCol(2, L"캐릭명", 155);
        addCol(3, L"서버명", 155);
        addCol(4, L"다이아 : 0", 200);

        g_app->lblInterval = mk(L"STATIC", L"간격:", 0, 0);
        g_app->edInterval  = mk(L"EDIT", Utf8ToWide(std::to_string(g_app->cfg.auto_interval_sec)).c_str(),
            ES_NUMBER | ES_RIGHT, IDC_ED_INTERVAL, WS_EX_CLIENTEDGE);
        g_app->lblSec      = mk(L"STATIC", L"s", 0, 0);

        g_app->chkHiliteSel = mk(L"BUTTON", L"선택 시 창 표시", BS_AUTOCHECKBOX, IDC_CHK_HILITE_SEL);
        SendMessageW(g_app->chkHiliteSel, BM_SETCHECK, g_app->cfg.highlight_on_select ? BST_CHECKED : BST_UNCHECKED, 0);

        g_app->chkMinHeight = mk(L"BUTTON", L"큰 창만 스캔(≥", BS_AUTOCHECKBOX, IDC_CHK_MIN_HEIGHT);
        SendMessageW(g_app->chkMinHeight, BM_SETCHECK, g_app->cfg.use_min_win_height ? BST_CHECKED : BST_UNCHECKED, 0);
        g_app->edMinHeight  = mk(L"EDIT", Utf8ToWide(std::to_string(g_app->cfg.scrcpy_min_height)).c_str(),
            ES_NUMBER | ES_RIGHT, IDC_ED_MIN_HEIGHT, WS_EX_CLIENTEDGE);
        g_app->lblPx        = mk(L"STATIC", L"px)", 0, 0);

        g_app->lblStatus = mk(L"STATIC", L"대기중 — 행을 더블클릭하면 다이아 인식 상세 설정이 열립니다.", SS_ENDELLIPSIS, 0);
        SendMessageW(g_app->lblStatus, WM_SETFONT, (WPARAM)g_app->fSmall, TRUE);

        g_app->btnAdbLoad  = mk(L"BUTTON", L"ADB 불러오기", BS_PUSHBUTTON, IDC_BTN_ADB_LOAD);
        g_app->btnPickWin  = mk(L"BUTTON", L"창 찍기", BS_PUSHBUTTON, IDC_BTN_PICK_WIN);
        g_app->btnMaximize   = mk(L"BUTTON", L"창 최대화", BS_PUSHBUTTON, IDC_BTN_MAXIMIZE);
        g_app->btnEditChar = mk(L"BUTTON", L"캐릭명 입력", BS_PUSHBUTTON, IDC_BTN_EDIT_CHAR);
        g_app->btnEditServer = mk(L"BUTTON", L"서버명 입력", BS_PUSHBUTTON, IDC_BTN_EDIT_SERVER);
        g_app->btnAddDev   = mk(L"BUTTON", L"기기추가", BS_PUSHBUTTON, IDC_BTN_ADD_DEV);
        g_app->btnDelDev   = mk(L"BUTTON", L"선택삭제", BS_PUSHBUTTON, IDC_BTN_DEL_DEV);
        g_app->btnSheet = mk(L"BUTTON", L"시트연동", BS_PUSHBUTTON, IDC_BTN_SHEET);

        g_app->btnScanSel    = mk(L"BUTTON", L"선택실행", BS_PUSHBUTTON, IDC_BTN_SCAN_SEL);
        g_app->btnScanAll    = mk(L"BUTTON", L"전체실행", BS_DEFPUSHBUTTON, IDC_BTN_SCAN_ALL);
        g_app->btnOpenDetail = mk(L"BUTTON", L"상세설정", BS_PUSHBUTTON, IDC_BTN_OPEN_DETAIL);

        LayoutMainControls(hwnd);
        RebuildMainListView(g_app->cfg.phones.empty() ? -1 : 0);
        UpdateScanButtonsState();

        if (g_app->shotMode == GuiShotMode::None && g_app->cfg.phones.empty()) {
            LoadAdbDevicesIntoList();
        }
        return 0;
    }

    case WM_SIZE:
        if (g_app && g_app->hwndInlineEdit) EndInlineCharEdit(true, false);
        LayoutMainControls(hwnd);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        RECT r = { 0, 0, 960, 620 };  // 템플릿 가로 띠 포함 필요 클라이언트 크기
        AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdcStatic = (HDC)wParam;
        SetBkMode(hdcStatic, TRANSPARENT);
        if ((HWND)lParam == g_app->lblStatus) {
            SetTextColor(hdcStatic, RGB(37, 99, 235));
        } else {
            SetTextColor(hdcStatic, RGB(30, 41, 59));
        }
        return (LRESULT)g_app->brBg;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);

        // 좌측 상단 다이아몬드 아이콘
        RECT rc;
        GetClientRect(hwnd, &rc);
        int iconW = 24, iconH = 24;
        int cx = 12, cy = 14;

        POINT pts[4] = {
            { cx,        cy - iconH / 2 },  // 위
            { cx + iconW / 2, cy },          // 오른쪽
            { cx,        cy + iconH / 2 },  // 아래
            { cx - iconW / 2, cy }           // 왼쪽
        };

        HBRUSH brDia = CreateSolidBrush(RGB(255, 215, 0));   // 금색 다이아
        HPEN penDia  = CreatePen(PS_SOLID, 2, RGB(184, 134, 11));
        HGDIOBJ oldBr = SelectObject(hdc, brDia);
        HGDIOBJ oldPen = SelectObject(hdc, penDia);
        Polygon(hdc, pts, 4);
        SelectObject(hdc, oldBr);
        SelectObject(hdc, oldPen);
        DeleteObject(brDia);
        DeleteObject(penDia);

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);

        if (nm && nm->hwndFrom == g_app->lvPhones) {
            if (nm->code == LVN_COLUMNCLICK) {
                auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lParam);
                int col = nmlv->iSubItem;
                if (col == 3 || col == 4) {              // 서버명(3), 다이아(4)
                    if (g_app->sortCol == col) {
                        g_app->sortAscending = !g_app->sortAscending;   // 같은 컬럼 → 방향 반전
                    } else {
                        g_app->sortCol = col;
                        g_app->sortAscending = true;
                    }
                    if (g_app->hwndInlineEdit) EndInlineCharEdit(true, false);
                    if (g_app->hwndInlineServerEdit) EndInlineServerEdit(true);
                    SortPhonesAndRebuild();
                }
                return 0;
            }

            if (nm->code == NM_DBLCLK) {
                auto* act = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                if (act->iItem >= 0 && act->iItem < (int)g_app->cfg.phones.size()) {
                    if (g_app->hwndInlineEdit) EndInlineCharEdit(true, false);
                    if (act->iSubItem == 4) {
                        // 다이아 컬럼 더블클릭: 상세 설정 창 열기
                        OpenDetailSettingsWindow(act->iItem, true);
                    } else if (act->iSubItem == 2) {
                        // 캐릭명 컬럼 더블클릭: 인라인 편집
                        BeginInlineCharEdit(act->iItem);
                    } else if (act->iSubItem == 3) {
                        // 서버명 컬럼 더블클릭: 인라인 편집
                        BeginInlineServerEdit(act->iItem);
                    }
                    // 그 외 컬럼(No, 시리얼 등)은 아무 동작 안 함
                }
                return 0;
            }
            if (nm->code == LVN_ITEMCHANGED) {
                auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lParam);
                if ((nmlv->uChanged & LVIF_STATE) && (nmlv->uNewState & LVIS_SELECTED)) {
                    int row = nmlv->iItem;
                    if (row >= 0 && row < (int)g_app->cfg.phones.size()) {
                        if (SendMessageW(g_app->chkHiliteSel, BM_GETCHECK, 0, 0) == BST_CHECKED &&
                            g_app->shotMode == GuiShotMode::None) {
                            FlashScrcpyWindowForSerial(g_app->cfg.phones[row].serial, false, 2000);
                        }
                    }
                }
                return 0;
            }
            if (nm->code == LVN_KEYDOWN) {
                auto* kd = reinterpret_cast<NMLVKEYDOWN*>(lParam);
                int sel = LvGetSelectedRow(g_app->lvPhones);
                if (kd->wVKey == VK_F2 && sel >= 0) {
                    BeginInlineCharEdit(sel);
                    return 0;
                }
                if (kd->wVKey == VK_RETURN && sel >= 0) {
                    OpenDetailSettingsWindow(sel, true);
                    return 0;
                }
                if (kd->wVKey == VK_DELETE && sel >= 0 && !g_app->scanRunning.load()) {
                    SendMessageW(hwnd, WM_COMMAND, IDC_BTN_DEL_DEV, 0);
                    return 0;
                }
            }
            if (nm->code == NM_RCLICK) {
                auto* act = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                int row = act->iItem;
                if (row >= 0 && row < (int)g_app->cfg.phones.size()) {
                    LvSelectSingleRow(g_app->lvPhones, row);
                    HMENU menu = CreatePopupMenu();
                    AppendMenuW(menu, MF_STRING, IDM_CTX_DETAIL, L"다이아 인식 상세 설정... (더블클릭)");
                    AppendMenuW(menu, MF_STRING, IDM_CTX_CHAR,   L"캐릭명 입력 / 수정 (F2)");
                    AppendMenuW(menu, MF_STRING, IDM_CTX_SERVER,  L"서버명 입력 / 수정");
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(menu, MF_STRING, IDM_CTX_SCAN,   L"이 기기 다이아 스캔");
                    AppendMenuW(menu, MF_STRING, IDM_CTX_BRING,  L"scrcpy 창 표시 및 앞으로 가져오기");
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(menu, MF_STRING, IDM_CTX_DEL,    L"목록에서 삭제 (Del)");
                    POINT pt;
                    GetCursorPos(&pt);
                    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
                    DestroyMenu(menu);
                }
                return 0;
            }
            if (nm->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                    return CDRF_NOTIFYITEMDRAW;
                }
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    return CDRF_NOTIFYSUBITEMDRAW;
                }
                if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                    int row = (int)cd->nmcd.dwItemSpec;
                    if (row >= 0 && row < (int)g_app->cfg.phones.size()) {
                        const auto& p = g_app->cfg.phones[row];
                        if (cd->iSubItem == 4) {
                            if (IsPendingActive(p)) {
                                cd->clrText = RGB(220, 38, 38); // 강한 붉은색 (확인 필요)
                            } else if (p.diaBigChange && !p.last_dia_str.empty()) {
                                cd->clrText = RGB(220, 38, 38); // 큰 변동 (클릭 전까지 빨강 유지)
                            } else if (p.last_scan_failed && !p.last_dia_str.empty()) {
                                cd->clrText = RGB(140, 140, 140); // 옅은 회색 (인식불가)
                            } else {
                                cd->clrText = RGB(15, 23, 42);
                            }
                        } else {
                            cd->clrText = RGB(15, 23, 42);
                        }
                    }
                    return CDRF_DODEFAULT;
                }
            }

            // 다이아 컬럼 클릭 시 보류값 적용 또는 표시 해제
            if (nm->code == NM_CLICK) {
                auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lParam);
                int row = nmlv->iItem;
                int col = nmlv->iSubItem;
                if (row >= 0 && row < (int)g_app->cfg.phones.size() && col == 4) {
                    auto& p = g_app->cfg.phones[row];
                    if (IsPendingActive(p)) {
                        // 보류값을 확정값으로 적용
                        CommitDia(p, p.diaPendingValue, FormatInt64WithCommas(p.diaPendingValue));
                        UpdateDiamondHeaderSum();
                        SaveConfigSilent();
                    } else {
                        p.diaPending = false;
                        p.diaBigChange = false;
                        p.diaPendingValue = -1;
                        p.last_scan_err.clear();
                    }
                    RefreshMainListRow(row);
                }
                return 0;
            }
        }
        break;
    }

    case WM_LBUTTONDOWN: {
        if (g_app->pickingScrcpyWin) {
            g_app->pickingScrcpyWin = false;
            ReleaseCapture();
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            SetWindowTextW(g_app->btnPickWin, L"창 찍기");

            POINT spt;
            GetCursorPos(&spt);
            HWND hHit = WindowFromPoint(spt);
            HWND hRoot = hHit ? GetAncestor(hHit, GA_ROOT) : nullptr;
            if (!hRoot || hRoot == hwnd || hRoot == g_app->hwndDetail) {
                SetMainStatus("창 찍기가 취소되었습니다.");
                return 0;
            }

            std::vector<AdbDeviceInfo> cands;
            for (const auto& p : g_app->cfg.phones) {
                AdbDeviceInfo d;
                d.serial = p.serial;
                d.state = "device";
                cands.push_back(d);
            }
            WindowEntry we;
            std::string matchHow;
            std::string matchedSerial = MatchWindowToAdbSerial(hRoot, cands, we, matchHow);
            int matchedRow = FindPhoneIndexBySerial(matchedSerial);
            if (matchedRow >= 0) {
                LvSelectSingleRow(g_app->lvPhones, matchedRow);
                FlashScrcpyWindowForSerial(matchedSerial, false, 2600);
            } else {
                SetMainStatus("클릭한 창과 일치하는 휴대폰 시리얼을 목록에서 찾지 못했습니다. 먼저 [ADB 불러오기]를 눌러주세요.");
            }
            return 0;
        }
        break;
    }

    case WM_HOTKEY: {
        if (wParam == ID_HOTKEY_FULLSCREEN) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            ToggleMaximizeScrcpyWindow(sel);
            return 0;
        }
        break;
    }

    case WM_KEYDOWN: {
        if (wParam == VK_ESCAPE && g_app->pickingScrcpyWin) {
            g_app->pickingScrcpyWin = false;
            ReleaseCapture();
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            SetWindowTextW(g_app->btnPickWin, L"창 찍기");
            SetMainStatus("창 찍기가 취소되었습니다.");
            return 0;
        }
        break;
    }

    case WM_TIMER: {
        if (wParam == IDT_HILITE_OFF) {
            HideDesktopHighlight();
            return 0;
        }
        if (wParam == IDT_GUISHOT) {
            KillTimer(hwnd, IDT_GUISHOT);
            HWND target = (g_app->shotMode == GuiShotMode::DetailPageDemo && g_app->hwndDetail)
                ? g_app->hwndDetail
                : hwnd;
            UpdateWindow(target);
            CaptureWindowToPngFile(target, g_app->outShotPath);
            if (g_app->hwndDetail) DestroyWindow(g_app->hwndDetail);
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }

    case WM_APP_SCAN_ROW_DONE: {
        auto* res = reinterpret_cast<ScanRowMsg*>(lParam);
        if (res) {
            g_app->scanDoneCount++;
            int idx = FindPhoneIndexBySerial(res->serial);
            if (idx >= 0) {
                auto& p = g_app->cfg.phones[idx];
                bool detailOpenSame = (g_app->hwndDetail && g_app->detailSerial == res->serial);

                if (res->ok) {
                    const int64_t prevDia = p.last_dia;
                    const int64_t newDia  = res->val;
                    const bool bigJump = (prevDia >= 0 && std::llabs(newDia - prevDia) >= 10000);

                    // ① 변화 없음: 보류할 이유가 없다. 시각만 갱신하고 표시 해제
                    if (newDia == prevDia) {
                        CommitDia(p, newDia, res->fmt);
                    }
                    // ② 값이 바뀐 경우에만 보류
                    else if (detailOpenSame || !res->diaValid ||
                             (bigJump && !(p.diaPending && p.diaPendingValue == newDia))) {
                        p.diaPending = true;  p.diaPendingValue = newDia;
                        if (detailOpenSame) {
                            p.last_scan_err = "상세 창 열림 - 수동 확인 필요";
                        } else if (!res->diaValid) {
                            p.last_scan_err = "낮은 신뢰도 또는 형식 오류";
                        } else {
                            p.last_scan_err = "급변 (" + FormatInt64WithCommas(prevDia) + "→" + FormatInt64WithCommas(newDia) + ")";
                        }
                    }
                    // ③ 정상 변화 또는 큰 변동 2회 연속 확인 → 확정
                    else {
                        CommitDia(p, newDia, res->fmt);
                        if (bigJump) p.diaBigChange = true;
                    }

                    RefreshMainListRow(idx);
                    g_app->scanSuccessCount++;
                } else {
                    p.last_scan_failed = true;
                    // 실패해도 diaPending 유지 (큰 변동 경고가 조용히 사라지지 않도록)
                    p.last_scan_err = res->err.empty() ? "미검출" : res->err;
                    RefreshMainListRow(idx);
                }
                UpdateDiamondHeaderSum();
            }

            // 실패 폰 개수 계산
            int failCount = 0;
            for (const auto& ph : g_app->cfg.phones) {
                if (ph.last_scan_failed) failCount++;
            }

            char prog[260];
            std::snprintf(prog, sizeof(prog), "다이아 스캔 진행 중... (%d / %d 완료, 성공 %d대, 실패 %d대)",
                g_app->scanDoneCount, g_app->scanTotalCount, g_app->scanSuccessCount, failCount);
            SetMainStatus(prog);
            delete res;
        }
        return 0;
    }

    case WM_APP_SHEET_DONE: {
        auto* m = reinterpret_cast<std::string*>(lParam);
        g_app->sheetSending.store(false);
        if (m) {
            SetMainStatus(*m);
            delete m;
        }
        return 0;
    }

    case WM_APP_SCAN_ALL_DONE: {
        g_app->scanRunning.store(false);
        SaveConfigSilent();
        UpdateScanButtonsState();
        if (g_app->sortCol >= 0) SortPhonesAndRebuild();

        int64_t sum = 0;
        for (const auto& p : g_app->cfg.phones) if (p.last_dia > 0) sum += p.last_dia;

        char doneMsg[256];
        std::snprintf(doneMsg, sizeof(doneMsg),
            "스캔 완료: 성공 %d / %d대  |  총 다이아: %s%s",
            g_app->scanSuccessCount, g_app->scanTotalCount,
            FormatInt64WithCommas(sum).c_str(),
            "");
        SetMainStatus(doneMsg);
        UpdateServerDiaStatus();
        if (g_app->sheetCfg.autoSend) SendToSheetAsync(false);
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (g_app->hwndInlineEdit && id != IDC_INLINE_EDIT) {
            EndInlineCharEdit(true, false);
        }

        if (id == IDC_BTN_ADB_LOAD) {
            LoadAdbDevicesIntoList();
            return 0;
        }
        if (id == IDC_BTN_PICK_WIN) {
            g_app->pickingScrcpyWin = true;
            SetWindowTextW(g_app->btnPickWin, L"선택중...");
            SetMainStatus("모니터에서 찾고 싶은 scrcpy 휴대폰 창을 마우스로 클릭하세요! (취소: ESC)");
            SetCapture(hwnd);
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return 0;
        }
        if (id == IDC_BTN_MAXIMIZE) {
            ToggleMaximizeScrcpyWindow(LvGetSelectedRow(g_app->lvPhones));
            return 0;
        }
        if (id == IDC_BTN_EDIT_CHAR || id == IDM_CTX_CHAR) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel < 0 && !g_app->cfg.phones.empty()) {
                sel = 0;
                LvSelectSingleRow(g_app->lvPhones, 0);
            }
            if (sel >= 0) BeginInlineCharEdit(sel);
            else SetMainStatus("캐릭명을 입력할 휴대폰을 목록에서 먼저 선택해 주세요.");
            return 0;
        }
        if (id == IDC_BTN_EDIT_SERVER || id == IDM_CTX_SERVER) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel < 0 && !g_app->cfg.phones.empty()) {
                sel = 0;
                LvSelectSingleRow(g_app->lvPhones, 0);
            }
            if (sel >= 0) BeginInlineServerEdit(sel);
            else SetMainStatus("서버명을 입력할 휴대폰을 목록에서 먼저 선택해 주세요.");
            return 0;
        }
        if (id == IDC_BTN_ADD_DEV) {
            OpenAddPhoneModal();
            return 0;
        }
        if (id == IDC_BTN_SHEET) {
            OpenSheetModal();
            return 0;
        }
        if (id == IDC_BTN_DEL_DEV || id == IDM_CTX_DEL) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel >= 0 && sel < (int)g_app->cfg.phones.size()) {
                std::string removed = g_app->cfg.phones[sel].serial;
                g_app->cfg.phones.erase(g_app->cfg.phones.begin() + sel);
                int nextSel = std::min(sel, (int)g_app->cfg.phones.size() - 1);
                RebuildMainListView(nextSel);
                SaveConfigSilent();
                SetMainStatus("목록에서 삭제됨: " + removed);
            }
            return 0;
        }
        if (id == IDC_BTN_SCAN_SEL || id == IDM_CTX_SCAN) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel < 0) {
                SetMainStatus("스캔할 기기를 목록에서 먼저 클릭해 주세요.");
                return 0;
            }
            StartScanAsync({ sel });
            return 0;
        }
        if (id == IDC_BTN_SCAN_ALL) {
            if (g_app->cfg.phones.empty()) LoadAdbDevicesIntoList();
            std::vector<int> all;
            for (int i = 0; i < (int)g_app->cfg.phones.size(); ++i) all.push_back(i);
            StartScanAsync(all);
            return 0;
        }
        if (id == IDC_BTN_OPEN_DETAIL || id == IDM_CTX_DETAIL) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel < 0 && !g_app->cfg.phones.empty()) sel = 0;
            OpenDetailSettingsWindow(sel, true);
            return 0;
        }
        if (id == IDM_CTX_BRING) {
            int sel = LvGetSelectedRow(g_app->lvPhones);
            if (sel >= 0 && sel < (int)g_app->cfg.phones.size()) {
                FlashScrcpyWindowForSerial(g_app->cfg.phones[sel].serial, true, 3000);
            }
            return 0;
        }
        if (id == IDC_CHK_HILITE_SEL || id == IDC_CHK_MIN_HEIGHT) {
            SyncMainControlsToConfig();
            SaveConfigSilent();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        g_app->scanStopReq.store(true);
        if (g_app->shotMode == GuiShotMode::None) {
            SyncMainControlsToConfig();
            SaveConfigSilent();
        }
        HideDesktopHighlight();
        if (g_app->hwndDetail) DestroyWindow(g_app->hwndDetail);
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        UnregisterHotKey(hwnd, ID_HOTKEY_FULLSCREEN);
        if (g_app->hwndHighlight) {
            DestroyWindow(g_app->hwndHighlight);
            g_app->hwndHighlight = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SeedDemoPhones(AppConfig& cfg) {
    struct DemoRow { const char* s; const char* c; const char* sv; int64_t d; };
    static const DemoRow rows[] = {
        { "R38M60B2VMP", "쥬디털지마라", "서버1", 1890 },
        { "R58M3265F2E", "내가돌아왔다1", "서버2", 97697 },
        { "R58N31TBL4W", "검성홍길동", "서버3", 128450 },
        { "R58M44V0H0X", "암흑기사01", "서버4", 54900 },
        { "R58N10J634R", "스나마스터", "서버5", 41200 },
        { "R58N72C9A2Z", "발키리여왕", "서버6", 83410 },
        { "R58MA3147PJ", "아크메이지7", "서버7", 67032 },
        { "R58N948M09Y", "무과금전사", "서버8", 15200 }
    };
    cfg.phones.clear();
    for (const auto& r : rows) {
        PhoneEntry p;
        p.serial = r.s;
        p.char_name = r.c;
        p.server_name = r.sv;
        p.last_dia = r.d;
        p.last_dia_str = FormatInt64WithCommas(r.d);
        p.last_ok_epoch = NowUnixSeconds();
        cfg.phones.push_back(p);
    }
}

} // namespace

int RunDiaScanGui(
    HINSTANCE hInstance,
    int nCmdShow,
    const std::wstring& runtimeDir,
    GuiShotMode shotMode,
    const std::wstring& demoImgPath,
    const std::wstring& outShotPath,
    bool checkForUpdate,
    const std::string& latestVersion
) {
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    DiaScanApp app;
    g_app = &app;
    app.hInst = hInstance;
    app.runtimeDir = runtimeDir;

    // 업데이트 상태 적용
    app.updateAvailable = checkForUpdate;
    app.latestVersion = latestVersion;

    app.shotMode = shotMode;
    app.demoImgPath = demoImgPath;
    app.outShotPath = outShotPath;
    app.shotMode = shotMode;
    app.demoImgPath = demoImgPath;
    app.outShotPath = outShotPath;

    std::string cfgErr;
    LoadAppConfig(GetConfigFilePath(), app.cfg, cfgErr);
    LoadSheetCfg(app.sheetCfg);
    if (shotMode != GuiShotMode::None) {
        SeedDemoPhones(app.cfg);
    }

    app.ocr.Init(runtimeDir, app.ocrInitErr);

    app.fUi     = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    app.fUiBold = CreateFontW(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    app.fSmall  = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    app.fBigDia = CreateFontW(-28, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"맑은 고딕");
    app.brBg    = CreateSolidBrush(RGB(242, 244, 248));
    app.brWhite = CreateSolidBrush(RGB(255, 255, 255));

    HICON hAppIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(102));  // IDI_APP_ICON = 102 (resource.h)
    if (!hAppIcon) hAppIcon = LoadIconW(nullptr, IDI_APPLICATION);

    auto regCls = [&](const wchar_t* name, WNDPROC proc, HBRUSH bg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = proc;
        wc.hInstance = hInstance;
        wc.hIcon = hAppIcon;
        wc.hIconSm = hAppIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = bg;
        wc.lpszClassName = name;
        RegisterClassExW(&wc);
    };

    regCls(L"DiaScanMainWndCls",   MainWndProc,         app.brBg);
    regCls(L"DiaScanDetailWndCls", DetailWndProc,       app.brBg);
    regCls(L"DiaScanAddModalCls",  AddPhoneModalProc,   app.brBg);
    regCls(L"DiaScanSheetModalCls", SheetModalProc,   app.brBg);
    regCls(L"DiaScanHighlightCls", HighlightOverlayProc, nullptr);

    // 창 제목: 업데이트 가능 시 표시
    std::wstring mainTitle = APP_WINDOW_TITLE;
    if (app.updateAvailable) {
        mainTitle += L" [새 버전 " + Utf8ToWide(app.latestVersion) + L"]";
    }

    app.hwndMain = CreateWindowExW(
        0, L"DiaScanMainWndCls", mainTitle.c_str(),
        WS_OVERLAPPEDWINDOW | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 960, 560,
        nullptr, nullptr, hInstance, nullptr
    );
    if (!app.hwndMain) return 1;

    // 창 제목표시줄에 프로그램 아이콘 명시적 설정 (앱 아이콘과 동일)
    SendMessageW(app.hwndMain, WM_SETICON, ICON_SMALL, (LPARAM)hAppIcon);
    SendMessageW(app.hwndMain, WM_SETICON, ICON_BIG,   (LPARAM)hAppIcon);

    ShowWindow(app.hwndMain, nCmdShow);
    UpdateWindow(app.hwndMain);

    // NumPad '+' 키 핫키 등록 (선택된 기기 전체화면 토글)
    RegisterHotKey(app.hwndMain, ID_HOTKEY_FULLSCREEN, 0, VK_ADD);

    if (shotMode == GuiShotMode::MainTableDemo) {
        LvSelectSingleRow(app.lvPhones, 2);
        SetMainStatus("스캔 완료: 성공 8 / 8대  |  행을 더블클릭하면 [다이아 인식 상세 설정]이 열립니다.");
        SetTimer(app.hwndMain, IDT_GUISHOT, 450, nullptr);
    } else if (shotMode == GuiShotMode::DetailPageDemo) {
        LvSelectSingleRow(app.lvPhones, 2);
        OpenDetailSettingsWindow(2, false);
        ImageBuffer demoImg;
        std::string err;
        if (!demoImgPath.empty() && LoadImageFromFile(demoImgPath, demoImg, err)) {
            app.detailImg = std::move(demoImg);
            ResolveActiveDiaRoi(app.cfg, app.detailSerial, app.detailImg.width, app.detailImg.height, app.detailRoi, app.detailProfSource);
            SyncDetailRoiEdits();
            RunDetailOcrAndPreview();
        }
        SetTimer(app.hwndMain, IDT_GUISHOT, 500, nullptr);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(app.fUi);
    DeleteObject(app.fUiBold);
    DeleteObject(app.fSmall);
    DeleteObject(app.fBigDia);
    DeleteObject(app.brBg);
    DeleteObject(app.brWhite);
    g_app = nullptr;
    return (int)msg.wParam;
}
