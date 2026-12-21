/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1ESensors.h: Clean-room Qualcomm QMI_SNS_CLIENT_SVC (service 0x190) client
 * over X1EQrtrProbe (IPCRTR GLINK).
 *
 * Protocol specification (public Qualcomm SEE / QMI_SNS_CLIENT_SVC v01 + Protobuf):
 *   - QMI header: type(1), txn(2), msg_id(2), len(2)
 *   - QMI_SNS_CLIENT_REQ_V01 = 0x0020 (TLV 0x01: u16 count + Protobuf payload)
 *   - QMI_SNS_CLIENT_RESP_V01 = 0x0020 (TLV 0x02 result, 0x10 client_id, 0x11 err)
 *   - QMI_SNS_CLIENT_REPORT_IND_V01 = 0x0021 / 0x0022 (TLV 0x02: u16 count + Protobuf event)
 *   - SUID Lookup sensor well-known SUID: {0xabababababababab, 0xabababababababab}, msg_id=512
 *   - On-change sensor config: msg_id=514; streaming config: msg_id=513; sensor data event: msg_id=1025
 *
 * Verified live against Yoga Slim 7x (X1E80100) ADSP QMI_SNS_CLIENT_SVC (node 5).
 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#include <string.h>
#else
#include <stdio.h>
#include <string.h>
#endif

#include "X1EQrtrProbe.h"

namespace x1e_sns {

static constexpr uint32_t kLocalPort       = 19u; // SUID lookup + ambient_light client
static constexpr uint32_t kLocalPortColor  = 20u; // color / rgb client (isolated from ALS)
static constexpr uint16_t kQmiClientReq    = 0x0020u;
static constexpr uint16_t kQmiReportInd1   = 0x0021u;
static constexpr uint16_t kQmiReportInd2   = 0x0022u;
static constexpr uint32_t kMsgAttrReq      = 1u;
static constexpr uint32_t kMsgAttrEvent    = 128u;
static constexpr uint32_t kMsgSuidReq      = 512u;
static constexpr uint32_t kMsgStreamCfg    = 513u;
static constexpr uint32_t kMsgOnChangeCfg  = 514u;
static constexpr uint32_t kMsgSuidEvent    = 768u;
static constexpr uint32_t kMsgSensorEvent  = 1025u;
static constexpr uint64_t kSuidLookupWord  = 0xABABABABABABABABULL;

// SNS_STD_SENSOR_ATTRID_STREAM_TYPE values
static constexpr uint8_t kStreamUnknown   = 0xFFu;
static constexpr uint8_t kStreamStreaming = 0u;
static constexpr uint8_t kStreamOnChange  = 1u;

struct Suid {
    uint64_t lo;
    uint64_t hi;
};

static inline bool suidEq(const Suid &a, const Suid &b)
{
    return a.lo == b.lo && a.hi == b.hi;
}

static inline bool suidNonZero(const Suid &s)
{
    return s.lo != 0u || s.hi != 0u;
}

struct State {
    uint8_t  active;
    uint8_t  alsSubscribed;
    uint8_t  colorSubscribed;
    uint8_t  alsStreamType;
    uint8_t  colorStreamType;
    uint8_t  hasLux;
    uint8_t  hasColor;
    uint16_t nextTxn;
    uint32_t reqSent;
    uint32_t respOk;
    uint32_t respErr;
    uint32_t indRx;
    uint32_t suidEvents;
    uint32_t alsFound;
    uint32_t colorFound;
    uint32_t rgbFound;
    uint32_t proxFound;
    uint32_t regFound;
    uint32_t suidSelfFound;
    Suid     alsSuid;
    Suid     colorSuid;
    Suid     rgbSuid;
    uint32_t alsEvents;
    uint32_t colorEvents;
    uint32_t attrEvents;
    uint32_t lastNData;
    uint32_t lastCentis[6];
    uint32_t lastColorNData;
    uint32_t lastColorCentis[6];
    uint32_t cachedLuxCentis;
    uint16_t cachedCctK;
    uint16_t cachedChromX;
    uint16_t cachedChromY;
    int32_t  lastLuxMilli;
    char     colorName[48];
    char     colorVendor[32];
    void (*onAlsSample)(void *ctx, uint32_t luxCentis, uint16_t cctKelvin,
                        uint16_t chromX10k, uint16_t chromY10k);
    void    *alsCtx;
    char     seenTypes[240];
};

// Pure-integer IEEE-754 float32 -> scaled integer converter (safe under -mgeneral-regs-only).
static inline uint32_t f32BitsToScaled(uint32_t bits, uint64_t scale, uint32_t maxVal)
{
    if (bits & 0x80000000u) return 0u; // negative
    const uint32_t expField = (bits >> 23) & 0xFFu;
    const uint32_t frac = bits & 0x7FFFFFu;
    if (expField == 0u || expField == 0xFFu) return 0u;
    const int32_t exp = static_cast<int32_t>(expField) - 127;
    if (exp < -20) return 0u;
    if (exp > 20) return maxVal;
    const uint64_t mant = (1ULL << 23) | frac;
    const uint64_t scaled = mant * scale;
    const int32_t shift = 23 - exp;
    uint64_t val = 0u;
    if (shift >= 63) {
        val = 0u;
    } else if (shift > 0) {
        val = (scaled + (1ULL << (shift - 1))) >> shift;
    } else if (shift == 0) {
        val = scaled;
    } else {
        const int32_t lsh = -shift;
        if (lsh >= 24) return maxVal;
        val = scaled << lsh;
    }
    if (val > maxVal) val = maxVal;
    return static_cast<uint32_t>(val);
}

static inline uint32_t f32BitsToCentis(uint32_t bits)
{
    return f32BitsToScaled(bits, 100ULL, 10000000u);
}

// Pure-integer McCamy CCT approximation from CIE 1931 (x, y) in 1e-4 units.
// Valid for daylight/blackbody loci (1500..25000 K); falls back to 6500 K outside range.
static inline uint16_t chromXyToCctKelvin(uint16_t x10k, uint16_t y10k)
{
    const int64_t denom = 1858LL - static_cast<int64_t>(y10k);
    if (denom > -100LL && denom < 100LL) return 6500u;
    // n in Q16: n = (x - 0.3320) / (0.1858 - y)
    const int64_t num = (static_cast<int64_t>(x10k) - 3320LL) * 65536LL;
    int64_t n = num / denom;
    if (n < -4LL * 65536LL) n = -4LL * 65536LL;
    if (n >  4LL * 65536LL) n =  4LL * 65536LL;
    const int64_t n2 = (n * n) / 65536LL;
    const int64_t n3 = (n2 * n) / 65536LL;
    // CCT = 437*n^3 + 3601*n^2 + 6861*n + 5517
    const int64_t cct = (437LL * n3) / 65536LL + (3601LL * n2) / 65536LL + (6861LL * n) / 65536LL + 5517LL;
    if (cct < 1500LL) return 1500u;
    if (cct > 25000LL) return 25000u;
    return static_cast<uint16_t>(cct);
}

// Pure-integer CIE 1931 Daylight locus y_D(x) in 1e-4 units:
//   y_D(x) = -3.000 * x^2 + 2.870 * x - 0.275
// Exact at D65 (x=3127 -> y_D=3291 vs 3290) and tracks natural white across 2700..9000 K.
static inline uint16_t daylightLocusY10k(uint16_t x10k)
{
    const int64_t x = static_cast<int64_t>(x10k);
    const int64_t y = (-3LL * x * x + 5000LL) / 10000LL + (287LL * x + 50LL) / 100LL - 2750LL;
    if (y < 2000LL) return 2000u;
    if (y > 5000LL) return 5000u;
    return static_cast<uint16_t>(y);
}

// Calibrate raw TCS3408/TCS3701 color sensor output before feeding macOS CoreBrightness True Tone:
//   1. Clamp chromaticity x to natural ambient range [3050..4450] (~2900..7000 K).
//   2. Clamp y within +/-0.0025 (+/-25) of CIE Daylight locus y_D(x), removing TCS3408's
//      low-y magenta/purple tint bias (e.g. raw xy=(0.3092, 0.3198) sits -0.0092 below D65).
//   3. Smoothly attenuate toward neutral D65 (3127, 3290) at low lux:
//        <= 15.00 lux -> exact D65 (eliminates low-SNR dim-room color drift),
//        15..60 lux   -> linear blend from D65 to calibrated ambient,
//        >= 60.00 lux -> full calibrated ambient on the Daylight locus.
//   4. Recompute consistent CCT from calibrated (x, y).
static inline void calibrateAlsColor(uint32_t luxCentis,
                                     uint16_t rawCctK, uint16_t rawX10k, uint16_t rawY10k,
                                     uint16_t &outCctK, uint16_t &outX10k, uint16_t &outY10k)
{
    (void)rawCctK;
    static constexpr uint16_t kD65X = 3127u;
    static constexpr uint16_t kD65Y = 3290u;
    static constexpr uint16_t kD65Cct = 6500u;
    static constexpr uint32_t kLowLuxCentis  = 1500u; // 15.00 lux
    static constexpr uint32_t kFullLuxCentis = 6000u; // 60.00 lux

    if (luxCentis <= kLowLuxCentis || rawX10k < 1000u || rawX10k > 8000u ||
        rawY10k < 1000u || rawY10k > 8000u) {
        outX10k = kD65X;
        outY10k = kD65Y;
        outCctK = kD65Cct;
        return;
    }

    uint16_t cx = rawX10k;
    if (cx < 3050u) cx = 3050u;
    if (cx > 4450u) cx = 4450u;

    const uint16_t yD = daylightLocusY10k(cx);
    const uint16_t yLo = (yD > 25u) ? static_cast<uint16_t>(yD - 25u) : 0u;
    const uint16_t yHi = static_cast<uint16_t>(yD + 25u);
    uint16_t cy = rawY10k;
    if (cy < yLo) cy = yLo;
    if (cy > yHi) cy = yHi;

    if (luxCentis < kFullLuxCentis) {
        const uint32_t span = kFullLuxCentis - kLowLuxCentis;
        const uint32_t w = luxCentis - kLowLuxCentis;
        const int64_t bx = static_cast<int64_t>(kD65X) +
            ((static_cast<int64_t>(cx) - static_cast<int64_t>(kD65X)) * static_cast<int64_t>(w)) /
            static_cast<int64_t>(span);
        const int64_t by = static_cast<int64_t>(kD65Y) +
            ((static_cast<int64_t>(cy) - static_cast<int64_t>(kD65Y)) * static_cast<int64_t>(w)) /
            static_cast<int64_t>(span);
        cx = static_cast<uint16_t>(bx);
        cy = static_cast<uint16_t>(by);
    }

    outX10k = cx;
    outY10k = cy;
    outCctK = chromXyToCctKelvin(cx, cy);
}

// Throttle steady-state 10 Hz TCS3408 indications before HID delivery to cut corebrightnessd wakeups:
//   - Large lux jump (>= 20% and >= 5.00 lux): deliver at >= 250 ms spacing.
//   - Moderate change (>= 5% / >= 1.00 lux or |dx|>=45 or |dy|>=35): deliver at >= 1000 ms.
//   - Steady state: heartbeat at >= 3000 ms (cuts steady wakeups by 96.7%).
static inline bool shouldDeliverAlsSample(uint64_t nowMs, uint64_t lastSentMs, bool hasSent,
                                          uint32_t luxC, uint32_t prevLuxC,
                                          uint16_t cx, uint16_t prevCx,
                                          uint16_t cy, uint16_t prevCy)
{
    if (!hasSent || nowMs < lastSentMs)
        return true;
    const uint64_t dt = nowMs - lastSentMs;
    const uint32_t dLux = (luxC >= prevLuxC) ? (luxC - prevLuxC) : (prevLuxC - luxC);
    const uint32_t dx = (cx >= prevCx) ? (cx - prevCx) : (prevCx - cx);
    const uint32_t dy = (cy >= prevCy) ? (cy - prevCy) : (prevCy - cy);

    const bool bigLux = (dLux >= 500u) && (prevLuxC == 0u || dLux * 5u >= prevLuxC);
    if (bigLux)
        return dt >= 250u;

    const bool modChange = (dLux >= 100u && (prevLuxC == 0u || dLux * 20u >= prevLuxC)) ||
                           (dx >= 45u) || (dy >= 35u);
    if (modChange)
        return dt >= 1000u;

    return dt >= 3000u;
}

// Pure-integer temporal stabilizer for True Tone + Auto-Brightness:
//   - Smooths lux (tau=600 ms) so short shadows/flicker don't jerk brightness or low-lux D65 blend.
//   - Smooths calibrated CIE (x, y) slowly (tau=6000 ms, Q8 fixed-point, dt capped <=2000 ms) to
//     absorb async als/color arrival skew, screen reflection off user, and sensor jitter.
//   - Holds committed (sentChromX, sentChromY, sentCctK) locked inside a deadband
//     (|dx|<45, |dy|<35, ~100-130 K) so CoreBrightness never hunts back and forth on small noise
//     or brightness-only updates, while smoothly tracking genuine lighting transitions.
struct AlsStabilizer {
    bool     initialized;
    uint64_t lastUpdateMs;
    uint64_t lastSentMs;
    uint64_t emaLuxQ8;
    uint64_t emaX10kQ8;
    uint64_t emaY10kQ8;
    uint32_t sentLuxCentis;
    uint16_t sentChromX;
    uint16_t sentChromY;
    uint16_t sentCctK;
};

static inline void resetAlsStabilizer(AlsStabilizer &st)
{
    memset(&st, 0, sizeof(st));
}

static inline bool stabilizeAlsSample(AlsStabilizer &st, uint64_t nowMs,
                                      uint32_t rawLuxC, uint16_t rawCctK,
                                      uint16_t rawX10k, uint16_t rawY10k,
                                      uint32_t &outLuxC, uint16_t &outCctK,
                                      uint16_t &outX10k, uint16_t &outY10k)
{
    static constexpr uint64_t kTauLuxMs       = 600ULL;
    static constexpr uint64_t kMaxDtLuxMs     = 1000ULL;
    static constexpr uint64_t kTauChromMs     = 6000ULL;
    static constexpr uint64_t kMaxDtChromMs   = 2000ULL;
    static constexpr uint32_t kChromDeadbandX = 45u; // 0.0045 CIE x (~100-130 K)
    static constexpr uint32_t kChromDeadbandY = 35u; // 0.0035 CIE y

    if (rawLuxC > 10000000u) rawLuxC = 10000000u;

    if (!st.initialized || nowMs < st.lastUpdateMs) {
        uint16_t tCct = 6500u, tX = 3127u, tY = 3290u;
        calibrateAlsColor(rawLuxC, rawCctK, rawX10k, rawY10k, tCct, tX, tY);
        st.initialized   = true;
        st.lastUpdateMs  = nowMs;
        st.lastSentMs    = nowMs;
        st.emaLuxQ8      = static_cast<uint64_t>(rawLuxC) << 8;
        st.emaX10kQ8     = static_cast<uint64_t>(tX) << 8;
        st.emaY10kQ8     = static_cast<uint64_t>(tY) << 8;
        st.sentLuxCentis = rawLuxC;
        st.sentChromX    = tX;
        st.sentChromY    = tY;
        st.sentCctK      = tCct;
        outLuxC = rawLuxC;
        outCctK = tCct;
        outX10k = tX;
        outY10k = tY;
        return true;
    }

    const uint64_t rawDt = nowMs - st.lastUpdateMs;
    st.lastUpdateMs = nowMs;

    // 1. Light lux EMA first so low-lux D65 blend uses stable lux rather than 1-sample flicker.
    const uint64_t dtLux = (rawDt < kMaxDtLuxMs) ? rawDt : kMaxDtLuxMs;
    if (dtLux > 0ULL) {
        const int64_t targetLuxQ8 = static_cast<int64_t>(static_cast<uint64_t>(rawLuxC) << 8);
        const int64_t curLuxQ8    = static_cast<int64_t>(st.emaLuxQ8);
        const int64_t nextLuxQ8   = curLuxQ8 + ((targetLuxQ8 - curLuxQ8) * static_cast<int64_t>(dtLux)) /
                                               static_cast<int64_t>(kTauLuxMs + dtLux);
        st.emaLuxQ8 = (nextLuxQ8 > 0LL) ? static_cast<uint64_t>(nextLuxQ8) : 0ULL;
    }
    const uint32_t filtLux = static_cast<uint32_t>((st.emaLuxQ8 + 128ULL) >> 8);

    // 2. Project onto CIE Daylight locus + smooth low-lux D65 blend, then slow chromaticity EMA.
    uint16_t tCct = 6500u, tX = 3127u, tY = 3290u;
    calibrateAlsColor(filtLux, rawCctK, rawX10k, rawY10k, tCct, tX, tY);

    const uint64_t dtChrom = (rawDt < kMaxDtChromMs) ? rawDt : kMaxDtChromMs;
    if (dtChrom > 0ULL) {
        const int64_t targetXQ8 = static_cast<int64_t>(static_cast<uint64_t>(tX) << 8);
        const int64_t targetYQ8 = static_cast<int64_t>(static_cast<uint64_t>(tY) << 8);
        const int64_t curXQ8    = static_cast<int64_t>(st.emaX10kQ8);
        const int64_t curYQ8    = static_cast<int64_t>(st.emaY10kQ8);
        const int64_t denom     = static_cast<int64_t>(kTauChromMs + dtChrom);
        const int64_t nextXQ8   = curXQ8 + ((targetXQ8 - curXQ8) * static_cast<int64_t>(dtChrom)) / denom;
        const int64_t nextYQ8   = curYQ8 + ((targetYQ8 - curYQ8) * static_cast<int64_t>(dtChrom)) / denom;
        st.emaX10kQ8 = (nextXQ8 > 0LL) ? static_cast<uint64_t>(nextXQ8) : 0ULL;
        st.emaY10kQ8 = (nextYQ8 > 0LL) ? static_cast<uint64_t>(nextYQ8) : 0ULL;
    }
    const uint16_t filtX = static_cast<uint16_t>((st.emaX10kQ8 + 128ULL) >> 8);
    const uint16_t filtY = static_cast<uint16_t>((st.emaY10kQ8 + 128ULL) >> 8);

    // 3. Deadband gate on chromaticity: only commit a new white point when EMA moves outside hysteresis.
    const uint32_t dx = (filtX >= st.sentChromX) ? (filtX - st.sentChromX) : (st.sentChromX - filtX);
    const uint32_t dy = (filtY >= st.sentChromY) ? (filtY - st.sentChromY) : (st.sentChromY - filtY);
    const bool chromBeyondDeadband = (dx >= kChromDeadbandX) || (dy >= kChromDeadbandY);

    const uint64_t dtSent = (nowMs >= st.lastSentMs) ? (nowMs - st.lastSentMs) : 0ULL;
    const bool chromCommit = chromBeyondDeadband && (dtSent >= 1000ULL);
    const uint16_t nextX   = chromCommit ? filtX : st.sentChromX;
    const uint16_t nextY   = chromCommit ? filtY : st.sentChromY;
    const uint16_t nextCct = chromCommit ? chromXyToCctKelvin(nextX, nextY) : st.sentCctK;

    const bool deliver = chromCommit || shouldDeliverAlsSample(
        nowMs, st.lastSentMs, true,
        filtLux, st.sentLuxCentis,
        nextX, st.sentChromX,
        nextY, st.sentChromY);

    outLuxC = filtLux;
    outX10k = nextX;
    outY10k = nextY;
    outCctK = nextCct;

    if (deliver) {
        st.lastSentMs    = nowMs;
        st.sentLuxCentis = filtLux;
        if (chromCommit) {
            st.sentChromX = nextX;
            st.sentChromY = nextY;
            st.sentCctK   = nextCct;
        }
    }
    return deliver;
}

static inline uint32_t pbPutVarint(uint8_t *out, uint32_t pos, uint32_t cap, uint64_t v)
{
    while (pos < cap) {
        uint8_t b = static_cast<uint8_t>(v & 0x7Fu);
        v >>= 7;
        if (v) {
            out[pos++] = static_cast<uint8_t>(b | 0x80u);
        } else {
            out[pos++] = b;
            return pos;
        }
    }
    return 0u;
}

static inline uint32_t pbPutBytes(uint8_t *out, uint32_t pos, uint32_t cap, uint32_t field,
                                  const void *data, uint32_t len)
{
    pos = pbPutVarint(out, pos, cap, (static_cast<uint64_t>(field) << 3) | 2u);
    if (!pos) return 0u;
    pos = pbPutVarint(out, pos, cap, len);
    if (!pos || pos + len > cap) return 0u;
    if (len) memcpy(out + pos, data, len);
    return pos + len;
}

static inline uint32_t pbPutFixed64(uint8_t *out, uint32_t pos, uint32_t cap, uint32_t field, uint64_t v)
{
    pos = pbPutVarint(out, pos, cap, (static_cast<uint64_t>(field) << 3) | 1u);
    if (!pos || pos + 8u > cap) return 0u;
    for (unsigned i = 0; i < 8u; ++i) out[pos++] = static_cast<uint8_t>(v >> (8u * i));
    return pos;
}

static inline uint32_t pbPutFixed32(uint8_t *out, uint32_t pos, uint32_t cap, uint32_t field, uint32_t v)
{
    pos = pbPutVarint(out, pos, cap, (static_cast<uint64_t>(field) << 3) | 5u);
    if (!pos || pos + 4u > cap) return 0u;
    for (unsigned i = 0; i < 4u; ++i) out[pos++] = static_cast<uint8_t>(v >> (8u * i));
    return pos;
}

static inline uint32_t buildClientReqPb(uint8_t *out, uint32_t cap, Suid suid, uint32_t msgId,
                                        const uint8_t *inner, uint32_t innerLen)
{
    uint8_t suidBuf[24];
    uint32_t sp = 0;
    sp = pbPutFixed64(suidBuf, sp, sizeof(suidBuf), 1u, suid.lo);
    sp = pbPutFixed64(suidBuf, sp, sizeof(suidBuf), 2u, suid.hi);
    if (!sp) return 0u;

    uint8_t suspBuf[8] = { 0x08u, 0x01u, 0x10u, 0x00u }; // client_proc=APSS(1), delivery=WAKEUP(0)
    uint8_t reqBuf[128];
    uint32_t rp = 0;
    if (inner && innerLen > 0u) {
        rp = pbPutBytes(reqBuf, 0u, sizeof(reqBuf), 2u, inner, innerLen);
        if (!rp) return 0u;
    }

    uint32_t p = 0;
    p = pbPutBytes(out, p, cap, 1u, suidBuf, sp);
    if (!p) return 0u;
    p = pbPutFixed32(out, p, cap, 2u, msgId);
    if (!p) return 0u;
    p = pbPutBytes(out, p, cap, 3u, suspBuf, 4u);
    if (!p) return 0u;
    p = pbPutBytes(out, p, cap, 4u, reqBuf, rp);
    return p;
}

static inline int sendSnsPbPort(x1e_qrtr::State *qrtr, State *s, uint32_t localPort,
                                const uint8_t *pb, uint32_t pbLen)
{
    if (!qrtr || !s || !pb || pbLen == 0u || pbLen > 400u) return -1;
    const int idx = x1e_qrtr::findRemote(qrtr, x1e_qrtr::kSvcQmiSnsClient);
    if (idx < 0) return -2;
    const x1e_qrtr::RemoteService &svc = qrtr->remote[idx];

    uint8_t qmi[512];
    const uint16_t txn = ++s->nextTxn;
    const uint16_t tlvLen = static_cast<uint16_t>(2u + pbLen);
    const uint16_t msgLen = static_cast<uint16_t>(3u + tlvLen);
    qmi[0] = QCOM_QMI_REQUEST;
    qmi[1] = static_cast<uint8_t>(txn & 0xFFu);
    qmi[2] = static_cast<uint8_t>(txn >> 8);
    qmi[3] = static_cast<uint8_t>(kQmiClientReq & 0xFFu);
    qmi[4] = static_cast<uint8_t>(kQmiClientReq >> 8);
    qmi[5] = static_cast<uint8_t>(msgLen & 0xFFu);
    qmi[6] = static_cast<uint8_t>(msgLen >> 8);
    qmi[7] = 0x01u; // TLV 0x01: payload
    qmi[8] = static_cast<uint8_t>(tlvLen & 0xFFu);
    qmi[9] = static_cast<uint8_t>(tlvLen >> 8);
    qmi[10] = static_cast<uint8_t>(pbLen & 0xFFu);
    qmi[11] = static_cast<uint8_t>(pbLen >> 8);
    memcpy(qmi + 12u, pb, pbLen);

    if (x1e_qrtr::sendData(qrtr, localPort, svc.node, svc.port, qmi, 12u + pbLen) == 0) {
        s->reqSent++;
        return 0;
    }
    return -3;
}

static inline int sendSnsPb(x1e_qrtr::State *qrtr, State *s, const uint8_t *pb, uint32_t pbLen)
{
    return sendSnsPbPort(qrtr, s, kLocalPort, pb, pbLen);
}

static inline int sendSuidLookup(x1e_qrtr::State *qrtr, State *s, const char *dtype, bool registerUpdates = false)
{
    if (!dtype || !dtype[0]) return -1;
    const uint32_t slen = static_cast<uint32_t>(strlen(dtype));
    if (slen > 48u) return -1;
    uint8_t inner[64];
    uint32_t ip = pbPutBytes(inner, 0u, sizeof(inner), 1u, dtype, slen);
    if (!ip || ip + 2u > sizeof(inner)) return -1;
    inner[ip++] = 0x10u; // field 2: register_updates
    inner[ip++] = registerUpdates ? 0x01u : 0x00u;

    uint8_t pb[256];
    const uint32_t pbLen = buildClientReqPb(pb, sizeof(pb), { kSuidLookupWord, kSuidLookupWord },
                                            kMsgSuidReq, inner, ip);
    if (!pbLen) return -1;
    return sendSnsPbPort(qrtr, s, kLocalPort, pb, pbLen);
}

static inline void sendStreamCfg(x1e_qrtr::State *qrtr, State *s, uint32_t localPort, Suid suid, uint32_t rateBitsF32)
{
    uint8_t rateInner[8];
    const uint32_t rp = pbPutFixed32(rateInner, 0u, sizeof(rateInner), 1u, rateBitsF32);
    if (!rp) return;
    uint8_t pb[128];
    const uint32_t slen = buildClientReqPb(pb, sizeof(pb), suid, kMsgStreamCfg, rateInner, rp);
    if (slen) (void)sendSnsPbPort(qrtr, s, localPort, pb, slen);
}

static inline bool pbReadVarint(const uint8_t *buf, uint32_t len, uint32_t *pos, uint64_t *out)
{
    uint64_t v = 0;
    unsigned shift = 0;
    while (*pos < len && shift < 64u) {
        uint8_t b = buf[(*pos)++];
        v |= static_cast<uint64_t>(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0u) {
            *out = v;
            return true;
        }
        shift += 7u;
    }
    return false;
}

static inline bool pbSkip(const uint8_t *buf, uint32_t len, uint32_t *pos, uint32_t wt)
{
    uint64_t v = 0;
    if (wt == 0u) return pbReadVarint(buf, len, pos, &v);
    if (wt == 1u) { if (*pos + 8u > len) return false; *pos += 8u; return true; }
    if (wt == 5u) { if (*pos + 4u > len) return false; *pos += 4u; return true; }
    if (wt == 2u) {
        if (!pbReadVarint(buf, len, pos, &v) || v > len - *pos) return false;
        *pos += static_cast<uint32_t>(v);
        return true;
    }
    return false;
}

static inline uint64_t rdLe64(const uint8_t *p)
{
    uint64_t v = 0;
    for (unsigned i = 0; i < 8u; ++i) v |= static_cast<uint64_t>(p[i]) << (8u * i);
    return v;
}

static inline uint32_t rdLe32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

static inline bool decodeSuidMsg(const uint8_t *sb, uint32_t bl, Suid *out)
{
    if (!sb || !out || bl < 18u) return false;
    Suid res = { 0u, 0u };
    uint32_t sp = 0;
    while (sp < bl) {
        uint64_t st = 0;
        if (!pbReadVarint(sb, bl, &sp, &st)) break;
        const uint32_t sf = static_cast<uint32_t>(st >> 3), sw = static_cast<uint32_t>(st & 7u);
        if (sf == 1u && sw == 1u && sp + 8u <= bl) { res.lo = rdLe64(sb + sp); sp += 8u; }
        else if (sf == 2u && sw == 1u && sp + 8u <= bl) { res.hi = rdLe64(sb + sp); sp += 8u; }
        else if (!pbSkip(sb, bl, &sp, sw)) break;
    }
    *out = res;
    return suidNonZero(res);
}

static inline void noteSeenType(State *s, const char *name, uint32_t count)
{
    size_t cur = strlen(s->seenTypes);
    if (cur + 24u >= sizeof(s->seenTypes)) return;
    snprintf(s->seenTypes + cur, sizeof(s->seenTypes) - cur, "%s%s:%u", cur ? "," : "", name, count);
}

static inline void ensureDefaults(State *s)
{
    if (s->cachedCctK == 0u) s->cachedCctK = 6500u;
    if (s->cachedChromX == 0u) s->cachedChromX = 3127u;
    if (s->cachedChromY == 0u) s->cachedChromY = 3290u;
    if (!s->hasLux && s->cachedLuxCentis == 0u) s->cachedLuxCentis = 20000u;
    if (s->alsStreamType == 0u && !s->alsSubscribed) s->alsStreamType = kStreamUnknown;
    if (s->colorStreamType == 0u && !s->colorSubscribed) s->colorStreamType = kStreamUnknown;
}

static inline void decodeSuidEvent(x1e_qrtr::State *qrtr, State *s, const uint8_t *pb, uint32_t len)
{
    char dtype[40] = {};
    uint32_t suidCnt = 0;
    Suid firstSuid = { 0, 0 };
    uint32_t pos = 0;
    while (pos < len) {
        uint64_t tag = 0;
        if (!pbReadVarint(pb, len, &pos, &tag)) break;
        const uint32_t field = static_cast<uint32_t>(tag >> 3);
        const uint32_t wt = static_cast<uint32_t>(tag & 7u);
        if (field == 1u && wt == 2u) {
            uint64_t sl = 0;
            if (!pbReadVarint(pb, len, &pos, &sl) || sl > len - pos) break;
            size_t c = (sl < sizeof(dtype) - 1u) ? static_cast<size_t>(sl) : sizeof(dtype) - 1u;
            memcpy(dtype, pb + pos, c);
            dtype[c] = '\0';
            pos += static_cast<uint32_t>(sl);
        } else if (field == 2u && wt == 2u) {
            uint64_t bl = 0;
            if (!pbReadVarint(pb, len, &pos, &bl) || bl > len - pos) break;
            if (suidCnt == 0u) (void)decodeSuidMsg(pb + pos, static_cast<uint32_t>(bl), &firstSuid);
            suidCnt++;
            pos += static_cast<uint32_t>(bl);
        } else {
            if (!pbSkip(pb, len, &pos, wt)) break;
        }
    }
    if (!dtype[0]) return;
    s->suidEvents++;
    noteSeenType(s, dtype, suidCnt);
    if (!strcmp(dtype, "suid") && suidCnt) s->suidSelfFound = suidCnt;
    if (!strcmp(dtype, "ambient_light") && suidCnt && suidNonZero(firstSuid)) {
        const bool already = s->alsSubscribed && suidEq(s->alsSuid, firstSuid);
        s->alsFound = suidCnt;
        s->alsSuid = firstSuid;
        if (!already) {
            s->alsSubscribed = 1u;
            s->alsStreamType = kStreamUnknown;
            uint8_t reqPb[128];
            const uint32_t alen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgAttrReq, nullptr, 0u);
            if (alen) (void)sendSnsPbPort(qrtr, s, kLocalPort, reqPb, alen);
            // Subscribe ON_CHANGE_CFG(514) on kLocalPort; if attr later reports STREAMING, we upgrade to STREAM_CFG.
            const uint32_t clen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgOnChangeCfg, nullptr, 0u);
            if (clen) (void)sendSnsPbPort(qrtr, s, kLocalPort, reqPb, clen);
        }
    }
    if (!strcmp(dtype, "color") && suidCnt && suidNonZero(firstSuid)) {
        const bool already = s->colorSubscribed && suidEq(s->colorSuid, firstSuid);
        s->colorFound = suidCnt;
        s->colorSuid = firstSuid;
        if (!already) {
            s->colorSubscribed = 1u;
            s->colorStreamType = kStreamUnknown;
            uint8_t reqPb[128];
            const uint32_t alen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgAttrReq, nullptr, 0u);
            if (alen) (void)sendSnsPbPort(qrtr, s, kLocalPortColor, reqPb, alen);
            // Subscribe ON_CHANGE_CFG(514) on isolated kLocalPortColor (do NOT blindly overwrite with STREAM_CFG!).
            const uint32_t clen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgOnChangeCfg, nullptr, 0u);
            if (clen) (void)sendSnsPbPort(qrtr, s, kLocalPortColor, reqPb, clen);
        }
    }
    if (!strcmp(dtype, "rgb") && suidCnt && suidNonZero(firstSuid)) {
        s->rgbFound = suidCnt;
        s->rgbSuid = firstSuid;
        // Fallback: if no dedicated "color" sensor was found yet, subscribe to "rgb" on kLocalPortColor
        if (!s->colorFound && !s->colorSubscribed) {
            s->colorSubscribed = 1u;
            s->colorStreamType = kStreamUnknown;
            uint8_t reqPb[128];
            const uint32_t alen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgAttrReq, nullptr, 0u);
            if (alen) (void)sendSnsPbPort(qrtr, s, kLocalPortColor, reqPb, alen);
            const uint32_t clen = buildClientReqPb(reqPb, sizeof(reqPb), firstSuid, kMsgOnChangeCfg, nullptr, 0u);
            if (clen) (void)sendSnsPbPort(qrtr, s, kLocalPortColor, reqPb, clen);
        }
    }
    if (!strcmp(dtype, "proximity") && suidCnt) s->proxFound = suidCnt;
    if (!strcmp(dtype, "registry") && suidCnt) s->regFound = suidCnt;
}

static inline void decodeAttrEvent(x1e_qrtr::State *qrtr, State *s, const Suid &evSuid,
                                   const uint8_t *pb, uint32_t len)
{
    s->attrEvents++;
    const bool isAls = s->alsFound && suidEq(evSuid, s->alsSuid);
    const bool isColor = (s->colorFound && suidEq(evSuid, s->colorSuid)) ||
                         (s->rgbFound && suidEq(evSuid, s->rgbSuid));
    // sns_std_attr_event: repeated field 1 (sns_std_attr: field 1=attr_id varint,
    // field 2=value msg -> field 1 values -> field 2=str, field 4=sint (zigzag varint))
    uint32_t pos = 0;
    while (pos < len) {
        uint64_t tag = 0;
        if (!pbReadVarint(pb, len, &pos, &tag)) break;
        const uint32_t f = static_cast<uint32_t>(tag >> 3), wt = static_cast<uint32_t>(tag & 7u);
        if (f == 1u && wt == 2u) {
            uint64_t alen = 0;
            if (!pbReadVarint(pb, len, &pos, &alen) || alen > len - pos) break;
            const uint8_t *ab = pb + pos;
            uint32_t ap = 0;
            uint64_t attrId = 999u;
            const uint8_t *valMsg = nullptr;
            uint32_t valLen = 0;
            while (ap < alen) {
                uint64_t at = 0;
                if (!pbReadVarint(ab, static_cast<uint32_t>(alen), &ap, &at)) break;
                uint32_t af = static_cast<uint32_t>(at >> 3), aw = static_cast<uint32_t>(at & 7u);
                if (af == 1u && aw == 0u) { (void)pbReadVarint(ab, static_cast<uint32_t>(alen), &ap, &attrId); }
                else if (af == 2u && aw == 2u) {
                    uint64_t vl = 0;
                    if (!pbReadVarint(ab, static_cast<uint32_t>(alen), &ap, &vl) || vl > alen - ap) break;
                    valMsg = ab + ap; valLen = static_cast<uint32_t>(vl); ap += valLen;
                } else if (!pbSkip(ab, static_cast<uint32_t>(alen), &ap, aw)) break;
            }
            if ((attrId == 0u || attrId == 1u || attrId == 2u) && valMsg && valLen > 0u) {
                uint32_t vp = 0;
                while (vp < valLen) {
                    uint64_t vt = 0;
                    if (!pbReadVarint(valMsg, valLen, &vp, &vt)) break;
                    uint32_t vf = static_cast<uint32_t>(vt >> 3), vw = static_cast<uint32_t>(vt & 7u);
                    if (vf == 1u && vw == 2u) {
                        uint64_t dl = 0;
                        if (!pbReadVarint(valMsg, valLen, &vp, &dl) || dl > valLen - vp) break;
                        const uint8_t *db = valMsg + vp;
                        uint32_t dp = 0;
                        while (dp < dl) {
                            uint64_t dt = 0;
                            if (!pbReadVarint(db, static_cast<uint32_t>(dl), &dp, &dt)) break;
                            uint32_t df = static_cast<uint32_t>(dt >> 3), dw = static_cast<uint32_t>(dt & 7u);
                            if ((attrId == 0u || attrId == 1u) && df == 2u && dw == 2u) {
                                uint64_t sl = 0;
                                if (!pbReadVarint(db, static_cast<uint32_t>(dl), &dp, &sl) || sl > dl - dp) break;
                                // Prefer populating colorName/colorVendor from color sensor (or ALS if empty)
                                if (isColor || !s->colorName[0]) {
                                    char *dst = (attrId == 0u) ? s->colorName : s->colorVendor;
                                    size_t cap = (attrId == 0u) ? sizeof(s->colorName) : sizeof(s->colorVendor);
                                    size_t c = (sl < cap - 1u) ? static_cast<size_t>(sl) : cap - 1u;
                                    memcpy(dst, db + dp, c);
                                    dst[c] = '\0';
                                }
                                dp += static_cast<uint32_t>(sl);
                            } else if (attrId == 2u && df == 4u && dw == 0u) {
                                // sns_std_attr_value_data.sint (sfixed/sint64 zigzag-encoded stream_type)
                                uint64_t zz = 0;
                                if (!pbReadVarint(db, static_cast<uint32_t>(dl), &dp, &zz)) break;
                                const int64_t stVal = static_cast<int64_t>((zz >> 1) ^ (0ULL - (zz & 1ULL)));
                                if (stVal >= 0 && stVal <= 3) {
                                    const uint8_t st = static_cast<uint8_t>(stVal);
                                    if (isAls && s->alsStreamType != st) {
                                        s->alsStreamType = st;
                                        if (st == kStreamStreaming)
                                            sendStreamCfg(qrtr, s, kLocalPort, s->alsSuid, 0x40000000u); // 2.0 Hz
                                    } else if (isColor && s->colorStreamType != st) {
                                        s->colorStreamType = st;
                                        if (st == kStreamStreaming)
                                            sendStreamCfg(qrtr, s, kLocalPortColor, evSuid, 0x40000000u); // 2.0 Hz
                                    }
                                }
                            } else if (!pbSkip(db, static_cast<uint32_t>(dl), &dp, dw)) break;
                        }
                        vp += static_cast<uint32_t>(dl);
                    } else if (!pbSkip(valMsg, valLen, &vp, vw)) break;
                }
            }
            pos += static_cast<uint32_t>(alen);
        } else if (!pbSkip(pb, len, &pos, wt)) break;
    }
}

static inline void handleSensorDataEvent(State *s, const Suid &evSuid, uint32_t dstPort,
                                         const uint8_t *epl, uint32_t eplLen)
{
    ensureDefaults(s);
    // sns_std_sensor_event: field 1 = packed or unpacked repeated float32 data
    uint32_t sp = 0;
    uint32_t dataBits[6] = {};
    uint32_t nData = 0;
    while (sp < eplLen && nData < 6u) {
        uint64_t st = 0;
        if (!pbReadVarint(epl, eplLen, &sp, &st)) break;
        const uint32_t sf = static_cast<uint32_t>(st >> 3), sw = static_cast<uint32_t>(st & 7u);
        if (sf == 1u && sw == 5u && sp + 4u <= eplLen) {
            dataBits[nData++] = rdLe32(epl + sp);
            sp += 4u;
        } else if (sf == 1u && sw == 2u) {
            uint64_t plen = 0;
            if (!pbReadVarint(epl, eplLen, &sp, &plen) || plen > eplLen - sp) break;
            const uint32_t endP = sp + static_cast<uint32_t>(plen);
            while (sp + 4u <= endP && nData < 6u) {
                dataBits[nData++] = rdLe32(epl + sp);
                sp += 4u;
            }
            sp = endP;
        } else if (!pbSkip(epl, eplLen, &sp, sw)) break;
    }
    if (nData == 0u) return;

    const bool matchAls = (s->alsFound && suidNonZero(evSuid) && suidEq(evSuid, s->alsSuid));
    const bool matchColor = (s->colorFound && suidNonZero(evSuid) && suidEq(evSuid, s->colorSuid)) ||
                            (s->rgbFound && suidNonZero(evSuid) && suidEq(evSuid, s->rgbSuid)) ||
                            (!matchAls && dstPort == kLocalPortColor);

    if (matchColor && !matchAls) {
        s->colorEvents++;
        s->lastColorNData = nData;
        for (uint32_t i = 0; i < nData && i < 6u; ++i)
            s->lastColorCentis[i] = f32BitsToCentis(dataBits[i]);

        bool updatedColor = false;
        // Format A: [lux, cct_K, chrom_x, chrom_y] (standard Qualcomm color / TCS3701 color)
        if (nData >= 4u) {
            const uint32_t c1 = s->lastColorCentis[1] / 100u;
            const uint32_t x10k = f32BitsToScaled(dataBits[2], 10000ULL, 10000u);
            const uint32_t y10k = f32BitsToScaled(dataBits[3], 10000ULL, 10000u);
            if (c1 >= 1500u && c1 <= 25000u &&
                x10k >= 1000u && x10k <= 8000u && y10k >= 1000u && y10k <= 8000u) {
                s->cachedCctK = static_cast<uint16_t>(c1);
                s->cachedChromX = static_cast<uint16_t>(x10k);
                s->cachedChromY = static_cast<uint16_t>(y10k);
                s->hasColor = 1u;
                updatedColor = true;
                if (!s->hasLux) {
                    s->cachedLuxCentis = s->lastColorCentis[0];
                    s->lastLuxMilli = static_cast<int32_t>(s->cachedLuxCentis * 10u);
                }
            }
        }
        // Format B: CIE XYZ [X, Y, Z, (optional cct or clear)] -> derive chromaticity (x, y) & CCT
        if (!updatedColor && nData >= 3u) {
            const uint64_t xScaled = f32BitsToScaled(dataBits[0], 1000ULL, 100000000u);
            const uint64_t yScaled = f32BitsToScaled(dataBits[1], 1000ULL, 100000000u);
            const uint64_t zScaled = f32BitsToScaled(dataBits[2], 1000ULL, 100000000u);
            const uint64_t sum = xScaled + yScaled + zScaled;
            if (sum > 0u) {
                const uint32_t x10k = static_cast<uint32_t>((xScaled * 10000ULL + sum / 2u) / sum);
                const uint32_t y10k = static_cast<uint32_t>((yScaled * 10000ULL + sum / 2u) / sum);
                if (x10k >= 1000u && x10k <= 8000u && y10k >= 1000u && y10k <= 8000u) {
                    s->cachedChromX = static_cast<uint16_t>(x10k);
                    s->cachedChromY = static_cast<uint16_t>(y10k);
                    uint16_t cct = chromXyToCctKelvin(s->cachedChromX, s->cachedChromY);
                    if (nData >= 4u) {
                        const uint32_t c3 = s->lastColorCentis[3] / 100u;
                        if (c3 >= 1500u && c3 <= 25000u) cct = static_cast<uint16_t>(c3);
                    }
                    s->cachedCctK = cct;
                    s->hasColor = 1u;
                    updatedColor = true;
                }
            }
        }
        // Format C: [lux, cct] (2-field lux+CCT without xy)
        if (!updatedColor && nData >= 2u) {
            const uint32_t c1 = s->lastColorCentis[1] / 100u;
            if (c1 >= 1500u && c1 <= 25000u) {
                s->cachedCctK = static_cast<uint16_t>(c1);
                s->hasColor = 1u;
                updatedColor = true;
                if (!s->hasLux) {
                    s->cachedLuxCentis = s->lastColorCentis[0];
                    s->lastLuxMilli = static_cast<int32_t>(s->cachedLuxCentis * 10u);
                }
            }
        }
        if (updatedColor && s->onAlsSample && (s->hasLux || !s->alsFound)) {
            s->onAlsSample(s->alsCtx, s->cachedLuxCentis, s->cachedCctK, s->cachedChromX, s->cachedChromY);
        }
        return;
    }

    // ambient_light (sns_ambient_light.proto: data[0]=lux, data[1]=raw_adc)
    // Preserve cached CCT / chromaticity from color sensor (never overwrite CCT with raw_adc!).
    s->alsEvents++;
    s->lastNData = nData;
    for (uint32_t i = 0; i < nData && i < 6u; ++i)
        s->lastCentis[i] = f32BitsToCentis(dataBits[i]);
    s->cachedLuxCentis = s->lastCentis[0];
    s->hasLux = 1u;
    s->lastLuxMilli = static_cast<int32_t>(s->cachedLuxCentis * 10u);

    // If no separate color sensor exists and a 4-field [lux, cct, x, y] arrives on ALS, accept color too
    if (!s->colorFound && !s->rgbFound && nData >= 4u) {
        const uint32_t c1 = s->lastCentis[1] / 100u;
        const uint32_t x10k = f32BitsToScaled(dataBits[2], 10000ULL, 10000u);
        const uint32_t y10k = f32BitsToScaled(dataBits[3], 10000ULL, 10000u);
        if (c1 >= 1500u && c1 <= 25000u &&
            x10k >= 1000u && x10k <= 8000u && y10k >= 1000u && y10k <= 8000u) {
            s->cachedCctK = static_cast<uint16_t>(c1);
            s->cachedChromX = static_cast<uint16_t>(x10k);
            s->cachedChromY = static_cast<uint16_t>(y10k);
            s->hasColor = 1u;
        }
    }
    if (s->onAlsSample)
        s->onAlsSample(s->alsCtx, s->cachedLuxCentis, s->cachedCctK, s->cachedChromX, s->cachedChromY);
}

static inline void onQrtrData(x1e_qrtr::State *qrtr, State *s, uint32_t dstPort,
                              const uint8_t *payload, uint32_t payloadLen)
{
    if (!s || (dstPort != kLocalPort && dstPort != kLocalPortColor)) return;
    QcomQmiMessage qm{};
    if (qcom_qmi_parse(payload, payloadLen, &qm) != 0) return;

    if (qm.type == QCOM_QMI_RESPONSE && qm.message == kQmiClientReq) {
        uint32_t rsz = 0;
        const uint8_t *rtlv = qcom_qmi_tlv(&qm, 0x02u, &rsz);
        if (rtlv && rsz >= 4u && rtlv[0] == 0u && rtlv[1] == 0u) s->respOk++;
        else s->respErr++;
        return;
    }
    if (qm.type == QCOM_QMI_INDICATION && (qm.message == kQmiReportInd1 || qm.message == kQmiReportInd2)) {
        s->indRx++;
        uint32_t psz = 0;
        const uint8_t *ptlv = qcom_qmi_tlv(&qm, 0x02u, &psz);
        if (!ptlv || psz < 2u) return;
        const uint16_t pbLen = static_cast<uint16_t>(ptlv[0] | (static_cast<uint16_t>(ptlv[1]) << 8));
        if (static_cast<uint32_t>(pbLen) + 2u > psz) return;
        const uint8_t *pb = ptlv + 2u;

        // First pass: extract field 1 = source SUID of sns_client_event_msg
        Suid evSuid = { 0u, 0u };
        {
            uint32_t p1 = 0;
            while (p1 < pbLen) {
                uint64_t tag = 0;
                if (!pbReadVarint(pb, pbLen, &p1, &tag)) break;
                const uint32_t field = static_cast<uint32_t>(tag >> 3);
                const uint32_t wt = static_cast<uint32_t>(tag & 7u);
                if (field == 1u && wt == 2u) {
                    uint64_t sl = 0;
                    if (!pbReadVarint(pb, pbLen, &p1, &sl) || sl > pbLen - p1) break;
                    (void)decodeSuidMsg(pb + p1, static_cast<uint32_t>(sl), &evSuid);
                    break;
                }
                if (!pbSkip(pb, pbLen, &p1, wt)) break;
            }
        }

        // Second pass: dispatch field 2 = events (repeated)
        uint32_t pos = 0;
        while (pos < pbLen) {
            uint64_t tag = 0;
            if (!pbReadVarint(pb, pbLen, &pos, &tag)) break;
            const uint32_t field = static_cast<uint32_t>(tag >> 3);
            const uint32_t wt = static_cast<uint32_t>(tag & 7u);
            if (field == 2u && wt == 2u) {
                uint64_t elen = 0;
                if (!pbReadVarint(pb, pbLen, &pos, &elen) || elen > pbLen - pos) break;
                const uint8_t *ev = pb + pos;
                uint32_t ep = 0, msgId = 0;
                const uint8_t *epl = nullptr;
                uint32_t eplLen = 0;
                while (ep < elen) {
                    uint64_t et = 0;
                    if (!pbReadVarint(ev, static_cast<uint32_t>(elen), &ep, &et)) break;
                    uint32_t ef = static_cast<uint32_t>(et >> 3), ew = static_cast<uint32_t>(et & 7u);
                    if (ef == 1u && ew == 5u && ep + 4u <= elen) { msgId = rdLe32(ev + ep); ep += 4u; }
                    else if (ef == 3u && ew == 2u) {
                        uint64_t pl = 0;
                        if (!pbReadVarint(ev, static_cast<uint32_t>(elen), &ep, &pl) || pl > elen - ep) break;
                        epl = ev + ep;
                        eplLen = static_cast<uint32_t>(pl);
                        ep += eplLen;
                    } else if (!pbSkip(ev, static_cast<uint32_t>(elen), &ep, ew)) break;
                }
                if (msgId == kMsgSuidEvent && epl) {
                    decodeSuidEvent(qrtr, s, epl, eplLen);
                } else if (msgId == kMsgAttrEvent && epl) {
                    decodeAttrEvent(qrtr, s, evSuid, epl, eplLen);
                } else if (msgId == kMsgSensorEvent && epl) {
                    handleSensorDataEvent(s, evSuid, dstPort, epl, eplLen);
                }
                pos += static_cast<uint32_t>(elen);
            } else {
                if (!pbSkip(pb, pbLen, &pos, wt)) break;
            }
        }
    }
}

static inline int runProbe(x1e_qrtr::State *qrtr, State *s)
{
    if (!qrtr || !s) return -1;
    if (x1e_qrtr::findRemote(qrtr, x1e_qrtr::kSvcQmiSnsClient) < 0)
        return -2; // QMI_SNS (0x190) not online yet
    ensureDefaults(s);
    s->active = 1u;
    s->seenTypes[0] = '\0';
    struct QuerySpec { const char *name; bool watch; };
    static const QuerySpec kQueries[] = {
        { "registry",      true  },
        { "ambient_light", true  },
        { "color",         true  },
        { "rgb",           true  },
        { "proximity",     false },
        { "accel",         false },
        { "hall",          false },
        { "suid",          false },
    };
    int sent = 0;
    for (unsigned i = 0; i < sizeof(kQueries) / sizeof(kQueries[0]); ++i) {
        if (sendSuidLookup(qrtr, s, kQueries[i].name, kQueries[i].watch) == 0)
            sent++;
    }
    return sent > 0 ? 0 : -3;
}

static inline size_t formatStatus(const State *s, char *buf, size_t cap)
{
    if (!buf || cap == 0u) return 0u;
    int n = snprintf(
        buf, cap,
        "act=%u req=%u respOk=%u respErr=%u ind=%u suidEv=%u attrEv=%u self=%u als=%u color=%u rgb=%u prox=%u reg=%u "
        "alsEv=%u colEv=%u n=%u v=[%u.%02u,%u.%02u,%u.%02u,%u.%02u] cn=%u cv=[%u.%02u,%u.%02u,%u.%02u,%u.%02u] "
        "cname=\"%s\" cvend=\"%s\" seen=[%s]",
        s ? (unsigned)s->active : 0u,
        s ? s->reqSent : 0u,
        s ? s->respOk : 0u,
        s ? s->respErr : 0u,
        s ? s->indRx : 0u,
        s ? s->suidEvents : 0u,
        s ? s->attrEvents : 0u,
        s ? s->suidSelfFound : 0u,
        s ? s->alsFound : 0u,
        s ? s->colorFound : 0u,
        s ? s->rgbFound : 0u,
        s ? s->proxFound : 0u,
        s ? s->regFound : 0u,
        s ? s->alsEvents : 0u,
        s ? s->colorEvents : 0u,
        s ? s->lastNData : 0u,
        s ? s->lastCentis[0] / 100u : 0u, s ? s->lastCentis[0] % 100u : 0u,
        s ? s->lastCentis[1] / 100u : 0u, s ? s->lastCentis[1] % 100u : 0u,
        s ? s->lastCentis[2] / 100u : 0u, s ? s->lastCentis[2] % 100u : 0u,
        s ? s->lastCentis[3] / 100u : 0u, s ? s->lastCentis[3] % 100u : 0u,
        s ? s->lastColorNData : 0u,
        s ? s->lastColorCentis[0] / 100u : 0u, s ? s->lastColorCentis[0] % 100u : 0u,
        s ? s->lastColorCentis[1] / 100u : 0u, s ? s->lastColorCentis[1] % 100u : 0u,
        s ? s->lastColorCentis[2] / 100u : 0u, s ? s->lastColorCentis[2] % 100u : 0u,
        s ? s->lastColorCentis[3] / 100u : 0u, s ? s->lastColorCentis[3] % 100u : 0u,
        (s && s->colorName[0]) ? s->colorName : "",
        (s && s->colorVendor[0]) ? s->colorVendor : "",
        (s && s->seenTypes[0]) ? s->seenTypes : "");
    if (n < 0) { buf[0] = '\0'; return 0u; }
    return static_cast<size_t>(n) >= cap ? cap - 1u : static_cast<size_t>(n);
}

} // namespace x1e_sns
