/* SPDX-License-Identifier: MIT */
/*
 * x1e-cam-tool.mm — Diagnostic and frame-capture CLI for Lenovo Yoga Slim 7x
 * built-in camera (X1ECamera IOService + OV02C10 SoftISP + AVFoundation).
 *
 * Usage:
 *   x1e-cam-tool --list                                 List AVFoundation & CMIO cameras
 *   x1e-cam-tool --probe                                Probe kernel X1ECamera IOService & sysctl
 *   x1e-cam-tool --capture out.ppm [--test-pattern] [--frames N]
 */

#import <AVFoundation/AVFoundation.h>
#import <CoreMediaIO/CoreMediaIO.h>
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <sys/sysctl.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>

#include "../X1ECameraAbi.h"
#include "X1ESoftIsp.h"

static void listCameras() {
    CMIOObjectPropertyAddress devProp = {
        kCMIOHardwarePropertyDevices,
        kCMIOObjectPropertyScopeGlobal,
        kCMIOObjectPropertyElementMain
    };
    UInt32 dataSize = 0;
    OSStatus st = CMIOObjectGetPropertyDataSize(kCMIOObjectSystemObject, &devProp, 0, NULL, &dataSize);
    printf("CMIO devices: count=%u (status=%d)\n",
           (unsigned)(dataSize / sizeof(CMIOObjectID)), (int)st);

    NSArray<AVCaptureDeviceType> *types = @[
        AVCaptureDeviceTypeBuiltInWideAngleCamera,
        AVCaptureDeviceTypeExternal,
        AVCaptureDeviceTypeContinuityCamera
    ];
    AVCaptureDeviceDiscoverySession *sess = [AVCaptureDeviceDiscoverySession
        discoverySessionWithDeviceTypes:types
                              mediaType:AVMediaTypeVideo
                               position:AVCaptureDevicePositionUnspecified];
    printf("AVCaptureDevice video count: %lu\n", (unsigned long)sess.devices.count);
    for (AVCaptureDevice *d in sess.devices) {
        printf("  - %s (model=%s, uid=%s, pos=%ld)\n",
               d.localizedName.UTF8String, d.modelID.UTF8String,
               d.uniqueID.UTF8String, (long)d.position);
    }
}

static void probeKernel() {
    char buf[512] = {};
    size_t len = sizeof(buf);
    if (sysctlbyname("debug.x1e_cam_status", buf, &len, NULL, 0) == 0) {
        printf("sysctl debug.x1e_cam_status: %s\n", buf);
    } else {
        printf("sysctl debug.x1e_cam_status: not present (current KC does not include X1ECameraEngine yet)\n");
    }

    CFMutableDictionaryRef match = IOServiceMatching(X1E_CAMERA_CLASS);
    io_service_t svc = match ? IOServiceGetMatchingService(kIOMainPortDefault, match) : IO_OBJECT_NULL;
    if (!svc) {
        printf("IOService \"%s\": NOT FOUND\n", X1E_CAMERA_CLASS);
        return;
    }
    printf("IOService \"%s\": FOUND (entry=0x%x)\n", X1E_CAMERA_CLASS, svc);
    io_connect_t conn = IO_OBJECT_NULL;
    kern_return_t kr = IOServiceOpen(svc, mach_task_self(), 0, &conn);
    IOObjectRelease(svc);
    if (kr != KERN_SUCCESS || !conn) {
        printf("IOServiceOpen failed: 0x%x\n", kr);
        return;
    }
    uint64_t out[5] = {};
    uint32_t outCnt = 5;
    kr = IOConnectCallScalarMethod(conn, X1ECameraMethodGetStatus, NULL, 0, out, &outCnt);
    if (kr == KERN_SUCCESS) {
        printf("GetStatus: state=0x%llx stage=%llu chip_id=0x%06llx frames=%llu last_err=%lld\n",
               out[0], out[1], out[2], out[3], (long long)out[4]);
    }
    IOServiceClose(conn);
}

static bool writePpm(const char *path, const uint8_t *bgra, uint32_t w, uint32_t h) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    std::vector<uint8_t> row(w * 3u);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *s = bgra + static_cast<size_t>(y) * w * 4u;
        for (uint32_t x = 0; x < w; ++x) {
            row[x * 3u + 0u] = s[x * 4u + 2u];
            row[x * 3u + 1u] = s[x * 4u + 1u];
            row[x * 3u + 2u] = s[x * 4u + 0u];
        }
        fwrite(row.data(), 1, row.size(), fp);
    }
    fclose(fp);
    return true;
}

static int captureFrames(const char *outPath, bool testPattern, uint32_t numFrames) {
    x1e_soft_isp::SoftIsp isp;
    std::vector<uint8_t> bgra(X1E_CAMERA_OUT_WIDTH * X1E_CAMERA_OUT_HEIGHT * 4u, 0);

    if (testPattern) {
        std::vector<uint8_t> raw(X1E_CAMERA_SLOT_BYTES, 0);
        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t f = 0; f < numFrames; ++f) {
            x1e_soft_isp::SoftIsp::generateTestRaw10(raw.data(), f);
            isp.processToBgra(raw.data(), X1E_CAMERA_RAW_STRIDE, bgra.data(), X1E_CAMERA_OUT_WIDTH * 4u, true);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const auto st = isp.lastStats();
        printf("Captured %u synthetic RAW10 frames in %.2f ms (%.2f ms/frame) AWB=(%.2f, %.2f) luma=%.1f\n",
               numFrames, ms, ms / numFrames, st.gainR, st.gainB, st.meanLuma);
        if (outPath) {
            if (writePpm(outPath, bgra.data(), X1E_CAMERA_OUT_WIDTH, X1E_CAMERA_OUT_HEIGHT))
                printf("Wrote %s (%ux%u PPM)\n", outPath, X1E_CAMERA_OUT_WIDTH, X1E_CAMERA_OUT_HEIGHT);
            else
                fprintf(stderr, "Failed to write %s\n", outPath);
        }
        return 0;
    }

    CFMutableDictionaryRef match = IOServiceMatching(X1E_CAMERA_CLASS);
    io_service_t svc = match ? IOServiceGetMatchingService(kIOMainPortDefault, match) : IO_OBJECT_NULL;
    if (!svc) {
        fprintf(stderr, "ERROR: IOService \"%s\" not found (rebuild/boot new KC or pass --test-pattern)\n",
                X1E_CAMERA_CLASS);
        return 1;
    }
    io_connect_t conn = IO_OBJECT_NULL;
    if (IOServiceOpen(svc, mach_task_self(), 0, &conn) != KERN_SUCCESS || !conn) {
        IOObjectRelease(svc);
        fprintf(stderr, "ERROR: IOServiceOpen failed\n");
        return 1;
    }
    IOObjectRelease(svc);

    mach_vm_address_t ctlAddr = 0, ringAddr = 0;
    mach_vm_size_t ctlSz = 0, ringSz = 0;
    if (IOConnectMapMemory64(conn, X1ECameraMemoryControl, mach_task_self(), &ctlAddr, &ctlSz, kIOMapAnywhere) != KERN_SUCCESS ||
        IOConnectMapMemory64(conn, X1ECameraMemoryRing, mach_task_self(), &ringAddr, &ringSz, kIOMapAnywhere) != KERN_SUCCESS) {
        IOServiceClose(conn);
        fprintf(stderr, "ERROR: IOConnectMapMemory64 failed\n");
        return 1;
    }

    auto *ctl = reinterpret_cast<X1ECameraControl *>(static_cast<uintptr_t>(ctlAddr));
    const auto *ring = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(ringAddr));
    uint64_t pat = 0;
    if (IOConnectCallScalarMethod(conn, X1ECameraMethodStart, &pat, 1, NULL, NULL) != KERN_SUCCESS) {
        fprintf(stderr, "ERROR: X1ECameraMethodStart failed (stage=%u err=%d chip=0x%06x)\n",
                ctl->stage, ctl->last_err, ctl->chip_id);
        IOServiceClose(conn);
        return 2;
    }

    uint64_t lastSeq = 0;
    uint32_t got = 0;
    for (int wait = 0; wait < 500 && got < numFrames; ++wait) {
        const uint64_t seq = __atomic_load_n(&ctl->frame_seq, __ATOMIC_ACQUIRE);
        if (seq > lastSeq) {
            const uint32_t slot = __atomic_load_n(&ctl->latest_slot, __ATOMIC_ACQUIRE);
            const uint8_t *raw = ring + static_cast<size_t>(slot % X1E_CAMERA_RING_SLOTS) * X1E_CAMERA_SLOT_BYTES;
            auto ae = isp.processToBgra(raw, X1E_CAMERA_RAW_STRIDE, bgra.data(), X1E_CAMERA_OUT_WIDTH * 4u, true);
            if (ae.changed) {
                uint64_t inVals[4] = { ae.exposureLines, ae.analogGain, ae.digitalGain, 0u };
                IOConnectCallScalarMethod(conn, X1ECameraMethodSetControls, inVals, 4, NULL, NULL);
            }
            lastSeq = seq;
            got++;
        } else {
            usleep(10000);
        }
    }

    IOConnectCallScalarMethod(conn, X1ECameraMethodStop, NULL, 0, NULL, NULL);
    const uint32_t csidPkts = ctl->csid_pkts;
    const uint32_t csidEcc = ctl->csid_ecc_err;
    const uint32_t csidCrc = ctl->csid_crc_err;
    IOServiceClose(conn);

    printf("Captured %u live OV02C10 frames (lastSeq=%llu, csid_pkts=%u, ecc=%u, crc=%u)\n",
           got, (unsigned long long)lastSeq, csidPkts, csidEcc, csidCrc);
    if (got > 0 && outPath) {
        if (writePpm(outPath, bgra.data(), X1E_CAMERA_OUT_WIDTH, X1E_CAMERA_OUT_HEIGHT))
            printf("Wrote %s\n", outPath);
    }
    return got > 0 ? 0 : 3;
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        bool doList = false, doProbe = false, doCap = false, testPat = false;
        const char *outPath = nullptr;
        uint32_t numFrames = 10;

        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--list") == 0) doList = true;
            else if (strcmp(argv[i], "--probe") == 0) doProbe = true;
            else if (strcmp(argv[i], "--test-pattern") == 0) testPat = true;
            else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) { doCap = true; outPath = argv[++i]; }
            else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) { numFrames = static_cast<uint32_t>(atoi(argv[++i])); }
        }

        if (!doList && !doProbe && !doCap) {
            doList = true;
            doProbe = true;
        }
        if (doList) listCameras();
        if (doProbe) probeKernel();
        if (doCap) return captureFrames(outPath, testPat, numFrames);
    }
    return 0;
}
