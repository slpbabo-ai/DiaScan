#pragma once

#include "common.h"

struct ImageBuffer {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bgra; // B, G, R, A (4 bytes/pixel)

    bool empty() const { return width <= 0 || height <= 0 || bgra.empty(); }
};

struct GrayImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> data; // 1 byte/pixel (0=black ink, 255=white bg)

    bool empty() const { return width <= 0 || height <= 0 || data.empty(); }
};

class GdiPlusSession {
    ULONG_PTR token_ = 0;
public:
    GdiPlusSession();
    ~GdiPlusSession();
};

bool LoadImageFromMemory(const uint8_t* bytes, size_t len, ImageBuffer& outImg, std::string& errOut);
bool LoadImageFromFile(const std::wstring& path, ImageBuffer& outImg, std::string& errOut);
bool SaveImageToPngFile(const ImageBuffer& img, const std::wstring& path, std::string& errOut);

// Checks if captured screen is all-black (FLAG_SECURE / DRM blocked screen)
bool IsBlackScreenCapture(const ImageBuffer& img);

// Computes active game viewport (optionally trimming pure-black letterbox/notch bars)
RECT DetectActiveViewport(const ImageBuffer& img, bool trimBlackBars);

// Computes pixel crop rect from percentage ROI within active viewport and returns cropped image
ImageBuffer CropByPct(
    const ImageBuffer& src,
    const RectPct& pct,
    bool trimBlackBars,
    RECT* outPixelRect = nullptr
);

// Converts pixel drag rect inside image back to percentage ROI relative to active viewport
RectPct PixelRectToPct(
    const ImageBuffer& src,
    RECT pxRect,
    bool trimBlackBars
);

// Upscale + grayscale/binarize preprocessing for OCR
void PreprocessForOcr(
    const ImageBuffer& crop,
    int upscaleFactor,
    PreprocMode mode,
    int threshold,
    GrayImage& outGray,
    ImageBuffer& outPreviewBgra
);

HBITMAP CreateHBitmapFromBuffer(const ImageBuffer& img);
