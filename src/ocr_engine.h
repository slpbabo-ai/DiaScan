#pragma once

#include "common.h"
#include "image_proc.h"
#include <mutex>
#include <vector>
#include <string>
#include <map>

struct DiaOcrResult {
    bool ok = false;
    std::string raw_text;
    std::string formatted_number; // e.g. "128,450"
    int64_t numeric_value = 0;
    int confidence = 0;           // 0..100
    double elapsed_ms = 0.0;
};

class OcrEngine {
public:
    OcrEngine() = default;
    ~OcrEngine();

    bool Init(const std::wstring& runtimeDir, std::string& errOut);
    bool IsReady() const { return ready_; }

    // Thread-safe diamond digit recognition (0-9 and comma whitelist)
    DiaOcrResult RecognizeDiamond(
        const ImageBuffer& rawDiaCrop,
        int upscaleFactor,
        PreprocMode primaryMode,
        int threshold,
        bool enableMultipass,
        GrayImage& outUsedGray,
        ImageBuffer& outUsedPreviewBgra
    );

    // Template matching on/off (default: off -> Tesseract)
    void SetTemplateMatching(bool enabled) { useTemplateMatching_ = enabled; }
    bool IsTemplateMatchingEnabled() const { return useTemplateMatching_; }

    // 템플릿 생성용 숫자 분할 (public)
    static std::vector<GrayImage> SplitDigitsForTemplate(const GrayImage& gray);

    // 템플릿 정규화: 고정 높이로 리사이징 (public)
    static GrayImage NormalizeTemplateHeight(const GrayImage& src, int targetH);

private:
    std::mutex mtx_;
    HMODULE hDll_ = nullptr;
    void* apiDia_ = nullptr;
    bool ready_ = false;
    bool useTemplateMatching_ = false;

    // Template matching members
    std::map<char, GrayImage> templates_; // '0'..'9', ','
    int templateW_ = 0;
    int templateH_ = 0;

    void* (*fnCreate_)() = nullptr;
    void  (*fnDelete_)(void*) = nullptr;
    void  (*fnEnd_)(void*) = nullptr;
    int   (*fnInit3_)(void*, const char*, const char*) = nullptr;
    int   (*fnSetVar_)(void*, const char*, const char*) = nullptr;
    void  (*fnSetPsm_)(void*, int) = nullptr;
    void  (*fnSetImage_)(void*, const unsigned char*, int, int, int, int) = nullptr;
    void  (*fnSetRes_)(void*, int) = nullptr;
    char* (*fnGetUtf8_)(void*) = nullptr;
    int   (*fnMeanConf_)(void*) = nullptr;
    void  (*fnDelText_)(const char*) = nullptr;
    void  (*fnClear_)(void*) = nullptr;

    std::string RunSingleApiUnlocked(void* api, const GrayImage& gray, int psm, int& outConf);

    // ---- Template matching implementation ----
    bool LoadTemplates(const std::wstring& templateDir, std::string& errOut);
    DiaOcrResult RecognizeByTemplate(
        const ImageBuffer& rawDiaCrop,
        int upscaleFactor,
        PreprocMode primaryMode,
        int threshold,
        GrayImage& outUsedGray,
        ImageBuffer& outUsedPreviewBgra
    );
};

std::string FormatWithCommas(const std::string& digits);
std::string FormatInt64WithCommas(int64_t val);
