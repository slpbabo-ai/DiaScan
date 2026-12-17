#include "ocr_engine.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <sstream>
#include <shlwapi.h>

namespace {

double ElapsedMsSince(LARGE_INTEGER start) {
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    if (freq.QuadPart == 0) return 0.0;
    return (double)(now.QuadPart - start.QuadPart) * 1000.0 / (double)freq.QuadPart;
}

// 그레이스케일 이미지를 Nearest Neighbor로 리사이징
GrayImage ResizeGrayNearest(const GrayImage& src, int dstW, int dstH) {
    GrayImage dst;
    if (src.empty() || dstW <= 0 || dstH <= 0) return dst;
    dst.width = dstW;
    dst.height = dstH;
    dst.data.assign((size_t)dstW * dstH, 255);
    float sx = (float)src.width / (float)dstW;
    float sy = (float)src.height / (float)dstH;
    for (int y = 0; y < dstH; ++y) {
        int syi = (int)std::floor((y + 0.5f) * sy);
        syi = std::clamp(syi, 0, src.height - 1);
        for (int x = 0; x < dstW; ++x) {
            int sxi = (int)std::floor((x + 0.5f) * sx);
            sxi = std::clamp(sxi, 0, src.width - 1);
            dst.data[(size_t)y * dstW + x] = src.data[(size_t)syi * src.width + sxi];
        }
    }
    return dst;
}

// 두 동일 크기 그레이스케일 이미지 간 평균 제곱 오차 (낮을수록 유사)
double MseBetween(const GrayImage& a, const GrayImage& b) {
    if (a.empty() || b.empty() || a.width != b.width || a.height != b.height) return 1e9;
    size_t n = (size_t)a.width * (size_t)a.height;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        int d = (int)a.data[i] - (int)b.data[i];
        sum += (double)(d * d);
    }
    return sum / (double)n;
}

// 수직 투영 프로파일로 숫자 영역 분할 (검은 글자 = 0 근처, 흰 배경 = 255)
// 투영이 0인 열(공백)으로 구분하여 개별 글자 이미지 반환
std::vector<GrayImage> SplitDigits(const GrayImage& gray) {
    std::vector<GrayImage> out;
    if (gray.empty()) return out;
    int w = gray.width, h = gray.height;
    std::vector<int> colDark(w, 0);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = &gray.data[(size_t)y * w];
        for (int x = 0; x < w; ++x) {
            if (row[x] < 128) colDark[x]++; // 어두운 픽셀 = 글자
        }
    }
    int x = 0;
    while (x < w) {
        // 공백 건너뛰기
        while (x < w && colDark[x] == 0) x++;
        if (x >= w) break;
        int x0 = x;
        while (x < w && colDark[x] > 0) x++;
        int x1 = x; // 배타적 끝
        int cw = x1 - x0;
        if (cw < 2) continue;
        GrayImage digit;
        digit.width = cw;
        digit.height = h;
        digit.data.assign((size_t)cw * h, 255);
        for (int y = 0; y < h; ++y) {
            std::memcpy(&digit.data[(size_t)y * cw], &gray.data[(size_t)y * w + x0], (size_t)cw);
        }
        out.push_back(std::move(digit));
    }
    return out;
}

} // namespace

std::string FormatWithCommas(const std::string& digits) {
    if (digits.empty()) return "";
    size_t firstNonZero = digits.find_first_not_of('0');
    std::string clean = (firstNonZero == std::string::npos) ? "0" : digits.substr(firstNonZero);

    std::string res;
    int cnt = 0;
    for (int i = (int)clean.size() - 1; i >= 0; --i) {
        if (cnt > 0 && cnt % 3 == 0) res.push_back(',');
        res.push_back(clean[i]);
        cnt++;
    }
    std::reverse(res.begin(), res.end());
    return res;
}

std::string FormatInt64WithCommas(int64_t val) {
    if (val < 0) return "-" + FormatWithCommas(std::to_string(-val));
    return FormatWithCommas(std::to_string(val));
}

OcrEngine::~OcrEngine() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (apiDia_ && fnEnd_ && fnDelete_) {
        fnEnd_(apiDia_);
        fnDelete_(apiDia_);
        apiDia_ = nullptr;
    }
    if (hDll_) {
        FreeLibrary(hDll_);
        hDll_ = nullptr;
    }
}

bool OcrEngine::Init(const std::wstring& runtimeDir, std::string& errOut) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (ready_) return true;

    std::wstring ocrDir = runtimeDir + L"\\ocr";
    if (!DirExistsW(ocrDir)) ocrDir = runtimeDir;

    SetDllDirectoryW(ocrDir.c_str());
    std::wstring dllPath = ocrDir + L"\\libtesseract-5.dll";
    hDll_ = LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!hDll_) {
        hDll_ = LoadLibraryW(dllPath.c_str());
    }
    SetDllDirectoryW(nullptr);
    if (!hDll_) {
        errOut = "libtesseract-5.dll 로드 실패 (오류 코드: " + std::to_string(GetLastError()) + ").";
        return false;
    }

    auto loadSym = [&](auto& fnPtr, const char* name) -> bool {
        FARPROC p = GetProcAddress(hDll_, name);
        if (!p) {
            errOut = std::string("Tesseract 함수 심볼 누락: ") + name;
            return false;
        }
        fnPtr = reinterpret_cast<std::decay_t<decltype(fnPtr)>>(p);
        return true;
    };

    if (!loadSym(fnCreate_,   "TessBaseAPICreate") ||
        !loadSym(fnDelete_,   "TessBaseAPIDelete") ||
        !loadSym(fnEnd_,      "TessBaseAPIEnd") ||
        !loadSym(fnInit3_,    "TessBaseAPIInit3") ||
        !loadSym(fnSetVar_,   "TessBaseAPISetVariable") ||
        !loadSym(fnSetPsm_,   "TessBaseAPISetPageSegMode") ||
        !loadSym(fnSetImage_, "TessBaseAPISetImage") ||
        !loadSym(fnSetRes_,   "TessBaseAPISetSourceResolution") ||
        !loadSym(fnGetUtf8_,  "TessBaseAPIGetUTF8Text") ||
        !loadSym(fnMeanConf_, "TessBaseAPIMeanTextConf") ||
        !loadSym(fnDelText_,  "TessDeleteText") ||
        !loadSym(fnClear_,    "TessBaseAPIClear")) {
        return false;
    }

    std::wstring tessdataW = ocrDir + L"\\tessdata";
    wchar_t shortBuf[MAX_PATH * 2] = {0};
    DWORD sn = GetShortPathNameW(tessdataW.c_str(), shortBuf, MAX_PATH * 2);
    std::string datapathAcp = (sn > 0 && sn < MAX_PATH * 2)
        ? WideToAcp(std::wstring(shortBuf, sn))
        : WideToAcp(tessdataW);

    apiDia_ = fnCreate_();
    if (!apiDia_ || fnInit3_(apiDia_, datapathAcp.c_str(), "eng") != 0) {
        errOut = "Tesseract 숫자 엔진(eng.traineddata) 초기화 실패.";
        return false;
    }
    fnSetVar_(apiDia_, "tessedit_char_whitelist", "0123456789,");
    fnSetVar_(apiDia_, "debug_file", "NUL");

    ready_ = true;

    // 템플릿 매칭용 숫자 이미지 로드 (실패해도 Tesseract는 그대로 사용)
    std::wstring tmplDir = runtimeDir + L"\\templates";
    if (DirExistsW(tmplDir)) {
        std::string tmplErr;
        if (LoadTemplates(tmplDir, tmplErr)) {
            useTemplateMatching_ = true;
        }
    }

    return true;
}

std::string OcrEngine::RunSingleApiUnlocked(void* api, const GrayImage& gray, int psm, int& outConf) {
    outConf = 0;
    if (!ready_ || !api || gray.empty()) return "";

    fnSetPsm_(api, psm);
    fnSetImage_(api, gray.data.data(), gray.width, gray.height, 1, gray.width);
    fnSetRes_(api, 300);

    char* utf8 = fnGetUtf8_(api);
    std::string res;
    if (utf8) {
        res = TrimUtf8(utf8);
        fnDelText_(utf8);
    }
    outConf = std::clamp(fnMeanConf_(api), 0, 100);
    fnClear_(api);
    return res;
}

DiaOcrResult OcrEngine::RecognizeDiamond(
    const ImageBuffer& rawDiaCrop,
    int upscaleFactor,
    PreprocMode primaryMode,
    int threshold,
    bool enableMultipass,
    GrayImage& outUsedGray,
    ImageBuffer& outUsedPreviewBgra
) {
    DiaOcrResult best;
    if (!ready_ || rawDiaCrop.empty()) return best;

    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);

    // 1) Tesseract 실행 (여러 전처리/PSM 시도)
    DiaOcrResult tessRes;
    {
        std::vector<PreprocMode> modes = { primaryMode };
        if (enableMultipass) {
            if (primaryMode != PREPROC_BRIGHT_TEXT) modes.push_back(PREPROC_BRIGHT_TEXT);
            if (primaryMode != PREPROC_AUTO_GAME)   modes.push_back(PREPROC_AUTO_GAME);
            if (primaryMode != PREPROC_OTSU)        modes.push_back(PREPROC_OTSU);
        }

        static const int kPsms[] = { 7, 6, 8 };
        for (PreprocMode m : modes) {
            GrayImage g;
            ImageBuffer prev;
            PreprocessForOcr(rawDiaCrop, upscaleFactor, m, threshold, g, prev);
            for (int psm : kPsms) {
                int conf = 0;
                std::string raw;
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    fnSetVar_(apiDia_, "tessedit_char_whitelist", "0123456789,");
                    raw = RunSingleApiUnlocked(apiDia_, g, psm, conf);
                }
                std::string digits;
                for (char c : raw) {
                    if (c >= '0' && c <= '9') digits.push_back(c);
                }
                if (!digits.empty()) {
                    bool commaOk = true;
                    for (size_t i = 0; i < raw.size(); ++i) {
                        if (raw[i] == ',') {
                            /* comma format already validated by loop */
                            if (i + 4 > raw.size()) { commaOk = false; break; }
                            bool ok3 = true;
                            for (int k = 1; k <= 3; ++k) {
                                if (raw[i + k] < '0' || raw[i + k] > '9') { ok3 = false; break; }
                            }
                            if (!ok3) { commaOk = false; break; }
                            i += 3;
                        }
                    }
                    if (commaOk && digits.size() <= 15 && conf >= 30) {
                        if (!tessRes.ok || conf > tessRes.confidence) {
                            tessRes.ok = true;
                            tessRes.raw_text = raw;
                            tessRes.formatted_number = FormatWithCommas(digits);
                            tessRes.numeric_value = std::strtoll(digits.c_str(), nullptr, 10);
                            tessRes.confidence = conf;
                            outUsedGray = g;
                            outUsedPreviewBgra = prev;
                        }
                    } else {
                        tessRes.ok = false;
                        tessRes.raw_text = raw;
                        tessRes.confidence = conf;
                    }
                    break;
                }
            }
            if (tessRes.ok && tessRes.confidence >= 80) break;
        }
        tessRes.elapsed_ms = ElapsedMsSince(t0);
    }

    // 2) 템플릿 매칭 (템플릿이 로드된 경우)
    DiaOcrResult tmplRes;
    if (useTemplateMatching_ && !templates_.empty()) {
        tmplRes = RecognizeByTemplate(rawDiaCrop, upscaleFactor, primaryMode, threshold, outUsedGray, outUsedPreviewBgra);
        // 템플릿만으로는 높은 신뢰도(90 이상)만 단독 채택
        if (tmplRes.ok && tmplRes.confidence < 90) tmplRes.ok = false;
    }

    // 3) 교차검증
    if (tessRes.ok && tmplRes.ok) {
        if (tessRes.numeric_value == tmplRes.numeric_value) {
            // 둘 다 일치 -> 채택, 신뢰도는 큰 값 사용
            best = tessRes;
            best.confidence = std::max(tessRes.confidence, tmplRes.confidence);
            best.raw_text = tessRes.raw_text + " / " + tmplRes.raw_text;
        } else {
            // 불일치 -> 보류 (diaValid=false로 처리: 호출 측에서 숫자 형식 검사로 걸러짐)
            best.ok = false;
            best.raw_text = tessRes.raw_text + " != " + tmplRes.raw_text;
            best.confidence = std::max(tessRes.confidence, tmplRes.confidence);
        }
    } else if (tessRes.ok) {
        best = tessRes;
    } else if (tmplRes.ok) {
        best = tmplRes;
    }

    best.elapsed_ms = ElapsedMsSince(t0);
    return best;
}

std::vector<GrayImage> OcrEngine::SplitDigitsForTemplate(const GrayImage& gray) {
    return SplitDigits(gray);
}

GrayImage OcrEngine::NormalizeTemplateHeight(const GrayImage& src, int targetH) {
    if (src.empty() || src.height == targetH || src.width <= 0 || src.height <= 0) return src;
    int normW = std::max(1, (int)std::lround((double)src.width * targetH / src.height));
    return ResizeGrayNearest(src, normW, targetH);
}

// 템플릿 이미지 디렉토리에서 0~9, 쉼표 템플릿 로드 (고정 높이 32px로 정규화)
bool OcrEngine::LoadTemplates(const std::wstring& templateDir, std::string& errOut) {
    templates_.clear();
    templateW_ = 0;
    templateH_ = 0;

    const char keys[] = { '0','1','2','3','4','5','6','7','8','9',',' };
    bool anyLoaded = false;
    const int kNormH = 32;  // 고정 높이

    for (char k : keys) {
        std::wstring fname;
        if (k == ',') fname = templateDir + L"\\comma.png";
        else fname = templateDir + L"\\" + std::wstring(1, k) + L".png";

        if (!DirExistsW(templateDir)) continue;

        ImageBuffer ib;
        std::string loadErr;
        if (!LoadImageFromFile(fname, ib, loadErr)) continue;

        // 그레이스케일로 변환
        GrayImage g;
        g.width = ib.width;
        g.height = ib.height;
        g.data.assign((size_t)ib.width * (size_t)ib.height, 255);
        for (size_t i = 0; i < (size_t)ib.width * (size_t)ib.height; ++i) {
            uint8_t b = ib.bgra[i * 4 + 0];
            uint8_t gv = ib.bgra[i * 4 + 1];
            uint8_t r = ib.bgra[i * 4 + 2];
            int luma = (77 * (int)r + 150 * (int)gv + 29 * (int)b) >> 8;
            g.data[i] = (uint8_t)luma;
        }

        if (g.height != kNormH && g.width > 0 && g.height > 0) {
            int normW = std::max(1, (int)std::lround((double)g.width * kNormH / g.height));
            g = ResizeGrayNearest(g, normW, kNormH);
        }

        if (templateW_ == 0) {
            templateW_ = g.width;
            templateH_ = g.height;
        }

        // 이진화 (128 이하 = 검정 글자, 그 이상 = 흰 배경)
        for (uint8_t& v : g.data) v = (v < 128) ? 0 : 255;

        templates_[k] = std::move(g);
        anyLoaded = true;
    }

    if (!anyLoaded) {
        errOut = "템플릿 이미지를 하나도 로드하지 못했습니다 (0.png~9.png, comma.png 필요).";
        return false;
    }

    return true;
}

// 그레이스케일 이진화 이미지에서 숫자/쉼표를 템플릿 매칭으로 인식
DiaOcrResult OcrEngine::RecognizeByTemplate(
    const ImageBuffer& rawDiaCrop,
    int upscaleFactor,
    PreprocMode primaryMode,
    int threshold,
    GrayImage& outUsedGray,
    ImageBuffer& outUsedPreviewBgra
) {
    DiaOcrResult res;
    if (templates_.empty() || rawDiaCrop.empty()) return res;

    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);

    // 전처리 (이진화 그레이스케일)
    ImageBuffer prev;
    PreprocessForOcr(rawDiaCrop, upscaleFactor, primaryMode, threshold, outUsedGray, prev);
    if (outUsedGray.empty()) return res;
    outUsedPreviewBgra = prev;

    // 숫자 영역 분할
    std::vector<GrayImage> digits = SplitDigits(outUsedGray);
    if (digits.empty()) return res;

    // 노이즈 제거: 가장 큰 덩어리 면적의 1/150 미만은 버림 (쉼표는 남김)
    int maxH = 0;
    for (auto& d : digits) maxH = std::max(maxH, d.height);
    int minArea = maxH * maxH / 150;
    digits.erase(std::remove_if(digits.begin(), digits.end(),
        [&](const GrayImage& d) { return (int)(d.width * d.height) < minArea; }),
        digits.end());
    if (digits.empty()) return res;

    // 각 영역을 템플릿 크기로 리사이징 후 가장 유사한 템플릿 선택
    std::string recognized;
    double totalConf = 0.0;
    int matchedCount = 0;

    for (const auto& d : digits) {
        if (d.empty()) continue;
        GrayImage dResized = ResizeGrayNearest(d, templateW_, templateH_);

        char bestChar = '?';
        double bestMse = 1e9;
        for (const auto& kv : templates_) {
            double mse = MseBetween(dResized, kv.second);
            if (mse < bestMse) {
                bestMse = mse;
                bestChar = kv.first;
            }
        }

        recognized.push_back(bestChar);

        // MSE를 신뢰도로 변환 (MSE가 0에 가까울수록 높은 신뢰도)
        // 템플릿 크기당 최대 MSE는 255*255 = 65025 (모든 픽셀 반대)
        double conf = 100.0 * (1.0 - bestMse / 65025.0);
        conf = std::clamp(conf, 0.0, 100.0);
        totalConf += conf;
        matchedCount++;
    }

    if (recognized.empty()) return res;

    // 쉼표 제거 후 숫자만 추출
    std::string digitsOnly;
    for (char c : recognized) {
        if (c >= '0' && c <= '9') digitsOnly.push_back(c);
    }

    if (digitsOnly.empty()) return res;

    res.ok = true;
    res.raw_text = recognized;
    res.formatted_number = FormatWithCommas(digitsOnly);
    try {
        res.numeric_value = std::stoll(digitsOnly);
    } catch (...) {
        res.numeric_value = 0;
    }
    res.confidence = matchedCount > 0 ? (int)(totalConf / matchedCount) : 0;
    res.elapsed_ms = ElapsedMsSince(t0);
    return res;
}
