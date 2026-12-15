/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1ECameraEngine.h — Clean-room Qualcomm X1E80100 CAMSS + CCI1 + OmniVision
 * OV02C10 camera kernel engine for macOS 27 on Lenovo Yoga Slim 7x (83ED).
 *
 * Architecture:
 *   - Lazy startup: publishes IOService "X1ECamera" without touching camera
 *     MMIO during boot. Hardware is brought up on demand when a userspace
 *     client calls X1ECameraMethodStart or via sysctl debug.x1e_cam_ctrl.
 *   - Power & Clocks: RPMh ARC (mxc.lvl, mmcx.lvl), BCM (MM1), RPMh VRM LDOs
 *     (PM8010 ldom3/ldom1 + PM8550 ldob7 for OV02C10; ldoc2/ldoc1 for CSIPHY4), GCC
 *     camera clocks, CAMCC Lucid OLE PLL0 (1200 MHz), TITAN_TOP_GDSC, RCGs
 *     and branch clocks.
 *   - Control bus: CCI1 (0x0AC16000) master 1 polling I2C @ 400 kHz to
 *     OV02C10 (addr 0x36, chip ID 0x560243), 1928x1092 @ 30fps 2-lane RAW10.
 *   - Capture pipeline: CSIPHY4 (0x0ACEC000) -> CSID_LITE0 (0x0ACC6000) RDI0
 *     -> VFE_LITE0 (0x0ACC7000) WM0 -> Apps SMMU (0x15000000) Stage-1 page
 *     table -> 4-slot shared RAW10 ring buffer exposed via X1ECameraUserClient.
 */
#pragma once

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/c++/OSNumber.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "../native-display/QcomRpmh.h"
#include "../native-display/X1EPlatformShared.h"
#include "X1ECameraAbi.h"
#include "X1ECameraRegs.h"

class X1ECamera;
class X1ECameraUserClient;

namespace x1e_camera {

using namespace x1e_cam_hw;

struct MmioWin {
    IOMemoryMap      *map  = nullptr;
    volatile uint8_t *va   = nullptr;
    uint64_t          size = 0;

    bool open(uint64_t phys, uint64_t sz, IOOptionBits cacheMode = kIOMapInhibitCache) {
        close();
        IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(phys, sz, kIODirectionInOut);
        if (!md) return false;
        IOMemoryMap *m = md->map(cacheMode);
        md->release();
        if (!m) return false;
        map  = m;
        va   = reinterpret_cast<volatile uint8_t *>(m->getVirtualAddress());
        size = sz;
        return va != nullptr;
    }

    void close() {
        if (map) {
            map->release();
            map = nullptr;
        }
        va   = nullptr;
        size = 0;
    }

    inline uint32_t rd32(uint32_t off) const {
        return *reinterpret_cast<volatile uint32_t *>(va + off);
    }

    inline void wr32(uint32_t off, uint32_t v) const {
        *reinterpret_cast<volatile uint32_t *>(va + off) = v;
        __asm__ volatile("dsb sy" ::: "memory");
    }

    inline void upd32(uint32_t off, uint32_t mask, uint32_t val) const {
        wr32(off, (rd32(off) & ~mask) | (val & mask));
    }
};

static inline void cacheCleanRange(const void *va, size_t len)
{
    const uintptr_t start = reinterpret_cast<uintptr_t>(va) & ~63ULL;
    const uintptr_t end   = reinterpret_cast<uintptr_t>(va) + len;
    for (uintptr_t p = start; p < end; p += 64u)
        __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void cacheCleanInvalidateRange(const void *va, size_t len)
{
    const uintptr_t start = reinterpret_cast<uintptr_t>(va) & ~63ULL;
    const uintptr_t end   = reinterpret_cast<uintptr_t>(va) + len;
    for (uintptr_t p = start; p < end; p += 64u)
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static constexpr uint32_t kNumL3Tables = 6u; /* 6 * 2 MiB = 12 MiB >= X1E_CAMERA_RING_TOTAL_BYTES */

struct EngineState {
    IOLock *lock = nullptr;
    X1ECamera *service = nullptr;

    /* Shared memory exposed to userspace */
    IOBufferMemoryDescriptor *ctlDesc  = nullptr;
    X1ECameraControl         *ctl      = nullptr;
    IOBufferMemoryDescriptor *ringDesc = nullptr;
    uint8_t                  *ringVa   = nullptr;

    /* MMIO windows */
    MmioWin gcc;
    MmioWin camcc;
    MmioWin cci1;
    MmioWin csiphy4;
    MmioWin csidWrap;
    MmioWin csidLite0;
    MmioWin vfeLite0;
    MmioWin smmu;
    MmioWin tlmmMclk;
    MmioWin tlmmSda;
    MmioWin tlmmScl;
    MmioWin tlmmRst;

    /* Resolved RPMh VRM addresses for camera rails */
    uint32_t railAddr[kNumCameraRails] = {};
    uint32_t railFoundMask = 0u;
    uint32_t railOnMask    = 0u;

    /* SMMU Stage-1 page tables */
    IOBufferMemoryDescriptor *ptL1 = nullptr;
    uint64_t *l1Va = nullptr;
    uint64_t  l1Pa = 0;
    IOBufferMemoryDescriptor *ptL2 = nullptr;
    uint64_t *l2Va = nullptr;
    uint64_t  l2Pa = 0;
    IOBufferMemoryDescriptor *ptL3[kNumL3Tables] = {};
    uint64_t *l3Va[kNumL3Tables] = {};
    uint64_t  l3Pa[kNumL3Tables] = {};
    uint32_t  smmuBank  = 0xFFFFFFFFu;
    uint32_t  smmuPages = 0u;
    uint32_t  smmuPgSz  = 0u;
    uint32_t  smmuMask  = 0u;
    bool      smmuReady = false;

    /* Pipeline state */
    uint32_t stage      = 0u;
    int32_t  lastErr    = 0;
    uint32_t chipId     = 0u;
    uint32_t cciHwVer   = 0u;
    uint32_t csidHwVer  = 0u;
    uint32_t activeSlot = 0u;
    uint32_t clients    = 0u;
    uint32_t activeUsers = 0u;
    bool     clocksUp   = false;
    bool     sensorUp   = false;
    bool     pipeUp     = false;
    volatile uint32_t streaming   = 0u;
    volatile uint32_t threadAlive = 0u;
    volatile uint32_t stopThread  = 0u;
    char     detail[256] = "idle (lazy)";
};

static EngineState gCam;

static inline uint32_t slotIova(uint32_t slot)
{
    return kCamssIovaBase + slot * X1E_CAMERA_SLOT_BYTES;
}

static bool pollMask(const MmioWin &w, uint32_t off, uint32_t mask, uint32_t want,
                     uint32_t stepUs, uint32_t maxUs)
{
    for (uint32_t waited = 0u; ; waited += stepUs) {
        if ((w.rd32(off) & mask) == want) return true;
        if (waited >= maxUs) return false;
        IODelay(stepUs);
    }
}

static bool enableBranch(const MmioWin &w, uint32_t off, bool skipHalt)
{
    w.upd32(off, 1u, 1u);
    if (skipHalt || (w.rd32(off) & (1u << 1))) return true;
    return pollMask(w, off, (1u << 31), 0u, 2u, 1000u);
}

static void disableBranch(const MmioWin &w, uint32_t off, bool skipHalt)
{
    w.upd32(off, 1u, 0u);
    if (skipHalt || (w.rd32(off) & (1u << 1))) return;
    (void)pollMask(w, off, (1u << 31), (1u << 31), 2u, 1000u);
}

static bool configureRcg(const MmioWin &w, uint32_t cmdOff, uint32_t srcSel, uint32_t hidDiv)
{
    w.upd32(cmdOff, (1u << 1), (1u << 1)); /* CMD_ROOT_EN */
    (void)pollMask(w, cmdOff, (1u << 31), 0u, 1u, 500u);
    const uint32_t mask = 0x1Fu | (7u << 8) | (3u << 12) | (1u << 20);
    w.upd32(cmdOff + 4u, mask, rcgEncodeCfg(srcSel, hidDiv));
    w.upd32(cmdOff, 1u, 1u); /* CMD_UPDATE */
    const bool ok = pollMask(w, cmdOff, 1u, 0u, 1u, 500u);
    w.upd32(cmdOff, (1u << 1), 0u);
    return ok;
}

static bool enableGdsc(const MmioWin &w, uint32_t gdscrOff)
{
    /* Wait times from camcc-x1e80100: en_rest=2, en_few=2, clk_dis=15; clear HW_CTL & SW_OVERRIDE */
    const uint32_t waitMask = (0xFu << 20) | (0xFu << 16) | (0xFu << 12);
    const uint32_t waitVal  = (2u << 20) | (2u << 16) | (15u << 12);
    w.upd32(gdscrOff, (1u << 1) | (1u << 2) | waitMask, waitVal);

    w.upd32(gdscrOff, 1u, 0u); /* clear SW_COLLAPSE */
    bool up = pollMask(w, gdscrOff + 4u, (1u << 16), (1u << 16), 2u, 4000u);
    if (!up) up = (w.rd32(gdscrOff) & (1u << 31)) != 0u;
    if (up) {
        IODelay(2);
        w.upd32(gdscrOff, (1u << 11), (1u << 11)); /* RETAIN_FF_ENABLE */
    }
    return up;
}

static void disableGdsc(const MmioWin &w, uint32_t gdscrOff)
{
    w.upd32(gdscrOff, 1u, 1u); /* set SW_COLLAPSE */
    for (unsigned i = 0; i < 1000u; ++i) {
        if ((w.rd32(gdscrOff + 4u) & (1u << 17)) != 0u ||
            (w.rd32(gdscrOff) & (1u << 31)) == 0u)
            return;
        IODelay(2);
    }
}

/* ---- RPMh helpers (serialized via shared X1ERpmhLockGuard) ---- */
static bool sendRpmhBatch(const MmioWin &rscW, const QcomRscLayout &layout, unsigned tcs,
                          const uint32_t *addrs, const uint32_t *vals, unsigned count)
{
    QcomRpmhWrite writes[24];
    const unsigned nw = qcom_rpmh_active_request(&layout, tcs, addrs, vals, count, writes, 24u);
    if (nw == 0u) return false;
    for (unsigned i = 0; i < nw; ++i)
        rscW.wr32(kAppsRscTcsOff + writes[i].offset, writes[i].value);
    const uint32_t irqBit = 1u << tcs;
    bool done = false;
    for (unsigned i = 0; i < 200u; ++i) {
        if (rscW.rd32(kAppsRscTcsOff + layout.irq_status) & irqBit) {
            done = true;
            break;
        }
        IODelay(500);
    }
    const unsigned nf = qcom_rpmh_finish(&layout, tcs, writes, 24u);
    for (unsigned i = 0; i < nf; ++i)
        rscW.wr32(kAppsRscTcsOff + writes[i].offset, writes[i].value);
    return done;
}

static bool lookupCmdDbRails(uint32_t *outMxcAddr, uint32_t *outMxcIdx,
                             uint32_t *outMmcxAddr, uint32_t *outMmcxIdx,
                             uint32_t *outMm1Addr)
{
    MmioWin dbW{};
    if (!dbW.open(kCmdDbPhys, kCmdDbSize, kIOMapInhibitCache))
        return false;
    uint8_t *dbCopy = static_cast<uint8_t *>(IOMalloc(kCmdDbSize));
    if (!dbCopy) { dbW.close(); return false; }
    for (uint32_t i = 0; i < kCmdDbSize; i += 4u) {
        const uint32_t w = dbW.rd32(i);
        memcpy(dbCopy + i, &w, 4u);
    }
    dbW.close();

    QcomRpmhResource res{};
    if (outMxcAddr && outMxcIdx) {
        *outMxcAddr = 0u; *outMxcIdx = 0u;
        if (qcom_cmd_db_find(dbCopy, kCmdDbSize, "mxc.lvl", &res) == 0 &&
            qcom_rpmh_level_index(&res, 0xFFFFFFFFu, outMxcIdx) == 0) {
            *outMxcAddr = res.address;
        }
    }
    if (outMmcxAddr && outMmcxIdx) {
        *outMmcxAddr = 0u; *outMmcxIdx = 0u;
        if (qcom_cmd_db_find(dbCopy, kCmdDbSize, "mmcx.lvl", &res) == 0 &&
            qcom_rpmh_level_index(&res, 0xFFFFFFFFu, outMmcxIdx) == 0) {
            *outMmcxAddr = res.address;
        }
    }
    if (outMm1Addr) {
        *outMm1Addr = 0u;
        if (qcom_cmd_db_find(dbCopy, kCmdDbSize, "MM1", &res) == 0)
            *outMm1Addr = res.address;
    }

    gCam.railFoundMask = 0u;
    static const char *const kFallbackNames[kNumCameraRails] = {
        "L3M", "L7B", "L1M", "L2C", "L1C"
    };
    for (uint32_t i = 0; i < kNumCameraRails; ++i) {
        gCam.railAddr[i] = 0u;
        if (qcom_cmd_db_find(dbCopy, kCmdDbSize, kCameraRails[i].cmdDbName, &res) == 0 && res.address) {
            gCam.railAddr[i] = res.address;
            gCam.railFoundMask |= (1u << i);
        } else if (qcom_cmd_db_find(dbCopy, kCmdDbSize, kFallbackNames[i], &res) == 0 && res.address) {
            gCam.railAddr[i] = res.address;
            gCam.railFoundMask |= (1u << i);
        }
    }

    IOFree(dbCopy, kCmdDbSize);
    return true;
}

static bool setCameraRails(bool enable, bool includeSharedDomains)
{
    uint32_t mxcAddr = 0u, mxcIdx = 0u, mmcxAddr = 0u, mmcxIdx = 0u, mm1Addr = 0u;
    if (!lookupCmdDbRails(&mxcAddr, &mxcIdx, &mmcxAddr, &mmcxIdx, &mm1Addr)) {
        snprintf(gCam.detail, sizeof(gCam.detail), "rpmh: cmd-db map failed");
        return false;
    }

    X1ERpmhLockGuard rpmhGuard;
    MmioWin rscW{};
    if (!rscW.open(kAppsRscPhys, kAppsRscSize, kIOMapInhibitCache)) {
        snprintf(gCam.detail, sizeof(gCam.detail), "rpmh: APPS RSC map failed");
        return false;
    }
    constexpr unsigned kTcs = 1u;
    const QcomRscLayout layout = qcom_rsc_layout(rscW.rd32(0x00u));

    bool ok = true;
    /* Shared domains (mxc.lvl, mmcx.lvl, MM1) are ONLY voted ON; never unvoted because MDSS/VPU share them */
    if (enable && includeSharedDomains) {
        uint32_t addrs[3] = {};
        uint32_t vals[3]  = {};
        unsigned cnt = 0;
        if (mxcAddr)  { addrs[cnt] = mxcAddr;  vals[cnt] = mxcIdx;      ++cnt; }
        if (mmcxAddr) { addrs[cnt] = mmcxAddr; vals[cnt] = mmcxIdx;     ++cnt; }
        if (mm1Addr)  { addrs[cnt] = mm1Addr;  vals[cnt] = 0x60040041u; ++cnt; }
        if (cnt > 0u)
            ok = sendRpmhBatch(rscW, layout, kTcs, addrs, vals, cnt);
    }

    /* Dedicated camera VRM LDOs: voltage (mV), mode (HPM=7), enable (1/0) */
    uint32_t onMask = 0u;
    for (uint32_t i = 0; i < kNumCameraRails; ++i) {
        const uint32_t base = gCam.railAddr[i];
        if (!base) continue;
        if (enable) {
            uint32_t addrs[3] = { base + kVrmRegVoltage, base + kVrmRegMode, base + kVrmRegEnable };
            uint32_t vals[3]  = { kCameraRails[i].millivolts, kCameraRails[i].mode, 1u };
            if (sendRpmhBatch(rscW, layout, kTcs, addrs, vals, 3u))
                onMask |= (1u << i);
            else
                ok = false;
        } else {
            uint32_t addrs[1] = { base + kVrmRegEnable };
            uint32_t vals[1]  = { 0u };
            (void)sendRpmhBatch(rscW, layout, kTcs, addrs, vals, 1u);
        }
    }
    gCam.railOnMask = enable ? onMask : 0u;
    if (gCam.ctl) gCam.ctl->rail_mask = gCam.railOnMask;
    rscW.close();
    return ok && (!enable || (gCam.railFoundMask != 0u));
}

/* ---- TLMM Pinmux ---- */
static bool openTlmmPins()
{
    if (!gCam.tlmmMclk.va && !gCam.tlmmMclk.open(kTlmmPhys + kGpioMclk4 * kTlmmStride, kTlmmStride))
        return false;
    if (!gCam.tlmmSda.va && !gCam.tlmmSda.open(kTlmmPhys + kGpioCci1Sda * kTlmmStride, kTlmmStride))
        return false;
    if (!gCam.tlmmScl.va && !gCam.tlmmScl.open(kTlmmPhys + kGpioCci1Scl * kTlmmStride, kTlmmStride))
        return false;
    if (!gCam.tlmmRst.va && !gCam.tlmmRst.open(kTlmmPhys + kGpioSensorRstN * kTlmmStride, kTlmmStride))
        return false;
    return true;
}

static void tlmmWritePinCfg(MmioWin &win, uint32_t func, uint32_t drvMa, uint32_t pull, bool oe)
{
    const uint32_t cur = win.rd32(kTlmmCfgReg);
    win.wr32(kTlmmCfgReg, tlmmApplyCfg(cur, func, drvMa, pull, oe));
}

static void configureTlmmActive()
{
    if (!openTlmmPins()) return;
    /* Assert sensor reset (active-low -> drive 0) first; claim eGPIO ownership on AON-capable pins */
    gCam.tlmmRst.wr32(kTlmmInOutReg, 0u);
    tlmmWritePinCfg(gCam.tlmmRst, 0u, 2u, kTlmmPullNone, true);
    /* MCLK4 = gpio100 func 1 (cam_aon), 16 mA */
    tlmmWritePinCfg(gCam.tlmmMclk, 1u, 16u, kTlmmPullNone, false);
    /* CCI1_I2C1 = gpio235/236 func 1 (aon_cci), 2 mA, pull-up */
    tlmmWritePinCfg(gCam.tlmmSda, 1u, 2u, kTlmmPullUp, false);
    tlmmWritePinCfg(gCam.tlmmScl, 1u, 2u, kTlmmPullUp, false);
}

static void setSensorResetActive(bool inReset)
{
    if (!gCam.tlmmRst.va) return;
    /* GPIO_ACTIVE_LOW: inReset=true -> drive 0; inReset=false -> drive 1 (bit 1 = GPIO_OUT) */
    gCam.tlmmRst.wr32(kTlmmInOutReg, inReset ? 0u : (1u << 1));
}

/* ---- Stage 1: Clocks, PLL0, TITAN_TOP_GDSC, Rails, TLMM ---- */
static bool bringUpPowerAndClocksLocked()
{
    if (gCam.clocksUp) return true;

    configureTlmmActive();

    if (!setCameraRails(true, true)) {
        gCam.lastErr = -101;
        IOLog("[x1e-cam] stage1: RPMh rails failed found=%#x on=%#x (%s)\n",
              gCam.railFoundMask, gCam.railOnMask, gCam.detail);
        return false;
    }
    IOSleep(10); /* allow PM8010/PM8550 LDOs and I2C pull-up rail (1.8 V) to stabilize */

    if (!gCam.gcc.va && !gCam.gcc.open(kGccPhys, kGccSize)) { gCam.lastErr = -102; return false; }
    if (!gCam.camcc.va && !gCam.camcc.open(kCamccPhys, kCamccSize)) { gCam.lastErr = -103; return false; }

    /* GCC camera AHB/XO BEFORE any CAMCC access */
    if (!enableBranch(gCam.gcc, kGccCameraAhbCbcr, false)) {
        gCam.lastErr = -104;
        snprintf(gCam.detail, sizeof(gCam.detail), "gcc camera ahb timeout cbcr=%#x",
                 gCam.gcc.rd32(kGccCameraAhbCbcr));
        return false;
    }
    (void)enableBranch(gCam.gcc, kGccCameraXoCbcr, true);
    (void)enableBranch(gCam.gcc, kGccQmipCamRtAhbCbcr, true);
    (void)enableBranch(gCam.gcc, kGccQmipCamNrtAhbCbcr, true);

    /* CAMCC critical clocks required for TITAN_TOP_GDSC */
    (void)enableBranch(gCam.camcc, kCamccGdscCbcr, true);
    (void)enableBranch(gCam.camcc, kCamccSleepCbcr, true);
    (void)enableBranch(gCam.camcc, kCamccCoreAhbCbcr, true);
    (void)enableBranch(gCam.camcc, kCamccCamnocDcdXoCbcr, true);
    (void)enableBranch(gCam.camcc, kCamccCamnocXoCbcr, true);

    /* Configure and lock CAM_CC_PLL0 (Lucid OLE, 1200 MHz: MAIN=1200, EVEN=600, ODD=400) */
    const bool pllLocked = ((gCam.camcc.rd32(kCamccPll0 + kPllOpmode) & 1u) != 0u &&
                            (gCam.camcc.rd32(kCamccPll0 + kPllMode) & 1u) != 0u &&
                            (gCam.camcc.rd32(kCamccPll0 + kPllMode) & (1u << 31)) != 0u);
    if (!pllLocked) {
        const uint32_t calL = kCamccPll0LVal | (kCamccPll0CalL << 16) | (kCamccPll0CalL << 24);
        gCam.camcc.wr32(kCamccPll0 + kPllLVal,      calL);
        gCam.camcc.wr32(kCamccPll0 + kPllAlpha,     kCamccPll0Alpha);
        gCam.camcc.wr32(kCamccPll0 + kPllCfgCtl,    kCamccPll0CfgCtl);
        gCam.camcc.wr32(kCamccPll0 + kPllCfgCtlU,   kCamccPll0CfgCtlU);
        gCam.camcc.wr32(kCamccPll0 + kPllCfgCtlU1,  kCamccPll0CfgCtlU1);
        gCam.camcc.wr32(kCamccPll0 + kPllUserCtl,   kCamccPll0UserCtl);
        gCam.camcc.wr32(kCamccPll0 + kPllUserCtlU,  kCamccPll0UserCtlU);
        gCam.camcc.wr32(kCamccPll0 + kPllTestCtl,   kCamccPll0TestCtl);
        gCam.camcc.wr32(kCamccPll0 + kPllTestCtlU,  kCamccPll0TestCtlU);
        gCam.camcc.wr32(kCamccPll0 + kPllTestCtlU1, kCamccPll0TestCtlU1);
        gCam.camcc.wr32(kCamccPll0 + kPllTestCtlU2, kCamccPll0TestCtlU2);

        gCam.camcc.upd32(kCamccPll0 + kPllMode, 1u, 0u);
        gCam.camcc.wr32(kCamccPll0 + kPllOpmode, 0u);
        gCam.camcc.upd32(kCamccPll0 + kPllMode, (1u << 2), (1u << 2)); /* RESET_N = 1 */
        gCam.camcc.wr32(kCamccPll0 + kPllOpmode, 1u);                  /* RUN */
        if (!pollMask(gCam.camcc, kCamccPll0 + kPllMode, (1u << 31), (1u << 31), 2u, 4000u)) {
            gCam.lastErr = -105;
            snprintf(gCam.detail, sizeof(gCam.detail), "camcc pll0 lock fail mode=%#x op=%#x",
                     gCam.camcc.rd32(kCamccPll0 + kPllMode),
                     gCam.camcc.rd32(kCamccPll0 + kPllOpmode));
            return false;
        }
    }
    /* Always ensure MAIN (bit 0), EVEN (bit 1), ODD (bit 2) outputs + OUTCTRL are enabled */
    gCam.camcc.upd32(kCamccPll0 + kPllUserCtl, 7u, 7u);
    gCam.camcc.upd32(kCamccPll0 + kPllMode, 1u, 1u);

    /* Power on TITAN_TOP_GDSC before configuring CAMSS-domain RCGs & branch clocks */
    if (!enableGdsc(gCam.camcc, kCamccTitanTopGdsc)) {
        gCam.lastErr = -106;
        snprintf(gCam.detail, sizeof(gCam.detail), "titan_top gdsc timeout gdscr=%#x cfg=%#x",
                 gCam.camcc.rd32(kCamccTitanTopGdsc), gCam.camcc.rd32(kCamccTitanTopGdsc + 4u));
        return false;
    }

    /* Configure all required CAMCC RCGs and verify CMD_RCGR UPDATE clears */
    struct RcgCfg { uint32_t off; uint32_t src; uint32_t hid; };
    static constexpr RcgCfg kRcgs[] = {
        { kCamccSlowAhbRcg,      2u, 14u }, /* 600 / 7.5 = 80 MHz */
        { kCamccFastAhbRcg,      2u,  5u }, /* 600 / 3   = 200 MHz */
        { kCamccCamnocAxiRtRcg,  3u,  1u }, /* 400 / 1   = 400 MHz */
        { kCamccCci1Rcg,         2u, 31u }, /* 600 / 16  = 37.5 MHz */
        { kCamccMclk4Rcg,        0u,  1u }, /* BI_TCXO   = 19.2 MHz */
        { kCamccCsi4PhyTimerRcg, 3u,  1u }, /* 400 / 1   = 400 MHz */
        { kCamccCphyRxRcg,       1u,  5u }, /* 1200 / 3  = 400 MHz */
        { kCamccCsidRcg,         1u,  5u }, /* 1200 / 3  = 400 MHz */
        { kCamccIfeLiteRcg,      3u,  1u }, /* 400 / 1   = 400 MHz */
        { kCamccIfeLiteCsidRcg,  3u,  1u }, /* 400 / 1   = 400 MHz */
    };
    for (const auto &r : kRcgs) {
        if (!configureRcg(gCam.camcc, r.off, r.src, r.hid)) {
            gCam.lastErr = -107;
            snprintf(gCam.detail, sizeof(gCam.detail), "stage1 rcg %#x timeout cmd=%#x cfg=%#x",
                     r.off, gCam.camcc.rd32(r.off), gCam.camcc.rd32(r.off + 4u));
            IOLog("[x1e-cam] %s\n", gCam.detail);
            return false;
        }
    }

    /* Enable GCC AXI and CAMCC branch clocks (refuse Stage 3 if any critical branch stays halted) */
    (void)enableBranch(gCam.gcc, kGccCameraHfAxiCbcr, true);
    (void)enableBranch(gCam.gcc, kGccCameraSfAxiCbcr, true);

    static constexpr uint32_t kBranches[] = {
        kCamccCpasAhbCbcr, kCamccCpasFastAhbCbcr,
        kCamccCamnocAxiRtCbcr, kCamccCamnocAxiNrtCbcr,
        kCamccCci1Cbcr, kCamccMclk4Cbcr,
        kCamccCsi4PhyTimerCbcr, kCamccCsiphy4Cbcr,
        kCamccCsidCbcr, kCamccCsidCsiphyRxCbcr,
        kCamccIfeLiteAhbCbcr, kCamccCpasIfeLiteCbcr,
        kCamccIfeLiteCbcr, kCamccIfeLiteCsidCbcr, kCamccIfeLiteCphyRxCbcr,
    };
    for (uint32_t off : kBranches) {
        if (!enableBranch(gCam.camcc, off, false)) {
            gCam.lastErr = -108;
            snprintf(gCam.detail, sizeof(gCam.detail), "stage1 cbcr %#x halted val=%#x",
                     off, gCam.camcc.rd32(off));
            IOLog("[x1e-cam] %s\n", gCam.detail);
            return false;
        }
    }

    gCam.clocksUp = true;
    gCam.stage = 1u;
    gCam.lastErr = 0;
    if (gCam.ctl) {
        __atomic_or_fetch(&gCam.ctl->state, X1ECameraStatePowered, __ATOMIC_ACQ_REL);
        __atomic_store_n(&gCam.ctl->stage, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&gCam.ctl->last_err, 0, __ATOMIC_RELEASE);
    }
    snprintf(gCam.detail, sizeof(gCam.detail),
             "stage1 OK rails=%#x/%#x pll0=%#x gdsc=%#x",
             gCam.railOnMask, gCam.railFoundMask,
             gCam.camcc.rd32(kCamccPll0 + kPllMode),
             gCam.camcc.rd32(kCamccTitanTopGdsc));
    IOLog("[x1e-cam] %s\n", gCam.detail);
    return true;
}

/* ---- Stage 2: CCI1 (polling) & OV02C10 sensor probe ---- */
static void cciClearIrqs(uint32_t mask)
{
    gCam.cci1.wr32(kCciIrqClear0, mask);
    gCam.cci1.wr32(kCciIrqGlobalClear, 1u);
}

static bool cciInitLocked()
{
    if (!gCam.cci1.va && !gCam.cci1.open(kCci1Phys, kCci1Size))
        return false;

    gCam.cciHwVer = gCam.cci1.rd32(kCciHwVersion);
    if (gCam.cciHwVer == 0u || gCam.cciHwVer == 0xFFFFFFFFu) {
        snprintf(gCam.detail, sizeof(gCam.detail), "cci1 unclocked ver=%#x", gCam.cciHwVer);
        return false;
    }

    const uint32_t irqMask = kCciIrqM1RdDone | kCciIrqM1Q0Report | kCciIrqM1Q1Report |
                             kCciIrqRstDoneAck | kCciIrqM1HaltAck | kCciIrqM1ErrMask;
    gCam.cci1.wr32(kCciIrqMask0, irqMask);
    cciClearIrqs(0xFFFFFFFFu);

    gCam.cci1.wr32(kCciResetCmd, kCciResetAllMask);
    if (!pollMask(gCam.cci1, kCciIrqStatus0, kCciIrqRstDoneAck, kCciIrqRstDoneAck, 10u, 100000u)) {
        snprintf(gCam.detail, sizeof(gCam.detail), "cci1 reset timeout irq=%#x",
                 gCam.cci1.rd32(kCciIrqStatus0));
        return false;
    }
    cciClearIrqs(0xFFFFFFFFu);

    /* Re-apply IRQ mask and master 1 400 kHz timing for 37.5 MHz CCI clock */
    gCam.cci1.wr32(kCciIrqMask0, irqMask);
    const CciTiming &t = kCciTiming37m5Fast;
    gCam.cci1.wr32(cciSclCtl(kCciMasterIdx),  (static_cast<uint32_t>(t.thigh) << 16) | t.tlow);
    gCam.cci1.wr32(cciSdaCtl0(kCciMasterIdx), (static_cast<uint32_t>(t.tsuSto) << 16) | t.tsuSta);
    gCam.cci1.wr32(cciSdaCtl1(kCciMasterIdx), (static_cast<uint32_t>(t.thdDat) << 16) | t.thdSta);
    gCam.cci1.wr32(cciSdaCtl2(kCciMasterIdx), t.tbuf);
    gCam.cci1.wr32(cciMiscCtl(kCciMasterIdx), kCciMiscSclStretch | (static_cast<uint32_t>(t.trdhld) << 4) | t.tsp);
    return true;
}

static int cciRunQueueLocked(uint32_t queue, uint32_t doneBit)
{
    const uint32_t words = gCam.cci1.rd32(cciCurWordCnt(kCciMasterIdx, queue));
    gCam.cci1.wr32(cciExecWordCnt(kCciMasterIdx, queue), words);
    cciClearIrqs(doneBit | kCciIrqM1ErrMask);
    gCam.cci1.wr32(kCciQueueStart, 1u << (kCciMasterIdx * 2u + queue));

    for (uint32_t waited = 0u; waited < 100000u; waited += 20u) {
        const uint32_t st = gCam.cci1.rd32(kCciIrqStatus0);
        if (st & (doneBit | kCciIrqM1ErrMask)) {
            cciClearIrqs(st);
            if (st & kCciIrqM1ErrMask) {
                /* Halt & reset master 1 on error */
                gCam.cci1.wr32(kCciHaltReq, (1u << kCciMasterIdx));
                (void)pollMask(gCam.cci1, kCciIrqStatus0, kCciIrqM1HaltAck, kCciIrqM1HaltAck, 10u, 10000u);
                gCam.cci1.wr32(kCciResetCmd, kCciResetM1Mask);
                (void)pollMask(gCam.cci1, kCciIrqStatus0, kCciIrqRstDoneAck, kCciIrqRstDoneAck, 10u, 10000u);
                cciClearIrqs(0xFFFFFFFFu);
                return (st & (kCciIrqM1Q0Nack | kCciIrqM1Q1Nack)) ? -201 : -202;
            }
            return 0;
        }
        IODelay(20);
    }
    const uint32_t irqSt = gCam.cci1.rd32(kCciIrqStatus0);
    const uint32_t curWc = gCam.cci1.rd32(cciCurWordCnt(kCciMasterIdx, queue));
    const uint32_t sdaCfg = gCam.tlmmSda.va ? gCam.tlmmSda.rd32(kTlmmCfgReg) : 0u;
    const uint32_t sdaIn  = gCam.tlmmSda.va ? (gCam.tlmmSda.rd32(kTlmmInOutReg) & 1u) : 0u;
    const uint32_t sclCfg = gCam.tlmmScl.va ? gCam.tlmmScl.rd32(kTlmmCfgReg) : 0u;
    const uint32_t sclIn  = gCam.tlmmScl.va ? (gCam.tlmmScl.rd32(kTlmmInOutReg) & 1u) : 0u;
    const uint32_t cciCbcr = gCam.camcc.va ? gCam.camcc.rd32(kCamccCci1Cbcr) : 0u;
    const uint32_t cciRcgCmd = gCam.camcc.va ? gCam.camcc.rd32(kCamccCci1Rcg) : 0u;
    const uint32_t cciRcgCfg = gCam.camcc.va ? gCam.camcc.rd32(kCamccCci1Rcg + 4u) : 0u;
    snprintf(gCam.detail, sizeof(gCam.detail),
             "cci1 q%u timeout ver=%#x irq=%#x wc=%u->%u sda=%#x/%u scl=%#x/%u cbcr=%#x rcg=%#x/%#x",
             queue, gCam.cciHwVer, irqSt, words, curWc, sdaCfg, sdaIn, sclCfg, sclIn,
             cciCbcr, cciRcgCmd, cciRcgCfg);
    IOLog("[x1e-cam] %s\n", gCam.detail);
    return -203;
}

static int cciWriteBytesLocked(uint8_t addr7, const uint8_t *buf, uint16_t len)
{
    uint32_t words[3] = {};
    const uint32_t nWords = cciPackWriteWords(buf, len, words);
    if (nWords == 0u) return -204;

    const uint32_t q = 0u;
    gCam.cci1.wr32(cciLoadData(kCciMasterIdx, q), kCciCmdSetParam | (static_cast<uint32_t>(addr7 & 0x7Fu) << 4));
    for (uint32_t i = 0; i < nWords; ++i)
        gCam.cci1.wr32(cciLoadData(kCciMasterIdx, q), words[i]);
    gCam.cci1.wr32(cciLoadData(kCciMasterIdx, q), kCciCmdReport | kCciCmdReportIrqEn);
    return cciRunQueueLocked(q, kCciIrqM1Q0Report);
}

static int cciReadBytesLocked(uint8_t addr7, uint8_t *buf, uint16_t len)
{
    if (!buf || len == 0u || len > 12u) return -204;
    const uint32_t q = 1u;
    gCam.cci1.wr32(cciLoadData(kCciMasterIdx, q), kCciCmdSetParam | (static_cast<uint32_t>(addr7 & 0x7Fu) << 4));
    gCam.cci1.wr32(cciLoadData(kCciMasterIdx, q), kCciCmdRead | (static_cast<uint32_t>(len) << 4));
    const int rc = cciRunQueueLocked(q, kCciIrqM1RdDone);
    if (rc < 0) return rc;

    uint32_t wordsRead = gCam.cci1.rd32(cciReadBufLvl(kCciMasterIdx));
    const uint32_t wordsExp = static_cast<uint32_t>(len) / 4u + 1u;
    if (wordsRead < wordsExp) return -205;

    uint16_t idx = 0u;
    bool first = true;
    while (wordsRead-- > 0u) {
        const uint32_t w = gCam.cci1.rd32(cciReadData(kCciMasterIdx));
        for (uint32_t b = 0; b < 4u && idx < len; ++b) {
            if (first) { first = false; continue; } /* First byte of CCI read FIFO is dummy */
            buf[idx++] = static_cast<uint8_t>((w >> (b * 8u)) & 0xFFu);
        }
    }
    return 0;
}

static int ovWriteReg8Locked(uint16_t reg, uint8_t val)
{
    const uint8_t msg[3] = { static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFFu), val };
    return cciWriteBytesLocked(kOv02c10I2cAddr, msg, 3u);
}

static int ovWriteReg16Locked(uint16_t reg, uint16_t val)
{
    const uint8_t msg[4] = {
        static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFFu),
        static_cast<uint8_t>(val >> 8), static_cast<uint8_t>(val & 0xFFu)
    };
    return cciWriteBytesLocked(kOv02c10I2cAddr, msg, 4u);
}

static int ovWriteReg24Locked(uint16_t reg, uint32_t val)
{
    const uint8_t msg[5] = {
        static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFFu),
        static_cast<uint8_t>((val >> 16) & 0xFFu),
        static_cast<uint8_t>((val >> 8) & 0xFFu),
        static_cast<uint8_t>(val & 0xFFu)
    };
    return cciWriteBytesLocked(kOv02c10I2cAddr, msg, 5u);
}

static int ovReadRegLocked(uint16_t reg, uint8_t *out, uint16_t len)
{
    const uint8_t addrBuf[2] = { static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFFu) };
    int rc = cciWriteBytesLocked(kOv02c10I2cAddr, addrBuf, 2u);
    if (rc < 0) return rc;
    return cciReadBytesLocked(kOv02c10I2cAddr, out, len);
}

static bool probeSensorLocked()
{
    if (gCam.sensorUp) return true;
    if (!bringUpPowerAndClocksLocked()) return false;
    if (!cciInitLocked()) { gCam.lastErr = -200; return false; }

    /* OV02C10 reset release timing: >=2 ms asserted, then >=5 ms after deassert */
    setSensorResetActive(true);
    IOSleep(3);
    setSensorResetActive(false);
    IOSleep(6);

    uint8_t idBytes[3] = {};
    const int rc = ovReadRegLocked(kOv02c10RegChipId, idBytes, 3u);
    if (rc < 0) {
        gCam.lastErr = rc;
        if (rc != -203) {
            const uint32_t sdaIn = gCam.tlmmSda.va ? (gCam.tlmmSda.rd32(kTlmmInOutReg) & 1u) : 0u;
            const uint32_t sclIn = gCam.tlmmScl.va ? (gCam.tlmmScl.rd32(kTlmmInOutReg) & 1u) : 0u;
            snprintf(gCam.detail, sizeof(gCam.detail),
                     "stage2: OV02C10 I2C read failed rc=%d ver=%#x sdaIn=%u sclIn=%u (check privacy switch!)",
                     rc, gCam.cciHwVer, sdaIn, sclIn);
            IOLog("[x1e-cam] %s\n", gCam.detail);
        }
        return false;
    }
    gCam.chipId = (static_cast<uint32_t>(idBytes[0]) << 16) |
                  (static_cast<uint32_t>(idBytes[1]) << 8)  |
                  static_cast<uint32_t>(idBytes[2]);
    if (gCam.ctl) gCam.ctl->chip_id = gCam.chipId;
    if (gCam.chipId != kOv02c10ChipId) {
        gCam.lastErr = -206;
        snprintf(gCam.detail, sizeof(gCam.detail),
                 "stage2: chip ID mismatch got=%#08x want=%#08x", gCam.chipId, kOv02c10ChipId);
        IOLog("[x1e-cam] %s\n", gCam.detail);
        return false;
    }

    gCam.sensorUp = true;
    gCam.stage = 2u;
    gCam.lastErr = 0;
    if (gCam.ctl) {
        __atomic_or_fetch(&gCam.ctl->state, X1ECameraStateSensorOk, __ATOMIC_ACQ_REL);
        __atomic_store_n(&gCam.ctl->stage, 2u, __ATOMIC_RELEASE);
        __atomic_store_n(&gCam.ctl->last_err, 0, __ATOMIC_RELEASE);
    }
    snprintf(gCam.detail, sizeof(gCam.detail),
             "stage2 OK cciVer=%#x OV02C10 chipId=%#06x", gCam.cciHwVer, gCam.chipId);
    IOLog("[x1e-cam] %s\n", gCam.detail);
    return true;
}

/* ---- Stage 3: Apps SMMU Stage-1 CB + CSIPHY4 + CSID_LITE0 + VFE_LITE0 ---- */
static bool allocPtPage(IOBufferMemoryDescriptor *&desc, uint64_t *&va, uint64_t &pa)
{
    desc = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous), 4096u, 0x0000000FFFFFF000ULL);
    if (!desc) return false;
    if (desc->prepare(kIODirectionInOut) != kIOReturnSuccess) { desc->release(); desc = nullptr; return false; }
    va = reinterpret_cast<uint64_t *>(desc->getBytesNoCopy());
    memset(va, 0, 4096u);
    IOByteCount segLen = 0;
    pa = desc->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
    if (!pa || segLen < 4096u) { desc->complete(kIODirectionInOut); desc->release(); desc = nullptr; va = nullptr; return false; }
    cacheCleanRange(va, 4096u);
    return true;
}

static void smmuTlbiCb()
{
    if (!gCam.smmu.va || gCam.smmuBank == 0xFFFFFFFFu) return;
    const uint32_t cbOff = (gCam.smmuPages + gCam.smmuBank) * gCam.smmuPgSz;
    gCam.smmu.wr32(cbOff + 0x618u, 0xFFFFFFFFu);
    gCam.smmu.wr32(cbOff + 0x7F0u, 0xFFFFFFFFu);
    (void)pollMask(gCam.smmu, cbOff + 0x7F4u, 1u, 0u, 1u, 1000u);
}

static void smmuTlbiGlobal()
{
    if (!gCam.smmu.va) return;
    gCam.smmu.wr32(0x78u, 0xFFFFFFFFu);
    gCam.smmu.wr32(0x70u, 0xFFFFFFFFu);
    (void)pollMask(gCam.smmu, 0x74u, 1u, 0u, 1u, 1000u);
}

static bool setupSmmuLocked()
{
    if (gCam.smmuReady) return true;
    if (!gCam.ringDesc) return false;
    if (!gCam.smmu.va && !gCam.smmu.open(kAppsSmmuPhys, kAppsSmmuSize))
        return false;

    const uint32_t idr0   = gCam.smmu.rd32(0x20u);
    const uint32_t idr1   = gCam.smmu.rd32(0x24u);
    const uint32_t idr2   = gCam.smmu.rd32(0x28u);
    const uint32_t groups = idr0 & 0xFFu;
    const uint32_t banks  = idr1 & 0xFFu;
    const uint32_t pages  = 1u << (((idr1 >> 28) & 7u) + 1u);
    const uint32_t pgSz   = (idr1 & (1u << 31)) ? 65536u : 4096u;
    if (!(idr0 & (1u << 30)) || !(idr2 & (1u << 12)) || groups == 0u || groups > 128u ||
        banks < 2u || banks > 128u || static_cast<uint64_t>(pages + banks) * pgSz > kAppsSmmuSize)
        return false;

    gCam.smmuPages = pages;
    gCam.smmuPgSz  = pgSz;

    if (!gCam.ptL1 && !allocPtPage(gCam.ptL1, gCam.l1Va, gCam.l1Pa)) return false;
    if (!gCam.ptL2 && !allocPtPage(gCam.ptL2, gCam.l2Va, gCam.l2Pa)) return false;
    for (uint32_t i = 0; i < kNumL3Tables; ++i) {
        if (!gCam.ptL3[i] && !allocPtPage(gCam.ptL3[i], gCam.l3Va[i], gCam.l3Pa[i]))
            return false;
    }

    /* Map [0x10000000 .. 0x10000000 + X1E_CAMERA_RING_TOTAL_BYTES) via L1[0] -> L2[128..133] -> L3 */
    gCam.l1Va[0] = (gCam.l2Pa & ~0xFFFULL) | 0x3ULL;
    const uint32_t l2BaseIdx = (kCamssIovaBase >> 21) & 0x1FFu; /* 128 */
    for (uint32_t i = 0; i < kNumL3Tables; ++i)
        gCam.l2Va[l2BaseIdx + i] = (gCam.l3Pa[i] & ~0xFFFULL) | 0x3ULL;

    /* Populate 4 KiB L3 leaf PTEs for every page in ringDesc */
    static constexpr uint64_t kLeafAttr = (3ULL << 0)  | /* Page descriptor */
                                          (0ULL << 2)  | /* AttrIndx=0 (WB-RWA) */
                                          (1ULL << 6)  | /* AP=01 (RW) */
                                          (3ULL << 8)  | /* SH=11 (Inner Shareable) */
                                          (1ULL << 10);  /* AF=1 */
    const uint32_t totalPages = X1E_CAMERA_RING_TOTAL_BYTES / 4096u;
    for (uint32_t pg = 0; pg < totalPages; ++pg) {
        IOByteCount segLen = 0;
        const uint64_t pa = gCam.ringDesc->getPhysicalSegment(static_cast<IOByteCount>(pg) * 4096u,
                                                              &segLen, kIOMemoryMapperNone);
        if (!pa) return false;
        const uint32_t tIdx = pg / 512u;
        const uint32_t eIdx = pg % 512u;
        if (tIdx >= kNumL3Tables) return false;
        gCam.l3Va[tIdx][eIdx] = (pa & 0x0000FFFFFFFFF000ULL) | kLeafAttr;
    }
    cacheCleanRange(gCam.l1Va, 4096u);
    cacheCleanRange(gCam.l2Va, 4096u);
    for (uint32_t i = 0; i < kNumL3Tables; ++i)
        cacheCleanRange(gCam.l3Va[i], 4096u);

    /* Find highest unused Context Bank */
    uint64_t usedBanks[2] = { 0, 0 };
    for (uint32_t i = 0; i < groups; ++i) {
        const uint32_t smr  = gCam.smmu.rd32(0x800u + 4u * i);
        const uint32_t s2cr = gCam.smmu.rd32(0xC00u + 4u * i);
        if (!(smr & 0x80000000u)) continue;
        if ((s2cr & 0x30000u) == 0u) {
            const uint32_t b = s2cr & 0xFFu;
            if (b < banks) usedBanks[b / 64u] |= (1ULL << (b % 64u));
        }
    }
    uint32_t bank = 0xFFFFFFFFu;
    for (int b = static_cast<int>(banks) - 1; b >= 1; --b) {
        if ((usedBanks[b / 64] >> (b % 64)) & 1ULL) continue;
        const uint32_t cbOff = (pages + static_cast<uint32_t>(b)) * pgSz;
        if (gCam.smmu.rd32(cbOff + 0x00u) & 1u) continue;
        bank = static_cast<uint32_t>(b);
        break;
    }
    if (bank == 0xFFFFFFFFu) return false;

    const uint32_t cbOff = (pages + bank) * pgSz;
    const uint32_t asid  = bank & 0xFFu;
    gCam.smmu.wr32(0x1800u + 4u * bank, 1u);          /* CBA2R: VA64=1 */
    gCam.smmu.wr32(0x1000u + 4u * bank, 0x0001F300u); /* CBAR: Stage-1 + S2 bypass */
    gCam.smmu.wr32(cbOff + 0x00u, 0u);
    gCam.smmu.wr32(cbOff + 0x38u, 0x000000FFu);       /* MAIR0[0] = WB-RWA */
    gCam.smmu.wr32(cbOff + 0x3Cu, 0u);
    gCam.smmu.wr32(cbOff + 0x10u, 0x00038002u);       /* TCR2: PASIZE=40b, AS=1, SEP=111 */
    gCam.smmu.wr32(cbOff + 0x30u, 0x0080351Cu);       /* TCR: T0SZ=28, WB-RWA, IS, 4K, EPD1=1 */
    gCam.smmu.wr32(cbOff + 0x20u, static_cast<uint32_t>(gCam.l1Pa & 0xFFFFFFFFu));
    gCam.smmu.wr32(cbOff + 0x24u, static_cast<uint32_t>(gCam.l1Pa >> 32) | (asid << 16));
    gCam.smmu.wr32(cbOff + 0x28u, 0u);
    gCam.smmu.wr32(cbOff + 0x2Cu, asid << 16);
    gCam.smmu.wr32(cbOff + 0x34u, 0u);
    gCam.smmu.wr32(cbOff + 0x58u, 0xFFFFFFFFu);

    gCam.smmuBank = bank;
    smmuTlbiCb();
    gCam.smmu.wr32(cbOff + 0x00u, 0x00001027u); /* SCTLR: M=1, TRE=1, AFE=1, CFRE=1 */

    uint32_t smMask = 0u;
    for (uint32_t s = 0; s < kCamssNumSids; ++s) {
        const uint16_t wantSid = kCamssSids[s].sid;
        const uint16_t wantMk  = kCamssSids[s].mask;
        const uint32_t wantSmr = smmuEncodeSmr(wantSid, wantMk);
        uint32_t slot = 0xFFFFFFFFu, freeSlot = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < groups; ++i) {
            const uint32_t smr = gCam.smmu.rd32(0x800u + 4u * i);
            if (!(smr & 0x80000000u)) {
                if (freeSlot == 0xFFFFFFFFu) freeSlot = i;
                continue;
            }
            const uint16_t id = static_cast<uint16_t>(smr & 0x7FFFu);
            const uint16_t mk = static_cast<uint16_t>((smr >> 16) & 0x7FFFu);
            if (((id ^ wantSid) & static_cast<uint16_t>(~(mk | wantMk))) == 0u) {
                slot = i;
                break;
            }
        }
        if (slot == 0xFFFFFFFFu) slot = freeSlot;
        if (slot == 0xFFFFFFFFu) continue;
        const uint32_t oldSmr  = gCam.smmu.rd32(0x800u + 4u * slot);
        const uint32_t oldS2cr = gCam.smmu.rd32(0xC00u + 4u * slot);
        gCam.smmu.wr32(0xC00u + 4u * slot, bank & 0xFFu);
        gCam.smmu.wr32(0x800u + 4u * slot, wantSmr);
        IOLog("[x1e-cam] SMMU SID 0x%x/0x%x -> slot[%u] CB[%u] (old %#x/%#x -> new %#x/%#x)\n",
              wantSid, wantMk, slot, bank, oldSmr, oldS2cr,
              gCam.smmu.rd32(0x800u + 4u * slot), gCam.smmu.rd32(0xC00u + 4u * slot));
        smMask |= (1u << s);
    }
    gCam.smmuMask  = smMask;
    smmuTlbiGlobal();
    IOLog("[x1e-cam] SMMU CB[%u] ready smMask=%#x gfsr=%#x fsr=%#x\n",
          bank, smMask, gCam.smmu.rd32(0x48u), gCam.smmu.rd32(cbOff + 0x58u));
    gCam.smmuReady = (smMask != 0u);
    if (gCam.ctl) gCam.ctl->smmu_cb = bank;
    return gCam.smmuReady;
}

static bool bringUpPipelineLocked()
{
    if (gCam.pipeUp) return true;
    if (!probeSensorLocked()) return false;
    if (!setupSmmuLocked()) {
        gCam.lastErr = -301;
        snprintf(gCam.detail, sizeof(gCam.detail), "stage3: Apps SMMU setup failed");
        return false;
    }

    if (!gCam.csiphy4.va && !gCam.csiphy4.open(kCsiphy4Phys, kCsiphy4Size)) { gCam.lastErr = -302; return false; }
    if (!gCam.csidWrap.va && !gCam.csidWrap.open(kCsidWrapPhys, kCsidWrapSize)) { gCam.lastErr = -303; return false; }
    if (!gCam.csidLite0.va && !gCam.csidLite0.open(kCsidLite0Phys, kCsidLite0Size)) { gCam.lastErr = -304; return false; }
    if (!gCam.vfeLite0.va && !gCam.vfeLite0.open(kVfeLite0Phys, kVfeLite0Size)) { gCam.lastErr = -305; return false; }

    /* 1. CSIPHY4 reset & 2-lane D-PHY init (data lanes 0,1 + clock lane 7) */
    IOLog("[x1e-cam] stage3 step1: CSIPHY4 init\n");
    gCam.csiphy4.wr32(csiphyCmnCtrl(0u), 1u);
    IOSleep(6);
    gCam.csiphy4.wr32(csiphyCmnCtrl(0u), 0u);

    const uint8_t settleCnt = csiphyCalcSettleCnt(kOv02c10LinkFreqHz, 400000000u);
    const uint32_t laneEnableVal = kCsiphyCtrl5ClkEn | (1u << 0) | (1u << 2); /* data pos 0, 1 */
    gCam.csiphy4.wr32(csiphyCmnCtrl(5u), laneEnableVal);
    gCam.csiphy4.wr32(csiphyCmnCtrl(6u), kCsiphyCtrl6PwrdnB);
    gCam.csiphy4.wr32(csiphyCmnCtrl(7u), 0x02u);
    gCam.csiphy4.wr32(csiphyCmnCtrl(0u), 0x00u);

    for (size_t i = 0; i < sizeof(kCsiphyX1eRegs) / sizeof(kCsiphyX1eRegs[0]); ++i) {
        const CsiphyRegEntry &e = kCsiphyX1eRegs[i];
        if (e.kind == kCsiphyParamSkewCal) continue;
        const uint32_t v = (e.kind == kCsiphyParamSettleLo) ? settleCnt : e.val;
        gCam.csiphy4.wr32(e.addr, v);
        if (e.delayUs) IODelay(e.delayUs);
    }
    for (uint32_t i = 11u; i < 22u; ++i)
        gCam.csiphy4.wr32(csiphyCmnCtrl(i), 0u);

    /* 2. CSID_LITE0 reset */
    IOLog("[x1e-cam] stage3 step2: CSID_LITE0 reset\n");
    gCam.csidHwVer = gCam.csidLite0.rd32(kCsidHwVersion);
    gCam.csidLite0.wr32(kCsidIrqCmd, 1u);
    gCam.csidLite0.wr32(kCsidResetCfg, (1u << 0) | (1u << 4)); /* IMMEDIATE | COMPLETE */
    gCam.csidLite0.wr32(kCsidResetCmd, (1u << 0) | (1u << 1)); /* HW_RESET | SW_RESET */
    if (!pollMask(gCam.csidLite0, kCsidTopIrqStatus, kCsidTopIrqReset, kCsidTopIrqReset, 20u, 50000u)) {
        gCam.lastErr = -306;
        snprintf(gCam.detail, sizeof(gCam.detail), "stage3: CSID_LITE0 reset timeout ver=%#x top=%#x",
                 gCam.csidHwVer, gCam.csidLite0.rd32(kCsidTopIrqStatus));
        return false;
    }
    gCam.csidLite0.wr32(kCsidTopIrqClear, 0xFFFFFFFFu);
    gCam.csidLite0.wr32(kCsidBufDoneIrqClear, 0xFFFFFFFFu);
    gCam.csidLite0.wr32(kCsidRdi0IrqClear, 0xFFFFFFFFu);
    gCam.csidLite0.wr32(kCsidIrqCmd, 1u);

    gCam.csidLite0.wr32(kCsidRdi0IrqMask, kCsidRdi0IrqRupDone);
    gCam.csidLite0.wr32(kCsidBufDoneIrqMask, kCsidLiteBufDoneRdi0);
    gCam.csidLite0.wr32(kCsidTopIrqMask, kCsidTopIrqReset | kCsidTopIrqBufDone);

    /* 3. CSID_WRAPPER & CSID_LITE0 RDI0 stream configuration */
    IOLog("[x1e-cam] stage3 step3: CSID_WRAPPER(id=%u) & CSID_LITE0 RDI0\n", kCsidLite0Id);
    gCam.csidWrap.wr32(csidWrapIoPathCfg0(kCsidLite0Id),
                       kCsidWrapOutputIfeEn | kCsidWrapInternalCsid);

    gCam.csidLite0.wr32(kCsidRdi0FrmDropPeriod, 0u);
    gCam.csidLite0.wr32(kCsidRdi0Cfg0, csidEncodeRdi0Cfg0(kMipiDtRaw10, 0u, false));
    gCam.csidLite0.wr32(kCsidRdi0Cfg1, kCsidRdi0Cfg1MipiRaw);
    gCam.csidLite0.wr32(kCsidRdi0SubsamplePer, 0u);
    gCam.csidLite0.wr32(kCsidRdi0SubsamplePat, 1u);
    gCam.csidLite0.wr32(kCsidRdi0Ctrl, 0u);
    gCam.csidLite0.wr32(kCsidRdi0Cfg0, csidEncodeRdi0Cfg0(kMipiDtRaw10, 0u, true));
    gCam.csidLite0.wr32(kCsidRxCfg0, csidEncodeRxCfg0(2u, kCsiphy4Index));
    gCam.csidLite0.wr32(kCsidRxCfg1, 1u); /* PACKET_ECC_CORRECTION_EN */
    gCam.csidLite0.wr32(kCsidRdi0Ctrl, 1u); /* RESUME_AT_FRAME_BOUNDARY */

    /* 4. VFE_LITE0 WM0 (RDI0) DMA configuration */
    IOLog("[x1e-cam] stage3 step4: VFE_LITE0 WM0 iova0=%#x\n", slotIova(0u));
    gCam.vfeLite0.wr32(kVfeLiteTopIrqMask0, 0u);
    gCam.vfeLite0.wr32(kVfeLiteTopIrqMask1, 0u);
    gCam.vfeLite0.wr32(kVfeLiteBusIrqMask0, 0u);
    gCam.vfeLite0.wr32(kVfeLiteBusIrqMask1, 0u);

    gCam.vfeLite0.wr32(kVfeLiteWm0ImgCfg0, vfeEncodeImgCfg0(X1E_CAMERA_RAW_HEIGHT, X1E_CAMERA_RAW_STRIDE));
    gCam.vfeLite0.wr32(kVfeLiteWm0ImgCfg1, 0u);
    gCam.vfeLite0.wr32(kVfeLiteWm0ImgCfg2, X1E_CAMERA_RAW_STRIDE);
    gCam.vfeLite0.wr32(kVfeLiteWm0PackerCfg, 0u);
    gCam.vfeLite0.wr32(kVfeLiteWm0FrameIncr, X1E_CAMERA_RAW_STRIDE * X1E_CAMERA_RAW_HEIGHT);
    gCam.vfeLite0.wr32(kVfeLiteWm0MmuPrefCfg, 1u);
    gCam.vfeLite0.wr32(kVfeLiteWm0MmuPrefMax, 0xFFFFFFFFu);
    gCam.vfeLite0.wr32(kVfeLiteWm0DropPat, 1u);
    gCam.vfeLite0.wr32(kVfeLiteWm0DropPer, 0u);
    gCam.vfeLite0.wr32(kVfeLiteWm0SubsampPat, 1u);
    gCam.vfeLite0.wr32(kVfeLiteWm0SubsampPer, 0u);

    gCam.activeSlot = 0u;
    gCam.vfeLite0.wr32(kVfeLiteWm0ImgAddr, slotIova(0u));
    gCam.vfeLite0.wr32(kVfeLiteWm0Cfg, 1u); /* EN */
    gCam.csidLite0.wr32(kCsidRegUpdateCmd, kCsidRegUpdateRdi0);

    gCam.pipeUp = true;
    gCam.stage = 3u;
    gCam.lastErr = 0;
    if (gCam.ctl) {
        __atomic_or_fetch(&gCam.ctl->state, X1ECameraStatePipelineOk, __ATOMIC_ACQ_REL);
        __atomic_store_n(&gCam.ctl->stage, 3u, __ATOMIC_RELEASE);
        __atomic_store_n(&gCam.ctl->last_err, 0, __ATOMIC_RELEASE);
    }
    snprintf(gCam.detail, sizeof(gCam.detail),
             "stage3 OK smmuCb=%u sidMask=%#x settle=%u csidVer=%#x iova0=%#x",
             gCam.smmuBank, gCam.smmuMask, settleCnt, gCam.csidHwVer, slotIova(0u));
    IOLog("[x1e-cam] %s\n", gCam.detail);
    return true;
}

/* ---- Stage 4: OV02C10 mode setup, controls, & streaming thread ---- */
static void applySensorControlsLocked()
{
    if (!gCam.ctl || !gCam.sensorUp) return;
    uint32_t exp = gCam.ctl->req_exposure;
    if (exp < X1E_CAMERA_EXP_MIN) exp = X1E_CAMERA_EXP_MIN;
    if (exp > X1E_CAMERA_EXP_MAX) exp = X1E_CAMERA_EXP_MAX;
    uint32_t ag = gCam.ctl->req_analog_gain;
    if (ag < X1E_CAMERA_AGAIN_MIN) ag = X1E_CAMERA_AGAIN_MIN;
    if (ag > X1E_CAMERA_AGAIN_MAX) ag = X1E_CAMERA_AGAIN_MAX;
    uint32_t dg = gCam.ctl->req_digital_gain;
    if (dg < X1E_CAMERA_DGAIN_MIN) dg = X1E_CAMERA_DGAIN_MIN;
    if (dg > X1E_CAMERA_DGAIN_MAX) dg = X1E_CAMERA_DGAIN_MAX;
    const uint32_t pat   = gCam.ctl->req_test_pattern;
    const uint32_t hflip = gCam.ctl->req_hflip ? 1u : 0u;
    const uint32_t vflip = gCam.ctl->req_vflip ? 1u : 0u;

    (void)ovWriteReg16Locked(kOv02c10RegVts, kOv02c10Vts2Lane30Fps);
    (void)ovWriteReg16Locked(kOv02c10RegExposure, static_cast<uint16_t>(exp));
    (void)ovWriteReg16Locked(kOv02c10RegAnalogGain, static_cast<uint16_t>(ag << 4));
    (void)ovWriteReg24Locked(kOv02c10RegDigitalGain, dg << 6);

    (void)ovWriteReg16Locked(kOv02c10RegIspXWin, hflip ? 2u : 1u);
    (void)ovWriteReg16Locked(kOv02c10RegIspYWin, vflip ? 2u : 1u);
    uint8_t rot = 0xA0u | (hflip ? 0u : (1u << 3)) | (vflip ? (1u << 4) : 0u);
    (void)ovWriteReg8Locked(kOv02c10RegRotate, rot);

    if (pat == 0u) {
        (void)ovWriteReg8Locked(kOv02c10RegTestPattern, 0x00u);
        __atomic_and_fetch(&gCam.ctl->state, ~X1ECameraStateTestPattern, __ATOMIC_ACQ_REL);
    } else {
        (void)ovWriteReg8Locked(kOv02c10RegTestPattern,
                                static_cast<uint8_t>(0x80u | ((pat - 1u) & 3u)));
        __atomic_or_fetch(&gCam.ctl->state, X1ECameraStateTestPattern, __ATOMIC_ACQ_REL);
    }
    __atomic_store_n(&gCam.ctl->ctrl_applied_gen,
                     __atomic_load_n(&gCam.ctl->ctrl_gen, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
}

static void captureThreadFn(void *, wait_result_t)
{
    __atomic_store_n(&gCam.threadAlive, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&gCam.stopThread, __ATOMIC_ACQUIRE) == 0u) {
        IOLockLock(gCam.lock);
        if (!__atomic_load_n(&gCam.streaming, __ATOMIC_ACQUIRE) || !gCam.pipeUp) {
            IOLockUnlock(gCam.lock);
            IOSleep(10);
            continue;
        }

        const uint32_t topSt = gCam.csidLite0.rd32(kCsidTopIrqStatus);
        const uint32_t rxSt  = gCam.csidLite0.rd32(kCsidRxIrqStatus);
        const uint32_t bufSt = gCam.csidLite0.rd32(kCsidBufDoneIrqStatus);
        const uint32_t rdiSt = gCam.csidLite0.rd32(kCsidRdi0IrqStatus);

        if (topSt || rxSt || bufSt || rdiSt) {
            if (topSt) gCam.csidLite0.wr32(kCsidTopIrqClear, topSt);
            if (rxSt)  gCam.csidLite0.wr32(kCsidRxIrqClear, rxSt);
            if (bufSt) gCam.csidLite0.wr32(kCsidBufDoneIrqClear, bufSt);
            if (rdiSt) gCam.csidLite0.wr32(kCsidRdi0IrqClear, rdiSt);
            gCam.csidLite0.wr32(kCsidIrqCmd, 1u);
        }

        if (bufSt & kCsidLiteBufDoneRdi0) {
            const uint32_t doneSlot = gCam.activeSlot;
            const uint32_t nextSlot = (doneSlot + 1u) % X1E_CAMERA_RING_SLOTS;
            gCam.activeSlot = nextSlot;

            /* Queue next slot IOVA immediately for back-to-back 30fps capture */
            gCam.vfeLite0.wr32(kVfeLiteWm0ImgAddr, slotIova(nextSlot));
            gCam.csidLite0.wr32(kCsidRegUpdateCmd, kCsidRegUpdateRdi0);

            /* Ensure CPU sees fresh DMA payload even if CAMNOC is non-coherent */
            if (gCam.ringVa) {
                cacheCleanInvalidateRange(gCam.ringVa + doneSlot * X1E_CAMERA_SLOT_BYTES,
                                          X1E_CAMERA_RAW_STRIDE * X1E_CAMERA_RAW_HEIGHT);
            }

            if (gCam.ctl) {
                const uint64_t now = mach_absolute_time();
                const uint64_t seq = gCam.ctl->frame_seq + 1ULL;
                gCam.ctl->slot_ts[doneSlot]  = now;
                gCam.ctl->slot_seq[doneSlot] = seq;
                gCam.ctl->latest_slot        = doneSlot;
                gCam.ctl->frame_host_ts      = now;
                __atomic_store_n(&gCam.ctl->frame_seq, seq, __ATOMIC_RELEASE);
            }
        }

        /* Apply pending userspace AE/gain/flip/test-pattern updates */
        if (gCam.ctl && gCam.ctl->ctrl_gen != gCam.ctl->ctrl_applied_gen)
            applySensorControlsLocked();

        /* Periodic hardware telemetry */
        if (gCam.ctl) {
            gCam.ctl->csid_pkts    = gCam.csidLite0.rd32(kCsidRxTotalPkts);
            gCam.ctl->csid_ecc_err = gCam.csidLite0.rd32(kCsidRxStatsEcc);
            gCam.ctl->csid_crc_err = gCam.csidLite0.rd32(kCsidRxCrcErrors);
            gCam.ctl->vfe_bus_viol = gCam.vfeLite0.rd32(kVfeLiteBusViolStatus);
            gCam.ctl->vfe_bus_ovf  = gCam.vfeLite0.rd32(kVfeLiteBusOvfStatus);
            if (gCam.smmuReady) {
                const uint32_t cbOff = (gCam.smmuPages + gCam.smmuBank) * gCam.smmuPgSz;
                gCam.ctl->smmu_fsr = gCam.smmu.rd32(cbOff + 0x58u);
            }
        }

        IOLockUnlock(gCam.lock);
        IOSleep(2);
    }
    __atomic_store_n(&gCam.threadAlive, 0u, __ATOMIC_RELEASE);
}

static bool startStreamingLocked(uint32_t testPattern)
{
    if (!bringUpPipelineLocked()) return false;

    if (gCam.ctl) {
        __atomic_store_n(&gCam.ctl->req_test_pattern, testPattern, __ATOMIC_RELEASE);
        __atomic_add_fetch(&gCam.ctl->ctrl_gen, 1u, __ATOMIC_ACQ_REL);
    }

    if (__atomic_load_n(&gCam.streaming, __ATOMIC_ACQUIRE) != 0u) {
        applySensorControlsLocked();
        return true;
    }

    /* Program OV02C10 1928x1092 base + 2-lane 400 MHz tables */
    for (size_t i = 0; i < sizeof(kOv02c10BaseRegs) / sizeof(kOv02c10BaseRegs[0]); ++i) {
        const int rc = ovWriteReg8Locked(kOv02c10BaseRegs[i].reg, kOv02c10BaseRegs[i].val);
        if (rc < 0) {
            gCam.lastErr = -401;
            snprintf(gCam.detail, sizeof(gCam.detail),
                     "stage4: OV02C10 base reg %#06x write failed rc=%d",
                     kOv02c10BaseRegs[i].reg, rc);
            return false;
        }
    }
    for (size_t i = 0; i < sizeof(kOv02c10Lane2Regs) / sizeof(kOv02c10Lane2Regs[0]); ++i) {
        const int rc = ovWriteReg8Locked(kOv02c10Lane2Regs[i].reg, kOv02c10Lane2Regs[i].val);
        if (rc < 0) {
            gCam.lastErr = -402;
            snprintf(gCam.detail, sizeof(gCam.detail),
                     "stage4: OV02C10 lane2 reg %#06x write failed rc=%d",
                     kOv02c10Lane2Regs[i].reg, rc);
            return false;
        }
    }

    applySensorControlsLocked();

    const int rc = ovWriteReg8Locked(kOv02c10RegStreamCtrl, 1u);
    if (rc < 0) {
        gCam.lastErr = -403;
        snprintf(gCam.detail, sizeof(gCam.detail), "stage4: OV02C10 stream-on failed rc=%d", rc);
        return false;
    }

    __atomic_store_n(&gCam.stopThread, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&gCam.streaming, 1u, __ATOMIC_RELEASE);
    gCam.stage = 4u;
    gCam.lastErr = 0;
    if (gCam.ctl) {
        __atomic_or_fetch(&gCam.ctl->state, X1ECameraStateStreaming, __ATOMIC_ACQ_REL);
        __atomic_store_n(&gCam.ctl->stage, 4u, __ATOMIC_RELEASE);
        __atomic_store_n(&gCam.ctl->last_err, 0, __ATOMIC_RELEASE);
    }

    if (__atomic_load_n(&gCam.threadAlive, __ATOMIC_ACQUIRE) == 0u) {
        thread_t th = THREAD_NULL;
        if (kernel_thread_start(captureThreadFn, nullptr, &th) == KERN_SUCCESS)
            thread_deallocate(th);
    }

    snprintf(gCam.detail, sizeof(gCam.detail),
             "stage4 STREAMING 1928x1092@30 RAW10 pat=%u cb=%u",
             testPattern, gCam.smmuBank);
    IOLog("[x1e-cam] %s\n", gCam.detail);
    return true;
}

static void stopHardwareLocked()
{
    __atomic_store_n(&gCam.streaming, 0u, __ATOMIC_RELEASE);

    if (gCam.sensorUp && gCam.cci1.va)
        (void)ovWriteReg8Locked(kOv02c10RegStreamCtrl, 0u);

    if (gCam.pipeUp) {
        if (gCam.vfeLite0.va) gCam.vfeLite0.wr32(kVfeLiteWm0Cfg, 0u);
        if (gCam.csidLite0.va) {
            gCam.csidLite0.wr32(kCsidRdi0Ctrl, 0u);
            gCam.csidLite0.wr32(kCsidRdi0Cfg0, 0u);
        }
        if (gCam.csiphy4.va) {
            gCam.csiphy4.wr32(csiphyCmnCtrl(5u), 0u);
            gCam.csiphy4.wr32(csiphyCmnCtrl(6u), 0u);
        }
        gCam.pipeUp = false;
    }

    if (gCam.sensorUp) {
        setSensorResetActive(true);
        gCam.sensorUp = false;
    }

    if (gCam.clocksUp) {
        static constexpr uint32_t kBranches[] = {
            kCamccIfeLiteCphyRxCbcr, kCamccIfeLiteCsidCbcr, kCamccIfeLiteCbcr,
            kCamccCpasIfeLiteCbcr, kCamccIfeLiteAhbCbcr,
            kCamccCsidCsiphyRxCbcr, kCamccCsidCbcr,
            kCamccCsiphy4Cbcr, kCamccCsi4PhyTimerCbcr,
            kCamccMclk4Cbcr, kCamccCci1Cbcr,
            kCamccCamnocAxiNrtCbcr, kCamccCamnocAxiRtCbcr,
            kCamccCpasFastAhbCbcr, kCamccCpasAhbCbcr,
        };
        if (gCam.camcc.va) {
            for (uint32_t off : kBranches)
                disableBranch(gCam.camcc, off, true);
            disableGdsc(gCam.camcc, kCamccTitanTopGdsc);
        }
        (void)setCameraRails(false, false);
        gCam.clocksUp = false;
    }

    gCam.stage = 0u;
    if (gCam.ctl) {
        gCam.ctl->state = X1ECameraStateReady;
        gCam.ctl->stage = 0u;
    }
    snprintf(gCam.detail, sizeof(gCam.detail), "stopped (powered down)");
}

static void surveyReadOnlyLocked()
{
    uint32_t mxcAddr = 0u, mxcIdx = 0u, mmcxAddr = 0u, mmcxIdx = 0u, mm1Addr = 0u;
    const bool dbOk = lookupCmdDbRails(&mxcAddr, &mxcIdx, &mmcxAddr, &mmcxIdx, &mm1Addr);
    uint32_t gccAhb = 0u, rstCfg = 0u, rstIn = 0u, mclkCfg = 0u;
    if (gCam.gcc.va || gCam.gcc.open(kGccPhys, kGccSize))
        gccAhb = gCam.gcc.rd32(kGccCameraAhbCbcr);
    if (openTlmmPins()) {
        rstCfg  = gCam.tlmmRst.rd32(kTlmmCfgReg);
        rstIn   = gCam.tlmmRst.rd32(kTlmmInOutReg);
        mclkCfg = gCam.tlmmMclk.rd32(kTlmmCfgReg);
    }
    snprintf(gCam.detail, sizeof(gCam.detail),
             "survey db=%u railsFound=%#x(l3m=%#x,l7b=%#x,l1m=%#x,l2c=%#x,l1c=%#x) mxc=%#x mmcx=%#x gccAhb=%#x rst=%#x/%#x mclk=%#x",
             dbOk ? 1u : 0u, gCam.railFoundMask,
             gCam.railAddr[0], gCam.railAddr[1], gCam.railAddr[2], gCam.railAddr[3], gCam.railAddr[4],
             mxcAddr, mmcxAddr, gccAhb, rstCfg, rstIn, mclkCfg);
    IOLog("[x1e-cam] %s\n", gCam.detail);
}

static bool ensureBuffersAllocatedLocked()
{
    if (!gCam.ctlDesc) {
        gCam.ctlDesc = IOBufferMemoryDescriptor::inTaskWithOptions(
            kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryKernelUserShared), 4096u, 4096u);
        if (!gCam.ctlDesc) return false;
        if (gCam.ctlDesc->prepare(kIODirectionInOut) != kIOReturnSuccess) {
            gCam.ctlDesc->release();
            gCam.ctlDesc = nullptr;
            return false;
        }
        gCam.ctl = reinterpret_cast<X1ECameraControl *>(gCam.ctlDesc->getBytesNoCopy());
        memset(gCam.ctl, 0, 4096u);
        gCam.ctl->magic            = X1E_CAMERA_MAGIC;
        gCam.ctl->version          = X1E_CAMERA_VERSION;
        gCam.ctl->raw_width        = X1E_CAMERA_RAW_WIDTH;
        gCam.ctl->raw_height       = X1E_CAMERA_RAW_HEIGHT;
        gCam.ctl->raw_stride       = X1E_CAMERA_RAW_STRIDE;
        gCam.ctl->slot_bytes       = X1E_CAMERA_SLOT_BYTES;
        gCam.ctl->ring_slots       = X1E_CAMERA_RING_SLOTS;
        gCam.ctl->pixel_format     = X1E_CAMERA_FMT_MIPI_SGRBG10;
        gCam.ctl->state            = X1ECameraStateReady;
        gCam.ctl->req_exposure     = X1E_CAMERA_EXP_DEFAULT;
        gCam.ctl->req_analog_gain  = X1E_CAMERA_AGAIN_DEFAULT;
        gCam.ctl->req_digital_gain = X1E_CAMERA_DGAIN_DEFAULT;
    }
    if (!gCam.ringDesc) {
        gCam.ringDesc = IOBufferMemoryDescriptor::inTaskWithOptions(
            kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryKernelUserShared),
            X1E_CAMERA_RING_TOTAL_BYTES, 4096u);
        if (!gCam.ringDesc) return false;
        if (gCam.ringDesc->prepare(kIODirectionInOut) != kIOReturnSuccess) {
            gCam.ringDesc->release();
            gCam.ringDesc = nullptr;
            return false;
        }
        gCam.ringVa = reinterpret_cast<uint8_t *>(gCam.ringDesc->getBytesNoCopy());
        memset(gCam.ringVa, 0, X1E_CAMERA_RING_TOTAL_BYTES);
    }
    return true;
}

static void formatStatus(char *out, size_t outSz)
{
    if (!out || outSz == 0u) return;
    if (!gCam.lock) {
        snprintf(out, outSz, "uninitialized");
        return;
    }
    IOLockLock(gCam.lock);
    const uint64_t frames = gCam.ctl ? gCam.ctl->frame_seq : 0ULL;
    const uint32_t pkts   = gCam.ctl ? gCam.ctl->csid_pkts : 0u;
    const uint32_t ecc    = gCam.ctl ? gCam.ctl->csid_ecc_err : 0u;
    const uint32_t crc    = gCam.ctl ? gCam.ctl->csid_crc_err : 0u;
    const uint32_t viol   = gCam.ctl ? gCam.ctl->vfe_bus_viol : 0u;
    const uint32_t ovf    = gCam.ctl ? gCam.ctl->vfe_bus_ovf  : 0u;
    const uint32_t fsr    = gCam.ctl ? gCam.ctl->smmu_fsr     : 0u;
    snprintf(out, outSz,
             "st=%u err=%d chip=%#06x rails=%#x/%#x cb=%u frames=%llu pkts=%u ecc=%u crc=%u viol=%#x ovf=%#x fsr=%#x cli=%u detail=\"%s\"",
             gCam.stage, gCam.lastErr, gCam.chipId, gCam.railOnMask, gCam.railFoundMask,
             gCam.smmuBank, static_cast<unsigned long long>(frames),
             pkts, ecc, crc, viol, ovf, fsr, gCam.clients, gCam.detail);
    IOLockUnlock(gCam.lock);
}

static int currentStage()
{
    return static_cast<int>(gCam.stage);
}

static int handleSysctlCtrl(int cmd)
{
    if (!gCam.lock) return ENODEV;
    IOLockLock(gCam.lock);
    (void)ensureBuffersAllocatedLocked();
    switch (cmd) {
    case 0: stopHardwareLocked(); break;
    case 1: (void)bringUpPowerAndClocksLocked(); break;
    case 2: (void)probeSensorLocked(); break;
    case 3: (void)bringUpPipelineLocked(); break;
    case 4: (void)startStreamingLocked(0u); break;
    case 5: (void)startStreamingLocked(1u); break; /* OV02C10 color bar test pattern */
    case 9: surveyReadOnlyLocked(); break;
    default: break;
    }
    IOLockUnlock(gCam.lock);
    return 0;
}

} /* namespace x1e_camera */

/* ---- IOService + IOUserClient for macOS CoreMediaIO Camera Extension ---- */
class X1ECameraUserClient : public IOUserClient {
    OSDeclareDefaultStructors(X1ECameraUserClient)
private:
    bool fStreaming = false;
public:
    bool initWithTask(task_t, void *, UInt32, OSDictionary *) override {
        return IOUserClient::init();
    }
    bool start(IOService *provider) override {
        if (!IOUserClient::start(provider)) return false;
        if (x1e_camera::gCam.lock) {
            IOLockLock(x1e_camera::gCam.lock);
            (void)x1e_camera::ensureBuffersAllocatedLocked();
            x1e_camera::gCam.clients++;
            if (x1e_camera::gCam.ctl) x1e_camera::gCam.ctl->clients = x1e_camera::gCam.clients;
            IOLockUnlock(x1e_camera::gCam.lock);
        }
        return true;
    }
    IOReturn clientClose() override {
        if (x1e_camera::gCam.lock) {
            IOLockLock(x1e_camera::gCam.lock);
            if (fStreaming) {
                fStreaming = false;
                if (x1e_camera::gCam.activeUsers > 0u)
                    x1e_camera::gCam.activeUsers--;
                if (x1e_camera::gCam.activeUsers == 0u)
                    x1e_camera::stopHardwareLocked();
            }
            if (x1e_camera::gCam.clients > 0u) x1e_camera::gCam.clients--;
            if (x1e_camera::gCam.ctl) x1e_camera::gCam.ctl->clients = x1e_camera::gCam.clients;
            IOLockUnlock(x1e_camera::gCam.lock);
        }
        terminate();
        return kIOReturnSuccess;
    }
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override {
        IOBufferMemoryDescriptor *d = nullptr;
        if (x1e_camera::gCam.lock) {
            IOLockLock(x1e_camera::gCam.lock);
            (void)x1e_camera::ensureBuffersAllocatedLocked();
            if (type == X1ECameraMemoryControl)   d = x1e_camera::gCam.ctlDesc;
            else if (type == X1ECameraMemoryRing) d = x1e_camera::gCam.ringDesc;
            if (d) d->retain();
            IOLockUnlock(x1e_camera::gCam.lock);
        }
        if (!d) return kIOReturnNoMemory;
        *memory  = d;
        *options = 0;
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *, OSObject *, void *) override {
        if (!x1e_camera::gCam.lock) return kIOReturnNotReady;
        IOReturn ret = kIOReturnSuccess;
        IOLockLock(x1e_camera::gCam.lock);
        (void)x1e_camera::ensureBuffersAllocatedLocked();
        switch (selector) {
        case X1ECameraMethodStart: {
            const uint32_t pat = (args && args->scalarInputCount >= 1u)
                ? static_cast<uint32_t>(args->scalarInput[0]) : 0u;
            if (x1e_camera::startStreamingLocked(pat)) {
                if (!fStreaming) {
                    fStreaming = true;
                    x1e_camera::gCam.activeUsers++;
                }
            } else {
                ret = kIOReturnIOError;
            }
            break;
        }
        case X1ECameraMethodStop:
            if (fStreaming) {
                fStreaming = false;
                if (x1e_camera::gCam.activeUsers > 0u)
                    x1e_camera::gCam.activeUsers--;
                if (x1e_camera::gCam.activeUsers == 0u)
                    x1e_camera::stopHardwareLocked();
            }
            break;
        case X1ECameraMethodSetControls:
            if (args && args->scalarInputCount >= 4u && x1e_camera::gCam.ctl) {
                __atomic_store_n(&x1e_camera::gCam.ctl->req_exposure,
                                 static_cast<uint32_t>(args->scalarInput[0]), __ATOMIC_RELEASE);
                __atomic_store_n(&x1e_camera::gCam.ctl->req_analog_gain,
                                 static_cast<uint32_t>(args->scalarInput[1]), __ATOMIC_RELEASE);
                __atomic_store_n(&x1e_camera::gCam.ctl->req_digital_gain,
                                 static_cast<uint32_t>(args->scalarInput[2]), __ATOMIC_RELEASE);
                __atomic_store_n(&x1e_camera::gCam.ctl->req_test_pattern,
                                 static_cast<uint32_t>(args->scalarInput[3]), __ATOMIC_RELEASE);
                __atomic_add_fetch(&x1e_camera::gCam.ctl->ctrl_gen, 1u, __ATOMIC_ACQ_REL);
            } else {
                ret = kIOReturnBadArgument;
            }
            break;
        case X1ECameraMethodSetFlip:
            if (args && args->scalarInputCount >= 2u && x1e_camera::gCam.ctl) {
                __atomic_store_n(&x1e_camera::gCam.ctl->req_hflip,
                                 args->scalarInput[0] ? 1u : 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&x1e_camera::gCam.ctl->req_vflip,
                                 args->scalarInput[1] ? 1u : 0u, __ATOMIC_RELEASE);
                __atomic_add_fetch(&x1e_camera::gCam.ctl->ctrl_gen, 1u, __ATOMIC_ACQ_REL);
            } else {
                ret = kIOReturnBadArgument;
            }
            break;
        case X1ECameraMethodGetStatus:
            if (args && args->scalarOutputCount >= 5u) {
                args->scalarOutput[0] = x1e_camera::gCam.ctl ? x1e_camera::gCam.ctl->state : 0u;
                args->scalarOutput[1] = x1e_camera::gCam.stage;
                args->scalarOutput[2] = x1e_camera::gCam.chipId;
                args->scalarOutput[3] = x1e_camera::gCam.ctl ? x1e_camera::gCam.ctl->frame_seq : 0ULL;
                args->scalarOutput[4] = static_cast<uint64_t>(static_cast<int64_t>(x1e_camera::gCam.lastErr));
            } else {
                ret = kIOReturnBadArgument;
            }
            break;
        default:
            ret = kIOReturnBadArgument;
            break;
        }
        IOLockUnlock(x1e_camera::gCam.lock);
        return ret;
    }
};

class X1ECamera : public IOService {
    OSDeclareDefaultStructors(X1ECamera)
public:
    bool publish() {
        if (!init()) return false;
        setProperty("NativeSandboxGrantProcess", "*");
        setProperty("X1ECameraSensor", "OmniVision OV02C10");
        setProperty("X1ECameraMode", "1928x1092@30 RAW10 GRBG (CSIPHY4 -> CSID_LITE0 -> VFE_LITE0)");
        IOService *root = IOService::getPlatform();
        if (!root || !attach(root)) return false;
        registerService();
        return true;
    }
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           OSDictionary *properties, IOUserClient **handler) override {
        auto *uc = new X1ECameraUserClient;
        if (!uc) return kIOReturnNoMemory;
        if (!uc->initWithTask(owningTask, securityID, type, properties) ||
            !uc->attach(this) || !uc->start(this)) {
            uc->release();
            return kIOReturnError;
        }
        *handler = uc;
        return kIOReturnSuccess;
    }
};

OSDefineMetaClassAndStructors(X1ECameraUserClient, IOUserClient)
OSDefineMetaClassAndStructors(X1ECamera, IOService)

namespace x1e_camera {

static void publishIfEnabled()
{
    if (!gCam.lock) gCam.lock = IOLockAlloc();
    uint32_t camEn = 1u;
    PE_parse_boot_argn("x1e-cam", &camEn, sizeof(camEn));
    if (camEn == 0u) {
        snprintf(gCam.detail, sizeof(gCam.detail), "disabled by boot-arg x1e-cam=0");
        return;
    }
    if (gCam.service) return;
    auto *svc = new X1ECamera;
    if (svc && svc->publish()) {
        gCam.service = svc;
        IOLog("[x1e-cam] published IOService X1ECamera (lazy bringup; debug.x1e_cam_ctrl=1..5,9)\n");
    } else if (svc) {
        svc->release();
    }
}

} /* namespace x1e_camera */
