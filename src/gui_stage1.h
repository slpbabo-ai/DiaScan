#pragma once

#include "common.h"

enum class GuiShotMode {
    None = 0,
    MainTableDemo = 1,
    DetailPageDemo = 2
};

int RunDiaScanGui(
    HINSTANCE hInstance,
    int nCmdShow,
    const std::wstring& runtimeDir,
    GuiShotMode shotMode = GuiShotMode::None,
    const std::wstring& demoImgPath = L"",
    const std::wstring& outShotPath = L"",
    bool checkForUpdate = false,
    const std::string& latestVersion = ""
);
