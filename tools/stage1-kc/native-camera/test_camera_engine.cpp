/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * test_camera_engine.cpp — Host unit & hardware-simulation tests for
 * X1ECameraAbi.h and X1ECameraRegs.h + QcomRpmh.c.
 *
 * Build & run:
 *   clang -c -O2 -Wall -Wextra -Werror tools/stage1-kc/native-display/QcomRpmh.c -o /tmp/QcomRpmh.o
 *   clang++ -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *     tools/stage1-kc/native-camera/test_camera_engine.cpp /tmp/QcomRpmh.o \
 *     -o /tmp/test_camera_engine && /tmp/test_camera_engine
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <vector>

#include "../native-display/QcomRpmh.h"
#include "X1ECameraAbi.h"
#include "X1ECameraRegs.h"

namespace mock_hw {

struct Region {
    uint64_t phys;
    uint64_t size;
    std::vector<uint8_t> mem;
};

static std::vector<Region *> gRegions;
static std::map<uint16_t, uint8_t> gOvRegs;
static uint32_t gRpmhWrites = 0;
static std::map<uint32_t, uint32_t> gRpmhLastVal;
static std::vector<uint32_t> gCciQueue[2];
static std::vector<uint32_t> gCciReadFifo;
static uint16_t gOvCursor = 0;

static Region *findOrCreate(uint64_t phys, uint64_t sz)
{
    for (auto *r : gRegions) {
        if (r->phys == phys && r->size == sz) return r;
    }
    auto *r = new Region{ phys, sz, std::vector<uint8_t>(sz, 0) };
    gRegions.push_back(r);
    return r;
}

static inline void wr32Raw(Region *r, uint32_t off, uint32_t v)
{
    if (off + 4u <= r->size) memcpy(r->mem.data() + off, &v, 4u);
}

static inline uint32_t rd32Raw(Region *r, uint32_t off)
{
    uint32_t v = 0;
    if (off + 4u <= r->size) memcpy(&v, r->mem.data() + off, 4u);
    return v;
}

static void initCmdDb()
{
    Region *db = findOrCreate(x1e_cam_hw::kCmdDbPhys, x1e_cam_hw::kCmdDbSize);
    std::fill(db->mem.begin(), db->mem.end(), 0);
    wr32Raw(db, 0x00u, 1u);
    wr32Raw(db, 0x04u, QCOM_CMD_DB_MAGIC);

    uint32_t hdrOff = 0x08u;
    auto writeSlv = [&](uint16_t slvId, uint16_t hOff, uint16_t dOff, uint16_t cnt) {
        uint16_t vals[8] = { slvId, hOff, dOff, cnt, 1u, 0, 0, 0 };
        memcpy(db->mem.data() + hdrOff, vals, sizeof(vals));
        hdrOff += 16u;
    };

    writeSlv(3u, 0x000u, 0x400u, 2u); /* ARC */
    writeSlv(4u, 0x040u, 0x500u, 5u); /* VRM */
    writeSlv(5u, 0x100u, 0x600u, 1u); /* BCM */

    const uint32_t entryBase = 144u;
    auto writeEntry = [&](uint32_t relOff, const char *name, uint32_t addr, uint16_t auxLen, uint16_t auxOff) {
        uint8_t *p = db->mem.data() + entryBase + relOff;
        memset(p, 0, 24u);
        memcpy(p, name, strlen(name) < 8 ? strlen(name) : 8);
        memcpy(p + 16, &addr, 4u);
        memcpy(p + 20, &auxLen, 2u);
        memcpy(p + 22, &auxOff, 2u);
    };

    writeEntry(0x000u, "mxc.lvl",  0x30010u, 8u, 0x000u);
    writeEntry(0x018u, "mmcx.lvl", 0x30020u, 8u, 0x010u);
    uint16_t levels[4] = { 0, 64, 128, 256 };
    memcpy(db->mem.data() + entryBase + 0x400u + 0x000u, levels, sizeof(levels));
    memcpy(db->mem.data() + entryBase + 0x400u + 0x010u, levels, sizeof(levels));

    writeEntry(0x040u + 0 * 24u, "ldom3", 0x40100u, 0u, 0u);
    writeEntry(0x040u + 1 * 24u, "ldob7", 0x40200u, 0u, 0u);
    writeEntry(0x040u + 2 * 24u, "ldom1", 0x40300u, 0u, 0u);
    writeEntry(0x040u + 3 * 24u, "ldoc2", 0x40400u, 0u, 0u);
    writeEntry(0x040u + 4 * 24u, "ldoc1", 0x40500u, 0u, 0u);
    writeEntry(0x100u, "MM1", 0x50000u, 0u, 0u);
}

static void initHardwareRegions()
{
    initCmdDb();
    Region *rsc = findOrCreate(x1e_cam_hw::kAppsRscPhys, x1e_cam_hw::kAppsRscSize);
    wr32Raw(rsc, 0x00u, (3u << 16));

    Region *cci = findOrCreate(x1e_cam_hw::kCci1Phys, x1e_cam_hw::kCci1Size);
    wr32Raw(cci, x1e_cam_hw::kCciHwVersion, 0x01090000u);

    gOvRegs.clear();
    gOvRegs[0x300Au] = 0x56u;
    gOvRegs[0x300Bu] = 0x02u;
    gOvRegs[0x300Cu] = 0x43u;
}

static void processCciQueue(Region *cci, uint32_t q)
{
    auto &words = gCciQueue[q];
    if (words.empty()) return;
    if (q == 0u) {
        std::vector<uint8_t> bytes;
        for (size_t i = 1; i + 1 < words.size(); ++i) {
            uint32_t w = words[i];
            for (int b = 0; b < 4; ++b)
                bytes.push_back(static_cast<uint8_t>((w >> (b * 8)) & 0xFFu));
        }
        if (!bytes.empty() && (bytes[0] & 0xFu) == x1e_cam_hw::kCciCmdWrite) {
            uint32_t len = (bytes[0] >> 4) & 0xFu;
            if (len >= 2u && 1u + len <= bytes.size()) {
                uint16_t reg = (static_cast<uint16_t>(bytes[1]) << 8) | bytes[2];
                gOvCursor = reg;
                for (uint32_t k = 2u; k < len; ++k)
                    gOvRegs[static_cast<uint16_t>(reg + (k - 2u))] = bytes[1u + k];
            }
        }
        wr32Raw(cci, x1e_cam_hw::kCciIrqStatus0, x1e_cam_hw::kCciIrqM1Q0Report);
    } else {
        uint32_t len = (words.size() >= 2u) ? ((words[1] >> 4) & 0xFFu) : 0u;
        gCciReadFifo.clear();
        std::vector<uint8_t> resp;
        resp.push_back(0xAAu);
        for (uint32_t i = 0; i < len; ++i)
            resp.push_back(gOvRegs[static_cast<uint16_t>(gOvCursor + i)]);
        while (resp.size() % 4u != 0u) resp.push_back(0u);
        for (size_t i = 0; i < resp.size(); i += 4u) {
            uint32_t w = resp[i] | (uint32_t(resp[i + 1]) << 8) |
                         (uint32_t(resp[i + 2]) << 16) | (uint32_t(resp[i + 3]) << 24);
            gCciReadFifo.push_back(w);
        }
        wr32Raw(cci, x1e_cam_hw::cciReadBufLvl(1u), static_cast<uint32_t>(gCciReadFifo.size()));
        wr32Raw(cci, x1e_cam_hw::kCciIrqStatus0, x1e_cam_hw::kCciIrqM1RdDone);
    }
    words.clear();
    wr32Raw(cci, x1e_cam_hw::cciCurWordCnt(1u, q), 0u);
}

static void onWrite(uint64_t phys, uint32_t off, uint32_t val)
{
    Region *r = nullptr;
    for (auto *cand : gRegions) {
        if (cand->phys == phys) { r = cand; break; }
    }
    assert(r != nullptr);
    wr32Raw(r, off, val);

    if (phys == x1e_cam_hw::kAppsRscPhys) {
        const QcomRscLayout l = qcom_rsc_layout(3u << 16);
        const uint32_t base = x1e_cam_hw::kAppsRscTcsOff;
        if (off == base + l.tcs_stride * 1u + l.control && (val & (1u << 24))) {
            const uint32_t en = rd32Raw(r, base + l.tcs_stride * 1u + l.cmd_enable);
            for (uint32_t c = 0; c < 4u; ++c) {
                if (en & (1u << c)) {
                    uint32_t a = rd32Raw(r, base + l.tcs_stride * 1u + l.cmd_addr + c * l.cmd_stride);
                    uint32_t d = rd32Raw(r, base + l.tcs_stride * 1u + l.cmd_data + c * l.cmd_stride);
                    gRpmhLastVal[a] = d;
                    gRpmhWrites++;
                }
            }
            wr32Raw(r, base + l.irq_status, (1u << 1));
        } else if (off == base + l.irq_clear) {
            wr32Raw(r, base + l.irq_status, rd32Raw(r, base + l.irq_status) & ~val);
        }
    } else if (phys == x1e_cam_hw::kCamccPhys) {
        if (off == x1e_cam_hw::kCamccPll0 + x1e_cam_hw::kPllOpmode && (val & 1u)) {
            wr32Raw(r, x1e_cam_hw::kCamccPll0 + x1e_cam_hw::kPllMode,
                    rd32Raw(r, x1e_cam_hw::kCamccPll0 + x1e_cam_hw::kPllMode) | (1u << 31));
        }
        if (off == x1e_cam_hw::kCamccTitanTopGdsc) {
            if ((val & 1u) == 0u) {
                wr32Raw(r, off, val | (1u << 31));
                wr32Raw(r, off + 4u, (1u << 16));
            } else {
                wr32Raw(r, off, val & ~(1u << 31));
                wr32Raw(r, off + 4u, (1u << 17));
            }
        }
    } else if (phys == x1e_cam_hw::kCci1Phys) {
        if (off == x1e_cam_hw::kCciResetCmd) {
            wr32Raw(r, x1e_cam_hw::kCciIrqStatus0, x1e_cam_hw::kCciIrqRstDoneAck);
        } else if (off == x1e_cam_hw::kCciIrqClear0) {
            wr32Raw(r, x1e_cam_hw::kCciIrqStatus0, rd32Raw(r, x1e_cam_hw::kCciIrqStatus0) & ~val);
        } else if (off == x1e_cam_hw::cciLoadData(1u, 0u)) {
            gCciQueue[0].push_back(val);
            wr32Raw(r, x1e_cam_hw::cciCurWordCnt(1u, 0u), static_cast<uint32_t>(gCciQueue[0].size()));
        } else if (off == x1e_cam_hw::cciLoadData(1u, 1u)) {
            gCciQueue[1].push_back(val);
            wr32Raw(r, x1e_cam_hw::cciCurWordCnt(1u, 1u), static_cast<uint32_t>(gCciQueue[1].size()));
        } else if (off == x1e_cam_hw::kCciQueueStart) {
            if (val & (1u << 2)) processCciQueue(r, 0u);
            if (val & (1u << 3)) processCciQueue(r, 1u);
        }
    }
}

static uint32_t onRead(uint64_t phys, uint32_t off)
{
    Region *r = nullptr;
    for (auto *cand : gRegions) {
        if (cand->phys == phys) { r = cand; break; }
    }
    assert(r != nullptr);
    if (phys == x1e_cam_hw::kCci1Phys && off == x1e_cam_hw::cciReadData(1u)) {
        if (gCciReadFifo.empty()) return 0u;
        uint32_t v = gCciReadFifo.front();
        gCciReadFifo.erase(gCciReadFifo.begin());
        return v;
    }
    return rd32Raw(r, off);
}

} /* namespace mock_hw */

struct SimMmio {
    uint64_t phys = 0;
    uint64_t size = 0;
    bool open(uint64_t p, uint64_t s) { phys = p; size = s; mock_hw::findOrCreate(p, s); return true; }
    uint32_t rd32(uint32_t off) const { return mock_hw::onRead(phys, off); }
    void wr32(uint32_t off, uint32_t v) const { mock_hw::onWrite(phys, off, v); }
};

static void testPureProtocolEncoders()
{
    static_assert(X1E_CAMERA_RAW_WIDTH == 1928u);
    static_assert(X1E_CAMERA_RAW_HEIGHT == 1092u);
    static_assert(X1E_CAMERA_RAW_STRIDE % 16u == 0u);
    static_assert(X1E_CAMERA_RAW_STRIDE >= (X1E_CAMERA_RAW_WIDTH * 10u) / 8u);
    static_assert(X1E_CAMERA_SLOT_BYTES % 4096u == 0u);
    static_assert(X1E_CAMERA_SLOT_BYTES >= X1E_CAMERA_RAW_STRIDE * X1E_CAMERA_RAW_HEIGHT);
    static_assert(X1E_CAMERA_RING_TOTAL_BYTES <= 6u * 2u * 1024u * 1024u);

    assert(x1e_cam_hw::tlmmEncodeCfg(1u, 16u, x1e_cam_hw::kTlmmPullNone, false) == ((1u << 2) | (7u << 6)));
    assert(x1e_cam_hw::tlmmEncodeCfg(1u, 2u, x1e_cam_hw::kTlmmPullUp, false) == (3u | (1u << 2)));
    assert(x1e_cam_hw::tlmmEncodeCfg(0u, 2u, x1e_cam_hw::kTlmmPullNone, true) == (1u << 9));
    // X1E80100 AON-capable pins (egpio_present=bit 11): tlmmApplyCfg must set egpio_enable=bit 12 (0x807 -> 0x1807)
    assert(x1e_cam_hw::tlmmApplyCfg(0x807u, 1u, 2u, x1e_cam_hw::kTlmmPullUp, false) == 0x1807u);
    assert(x1e_cam_hw::tlmmApplyCfg(0x800u, 0u, 2u, x1e_cam_hw::kTlmmPullNone, true) == (0x1800u | (1u << 9)));
    // Non-eGPIO pin (bit 11 clear): bit 12 must stay 0
    assert(x1e_cam_hw::tlmmApplyCfg(0x000u, 1u, 2u, x1e_cam_hw::kTlmmPullUp, false) == 0x007u);

    assert(x1e_cam_hw::csiphyCalcSettleCnt(400000000ULL, 400000000u) == 31u);
    assert(x1e_cam_hw::csiphyCalcSettleCnt(400000000ULL, 266666667u) == 18u);

    const uint32_t rxCfg0 = x1e_cam_hw::csidEncodeRxCfg0(2u, x1e_cam_hw::kCsiphy4Index);
    assert((rxCfg0 & 3u) == 1u);
    assert(((rxCfg0 >> 4) & 0xFu) == 0u);
    assert(((rxCfg0 >> 8) & 0xFu) == 1u);
    assert(((rxCfg0 >> 20) & 0xFu) == 5u);

    const uint32_t rdi0 = x1e_cam_hw::csidEncodeRdi0Cfg0(x1e_cam_hw::kMipiDtRaw10, 0u, true);
    assert(((rdi0 >> 12) & 0xFu) == 0xFu);
    assert(((rdi0 >> 16) & 0x3Fu) == 0x2Bu);
    assert(((rdi0 >> 22) & 0x1Fu) == 0u);
    assert((rdi0 & (1u << 31)) != 0u);

    const uint32_t imgCfg0 = x1e_cam_hw::vfeEncodeImgCfg0(X1E_CAMERA_RAW_HEIGHT, X1E_CAMERA_RAW_STRIDE);
    assert((imgCfg0 >> 16) == 1092u);
    assert((imgCfg0 & 0xFFFFu) == (2416u >> 4));

    uint32_t w[3] = {};
    const uint8_t regWrite3[3] = { 0x01u, 0x00u, 0x01u };
    assert(x1e_cam_hw::cciPackWriteWords(regWrite3, 3u, w) == 1u);
    assert(w[0] == (0x39u | (0x01u << 8) | (0x00u << 16) | (0x01u << 24)));
    assert(x1e_cam_hw::cciPackWriteWords(regWrite3, 0u, w) == 0u);
    assert(x1e_cam_hw::cciPackWriteWords(regWrite3, 11u, w) == 0u);

    assert(x1e_cam_hw::kCsidLite0Id == 2u);
    assert(x1e_cam_hw::csidWrapIoPathCfg0(x1e_cam_hw::kCsidLite0Id) == 0x08u);
    assert(x1e_cam_hw::kCamssNumSids == 2u);
    assert(x1e_cam_hw::smmuEncodeSmr(0x0800u, 0x0060u) == (0x80000000u | (0x0060u << 16) | 0x0800u));
    assert(x1e_cam_hw::smmuEncodeSmr(0x18A0u, 0x0000u) == (0x80000000u | 0x18A0u));
    // Regression guard: NO two CAMSS SMRs may overlap on ARM SMMUv2 (overlapping SMRs hang EL2 Apps SMMU)
    for (uint32_t a = 0; a < x1e_cam_hw::kCamssNumSids; ++a) {
        for (uint32_t b = a + 1u; b < x1e_cam_hw::kCamssNumSids; ++b) {
            const uint16_t s1 = x1e_cam_hw::kCamssSids[a].sid, m1 = x1e_cam_hw::kCamssSids[a].mask;
            const uint16_t s2 = x1e_cam_hw::kCamssSids[b].sid, m2 = x1e_cam_hw::kCamssSids[b].mask;
            assert(((s1 ^ s2) & static_cast<uint16_t>(~(m1 | m2))) != 0u);
        }
    }

    assert(sizeof(x1e_cam_hw::kOv02c10BaseRegs) / sizeof(x1e_cam_hw::kOv02c10BaseRegs[0]) == 199u);
    assert(sizeof(x1e_cam_hw::kOv02c10Lane2Regs) / sizeof(x1e_cam_hw::kOv02c10Lane2Regs[0]) == 23u);
    printf("PASS: testPureProtocolEncoders\n");
}

static void testFullHardwareStateMachineSimulation()
{
    mock_hw::initHardwareRegions();
    mock_hw::gRpmhWrites = 0;
    mock_hw::gRpmhLastVal.clear();

    auto *db = mock_hw::findOrCreate(x1e_cam_hw::kCmdDbPhys, x1e_cam_hw::kCmdDbSize);
    QcomRpmhResource res{};
    uint32_t idx = 0;
    assert(qcom_cmd_db_find(db->mem.data(), db->size, "mxc.lvl", &res) == 0 && res.address == 0x30010u);
    assert(qcom_rpmh_level_index(&res, 0xFFFFFFFFu, &idx) == 0 && idx == 3u);
    assert(qcom_cmd_db_find(db->mem.data(), db->size, "mmcx.lvl", &res) == 0 && res.address == 0x30020u);
    assert(qcom_cmd_db_find(db->mem.data(), db->size, "MM1", &res) == 0 && res.address == 0x50000u);

    const uint32_t wantAddrs[5] = { 0x40100u, 0x40200u, 0x40300u, 0x40400u, 0x40500u };
    SimMmio rsc;
    rsc.open(x1e_cam_hw::kAppsRscPhys, x1e_cam_hw::kAppsRscSize);
    const QcomRscLayout layout = qcom_rsc_layout(rsc.rd32(0x00u));

    auto sendBatch = [&](const uint32_t *a, const uint32_t *v, unsigned cnt) {
        QcomRpmhWrite w[24];
        unsigned nw = qcom_rpmh_active_request(&layout, 1u, a, v, cnt, w, 24u);
        assert(nw > 0u);
        for (unsigned i = 0; i < nw; ++i)
            rsc.wr32(x1e_cam_hw::kAppsRscTcsOff + w[i].offset, w[i].value);
        assert((rsc.rd32(x1e_cam_hw::kAppsRscTcsOff + layout.irq_status) & (1u << 1)) != 0u);
        unsigned nf = qcom_rpmh_finish(&layout, 1u, w, 24u);
        for (unsigned i = 0; i < nf; ++i)
            rsc.wr32(x1e_cam_hw::kAppsRscTcsOff + w[i].offset, w[i].value);
    };

    for (uint32_t i = 0; i < x1e_cam_hw::kNumCameraRails; ++i) {
        assert(qcom_cmd_db_find(db->mem.data(), db->size, x1e_cam_hw::kCameraRails[i].cmdDbName, &res) == 0);
        assert(res.address == wantAddrs[i]);
        uint32_t a[3] = { res.address + 0u, res.address + 8u, res.address + 4u };
        uint32_t v[3] = { x1e_cam_hw::kCameraRails[i].millivolts, x1e_cam_hw::kCameraRails[i].mode, 1u };
        sendBatch(a, v, 3u);
    }
    assert(mock_hw::gRpmhWrites == 15u);
    assert(mock_hw::gRpmhLastVal[0x40100u] == 1800u && mock_hw::gRpmhLastVal[0x40104u] == 1u);
    assert(mock_hw::gRpmhLastVal[0x40200u] == 2800u && mock_hw::gRpmhLastVal[0x40204u] == 1u);
    assert(mock_hw::gRpmhLastVal[0x40300u] == 1200u && mock_hw::gRpmhLastVal[0x40304u] == 1u);
    assert(mock_hw::gRpmhLastVal[0x40400u] ==  880u && mock_hw::gRpmhLastVal[0x40404u] == 1u);
    assert(mock_hw::gRpmhLastVal[0x40500u] == 1200u && mock_hw::gRpmhLastVal[0x40504u] == 1u);

    SimMmio cci;
    cci.open(x1e_cam_hw::kCci1Phys, x1e_cam_hw::kCci1Size);
    cci.wr32(x1e_cam_hw::kCciResetCmd, x1e_cam_hw::kCciResetAllMask);
    assert((cci.rd32(x1e_cam_hw::kCciIrqStatus0) & x1e_cam_hw::kCciIrqRstDoneAck) != 0u);
    cci.wr32(x1e_cam_hw::kCciIrqClear0, 0xFFFFFFFFu);

    uint8_t addrMsg[2] = { 0x30u, 0x0Au };
    uint32_t words[3] = {};
    assert(x1e_cam_hw::cciPackWriteWords(addrMsg, 2u, words) == 1u);
    cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), x1e_cam_hw::kCciCmdSetParam | (0x36u << 4));
    cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), words[0]);
    cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), x1e_cam_hw::kCciCmdReport | x1e_cam_hw::kCciCmdReportIrqEn);
    cci.wr32(x1e_cam_hw::kCciQueueStart, (1u << 2));
    assert((cci.rd32(x1e_cam_hw::kCciIrqStatus0) & x1e_cam_hw::kCciIrqM1Q0Report) != 0u);
    cci.wr32(x1e_cam_hw::kCciIrqClear0, 0xFFFFFFFFu);

    cci.wr32(x1e_cam_hw::cciLoadData(1u, 1u), x1e_cam_hw::kCciCmdSetParam | (0x36u << 4));
    cci.wr32(x1e_cam_hw::cciLoadData(1u, 1u), x1e_cam_hw::kCciCmdRead | (3u << 4));
    cci.wr32(x1e_cam_hw::kCciQueueStart, (1u << 3));
    assert((cci.rd32(x1e_cam_hw::kCciIrqStatus0) & x1e_cam_hw::kCciIrqM1RdDone) != 0u);
    assert(cci.rd32(x1e_cam_hw::cciReadBufLvl(1u)) == 1u);
    uint32_t rawWord = cci.rd32(x1e_cam_hw::cciReadData(1u));
    uint32_t chipId = (((rawWord >> 8) & 0xFFu) << 16) |
                      (((rawWord >> 16) & 0xFFu) << 8) |
                      ((rawWord >> 24) & 0xFFu);
    assert(chipId == x1e_cam_hw::kOv02c10ChipId);

    auto writeOv = [&](uint16_t reg, uint8_t val) {
        uint8_t msg[3] = { static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFFu), val };
        uint32_t pw[3] = {};
        assert(x1e_cam_hw::cciPackWriteWords(msg, 3u, pw) == 1u);
        cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), x1e_cam_hw::kCciCmdSetParam | (0x36u << 4));
        cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), pw[0]);
        cci.wr32(x1e_cam_hw::cciLoadData(1u, 0u), x1e_cam_hw::kCciCmdReport | x1e_cam_hw::kCciCmdReportIrqEn);
        cci.wr32(x1e_cam_hw::kCciQueueStart, (1u << 2));
        assert((cci.rd32(x1e_cam_hw::kCciIrqStatus0) & x1e_cam_hw::kCciIrqM1Q0Report) != 0u);
        cci.wr32(x1e_cam_hw::kCciIrqClear0, 0xFFFFFFFFu);
    };
    for (const auto &rv : x1e_cam_hw::kOv02c10BaseRegs) writeOv(rv.reg, rv.val);
    for (const auto &rv : x1e_cam_hw::kOv02c10Lane2Regs) writeOv(rv.reg, rv.val);
    writeOv(x1e_cam_hw::kOv02c10RegStreamCtrl, 1u);

    assert(mock_hw::gOvRegs[0x3808u] == 0x07u && mock_hw::gOvRegs[0x3809u] == 0x88u);
    assert(mock_hw::gOvRegs[0x380Au] == 0x04u && mock_hw::gOvRegs[0x380Bu] == 0x44u);
    assert(mock_hw::gOvRegs[0x0305u] == 0x90u);
    assert(mock_hw::gOvRegs[0x0100u] == 0x01u);

    SimMmio camcc;
    camcc.open(x1e_cam_hw::kCamccPhys, x1e_cam_hw::kCamccSize);
    camcc.wr32(x1e_cam_hw::kCamccPll0 + x1e_cam_hw::kPllOpmode, 1u);
    assert((camcc.rd32(x1e_cam_hw::kCamccPll0 + x1e_cam_hw::kPllMode) & (1u << 31)) != 0u);
    camcc.wr32(x1e_cam_hw::kCamccTitanTopGdsc, 0u);
    assert((camcc.rd32(x1e_cam_hw::kCamccTitanTopGdsc + 4u) & (1u << 16)) != 0u);

    for (auto *r : mock_hw::gRegions) delete r;
    mock_hw::gRegions.clear();
    printf("PASS: testFullHardwareStateMachineSimulation\n");
}

int main()
{
    testPureProtocolEncoders();
    testFullHardwareStateMachineSimulation();
    printf("ALL CAMERA ENGINE HOST TESTS PASSED!\n");
    return 0;
}
