#include "common.h"
#include "runtime_extractor.h"
#include "image_proc.h"
#include "ocr_engine.h"
#include "gui_stage1.h"

#include <shellapi.h>
#include <sstream>

namespace {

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

    return RunDiaScanGui(hInstance, nCmdShow, runtimeDir);
}
