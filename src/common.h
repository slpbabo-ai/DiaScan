#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

struct RectPct {
    double x = 0.0;
    double y = 0.0;
    double w = 10.0;
    double h = 5.0;
};

struct ResolutionRoiProfile {
    std::string key; // "serial:R58M35T7NTX", "2400x1080", "aspect:20:9"
    RectPct dia_roi;
};

struct PhoneEntry {
    std::string serial;
    std::string char_name;       // Manually entered by user
    std::string server_name;     // Manually entered by user (서버명)
    int64_t last_dia = -1;       // -1 = not scanned yet
    std::string last_dia_str;    // e.g. "97,697"
    int64_t last_ok_epoch = 0;   // Unix seconds of last successful diamond read
    bool last_scan_failed = false;
    std::string last_scan_err;   // 스캔 실패 사유 (오프라인, 검은 화면, 미검출 등)
    bool diaPending = false;     // 확인 필요 플래그 (급변/낮은 신뢰도)
    int64_t diaPendingValue = -1;// 대기 중인 값 (확인 전까지 이전 값 유지)
    bool diaBigChange = false;   // 큰 변동(1만 이상) 2회 연속 확인 후 확정 플래그 (클릭 전까지 빨강 유지)
};

enum PreprocMode {
    PREPROC_AUTO_GAME = 0,   // 자동 반전 + 대비강화 흑백 (게임 HUD 기본)
    PREPROC_OTSU = 1,        // Otsu 자동 이진화 (선명 흑백)
    PREPROC_BRIGHT_TEXT = 2, // 밝은 글씨 추출 (배경 제거 - 권장)
    PREPROC_PLAIN_GRAY = 3   // 원본 명암 흑백 확대 (반전 없음)
};

struct AppConfig {
    std::string adb_mode = "auto"; // "auto", "bundled", "custom"
    std::string custom_adb_path;

    int auto_interval_sec = 180;   // Default 180s (3 min)
    bool highlight_on_select = true;
    bool use_min_win_height = false;
    int scrcpy_min_height = 900;
    bool trim_black_bars = false;

    int upscale_factor = 3; // 2, 3, 4
    int dia_preproc_mode = PREPROC_BRIGHT_TEXT;
    int dia_threshold = 175;
    bool dia_multipass = true;

    RectPct default_dia_roi = { 4.35, 1.80, 11.50, 5.00 };

    std::vector<ResolutionRoiProfile> res_profiles;
    std::vector<PhoneEntry> phones;
};

// String & path helpers
std::wstring Utf8ToWide(const std::string& str);
std::string WideToUtf8(const std::wstring& wstr);
std::string WideToAcp(const std::wstring& wstr);
std::wstring GetExeDir();
std::wstring GetConfigFilePath();
bool FileExistsW(const std::wstring& path);
bool DirExistsW(const std::wstring& path);
bool EnsureDirRecursiveW(const std::wstring& path);
std::string TrimUtf8(const std::string& s);
std::string NowTimeStr();
int64_t NowUnixSeconds();

// Resolution & Diamond ROI profile helpers
std::string ComputeAspectLabel(int w, int h);
void ResolveActiveDiaRoi(
    const AppConfig& cfg,
    const std::string& serial,
    int imgW,
    int imgH,
    RectPct& outDia,
    std::string& outSourceLabel
);
void UpsertDiaProfile(
    AppConfig& cfg,
    const std::string& key,
    const RectPct& dia
);
bool RemoveDiaProfile(AppConfig& cfg, const std::string& key);

// Config persistence
bool LoadAppConfig(const std::wstring& path, AppConfig& cfg, std::string& errOut);
bool SaveAppConfig(const std::wstring& path, const AppConfig& cfg, std::string& errOut);
