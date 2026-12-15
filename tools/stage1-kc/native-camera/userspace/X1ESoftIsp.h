/* SPDX-License-Identifier: MIT */
/*
 * X1ESoftIsp.h — Clean-room ARM64 Software ISP for OmniVision OV02C10
 * (1928x1092 MIPI CSI-2 packed RAW10 GRBG Bayer -> 1920x1080 BGRA / NV12).
 *
 * Stages:
 *   1. MIPI CSI-2 RAW10 5-byte -> 4x10-bit pixel unpack (3 rolling line buffers)
 *   2. Optical Black Clamp (OBC = 64 @ 10-bit)
 *   3. 3x3 Bilinear GRBG Bayer Demosaic (1928x1092 -> 1920x1080 center crop)
 *   4. Grey-World Auto White Balance (AWB) with EMA temporal smoothing
 *   5. 3x3 sRGB Color Correction Matrix (fixed-point Q8) + 10-bit sRGB Gamma LUT
 *   6. Auto Exposure / Auto Gain Control (AE/AGC) feedback for OV02C10
 *   7. Direct BT.709 NV12 (420v) or BGRA32 output
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "../X1ECameraAbi.h"

namespace x1e_soft_isp {

struct AeControlOut {
    uint32_t exposureLines;
    uint32_t analogGain;
    uint32_t digitalGain;
    bool     changed;
};

struct FrameStats {
    float meanR;
    float meanG;
    float meanB;
    float meanLuma;
    float gainR;
    float gainB;
};

class SoftIsp {
public:
    SoftIsp() {
        buildGammaLut();
        reset();
    }

    void reset() {
        gainR_ = 1.45f; /* Typical OV02C10 daylight R/G starting point */
        gainB_ = 1.55f; /* Typical OV02C10 daylight B/G starting point */
        expLines_ = X1E_CAMERA_EXP_DEFAULT;
        analogGain_ = X1E_CAMERA_AGAIN_DEFAULT;
        digitalGain_ = X1E_CAMERA_DGAIN_DEFAULT;
        blackLevel_ = 64u;
        lastStats_ = { 0.f, 0.f, 0.f, 0.f, gainR_, gainB_ };
    }

    void setBlackLevel(uint16_t obc) { blackLevel_ = obc; }
    FrameStats lastStats() const { return lastStats_; }

    /* Pack 10-bit linear GRBG Bayer pixels (w x h) into MIPI CSI-2 packed RAW10 (5 bytes / 4 px) */
    static void packMipiRaw10(const uint16_t *src10, uint32_t w, uint32_t h,
                              uint8_t *dstRaw10, uint32_t dstStride) {
        for (uint32_t y = 0; y < h; ++y) {
            const uint16_t *s = src10 + static_cast<size_t>(y) * w;
            uint8_t *d = dstRaw10 + static_cast<size_t>(y) * dstStride;
            for (uint32_t x = 0; x + 3u < w; x += 4u) {
                const uint16_t p0 = s[x + 0u] & 0x3FFu;
                const uint16_t p1 = s[x + 1u] & 0x3FFu;
                const uint16_t p2 = s[x + 2u] & 0x3FFu;
                const uint16_t p3 = s[x + 3u] & 0x3FFu;
                d[0] = static_cast<uint8_t>(p0 >> 2);
                d[1] = static_cast<uint8_t>(p1 >> 2);
                d[2] = static_cast<uint8_t>(p2 >> 2);
                d[3] = static_cast<uint8_t>(p3 >> 2);
                d[4] = static_cast<uint8_t>((p0 & 3u) | ((p1 & 3u) << 2) |
                                            ((p2 & 3u) << 4) | ((p3 & 3u) << 6));
                d += 5;
            }
        }
    }

    /* Generate an animated synthetic MIPI RAW10 GRBG color-bar + moving scanline test frame */
    static void generateTestRaw10(uint8_t *dstRaw10, uint32_t frameIdx) {
        /* 8 SMPTE-style color bars in linear 10-bit (plus OBC=64 offset, OV02C10 green sensitivity) */
        static constexpr uint16_t kBars[8][3] = {
            { 700, 700, 700 }, /* White */
            { 700, 700,  80 }, /* Yellow */
            {  80, 700, 700 }, /* Cyan */
            {  80, 700,  80 }, /* Green */
            { 700,  80, 700 }, /* Magenta */
            { 700,  80,  80 }, /* Red */
            {  80,  80, 700 }, /* Blue */
            {  90,  90,  90 }, /* Dark Gray */
        };
        uint16_t row[X1E_CAMERA_RAW_WIDTH];
        const uint32_t barW = X1E_CAMERA_RAW_WIDTH / 8u;
        const uint32_t scanY = (frameIdx * 6u) % X1E_CAMERA_RAW_HEIGHT;

        for (uint32_t y = 0; y < X1E_CAMERA_RAW_HEIGHT; ++y) {
            const bool isScan = (y >= scanY && y < scanY + 8u);
            for (uint32_t x = 0; x < X1E_CAMERA_RAW_WIDTH; ++x) {
                uint32_t b = x / barW;
                if (b > 7u) b = 7u;
                uint16_t r = isScan ? 850u : kBars[b][0];
                uint16_t g = isScan ? 850u : kBars[b][1];
                uint16_t bl = isScan ? 850u : kBars[b][2];
                /* GRBG Bayer pattern: even y -> G, R; odd y -> B, G */
                uint16_t pix;
                if ((y & 1u) == 0u)
                    pix = ((x & 1u) == 0u) ? g : r;
                else
                    pix = ((x & 1u) == 0u) ? bl : g;
                uint32_t raw = static_cast<uint32_t>(pix) + 64u;
                if (raw > 1023u) raw = 1023u;
                row[x] = static_cast<uint16_t>(raw);
            }
            packMipiRaw10(row, X1E_CAMERA_RAW_WIDTH, 1u,
                          dstRaw10 + static_cast<size_t>(y) * X1E_CAMERA_RAW_STRIDE,
                          X1E_CAMERA_RAW_STRIDE);
        }
    }

    /* Process 1928x1092 MIPI RAW10 -> 1920x1080 BGRA32 (and optionally update AWB/AE) */
    AeControlOut processToBgra(const uint8_t *raw10, uint32_t rawStride,
                               uint8_t *dstBgra, uint32_t dstStride,
                               bool updateAuto = true) {
        return processInternal(raw10, rawStride, dstBgra, dstStride, nullptr, 0, nullptr, 0, false, updateAuto);
    }

    /* Process 1928x1092 MIPI RAW10 -> 1920x1080 NV12 (420v BT.709, preferred by CoreMediaIO) */
    AeControlOut processToNv12(const uint8_t *raw10, uint32_t rawStride,
                               uint8_t *dstY, uint32_t strideY,
                               uint8_t *dstUV, uint32_t strideUV,
                               bool updateAuto = true) {
        return processInternal(raw10, rawStride, nullptr, 0, dstY, strideY, dstUV, strideUV, true, updateAuto);
    }

private:
    static constexpr uint32_t kCropX = 4u; /* Even: preserves GRBG phase */
    static constexpr uint32_t kCropY = 6u; /* Even: preserves GRBG phase */

    uint8_t  srgbLut_[1024];
    uint16_t lineBuf_[4][X1E_CAMERA_RAW_WIDTH];
    uint16_t blackLevel_ = 64u;
    float    gainR_      = 1.45f;
    float    gainB_      = 1.55f;
    uint32_t expLines_   = X1E_CAMERA_EXP_DEFAULT;
    uint32_t analogGain_ = X1E_CAMERA_AGAIN_DEFAULT;
    uint32_t digitalGain_ = X1E_CAMERA_DGAIN_DEFAULT;
    FrameStats lastStats_ = {};

    void buildGammaLut() {
        for (uint32_t i = 0; i < 1024u; ++i) {
            const float lin = static_cast<float>(i) / 1023.0f;
            const float s = (lin <= 0.0031308f)
                ? (12.92f * lin)
                : (1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f);
            int v = static_cast<int>(s * 255.0f + 0.5f);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            srgbLut_[i] = static_cast<uint8_t>(v);
        }
    }

    inline void unpackRow(const uint8_t *src, uint16_t *dst) const {
        const uint16_t obc = blackLevel_;
        const uint32_t scaleQ10 = (obc < 900u) ? ((1023u << 10) / (1023u - obc)) : 1024u;
        uint32_t x = 0u;
        const uint8_t *p = src;
        for (; x + 3u < X1E_CAMERA_RAW_WIDTH; x += 4u, p += 5) {
            const uint32_t b4 = p[4];
            uint32_t v0 = (static_cast<uint32_t>(p[0]) << 2) | ((b4 >> 0) & 3u);
            uint32_t v1 = (static_cast<uint32_t>(p[1]) << 2) | ((b4 >> 2) & 3u);
            uint32_t v2 = (static_cast<uint32_t>(p[2]) << 2) | ((b4 >> 4) & 3u);
            uint32_t v3 = (static_cast<uint32_t>(p[3]) << 2) | ((b4 >> 6) & 3u);
            v0 = (v0 > obc) ? (((v0 - obc) * scaleQ10) >> 10) : 0u;
            v1 = (v1 > obc) ? (((v1 - obc) * scaleQ10) >> 10) : 0u;
            v2 = (v2 > obc) ? (((v2 - obc) * scaleQ10) >> 10) : 0u;
            v3 = (v3 > obc) ? (((v3 - obc) * scaleQ10) >> 10) : 0u;
            dst[x + 0u] = static_cast<uint16_t>(v0 > 1023u ? 1023u : v0);
            dst[x + 1u] = static_cast<uint16_t>(v1 > 1023u ? 1023u : v1);
            dst[x + 2u] = static_cast<uint16_t>(v2 > 1023u ? 1023u : v2);
            dst[x + 3u] = static_cast<uint16_t>(v3 > 1023u ? 1023u : v3);
        }
    }

    static inline uint32_t clamp10(int32_t v) {
        if (v < 0) return 0u;
        if (v > 1023) return 1023u;
        return static_cast<uint32_t>(v);
    }

    static inline uint8_t clamp8(int32_t v) {
        if (v < 0) return 0u;
        if (v > 255) return 255u;
        return static_cast<uint8_t>(v);
    }

    /* Fixed-point Q8 AWB + gentle OV02C10 sRGB CCM -> gamma-corrected 8-bit RGB */
    inline void shadePixel(uint32_t rRaw, uint32_t gRaw, uint32_t bRaw,
                           int32_t gRQ8, int32_t gBQ8,
                           uint8_t &outR, uint8_t &outG, uint8_t &outB) const {
        const int32_t rWb = (static_cast<int32_t>(rRaw) * gRQ8) >> 8;
        const int32_t gWb = static_cast<int32_t>(gRaw);
        const int32_t bWb = (static_cast<int32_t>(bRaw) * gBQ8) >> 8;

        /* Gentle daylight CCM (rows sum to 256): boosts color saturation cleanly without clipping */
        const int32_t rC = ( 307 * rWb -  38 * gWb -  13 * bWb) >> 8;
        const int32_t gC = ( -26 * rWb + 308 * gWb -  26 * bWb) >> 8;
        const int32_t bC = ( -13 * rWb -  38 * gWb + 307 * bWb) >> 8;

        outR = srgbLut_[clamp10(rC)];
        outG = srgbLut_[clamp10(gC)];
        outB = srgbLut_[clamp10(bC)];
    }

    AeControlOut processInternal(const uint8_t *raw10, uint32_t rawStride,
                                 uint8_t *dstBgra, uint32_t dstBgraStride,
                                 uint8_t *dstY, uint32_t strideY,
                                 uint8_t *dstUV, uint32_t strideUV,
                                 bool toNv12, bool updateAuto) {
        const int32_t gRQ8 = static_cast<int32_t>(gainR_ * 256.0f + 0.5f);
        const int32_t gBQ8 = static_cast<int32_t>(gainB_ * 256.0f + 0.5f);

        /* Pre-unpack rows kCropY-1, kCropY, kCropY+1 */
        unpackRow(raw10 + static_cast<size_t>(kCropY - 1u) * rawStride, lineBuf_[0]);
        unpackRow(raw10 + static_cast<size_t>(kCropY + 0u) * rawStride, lineBuf_[1]);
        unpackRow(raw10 + static_cast<size_t>(kCropY + 1u) * rawStride, lineBuf_[2]);

        uint64_t sumR = 0, sumG = 0, sumB = 0, sumLuma = 0;
        uint32_t statCount = 0;

        /* Process 2 output rows at a time (matches GRBG 2x2 Bayer tile and NV12 2x2 chroma) */
        for (uint32_t oy = 0; oy < X1E_CAMERA_OUT_HEIGHT; oy += 2u) {
            const uint32_t sy0 = kCropY + oy;
            const uint32_t sy1 = sy0 + 1u;

            /* Ensure 4 rolling lines: sy0-1, sy0, sy1, sy1+1 */
            const uint16_t *rTop0 = lineBuf_[(sy0 - 1u) & 3u];
            const uint16_t *rCur0 = lineBuf_[(sy0 + 0u) & 3u];
            const uint16_t *rCur1 = lineBuf_[(sy1 + 0u) & 3u];
            uint16_t *rBot1       = lineBuf_[(sy1 + 1u) & 3u];
            unpackRow(raw10 + static_cast<size_t>(sy1 + 1u) * rawStride, rBot1);

            uint8_t *bgra0 = toNv12 ? nullptr : (dstBgra + static_cast<size_t>(oy + 0u) * dstBgraStride);
            uint8_t *bgra1 = toNv12 ? nullptr : (dstBgra + static_cast<size_t>(oy + 1u) * dstBgraStride);
            uint8_t *yRow0 = toNv12 ? (dstY + static_cast<size_t>(oy + 0u) * strideY) : nullptr;
            uint8_t *yRow1 = toNv12 ? (dstY + static_cast<size_t>(oy + 1u) * strideY) : nullptr;
            uint8_t *uvRow = toNv12 ? (dstUV + static_cast<size_t>(oy >> 1) * strideUV) : nullptr;

            const bool sampleRow = ((oy & 7u) == 0u);

            for (uint32_t ox = 0; ox < X1E_CAMERA_OUT_WIDTH; ox += 2u) {
                const uint32_t sx0 = kCropX + ox;
                const uint32_t sx1 = sx0 + 1u;

                /* Pixel (0,0) = Gr */
                const uint32_t g00 = rCur0[sx0];
                const uint32_t r00 = (static_cast<uint32_t>(rCur0[sx0 - 1u]) + rCur0[sx1]) >> 1;
                const uint32_t b00 = (static_cast<uint32_t>(rTop0[sx0]) + rCur1[sx0]) >> 1;

                /* Pixel (0,1) = R */
                const uint32_t r01 = rCur0[sx1];
                const uint32_t g01 = (static_cast<uint32_t>(rTop0[sx1]) + rCur1[sx1] + rCur0[sx0] + rCur0[sx1 + 1u]) >> 2;
                const uint32_t b01 = (static_cast<uint32_t>(rTop0[sx0]) + rTop0[sx1 + 1u] + rCur1[sx0] + rCur1[sx1 + 1u]) >> 2;

                /* Pixel (1,0) = B */
                const uint32_t b10 = rCur1[sx0];
                const uint32_t g10 = (static_cast<uint32_t>(rCur0[sx0]) + rBot1[sx0] + rCur1[sx0 - 1u] + rCur1[sx1]) >> 2;
                const uint32_t r10 = (static_cast<uint32_t>(rCur0[sx0 - 1u]) + rCur0[sx1] + rBot1[sx0 - 1u] + rBot1[sx1]) >> 2;

                /* Pixel (1,1) = Gb */
                const uint32_t g11 = rCur1[sx1];
                const uint32_t b11 = (static_cast<uint32_t>(rCur1[sx0]) + rCur1[sx1 + 1u]) >> 1;
                const uint32_t r11 = (static_cast<uint32_t>(rCur0[sx1]) + rBot1[sx1]) >> 1;

                if (sampleRow && ((ox & 7u) == 0u)) {
                    sumR += r01;
                    sumG += (g00 + g11) >> 1;
                    sumB += b10;
                    statCount++;
                }

                uint8_t R00, G00, B00, R01, G01, B01, R10, G10, B10, R11, G11, B11;
                shadePixel(r00, g00, b00, gRQ8, gBQ8, R00, G00, B00);
                shadePixel(r01, g01, b01, gRQ8, gBQ8, R01, G01, B01);
                shadePixel(r10, g10, b10, gRQ8, gBQ8, R10, G10, B10);
                shadePixel(r11, g11, b11, gRQ8, gBQ8, R11, G11, B11);

                if (sampleRow && ((ox & 7u) == 0u)) {
                    sumLuma += (54u * R00 + 183u * G00 + 19u * B00) >> 8;
                }

                if (!toNv12) {
                    const size_t p0 = static_cast<size_t>(ox) * 4u;
                    bgra0[p0 + 0] = B00; bgra0[p0 + 1] = G00; bgra0[p0 + 2] = R00; bgra0[p0 + 3] = 255u;
                    bgra0[p0 + 4] = B01; bgra0[p0 + 5] = G01; bgra0[p0 + 6] = R01; bgra0[p0 + 7] = 255u;
                    bgra1[p0 + 0] = B10; bgra1[p0 + 1] = G10; bgra1[p0 + 2] = R10; bgra1[p0 + 3] = 255u;
                    bgra1[p0 + 4] = B11; bgra1[p0 + 5] = G11; bgra1[p0 + 6] = R11; bgra1[p0 + 7] = 255u;
                } else {
                    /* BT.709 video-range Y [16..235], Cb/Cr [16..240] */
                    auto rgbToY = [](int32_t R, int32_t G, int32_t B) -> uint8_t {
                        return clamp8(((47 * R + 157 * G + 16 * B + 128) >> 8) + 16);
                    };
                    yRow0[ox + 0u] = rgbToY(R00, G00, B00);
                    yRow0[ox + 1u] = rgbToY(R01, G01, B01);
                    yRow1[ox + 0u] = rgbToY(R10, G10, B10);
                    yRow1[ox + 1u] = rgbToY(R11, G11, B11);

                    const int32_t avgR = (static_cast<int32_t>(R00) + R01 + R10 + R11 + 2) >> 2;
                    const int32_t avgG = (static_cast<int32_t>(G00) + G01 + G10 + G11 + 2) >> 2;
                    const int32_t avgB = (static_cast<int32_t>(B00) + B01 + B10 + B11 + 2) >> 2;
                    uvRow[ox + 0u] = clamp8(((-26 * avgR - 87 * avgG + 112 * avgB + 128) >> 8) + 128);
                    uvRow[ox + 1u] = clamp8(((112 * avgR - 102 * avgG -  10 * avgB + 128) >> 8) + 128);
                }
            }

            /* Preload the row after sy1+1 for next iteration */
            if (oy + 2u < X1E_CAMERA_OUT_HEIGHT) {
                unpackRow(raw10 + static_cast<size_t>(sy1 + 2u) * rawStride,
                          lineBuf_[(sy1 + 2u) & 3u]);
            }
        }

        AeControlOut aeOut{ expLines_, analogGain_, digitalGain_, false };
        if (statCount > 0u) {
            const float mR = static_cast<float>(sumR) / static_cast<float>(statCount);
            const float mG = static_cast<float>(sumG) / static_cast<float>(statCount);
            const float mB = static_cast<float>(sumB) / static_cast<float>(statCount);
            const float mY = static_cast<float>(sumLuma) / static_cast<float>(statCount);

            if (updateAuto && mR > 8.0f && mG > 8.0f && mB > 8.0f) {
                const float targetR = std::clamp(mG / mR, 0.75f, 2.80f);
                const float targetB = std::clamp(mG / mB, 0.75f, 2.80f);
                gainR_ = gainR_ * 0.85f + targetR * 0.15f;
                gainB_ = gainB_ * 0.85f + targetB * 0.15f;
            }

            if (updateAuto) {
                /* Target sRGB luma ~118 with +-10 deadband */
                constexpr float kTargetY = 118.0f;
                if (mY < kTargetY - 10.0f || mY > kTargetY + 10.0f) {
                    const float curY = std::max(mY, 6.0f);
                    float ratio = std::clamp(kTargetY / curY, 0.75f, 1.35f);
                    /* Smooth damping */
                    ratio = 1.0f + (ratio - 1.0f) * 0.35f;
                    float totalEv = static_cast<float>(expLines_) * (static_cast<float>(analogGain_) / 16.0f);
                    totalEv *= ratio;
                    const float minEv = static_cast<float>(X1E_CAMERA_EXP_MIN);
                    const float maxEv = static_cast<float>(X1E_CAMERA_EXP_MAX) *
                                        (static_cast<float>(X1E_CAMERA_AGAIN_MAX) / 16.0f);
                    totalEv = std::clamp(totalEv, minEv, maxEv);

                    uint32_t newExp = expLines_;
                    uint32_t newAg  = analogGain_;
                    if (totalEv <= static_cast<float>(X1E_CAMERA_EXP_MAX)) {
                        newExp = static_cast<uint32_t>(std::clamp(totalEv, static_cast<float>(X1E_CAMERA_EXP_MIN),
                                                                  static_cast<float>(X1E_CAMERA_EXP_MAX)));
                        newAg = X1E_CAMERA_AGAIN_MIN;
                    } else {
                        newExp = X1E_CAMERA_EXP_MAX;
                        const float agF = (totalEv / static_cast<float>(X1E_CAMERA_EXP_MAX)) * 16.0f;
                        newAg = static_cast<uint32_t>(std::clamp(agF, static_cast<float>(X1E_CAMERA_AGAIN_MIN),
                                                                 static_cast<float>(X1E_CAMERA_AGAIN_MAX)));
                    }
                    if (newExp != expLines_ || newAg != analogGain_) {
                        expLines_   = newExp;
                        analogGain_ = newAg;
                        aeOut.exposureLines = expLines_;
                        aeOut.analogGain    = analogGain_;
                        aeOut.changed       = true;
                    }
                }
            }

            lastStats_ = { mR, mG, mB, mY, gainR_, gainB_ };
        }
        return aeOut;
    }
};

} /* namespace x1e_soft_isp */
