#include "image_proc.h"
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <cmath>
#include <cstring>
#include <algorithm>

GdiPlusSession::GdiPlusSession() {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&token_, &input, nullptr);
}

GdiPlusSession::~GdiPlusSession() {
    if (token_) {
        Gdiplus::GdiplusShutdown(token_);
        token_ = 0;
    }
}

namespace {

bool CopyBitmapToBuffer(Gdiplus::Bitmap* bmp, ImageBuffer& outImg, std::string& errOut) {
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) {
        errOut = "이미지 디코딩에 실패했습니다.";
        return false;
    }
    UINT w = bmp->GetWidth();
    UINT h = bmp->GetHeight();
    if (w == 0 || h == 0 || w > 16384 || h > 16384) {
        errOut = "비정상적인 이미지 해상도입니다.";
        return false;
    }

    Gdiplus::Rect rect(0, 0, (INT)w, (INT)h);
    Gdiplus::BitmapData bd = {};
    if (bmp->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) != Gdiplus::Ok) {
        errOut = "이미지 픽셀 버퍼 읽기에 실패했습니다.";
        return false;
    }

    outImg.width = (int)w;
    outImg.height = (int)h;
    outImg.bgra.resize((size_t)w * (size_t)h * 4);

    const uint8_t* srcBase = static_cast<const uint8_t*>(bd.Scan0);
    for (UINT y = 0; y < h; ++y) {
        const uint8_t* row = srcBase + (int64_t)y * bd.Stride;
        std::memcpy(&outImg.bgra[(size_t)y * w * 4], row, (size_t)w * 4);
    }
    bmp->UnlockBits(&bd);
    return true;
}

bool GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return false;
    std::vector<uint8_t> buf(size);
    auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; ++i) {
        if (std::wcscmp(info[i].MimeType, format) == 0) {
            *pClsid = info[i].Clsid;
            return true;
        }
    }
    return false;
}

inline float CubicHermite(float A, float B, float C, float D, float t) {
    float a = -A * 0.5f + (3.0f * B) * 0.5f - (3.0f * C) * 0.5f + D * 0.5f;
    float b = A - (5.0f * B) * 0.5f + 2.0f * C - D * 0.5f;
    float c = -A * 0.5f + C * 0.5f;
    float d = B;
    return a * t * t * t + b * t * t + c * t + d;
}

ImageBuffer UpscaleBicubic(const ImageBuffer& src, int factor) {
    factor = std::clamp(factor, 1, 6);
    if (factor == 1 || src.empty()) return src;

    int sw = src.width;
    int sh = src.height;
    int dw = sw * factor;
    int dh = sh * factor;

    // Horizontal pass (float RGB)
    std::vector<float> tmp((size_t)dw * sh * 3);
    for (int y = 0; y < sh; ++y) {
        const uint8_t* srow = &src.bgra[(size_t)y * sw * 4];
        float* drow = &tmp[(size_t)y * dw * 3];
        for (int dx = 0; dx < dw; ++dx) {
            float gx = ((dx + 0.5f) / (float)factor) - 0.5f;
            int ix = (int)std::floor(gx);
            float tx = gx - ix;
            int x0 = std::clamp(ix - 1, 0, sw - 1);
            int x1 = std::clamp(ix,     0, sw - 1);
            int x2 = std::clamp(ix + 1, 0, sw - 1);
            int x3 = std::clamp(ix + 2, 0, sw - 1);
            for (int c = 0; c < 3; ++c) {
                float v = CubicHermite(
                    (float)srow[x0 * 4 + c],
                    (float)srow[x1 * 4 + c],
                    (float)srow[x2 * 4 + c],
                    (float)srow[x3 * 4 + c],
                    tx
                );
                drow[dx * 3 + c] = std::clamp(v, 0.0f, 255.0f);
            }
        }
    }

    // Vertical pass
    ImageBuffer dst;
    dst.width = dw;
    dst.height = dh;
    dst.bgra.resize((size_t)dw * dh * 4);

    for (int dy = 0; dy < dh; ++dy) {
        float gy = ((dy + 0.5f) / (float)factor) - 0.5f;
        int iy = (int)std::floor(gy);
        float ty = gy - iy;
        int y0 = std::clamp(iy - 1, 0, sh - 1);
        int y1 = std::clamp(iy,     0, sh - 1);
        int y2 = std::clamp(iy + 1, 0, sh - 1);
        int y3 = std::clamp(iy + 2, 0, sh - 1);

        const float* r0 = &tmp[(size_t)y0 * dw * 3];
        const float* r1 = &tmp[(size_t)y1 * dw * 3];
        const float* r2 = &tmp[(size_t)y2 * dw * 3];
        const float* r3 = &tmp[(size_t)y3 * dw * 3];
        uint8_t* outRow = &dst.bgra[(size_t)dy * dw * 4];

        for (int dx = 0; dx < dw; ++dx) {
            for (int c = 0; c < 3; ++c) {
                float v = CubicHermite(
                    r0[dx * 3 + c],
                    r1[dx * 3 + c],
                    r2[dx * 3 + c],
                    r3[dx * 3 + c],
                    ty
                );
                outRow[dx * 4 + c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
            }
            outRow[dx * 4 + 3] = 255;
        }
    }
    return dst;
}

int ComputeBorderMedian(const std::vector<uint8_t>& gray, int w, int h) {
    if (w <= 0 || h <= 0) return 255;
    std::vector<uint8_t> border;
    border.reserve((size_t)(w + h) * 4);
    int band = std::min({ 3, w / 2, h / 2 });
    band = std::max(1, band);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (x < band || x >= w - band || y < band || y >= h - band) {
                border.push_back(gray[(size_t)y * w + x]);
            }
        }
    }
    if (border.empty()) return 255;
    std::nth_element(border.begin(), border.begin() + border.size() / 2, border.end());
    return border[border.size() / 2];
}

void PercentileStretch(std::vector<uint8_t>& gray, bool whitenPaper = true) {
    if (gray.empty()) return;
    uint32_t hist[256] = {0};
    for (uint8_t v : gray) hist[v]++;
    size_t n = gray.size();
    size_t loTarget = n / 50;      // 2%
    size_t hiTarget = n * 85 / 100; // 85% (ensures background HUD panel maps cleanly to pure white 255!)
    if (!whitenPaper) hiTarget = n - n / 50;
    int lo = 0, hi = 255;
    size_t acc = 0;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= loTarget) { lo = i; break; }
    }
    acc = 0;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= hiTarget) { hi = i; break; }
    }
    if (hi - lo < 20) return;
    float scale = 255.0f / (float)(hi - lo);
    for (uint8_t& v : gray) {
        int sv = (int)std::lround(((int)v - lo) * scale);
        if (whitenPaper && sv >= 225) sv = 255;
        v = (uint8_t)std::clamp(sv, 0, 255);
    }
}

void MildUnsharp3x3(std::vector<uint8_t>& gray, int w, int h) {
    if (w < 4 || h < 4) return;
    std::vector<uint8_t> src = gray;
    for (int y = 1; y + 1 < h; ++y) {
        for (int x = 1; x + 1 < w; ++x) {
            int sum = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    sum += src[(size_t)(y + dy) * w + (x + dx)];
                }
            }
            float blur = sum / 9.0f;
            float c = (float)src[(size_t)y * w + x];
            int sharp = (int)std::lround(c + 0.45f * (c - blur));
            gray[(size_t)y * w + x] = (uint8_t)std::clamp(sharp, 0, 255);
        }
    }
}

int ComputeOtsuThreshold(const std::vector<uint8_t>& gray) {
    uint32_t hist[256] = {0};
    for (uint8_t v : gray) hist[v]++;
    double total = (double)gray.size();
    if (total <= 0) return 128;

    double sumAll = 0.0;
    for (int t = 0; t < 256; ++t) sumAll += t * (double)hist[t];

    double sumB = 0.0;
    double wB = 0.0;
    double maxVar = -1.0;
    int bestT = 128;

    for (int t = 0; t < 256; ++t) {
        wB += hist[t];
        if (wB == 0.0) continue;
        double wF = total - wB;
        if (wF == 0.0) break;
        sumB += (double)t * hist[t];
        double mB = sumB / wB;
        double mF = (sumAll - sumB) / wF;
        double varBetween = wB * wF * (mB - mF) * (mB - mF);
        if (varBetween > maxVar) {
            maxVar = varBetween;
            bestT = t;
        }
    }
    return bestT;
}

} // namespace

bool LoadImageFromMemory(const uint8_t* bytes, size_t len, ImageBuffer& outImg, std::string& errOut) {
    if (!bytes || len == 0) {
        errOut = "빈 이미지 데이터입니다.";
        return false;
    }
    IStream* stream = SHCreateMemStream(bytes, (UINT)len);
    if (!stream) {
        errOut = "메모리 스트림 생성 실패.";
        return false;
    }
    Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromStream(stream, FALSE);
    bool ok = CopyBitmapToBuffer(bmp, outImg, errOut);
    delete bmp;
    stream->Release();
    return ok;
}

bool LoadImageFromFile(const std::wstring& path, ImageBuffer& outImg, std::string& errOut) {
    Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromFile(path.c_str(), FALSE);
    bool ok = CopyBitmapToBuffer(bmp, outImg, errOut);
    delete bmp;
    return ok;
}

bool SaveImageToPngFile(const ImageBuffer& img, const std::wstring& path, std::string& errOut) {
    if (img.empty()) {
        errOut = "저장할 이미지가 없습니다.";
        return false;
    }
    CLSID pngClsid;
    if (!GetEncoderClsid(L"image/png", &pngClsid)) {
        errOut = "PNG 인코더를 찾을 수 없습니다.";
        return false;
    }
    Gdiplus::Bitmap bmp(
        img.width,
        img.height,
        img.width * 4,
        PixelFormat32bppARGB,
        const_cast<BYTE*>(img.bgra.data())
    );
    if (bmp.Save(path.c_str(), &pngClsid, nullptr) != Gdiplus::Ok) {
        errOut = "PNG 이미지 파일 저장에 실패했습니다.";
        return false;
    }
    return true;
}

bool IsBlackScreenCapture(const ImageBuffer& img) {
    if (img.empty()) return true;
    size_t totalSampled = 0;
    size_t nearBlack = 0;
    double sumLuma = 0.0;

    int stepY = std::max(1, img.height / 200);
    int stepX = std::max(1, img.width / 200);
    for (int y = 0; y < img.height; y += stepY) {
        const uint8_t* row = &img.bgra[(size_t)y * img.width * 4];
        for (int x = 0; x < img.width; x += stepX) {
            uint8_t b = row[x * 4 + 0];
            uint8_t g = row[x * 4 + 1];
            uint8_t r = row[x * 4 + 2];
            uint8_t mx = std::max({ r, g, b });
            if (mx <= 5) nearBlack++;
            sumLuma += (0.299 * r + 0.587 * g + 0.114 * b);
            totalSampled++;
        }
    }
    if (totalSampled == 0) return true;
    double ratioBlack = (double)nearBlack / (double)totalSampled;
    double meanLuma = sumLuma / (double)totalSampled;
    return (ratioBlack >= 0.993 && meanLuma < 2.5);
}

RECT DetectActiveViewport(const ImageBuffer& img, bool trimBlackBars) {
    RECT rc = { 0, 0, img.width, img.height };
    if (!trimBlackBars || img.width < 64 || img.height < 64) return rc;

    int maxTrimX = img.width / 6;
    int maxTrimY = img.height / 6;

    auto isColBlack = [&](int x) {
        int dark = 0, cnt = 0;
        int step = std::max(1, img.height / 120);
        for (int y = img.height / 10; y < img.height * 9 / 10; y += step) {
            const uint8_t* p = &img.bgra[((size_t)y * img.width + x) * 4];
            if (std::max({ p[0], p[1], p[2] }) <= 6) dark++;
            cnt++;
        }
        return cnt > 0 && (dark * 100 >= cnt * 98);
    };

    auto isRowBlack = [&](int y) {
        int dark = 0, cnt = 0;
        int step = std::max(1, img.width / 120);
        for (int x = img.width / 10; x < img.width * 9 / 10; x += step) {
            const uint8_t* p = &img.bgra[((size_t)y * img.width + x) * 4];
            if (std::max({ p[0], p[1], p[2] }) <= 6) dark++;
            cnt++;
        }
        return cnt > 0 && (dark * 100 >= cnt * 98);
    };

    int left = 0;
    while (left < maxTrimX && isColBlack(left)) left++;
    int right = img.width - 1;
    while (right > img.width - 1 - maxTrimX && isColBlack(right)) right--;

    int top = 0;
    while (top < maxTrimY && isRowBlack(top)) top++;
    int bottom = img.height - 1;
    while (bottom > img.height - 1 - maxTrimY && isRowBlack(bottom)) bottom--;

    if (right - left > img.width / 2 && bottom - top > img.height / 2) {
        rc.left = left;
        rc.top = top;
        rc.right = right + 1;
        rc.bottom = bottom + 1;
    }
    return rc;
}

ImageBuffer CropByPct(
    const ImageBuffer& src,
    const RectPct& pct,
    bool trimBlackBars,
    RECT* outPixelRect
) {
    ImageBuffer out;
    if (src.empty()) return out;

    RECT vp = DetectActiveViewport(src, trimBlackBars);
    int vw = std::max<int>(1, vp.right - vp.left);
    int vh = std::max<int>(1, vp.bottom - vp.top);

    int x0 = vp.left + (int)std::lround(vw * (pct.x / 100.0));
    int y0 = vp.top  + (int)std::lround(vh * (pct.y / 100.0));
    int cw = (int)std::lround(vw * (pct.w / 100.0));
    int ch = (int)std::lround(vh * (pct.h / 100.0));

    x0 = std::clamp(x0, 0, std::max(0, src.width - 4));
    y0 = std::clamp(y0, 0, std::max(0, src.height - 4));
    cw = std::clamp(cw, 4, src.width - x0);
    ch = std::clamp(ch, 4, src.height - y0);

    if (outPixelRect) {
        outPixelRect->left = x0;
        outPixelRect->top = y0;
        outPixelRect->right = x0 + cw;
        outPixelRect->bottom = y0 + ch;
    }

    out.width = cw;
    out.height = ch;
    out.bgra.resize((size_t)cw * ch * 4);
    for (int y = 0; y < ch; ++y) {
        const uint8_t* srow = &src.bgra[((size_t)(y0 + y) * src.width + x0) * 4];
        uint8_t* drow = &out.bgra[(size_t)y * cw * 4];
        std::memcpy(drow, srow, (size_t)cw * 4);
    }
    return out;
}

RectPct PixelRectToPct(
    const ImageBuffer& src,
    RECT pxRect,
    bool trimBlackBars
) {
    RectPct r = { 0, 0, 10, 5 };
    if (src.empty()) return r;
    RECT vp = DetectActiveViewport(src, trimBlackBars);
    double vw = std::max<double>(1.0, (double)(vp.right - vp.left));
    double vh = std::max<double>(1.0, (double)(vp.bottom - vp.top));

    int x0 = std::min(pxRect.left, pxRect.right);
    int x1 = std::max(pxRect.left, pxRect.right);
    int y0 = std::min(pxRect.top, pxRect.bottom);
    int y1 = std::max(pxRect.top, pxRect.bottom);

    x0 = std::clamp<int>(x0, vp.left, vp.right - 2);
    x1 = std::clamp<int>(x1, x0 + 2, vp.right);
    y0 = std::clamp<int>(y0, vp.top, vp.bottom - 2);
    y1 = std::clamp<int>(y1, y0 + 2, vp.bottom);

    r.x = ((x0 - vp.left) * 100.0) / vw;
    r.y = ((y0 - vp.top)  * 100.0) / vh;
    r.w = ((x1 - x0)      * 100.0) / vw;
    r.h = ((y1 - y0)      * 100.0) / vh;
    return r;
}

void PreprocessForOcr(
    const ImageBuffer& crop,
    int upscaleFactor,
    PreprocMode mode,
    int threshold,
    GrayImage& outGray,
    ImageBuffer& outPreviewBgra
) {
    outGray = {};
    outPreviewBgra = {};
    if (crop.empty()) return;

    ImageBuffer up = UpscaleBicubic(crop, std::clamp(upscaleFactor, 2, 4));
    int uw = up.width;
    int uh = up.height;

    std::vector<uint8_t> work((size_t)uw * uh);

    if (mode == PREPROC_BRIGHT_TEXT) {
        // Anti-aliased bright glyph extraction: eliminates 3D terrain/grass background to pure white (255)
        // while keeping smooth dark ink (0..80) on bright game character names / HUD text.
        int thr = std::clamp(threshold, 20, 250);
        int lo = std::max(0, thr - 24);
        int hi = std::min(255, thr + 12);
        float span = (float)std::max(1, hi - lo);

        for (int i = 0; i < uw * uh; ++i) {
            uint8_t b = up.bgra[i * 4 + 0];
            uint8_t g = up.bgra[i * 4 + 1];
            uint8_t r = up.bgra[i * 4 + 2];
            int luma = (77 * r + 150 * g + 29 * b) >> 8;
            int mx = std::max({ (int)r, (int)g, (int)b });
            int val = (luma * 2 + mx) / 3;
            if (val <= lo) {
                work[i] = 255; // background -> pure white
            } else if (val >= hi) {
                work[i] = 0;   // bright glyph core -> black ink
            } else {
                float t = (val - lo) / span;
                work[i] = (uint8_t)std::clamp((int)std::lround(255.0f * (1.0f - t)), 0, 255);
            }
        }
    } else {
        // Compute standard luminance
        for (int i = 0; i < uw * uh; ++i) {
            uint8_t b = up.bgra[i * 4 + 0];
            uint8_t g = up.bgra[i * 4 + 1];
            uint8_t r = up.bgra[i * 4 + 2];
            work[i] = (uint8_t)((77 * r + 150 * g + 29 * b) >> 8);
        }

        if (mode == PREPROC_AUTO_GAME || mode == PREPROC_OTSU) {
            int bgMed = ComputeBorderMedian(work, uw, uh);
            if (bgMed < 140) {
                // Dark HUD background -> invert so text is dark on light background
                for (uint8_t& v : work) v = (uint8_t)(255 - v);
            }
        }

        PercentileStretch(work);

        if (mode == PREPROC_AUTO_GAME || mode == PREPROC_PLAIN_GRAY) {
            MildUnsharp3x3(work, uw, uh);
        } else if (mode == PREPROC_OTSU) {
            int otsuT = ComputeOtsuThreshold(work);
            for (uint8_t& v : work) {
                v = (v <= otsuT) ? 0 : 255;
            }
        }
    }

    // Add 16px white quiet-zone padding around all 4 sides for Tesseract LSTM accuracy
    const int pad = 16;
    int pw = uw + pad * 2;
    int ph = uh + pad * 2;
    outGray.width = pw;
    outGray.height = ph;
    outGray.data.assign((size_t)pw * ph, 255);

    for (int y = 0; y < uh; ++y) {
        std::memcpy(&outGray.data[(size_t)(y + pad) * pw + pad], &work[(size_t)y * uw], (size_t)uw);
    }

    outPreviewBgra.width = pw;
    outPreviewBgra.height = ph;
    outPreviewBgra.bgra.resize((size_t)pw * ph * 4);
    for (size_t i = 0; i < (size_t)pw * ph; ++i) {
        uint8_t g = outGray.data[i];
        outPreviewBgra.bgra[i * 4 + 0] = g;
        outPreviewBgra.bgra[i * 4 + 1] = g;
        outPreviewBgra.bgra[i * 4 + 2] = g;
        outPreviewBgra.bgra[i * 4 + 3] = 255;
    }
}

HBITMAP CreateHBitmapFromBuffer(const ImageBuffer& img) {
    if (img.empty()) return nullptr;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = img.width;
    bmi.bmiHeader.biHeight = -img.height; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hbmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (hbmp && bits) {
        std::memcpy(bits, img.bgra.data(), (size_t)img.width * img.height * 4);
    }
    return hbmp;
}
