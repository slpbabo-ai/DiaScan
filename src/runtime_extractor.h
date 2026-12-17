#pragma once

#include "common.h"

// Extracts embedded Tesseract 5.4 (ocr/) + untouched Google platform-tools (adb/)
// from PE resource IDR_RUNTIME_ZIP into DiaScan_Runtime_v2 if not already extracted.
bool EnsureRuntimeExtracted(std::wstring& outRuntimeDir, std::string& errOut);

std::wstring GetBundledAdbPath(const std::wstring& runtimeDir);
std::wstring GetBundledOcrDir(const std::wstring& runtimeDir);

// Resolves the optimal adb.exe path (respecting active scrcpy adb server to prevent disconnects).
std::wstring ResolveBestAdbPath(
    const AppConfig& cfg,
    const std::wstring& runtimeDir,
    std::string& outSourceDesc
);
