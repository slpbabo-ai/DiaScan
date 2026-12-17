#pragma once

#include "common.h"

struct AdbDeviceInfo {
    std::string serial;
    std::string state;        // "device", "offline", "unauthorized", etc.
    std::string model;        // e.g. "SM-G998N" from `adb devices -l`
    std::string transport_id; // e.g. "4"
};

struct WindowEntry {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::string title;
    std::string exe_name;     // e.g. "scrcpy.exe"
    std::string cmd_line;     // populated safely for scrcpy processes
    RECT rect = { 0, 0, 0, 0 };
    int width = 0;
    int height = 0;
    bool minimized = false;
};

struct ScrcpyWindowCheck {
    bool found = false;
    bool minimized = false;
    bool meets_size = false;
    HWND hwnd = nullptr;
    RECT rect = { 0, 0, 0, 0 };
    int width = 0;
    int height = 0;
    std::string matched_title;
    std::string match_how;    // "창제목", "scrcpy(-s)", "모델명"
    std::string summary_ko;
};

bool ListAdbDevices(
    const std::wstring& adbExePath,
    std::vector<AdbDeviceInfo>& outDevices,
    std::string& errOut
);

bool CaptureScreenPngViaAdb(
    const std::wstring& adbExePath,
    const std::string& serial,
    std::vector<uint8_t>& outPngBytes,
    bool& outCaptureBlocked,
    std::string& errOut
);

ScrcpyWindowCheck CheckScrcpyWindowForSerial(
    const std::string& serial,
    int minHeightPx,
    const std::string& optionalModel = "",
    const std::vector<WindowEntry>* preloadedWins = nullptr
);

std::vector<WindowEntry> ListAllTitledWindows();

// Given a top-level HWND clicked/hovered by the user, identify which connected ADB serial owns it
std::string MatchWindowToAdbSerial(
    HWND targetRootHwnd,
    const std::vector<AdbDeviceInfo>& devices,
    WindowEntry& outWin,
    std::string& outMatchHow
);
