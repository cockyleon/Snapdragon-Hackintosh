/* SPDX-License-Identifier: MIT */
/*
 * test_soft_isp.cpp — Unit tests and 1080p throughput benchmark for X1ESoftIsp.h
 *
 * Build & run:
 *   clang++ -std=c++20 -O3 -Wall -Wextra -Werror -fsanitize=undefined \
 *     tools/stage1-kc/native-camera/userspace/test_soft_isp.cpp \
 *     -o /tmp/test_soft_isp && /tmp/test_soft_isp
 */
#include <assert.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "X1ESoftIsp.h"

static void testRaw10RoundTripAndColors()
{
    using namespace x1e_soft_isp;
    std::vector<uint8_t> raw10(X1E_CAMERA_SLOT_BYTES, 0);
    std::vector<uint8_t> bgra(X1E_CAMERA_OUT_WIDTH * X1E_CAMERA_OUT_HEIGHT * 4u, 0);
    std::vector<uint8_t> yPlane(X1E_CAMERA_OUT_WIDTH * X1E_CAMERA_OUT_HEIGHT, 0);
    std::vector<uint8_t> uvPlane(X1E_CAMERA_OUT_WIDTH * (X1E_CAMERA_OUT_HEIGHT / 2u), 0);

    SoftIsp isp;
    /* Synthetic color bar frame */
    SoftIsp::generateTestRaw10(raw10.data(), 0u);

    /* Converge AWB over 10 frames (neutral grey-world bars have balanced R=G=B) */
    for (int i = 0; i < 10; ++i)
        isp.processToBgra(raw10.data(), X1E_CAMERA_RAW_STRIDE, bgra.data(), X1E_CAMERA_OUT_WIDTH * 4u, true);

    const FrameStats st = isp.lastStats();
    assert(st.meanR > 300.0f && st.meanG > 300.0f && st.meanB > 300.0f);
    assert(st.gainR > 0.85f && st.gainR < 1.20f);
    assert(st.gainB > 0.85f && st.gainB < 1.20f);

    /* Check bar 0 (White), bar 3 (Green), bar 5 (Red), bar 6 (Blue) at y=500 */
    auto pxAt = [&](uint32_t x, uint32_t y, uint8_t &R, uint8_t &G, uint8_t &B) {
        const uint8_t *p = bgra.data() + (static_cast<size_t>(y) * X1E_CAMERA_OUT_WIDTH + x) * 4u;
        B = p[0]; G = p[1]; R = p[2];
    };
    uint8_t R, G, B;
    pxAt(100, 500, R, G, B); /* White bar */
    assert(R > 190 && G > 190 && B > 190);
    pxAt(840, 500, R, G, B); /* Green bar */
    assert(G > 190 && R < 90 && B < 90);
    pxAt(1320, 500, R, G, B); /* Red bar */
    assert(R > 190 && G < 90 && B < 90);
    pxAt(1560, 500, R, G, B); /* Blue bar */
    assert(B > 190 && R < 90 && G < 90);

    /* Test NV12 output & green-tint AWB correction */
    isp.reset();
    /* Fill a green-tinted grey raw frame (G=600, R=350, B=320 + OBC=64) */
    std::vector<uint16_t> flat(X1E_CAMERA_RAW_WIDTH * X1E_CAMERA_RAW_HEIGHT);
    for (uint32_t y = 0; y < X1E_CAMERA_RAW_HEIGHT; ++y) {
        for (uint32_t x = 0; x < X1E_CAMERA_RAW_WIDTH; ++x) {
            uint16_t v;
            if ((y & 1u) == 0u) v = ((x & 1u) == 0u) ? 664u : 414u;
            else                v = ((x & 1u) == 0u) ? 384u : 664u;
            flat[static_cast<size_t>(y) * X1E_CAMERA_RAW_WIDTH + x] = v;
        }
    }
    SoftIsp::packMipiRaw10(flat.data(), X1E_CAMERA_RAW_WIDTH, X1E_CAMERA_RAW_HEIGHT,
                           raw10.data(), X1E_CAMERA_RAW_STRIDE);

    AeControlOut ae{};
    for (int i = 0; i < 20; ++i) {
        ae = isp.processToNv12(raw10.data(), X1E_CAMERA_RAW_STRIDE,
                               yPlane.data(), X1E_CAMERA_OUT_WIDTH,
                               uvPlane.data(), X1E_CAMERA_OUT_WIDTH, true);
    }
    const FrameStats st2 = isp.lastStats();
    /* AWB should push R gain toward ~600/350=1.71 and B gain toward ~600/320=1.875 */
    assert(st2.gainR > 1.55f && st2.gainR < 1.90f);
    assert(st2.gainB > 1.70f && st2.gainB < 2.05f);
    /* Neutral grey in NV12 should have U~128, V~128 */
    const uint8_t uMid = uvPlane[(540u / 2u) * X1E_CAMERA_OUT_WIDTH + 960u];
    const uint8_t vMid = uvPlane[(540u / 2u) * X1E_CAMERA_OUT_WIDTH + 961u];
    assert(uMid >= 118 && uMid <= 138);
    assert(vMid >= 118 && vMid <= 138);
    (void)ae;

    /* Test AE dark-scene brightening direction */
    isp.reset();
    std::fill(flat.begin(), flat.end(), 96u); /* Very dim: 32 above OBC=64 */
    SoftIsp::packMipiRaw10(flat.data(), X1E_CAMERA_RAW_WIDTH, X1E_CAMERA_RAW_HEIGHT,
                           raw10.data(), X1E_CAMERA_RAW_STRIDE);
    AeControlOut aeDark = isp.processToNv12(raw10.data(), X1E_CAMERA_RAW_STRIDE,
                                            yPlane.data(), X1E_CAMERA_OUT_WIDTH,
                                            uvPlane.data(), X1E_CAMERA_OUT_WIDTH, true);
    assert(aeDark.changed && aeDark.exposureLines > X1E_CAMERA_EXP_DEFAULT);

    printf("PASS: testRaw10RoundTripAndColors (AWB gainR=%.2f gainB=%.2f UV=(%u,%u) darkExp=%u)\n",
           st2.gainR, st2.gainB, uMid, vMid, aeDark.exposureLines);
}

static void benchmark1080p()
{
    using namespace x1e_soft_isp;
    std::vector<uint8_t> raw10(X1E_CAMERA_SLOT_BYTES, 0);
    std::vector<uint8_t> yPlane(X1E_CAMERA_OUT_WIDTH * X1E_CAMERA_OUT_HEIGHT, 0);
    std::vector<uint8_t> uvPlane(X1E_CAMERA_OUT_WIDTH * (X1E_CAMERA_OUT_HEIGHT / 2u), 0);
    SoftIsp::generateTestRaw10(raw10.data(), 1u);
    SoftIsp isp;

    constexpr int kIters = 30;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        isp.processToNv12(raw10.data(), X1E_CAMERA_RAW_STRIDE,
                          yPlane.data(), X1E_CAMERA_OUT_WIDTH,
                          uvPlane.data(), X1E_CAMERA_OUT_WIDTH, true);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double perFrameMs = totalMs / kIters;
    const double fps = 1000.0 / perFrameMs;
    printf("BENCH: 1928x1092 RAW10 -> 1920x1080 NV12 SoftISP = %.2f ms/frame (%.1f FPS single-thread)\n",
           perFrameMs, fps);
    assert(perFrameMs < 33.3); /* Must exceed 30 FPS real-time on single thread! */
}

int main()
{
    testRaw10RoundTripAndColors();
    benchmark1080p();
    printf("ALL SOFTISP TESTS PASSED!\n");
    return 0;
}
