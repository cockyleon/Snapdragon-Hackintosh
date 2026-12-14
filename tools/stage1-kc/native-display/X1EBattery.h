// SPDX-License-Identifier: MIT
// Clean-room X1E80100 ADSP GLINK PMIC Battery Manager (qcom_battmgr sc8280xp/x1e80100 protocol)
// and native macOS AppleSmartBattery (IOPMPowerSource) publisher.
#pragma once

#include <stdint.h>
#include <stddef.h>
#ifndef X1E_BATT_HOST_TEST
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include "X1EAdspSurvey.h"
#include "QcomGlink.h"
#endif

namespace x1e_batt {

static constexpr uint64_t kIpccPhys         = 0x00408000ULL;
static constexpr uint32_t kIpccSize         = 0x00001000u;
static constexpr uint32_t kIpccSendOff      = 0x0Cu;
static constexpr uint32_t kIpccRecvIdOff    = 0x10u;
static constexpr uint32_t kIpccRecvClearOff = 0x1Cu;
static constexpr uint32_t kIpccNone         = 0xFFFFFFFFu;
static constexpr uint32_t kIpccLpassGlink   = (3u << 16) | 0u; // client=3 (LPASS), signal=0 (GLINK)

static constexpr uint32_t kOwnerBattmgr     = 32778u; // 0x800a
static constexpr uint32_t kOwnerUcsi        = 32779u; // 0x800b (PMIC GLINK UCSI)
static constexpr uint32_t kOwnerAltmode     = 32780u; // 0x800c (PMIC GLINK Type-C PAN)
static constexpr uint32_t kTypeReqResp      = 1u;
static constexpr uint32_t kTypeNotify       = 2u;
static constexpr uint32_t kOpBatStatus      = 0x1u;
static constexpr uint32_t kOpReqNotif       = 0x4u;
static constexpr uint32_t kOpNotif          = 0x7u;
static constexpr uint32_t kOpBatInfo        = 0x9u;
static constexpr uint32_t kOpUcsiRead       = 0x11u;
static constexpr uint32_t kOpUcsiWrite      = 0x12u;
static constexpr uint32_t kOpUcsiNotify     = 0x13u;
static constexpr uint32_t kOpPanCmd         = 0x15u;
static constexpr uint32_t kOpPanNotif       = 0x16u;
static constexpr uint32_t kPanCmdEnable     = 0x10u;
static constexpr uint32_t kPanCmdAck        = 0x11u;

struct __attribute__((packed)) PanCmdReq {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint32_t cmd;
    uint32_t arg;
    uint32_t rsv;
};
static_assert(sizeof(PanCmdReq) == 24u, "PMIC GLINK PAN cmd must be 24 bytes");

struct __attribute__((packed)) UcsiWriteReq {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint8_t  buf[48];
    uint32_t reserved;
};
static_assert(sizeof(UcsiWriteReq) == 64u, "PMIC GLINK UCSI write must be 64 bytes");

struct __attribute__((packed)) PanNotifMsg {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
    uint8_t  port;
    uint8_t  orientation;
    uint8_t  mux;
    uint8_t  reserved;
    uint16_t vid;
    uint16_t svid;
    uint32_t flags;
    uint32_t ext[2];
};
static_assert(sizeof(PanNotifMsg) == 32u, "PMIC GLINK PAN notify must be 32 bytes");

struct PanRawLog {
    uint32_t seq;
    uint32_t len;
    uint32_t opcode;
    uint8_t  payload[12];
};

struct TypecPortSnap {
    bool     valid;
    uint8_t  orientation;
    uint8_t  mux;
    uint8_t  pinAssign;
    uint8_t  extByte;
    bool     hpd;
    bool     irqHpd;
    uint16_t vid;
    uint16_t svid;
    uint16_t svidPayload;
    uint32_t events;
};

struct UcsiConnSnap {
    bool     valid;
    uint8_t  msgIn[16];
    uint16_t statusChange;
    uint8_t  powerOp;
    bool     connected;
    uint8_t  partnerFlags;
    uint8_t  partnerType;
    uint32_t rdo;
    bool     altValid;
    uint16_t altSvid[2];
    uint32_t altMid[2];
};

struct TypecPanSnap {
    uint32_t rxTotal;
    uint32_t lastOpcode;
    uint32_t lastLen;
    uint32_t acksSent;
    bool     enableSent;
    uint32_t pendingAckMask;
    TypecPortSnap ports[3];
    PanRawLog log[8];
    uint32_t logHead;
    uint32_t logCount;
    bool     ucsiReadSent;
    bool     ucsiValid;
    bool     ucsiWriteAck;
    bool     ucsiNeedRead;
    uint32_t ucsiReadSeq;
    uint32_t ucsiCmdSeq;
    uint32_t ucsiStep;
    uint32_t ucsiWaitTicks;
    uint32_t ucsiSubIdx;
    uint16_t ucsiVersion;
    uint32_t ucsiCci;
    uint32_t ucsiBytes;
    uint32_t ucsiRxLen;
    uint32_t ucsiNotifies;
    uint8_t  ucsiBuf[48];
    uint8_t  ucsiNumConn;
    uint32_t ucsiCapAttr;
    uint16_t ucsiPdVer;
    UcsiConnSnap ucsiConn[3];
};

struct __attribute__((packed)) PmicGlinkHdr {
    uint32_t owner;
    uint32_t type;
    uint32_t opcode;
};

struct __attribute__((packed)) BattUpdateReq {
    PmicGlinkHdr hdr;
    uint32_t battery_id;
};

struct __attribute__((packed)) BattEnableReq {
    PmicGlinkHdr hdr;
    uint32_t battery_id;
    uint32_t power_state;
    uint32_t low_capacity;
    uint32_t high_capacity;
};
static_assert(sizeof(BattEnableReq) == 28u, "PMIC GLINK battmgr enable req must be 28 bytes");

struct __attribute__((packed)) BattInfoPayload {
    uint32_t power_unit;          // 0=mWh, 1=mAh
    uint32_t design_capacity;
    uint32_t last_full_capacity;
    uint32_t battery_tech;
    uint32_t design_voltage;      // mV
    uint32_t capacity_low;
    uint32_t capacity_warning;
    uint32_t cycle_count;
};

struct __attribute__((packed)) BattStatusPayload {
    uint32_t battery_state;       // BIT(0)=discharging, BIT(1)=charging, BIT(2)=critical
    uint32_t capacity;            // mWh or mAh
    uint32_t rate;                // mW or mA (unsigned magnitude)
    uint32_t battery_voltage;     // mV
    uint32_t power_state;         // BIT(0)=online, BIT(1)=discharging, BIT(2)=charging
    uint32_t charging_source;     // 1=AC, 2=USB, 3=Wireless
    uint32_t temperature;         // tenths of Kelvin
};

struct BattSnapshot {
    bool infoValid;
    bool statusValid;
    uint32_t powerUnit;
    uint32_t designCap;
    uint32_t fullCap;
    uint32_t designMv;
    uint32_t cycleCount;
    uint32_t batState;
    uint32_t curCap;
    uint32_t rate;
    uint32_t voltageMv;
    uint32_t powerState;
    uint32_t chgSource;
    uint32_t tempDeciK;
    int rawPercent;
    int percent;
    int ocvCellMv;
    bool voltageFallback;
    bool external;
    bool charging;
    bool full;
    bool atWarn;
    bool atCritical;
    int amperageMa;
    int timeRemainingMin;
    uint32_t rxCount;
    uint32_t infoRxCount;
    uint32_t statusRxCount;
    uint32_t notifRxCount;
};

static inline uint32_t estimateCellCount(uint32_t designMv, uint32_t voltageMv) {
    uint32_t refMv = (designMv >= 5000u && designMv <= 24000u)
        ? designMv
        : ((voltageMv >= 5000u && voltageMv <= 24000u) ? voltageMv : 7740u);
    uint32_t cells = (refMv + 1900u) / 3850u;
    if (cells < 1u) cells = 1u;
    if (cells > 6u) cells = 6u;
    return cells;
}

static inline int estimateCellOcvMv(uint32_t voltageMv, uint32_t cells, int ma, bool external) {
    if (voltageMv < 3000u || cells == 0u) return 0;
    int vCell = static_cast<int>(voltageMv / cells);
    // Typical 2S2P laptop pack internal resistance is ~90 mOhm (~45 mOhm/cell).
    // Compensate terminal voltage for IR rise during charging or sag during discharging.
    int effMa = ma;
    if (effMa == 0 && !external) {
        effMa = -800; // conservative light discharge load when rate is unavailable
    }
    int irMv = (effMa * 45) / 1000;
    if (irMv > 250) irMv = 250;
    if (irMv < -250) irMv = -250;
    return vCell - irMv;
}

static inline int ocvCellToPercent(int ocvCellMv) {
    // High-voltage Li-Po (3.85-3.87 V nominal, 4.35-4.40 V full, 3.30 V cutoff) OCV curve.
    static constexpr struct { int mv; int pct; } kPts[] = {
        { 3300,   0 },
        { 3450,   5 },
        { 3580,  10 },
        { 3670,  20 },
        { 3740,  30 },
        { 3800,  45 },
        { 3860,  55 },
        { 3950,  70 },
        { 4070,  85 },
        { 4210,  95 },
        { 4330, 100 },
    };
    static constexpr size_t kN = sizeof(kPts) / sizeof(kPts[0]);
    if (ocvCellMv <= kPts[0].mv) return kPts[0].pct;
    if (ocvCellMv >= kPts[kN - 1].mv) return kPts[kN - 1].pct;
    for (size_t i = 1; i < kN; ++i) {
        if (ocvCellMv <= kPts[i].mv) {
            int mv0 = kPts[i - 1].mv, mv1 = kPts[i].mv;
            int p0 = kPts[i - 1].pct, p1 = kPts[i].pct;
            int num = (ocvCellMv - mv0) * (p1 - p0);
            int den = mv1 - mv0;
            return p0 + (num + den / 2) / den;
        }
    }
    return 100;
}

static inline void applyBattInfo(BattSnapshot &s, const BattInfoPayload &info) {
    s.infoValid = true;
    s.infoRxCount++;
    s.powerUnit = info.power_unit;
    s.designCap = info.design_capacity;
    s.fullCap = info.last_full_capacity;
    s.designMv = info.design_voltage;
    s.cycleCount = info.cycle_count;
}

static inline void applyBattStatus(BattSnapshot &s, const BattStatusPayload &st) {
    s.statusValid = true;
    s.statusRxCount++;
    s.batState = st.battery_state;
    s.curCap = st.capacity;
    s.rate = st.rate;
    s.voltageMv = st.battery_voltage;
    s.powerState = st.power_state;
    s.chgSource = st.charging_source;
    s.tempDeciK = st.temperature;

    bool dischFlag = ((st.battery_state & 1u) != 0) || ((st.power_state & 2u) != 0);
    bool chgFlag   = ((st.battery_state & 2u) != 0) || ((st.power_state & 4u) != 0);
    bool ext       = (st.charging_source != 0u) || ((st.power_state & 1u) != 0);

    // Rate in BATTMGR_BAT_STATUS may be signed (negative on discharge) or unsigned magnitude.
    // 0xFFFFFFFF indicates unknown rate.
    int ma = 0;
    if (st.rate != 0xFFFFFFFFu && st.rate != 0x80000000u) {
        int32_t srate = static_cast<int32_t>(st.rate);
        bool neg = (srate < 0);
        uint32_t mag = neg ? static_cast<uint32_t>(-srate) : static_cast<uint32_t>(srate);
        if (mag <= 200000u) {
            if (s.powerUnit == 0u && st.battery_voltage >= 3000u) {
                ma = static_cast<int>((static_cast<uint64_t>(mag) * 1000ULL) / st.battery_voltage);
            } else {
                ma = static_cast<int>(mag);
            }
            if (neg || dischFlag) ma = -ma;
            if (!ext && ma > 0) ma = -ma;
        }
    }

    uint32_t denom = (s.fullCap > 0u) ? s.fullCap : s.designCap;
    int rawPct = 50;
    if (denom > 0u) {
        rawPct = static_cast<int>((static_cast<uint64_t>(st.capacity) * 100ULL + (denom / 2u)) / denom);
        if (rawPct > 100) rawPct = 100;
        if (rawPct < 0) rawPct = 0;
    }

    uint32_t cells = estimateCellCount(s.designMv, st.battery_voltage);
    int instOcv = estimateCellOcvMv(st.battery_voltage, cells, ma, ext);
    if (instOcv > 0) {
        int delta = instOcv - s.ocvCellMv;
        if (s.ocvCellMv <= 0 || delta > 250 || delta < -250) {
            s.ocvCellMv = instOcv;
        } else {
            s.ocvCellMv = (s.ocvCellMv * 3 + instOcv + 2) / 4;
        }
    }

    bool chg = chgFlag;
    bool disch = dischFlag;
    if (ext) {
        if (ma >= 200) {
            chg = true;
            disch = false;
        } else if (ma <= -200) {
            chg = false;
            disch = true;
        }
    } else {
        chg = false;
        disch = true;
    }

    // Detect fuel-gauge desynchronization where firmware reports near-full capacity
    // while measured open-circuit cell voltage is far below full.
    int estPct = (s.ocvCellMv > 0) ? ocvCellToPercent(s.ocvCellMv) : rawPct;
    if (s.ocvCellMv > 0) {
        bool severeDesync =
            (rawPct >= 90 && s.ocvCellMv < 3950) ||
            (rawPct >= 80 && s.ocvCellMv < 3800) ||
            (rawPct >= 50 && s.ocvCellMv < 3550) ||
            (rawPct >= 95 && chg && ma >= 500 && s.ocvCellMv < 4150);
        if (severeDesync) {
            s.voltageFallback = true;
        } else if (s.voltageFallback) {
            int diff = rawPct - estPct;
            if (diff < 0) diff = -diff;
            if (diff <= 10) {
                s.voltageFallback = false;
            }
        }
    }

    int pct = s.voltageFallback ? estPct : rawPct;
    if (chg && ma >= 300 && pct >= 100) {
        pct = 99;
    }
    if (pct < 1 && st.battery_voltage >= 3000u && (s.ocvCellMv > 3320 || ext)) {
        pct = 1;
    }

    // If desynced and plugged in with low voltage (e.g. trickle charge before current reports),
    // avoid falsely showing FullyCharged.
    if (ext && !disch && s.voltageFallback && pct < 98 && !chg) {
        chg = true;
    }
    bool full = ext && !chg && !disch && (pct >= 98) && (s.ocvCellMv == 0 || s.ocvCellMv >= 4180);

    uint32_t mv = (s.designMv >= 5000u) ? s.designMv : (st.battery_voltage >= 5000u ? st.battery_voltage : 7740u);
    uint32_t fullEnergy = (s.fullCap > 0u) ? s.fullCap : s.designCap;
    uint32_t rawFullMah = (s.powerUnit == 0u)
        ? static_cast<uint32_t>((static_cast<uint64_t>(fullEnergy) * 1000ULL) / mv)
        : fullEnergy;
    uint32_t rawCurMah = s.voltageFallback
        ? static_cast<uint32_t>((static_cast<uint64_t>(rawFullMah) * static_cast<uint64_t>(pct) + 50ULL) / 100ULL)
        : ((s.powerUnit == 0u)
            ? static_cast<uint32_t>((static_cast<uint64_t>(st.capacity) * 1000ULL) / mv)
            : st.capacity);

    int timeMin = -1;
    if (chg && ma >= 100 && rawFullMah > rawCurMah) {
        uint32_t rem = rawFullMah - rawCurMah;
        timeMin = static_cast<int>((static_cast<uint64_t>(rem) * 60ULL) / static_cast<uint64_t>(ma));
        if (timeMin > 1440) timeMin = 1440;
    } else if (disch && ma <= -100 && rawCurMah > 0u) {
        uint32_t drain = static_cast<uint32_t>(-ma);
        timeMin = static_cast<int>((static_cast<uint64_t>(rawCurMah) * 60ULL) / static_cast<uint64_t>(drain));
        if (timeMin > 1440) timeMin = 1440;
    } else if (full) {
        timeMin = 0;
    }

    s.rawPercent = rawPct;
    s.percent = pct;
    s.external = ext;
    s.charging = chg;
    s.full = full;
    s.atWarn = !ext && (pct <= 10);
    s.atCritical = !ext && (pct <= 5 || (st.battery_state & 4u) != 0);
    s.amperageMa = ma;
    s.timeRemainingMin = timeMin;
}

} // namespace x1e_batt

#ifndef X1E_BATT_HOST_TEST
class AppleSmartBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(AppleSmartBattery)
public:
    void setNum(const char *key, int64_t val) {
        const OSSymbol *sym = OSSymbol::withCString(key);
        OSNumber *n = OSNumber::withNumber((unsigned long long)val, 32);
        if (sym && n) setPSProperty(sym, n);
        OSSafeReleaseNULL(n);
        OSSafeReleaseNULL(sym);
    }
    void setFlag(const char *key, bool val) {
        const OSSymbol *sym = OSSymbol::withCString(key);
        if (sym) setPSProperty(sym, val ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(sym);
    }
    void setStr(const char *key, const char *val) {
        const OSSymbol *sym = OSSymbol::withCString(key);
        OSString *str = OSString::withCString(val);
        if (sym && str) setPSProperty(sym, str);
        OSSafeReleaseNULL(str);
        OSSafeReleaseNULL(sym);
    }
    void publishSnapshot(const x1e_batt::BattSnapshot &s) {
        setBatteryInstalled(true);
        setExternalConnected(s.external);
        setExternalChargeCapable(s.external);
        setIsCharging(s.charging);
        setAtWarnLevel(s.atWarn);
        setAtCriticalLevel(s.atCritical);
        setCurrentCapacity(s.percent);
        setMaxCapacity(100);
        setVoltage(s.voltageMv > 0 ? (int)s.voltageMv : 7740);
        setAmperage(s.amperageMa);
        if (s.cycleCount > 0) setCycleCount((int)s.cycleCount);
        setFlag("FullyCharged", s.full);
        setFlag("AppleRawExternalConnected", s.external);
        setNum("InstantAmperage", s.amperageMa);
        setNum("PermanentFailureStatus", 0);
        setStr("BatterySerialNumber", "X1E80100-BATT0");
        setStr("Serial", "X1E80100-BATT0");
        if (s.timeRemainingMin >= 0) {
            setNum("TimeRemaining", s.timeRemainingMin);
            if (s.charging) {
                setNum("AvgTimeToFull", s.timeRemainingMin);
                setNum("AvgTimeToEmpty", 65535);
            } else if (!s.external) {
                setNum("AvgTimeToEmpty", s.timeRemainingMin);
                setNum("AvgTimeToFull", 65535);
            } else {
                setNum("AvgTimeToFull", 0);
                setNum("AvgTimeToEmpty", 65535);
            }
        }
        uint32_t mv = (s.designMv >= 5000u) ? s.designMv : (s.voltageMv >= 5000u ? s.voltageMv : 7740u);
        uint32_t rawFullMah = (s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.fullCap * 1000ULL) / mv) : s.fullCap;
        uint32_t rawDesMah = (s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.designCap * 1000ULL) / mv) : s.designCap;
        uint32_t rawCurMah = s.voltageFallback
            ? (uint32_t)(((uint64_t)rawFullMah * (uint64_t)s.percent + 50ULL) / 100ULL)
            : ((s.powerUnit == 0u) ? (uint32_t)(((uint64_t)s.curCap * 1000ULL) / mv) : s.curCap);
        if (rawFullMah > 0) {
            setNum("AppleRawCurrentCapacity", rawCurMah);
            setNum("AppleRawMaxCapacity", rawFullMah);
            setNum("NominalChargeCapacity", rawFullMah);
        }
        if (rawDesMah > 0) {
            setNum(kIOPMPSDesignCapacityKey, rawDesMah);
        }
        if (s.tempDeciK > 2000u && s.tempDeciK < 4000u) {
            setNum("Temperature", (int64_t)s.tempDeciK * 10);
        }
        updateStatus();
    }
};

OSDefineMetaClassAndStructors(AppleSmartBattery, IOPMPowerSource)
#endif
