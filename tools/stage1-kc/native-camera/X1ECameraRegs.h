/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1ECameraRegs.h — Clean-room Qualcomm X1E80100 (Snapdragon X Elite) CAMSS,
 * CAMCC, CCI1, CSIPHY4, CSID_LITE0, VFE_LITE0, TLMM, RPMh VRM, and OmniVision
 * OV02C10 hardware register constants and pure host-testable protocol helpers
 * for Lenovo Yoga Slim 7x (83ED).
 *
 * All physical addresses, clock register offsets, regulator rails, GPIO mux
 * functions, and MIPI CSI-2 / sensor register tables are derived cleanly from
 * public Qualcomm X1E80100 / OV02C10 hardware specifications.
 */
#ifndef X1E_CAMERA_REGS_H
#define X1E_CAMERA_REGS_H

#include <stddef.h>
#include <stdint.h>

namespace x1e_cam_hw {

/* ---- Physical MMIO regions on X1E80100 (Lenovo Yoga Slim 7x) ---- */
static constexpr uint64_t kGccPhys         = 0x00100000ULL;
static constexpr uint64_t kGccSize         = 0x00100000ULL;

static constexpr uint64_t kTlmmPhys        = 0x0F100000ULL;
static constexpr uint64_t kTlmmStride      = 0x00001000ULL;

static constexpr uint64_t kCmdDbPhys       = 0x81C60000ULL;
static constexpr uint64_t kCmdDbSize       = 0x00020000ULL;
static constexpr uint64_t kAppsRscPhys     = 0x17520000ULL;
static constexpr uint64_t kAppsRscSize     = 0x00010000ULL;
static constexpr uint32_t kAppsRscTcsOff   = 0x00000D00u;

static constexpr uint64_t kAppsSmmuPhys    = 0x15000000ULL;
static constexpr uint64_t kAppsSmmuSize    = 0x00100000ULL;

static constexpr uint64_t kCamccPhys       = 0x0ADE0000ULL;
static constexpr uint64_t kCamccSize       = 0x00020000ULL;

static constexpr uint64_t kCci1Phys        = 0x0AC16000ULL;
static constexpr uint64_t kCci1Size        = 0x00001000ULL;

static constexpr uint64_t kCsiphy4Phys     = 0x0ACEC000ULL;
static constexpr uint64_t kCsiphy4Size     = 0x00004000ULL;

static constexpr uint64_t kCsidWrapPhys    = 0x0ACB6000ULL;
static constexpr uint64_t kCsidWrapSize    = 0x00001000ULL;

static constexpr uint64_t kCsidLite0Phys   = 0x0ACC6000ULL;
static constexpr uint64_t kCsidLite0Size   = 0x00001000ULL;

static constexpr uint64_t kVfeLite0Phys    = 0x0ACC7000ULL;
static constexpr uint64_t kVfeLite0Size    = 0x00002000ULL;

/* ---- Lenovo Yoga Slim 7x TLMM GPIO assignments ---- */
static constexpr uint32_t kGpioMclk4       = 100u; /* func 1 = cam_aon, 16 mA, no-pull */
static constexpr uint32_t kGpioCci1Sda     = 235u; /* func 1 = aon_cci, 2 mA, pull-up */
static constexpr uint32_t kGpioCci1Scl     = 236u; /* func 1 = aon_cci, 2 mA, pull-up */
static constexpr uint32_t kGpioSensorRstN  = 237u; /* func 0 = gpio, active-low reset */

/* TLMM register offsets inside a GPIO's 0x1000 page */
static constexpr uint32_t kTlmmCfgReg      = 0x00u;
static constexpr uint32_t kTlmmInOutReg    = 0x04u;

/* TLMM GPIO_CFG bitfields: pull[1:0], func[5:2], drv[8:6], oe[9], egpio_present[11], egpio_enable[12] */
static constexpr uint32_t kTlmmPullNone     = 0u;
static constexpr uint32_t kTlmmPullDown     = 1u;
static constexpr uint32_t kTlmmPullUp       = 3u;
static constexpr uint32_t kTlmmCfgLowMask   = 0x3FFu; /* pull[1:0], func[5:2], drv[8:6], oe[9] */
static constexpr uint32_t kTlmmEgpioPresent = (1u << 11); /* RO: pin has AON/island eGPIO mux */
static constexpr uint32_t kTlmmEgpioEnable  = (1u << 12); /* 1 = claim pin for APPS TLMM (pinctrl-msm.c) */

static inline uint32_t tlmmEncodeCfg(uint32_t func, uint32_t drvMa, uint32_t pull, bool oe)
{
    uint32_t drvCode = (drvMa >= 2u) ? ((drvMa - 2u) / 2u) : 0u;
    if (drvCode > 7u) drvCode = 7u;
    return (pull & 3u) | ((func & 0xFu) << 2) | ((drvCode & 7u) << 6) | (oe ? (1u << 9) : 0u);
}

/* Read-modify-write helper: updates pull/func/drv/oe while preserving upper TLMM bits
 * and setting EGPIO_ENABLE (bit 12) whenever EGPIO_PRESENT (bit 11) is set so APPS TLMM
 * claims ownership of AON-capable camera pins (GPIO 100/235/236/237 on X1E80100). */
static inline uint32_t tlmmApplyCfg(uint32_t curCfg, uint32_t func, uint32_t drvMa, uint32_t pull, bool oe)
{
    uint32_t val = (curCfg & ~kTlmmCfgLowMask) | tlmmEncodeCfg(func, drvMa, pull, oe);
    if (val & kTlmmEgpioPresent)
        val |= kTlmmEgpioEnable;
    return val;
}

/* ---- RPMh VRM regulator descriptors for Yoga Slim 7x OV02C10 + CSIPHY4 ---- */
static constexpr uint32_t kVrmRegVoltage   = 0x00u; /* voltage in mV */
static constexpr uint32_t kVrmRegEnable    = 0x04u; /* 0 = off, 1 = on */
static constexpr uint32_t kVrmRegMode      = 0x08u; /* PMIC5 LDO HPM = 7 */
static constexpr uint32_t kPmic5LdoModeHpm = 7u;

struct RailSpec {
    const char *cmdDbName;
    uint16_t    millivolts;
    uint8_t     mode;
    bool        isSensorRail; /* true = PM8010 sensor rail, false = CSIPHY4 PHY rail */
};

static constexpr uint32_t kNumCameraRails = 5u;
static constexpr RailSpec kCameraRails[kNumCameraRails] = {
    { "ldom3", 1800u, kPmic5LdoModeHpm, true  }, /* OV02C10 DOVDD (1.8 V, vreg_l3m_1p8) */
    { "ldob7", 2800u, kPmic5LdoModeHpm, true  }, /* OV02C10 AVDD  (2.8 V, vreg_l7b_2p8) */
    { "ldom1", 1200u, kPmic5LdoModeHpm, true  }, /* OV02C10 DVDD  (1.2 V, vreg_l1m_1p2) */
    { "ldoc2",  880u, kPmic5LdoModeHpm, false }, /* CSIPHY4 VDDA  (0.88 V, vreg_l2c_0p8) */
    { "ldoc1", 1200u, kPmic5LdoModeHpm, false }, /* CSIPHY4 VDDA  (1.2 V, vreg_l1c_1p2) */
};

/* ---- GCC camera clock offsets (base 0x00100000) ---- */
static constexpr uint32_t kGccCameraBcr          = 0x26000u;
static constexpr uint32_t kGccCameraAhbCbcr      = 0x26004u;
static constexpr uint32_t kGccQmipCamNrtAhbCbcr  = 0x26008u;
static constexpr uint32_t kGccQmipCamRtAhbCbcr   = 0x2600Cu;
static constexpr uint32_t kGccCameraHfAxiCbcr    = 0x26010u;
static constexpr uint32_t kGccCameraSfAxiCbcr    = 0x2601Cu;
static constexpr uint32_t kGccCameraXoCbcr       = 0x26028u;

/* ---- CAMCC clock & GDSC offsets (base 0x0ADE0000) ---- */
static constexpr uint32_t kCamccPll0             = 0x00000u; /* Lucid OLE PLL0 = 1200 MHz */
static constexpr uint32_t kPllMode               = 0x00u;
static constexpr uint32_t kPllOpmode             = 0x04u;
static constexpr uint32_t kPllLVal               = 0x10u;
static constexpr uint32_t kPllAlpha              = 0x14u;
static constexpr uint32_t kPllUserCtl            = 0x18u;
static constexpr uint32_t kPllUserCtlU           = 0x1Cu;
static constexpr uint32_t kPllCfgCtl             = 0x20u;
static constexpr uint32_t kPllCfgCtlU            = 0x24u;
static constexpr uint32_t kPllCfgCtlU1           = 0x28u;
static constexpr uint32_t kPllTestCtl            = 0x2Cu;
static constexpr uint32_t kPllTestCtlU           = 0x30u;
static constexpr uint32_t kPllTestCtlU1          = 0x34u;
static constexpr uint32_t kPllTestCtlU2          = 0x38u;

/* CAMCC PLL0 static configuration: 19.2 MHz * 62.5 = 1200 MHz
 * MAIN = 1200 MHz (src=1), EVEN = 600 MHz (post_div=2, src=2), ODD = 400 MHz (post_div=3, src=3) */
static constexpr uint32_t kCamccPll0LVal         = 0x3Eu;
static constexpr uint32_t kCamccPll0Alpha        = 0x8000u;
static constexpr uint32_t kCamccPll0CalL         = 0x44u;
static constexpr uint32_t kCamccPll0CfgCtl       = 0x20485699u;
static constexpr uint32_t kCamccPll0CfgCtlU      = 0x00182261u;
static constexpr uint32_t kCamccPll0CfgCtlU1     = 0x82AA299Cu;
static constexpr uint32_t kCamccPll0TestCtl      = 0x00000000u;
static constexpr uint32_t kCamccPll0TestCtlU     = 0x00000003u;
static constexpr uint32_t kCamccPll0TestCtlU1    = 0x00009000u;
static constexpr uint32_t kCamccPll0TestCtlU2    = 0x00000034u;
static constexpr uint32_t kCamccPll0UserCtl      = 0x00008400u; /* post_div_even=2 (bits 13:10=1), post_div_odd=3 (bits 17:14=2) */
static constexpr uint32_t kCamccPll0UserCtlU     = 0x00000005u;

/* CAMCC GDSC & critical CBCRs */
static constexpr uint32_t kCamccTitanTopGdsc     = 0x13A6Cu;
static constexpr uint32_t kCamccCoreAhbCbcr      = 0x13A80u;
static constexpr uint32_t kCamccXoRcg            = 0x13A84u;
static constexpr uint32_t kCamccGdscCbcr         = 0x13A9Cu;
static constexpr uint32_t kCamccSleepRcg         = 0x13AA0u;
static constexpr uint32_t kCamccSleepCbcr        = 0x13AB8u;

/* CAMCC RCGs */
static constexpr uint32_t kCamccFastAhbRcg       = 0x10018u; /* 200 MHz: PLL0_EVEN(2) / 3 (hid=5) */
static constexpr uint32_t kCamccSlowAhbRcg       = 0x10148u; /*  80 MHz: PLL0_EVEN(2) / 7.5 (hid=14) */
static constexpr uint32_t kCamccCphyRxRcg        = 0x11164u; /* 400 MHz: PLL0_MAIN(1) / 3 (hid=5) */
static constexpr uint32_t kCamccIfeLiteRcg       = 0x13000u; /* 400 MHz: PLL0_ODD(3)  / 1 (hid=1) */
static constexpr uint32_t kCamccIfeLiteCsidRcg   = 0x1313Cu; /* 400 MHz: PLL0_ODD(3)  / 1 (hid=1) */
static constexpr uint32_t kCamccCci1Rcg          = 0x1378Cu; /* 37.5 MHz: PLL0_EVEN(2) / 16 (hid=31) */
static constexpr uint32_t kCamccCsidRcg          = 0x138D4u; /* 400 MHz: PLL0_MAIN(1) / 3 (hid=5) */
static constexpr uint32_t kCamccCamnocAxiRtRcg   = 0x138F8u; /* 400 MHz: PLL0_ODD(3)  / 1 (hid=1) */
static constexpr uint32_t kCamccMclk4Rcg         = 0x15070u; /* 19.2 MHz: BI_TCXO(0) / 1 (hid=1) */
static constexpr uint32_t kCamccCsi4PhyTimerRcg  = 0x1538Cu; /* 400 MHz: PLL0_ODD(3)  / 1 (hid=1) */

/* CAMCC CBCRs */
static constexpr uint32_t kCamccIfeLiteCbcr      = 0x1312Cu;
static constexpr uint32_t kCamccCpasIfeLiteCbcr  = 0x13138u;
static constexpr uint32_t kCamccIfeLiteCsidCbcr  = 0x13268u;
static constexpr uint32_t kCamccIfeLiteCphyRxCbcr = 0x13274u;
static constexpr uint32_t kCamccIfeLiteAhbCbcr   = 0x13278u;
static constexpr uint32_t kCamccCci1Cbcr         = 0x138B8u;
static constexpr uint32_t kCamccCpasAhbCbcr      = 0x138BCu;
static constexpr uint32_t kCamccCpasFastAhbCbcr  = 0x138C8u;
static constexpr uint32_t kCamccCsidCbcr         = 0x138ECu;
static constexpr uint32_t kCamccCamnocAxiRtCbcr  = 0x13910u;
static constexpr uint32_t kCamccCamnocAxiNrtCbcr = 0x13920u;
static constexpr uint32_t kCamccCamnocDcdXoCbcr  = 0x1392Cu;
static constexpr uint32_t kCamccCamnocXoCbcr     = 0x13930u;
static constexpr uint32_t kCamccMclk4Cbcr        = 0x15088u;
static constexpr uint32_t kCamccCsidCsiphyRxCbcr = 0x15100u;
static constexpr uint32_t kCamccCsi4PhyTimerCbcr = 0x154B8u;
static constexpr uint32_t kCamccCsiphy4Cbcr      = 0x154BCu;

/* RCG CFG_RCGR helper: src_sel in [10:8], hid_div (2*div - 1) in [4:0] */
static inline uint32_t rcgEncodeCfg(uint32_t srcSel, uint32_t hidDiv)
{
    return (hidDiv & 0x1Fu) | ((srcSel & 7u) << 8);
}

/* ---- CCI1 (Camera Control Interface, base 0x0AC16000, master 1) ---- */
static constexpr uint32_t kCciMasterIdx          = 1u; /* cci1_i2c1 */
static constexpr uint32_t kCciHwVersion          = 0x000u;
static constexpr uint32_t kCciResetCmd           = 0x004u;
static constexpr uint32_t kCciResetAllMask       = 0x0F73F3F7u;
static constexpr uint32_t kCciResetM1Mask        = 0x0003F001u;
static constexpr uint32_t kCciQueueStart         = 0x008u;
static constexpr uint32_t kCciHaltReq            = 0x034u;

static inline uint32_t cciSclCtl(uint32_t m)     { return 0x100u + 0x100u * m; }
static inline uint32_t cciSdaCtl0(uint32_t m)    { return 0x104u + 0x100u * m; }
static inline uint32_t cciSdaCtl1(uint32_t m)    { return 0x108u + 0x100u * m; }
static inline uint32_t cciSdaCtl2(uint32_t m)    { return 0x10Cu + 0x100u * m; }
static inline uint32_t cciMiscCtl(uint32_t m)    { return 0x110u + 0x100u * m; }
static inline uint32_t cciReadData(uint32_t m)   { return 0x118u + 0x100u * m; }
static inline uint32_t cciReadBufLvl(uint32_t m) { return 0x11Cu + 0x100u * m; }

static inline uint32_t cciExecWordCnt(uint32_t m, uint32_t q) { return 0x300u + 0x200u * m + 0x100u * q; }
static inline uint32_t cciCurWordCnt(uint32_t m, uint32_t q)  { return 0x304u + 0x200u * m + 0x100u * q; }
static inline uint32_t cciLoadData(uint32_t m, uint32_t q)    { return 0x310u + 0x200u * m + 0x100u * q; }

static constexpr uint32_t kCciIrqGlobalClear     = 0xC00u;
static constexpr uint32_t kCciIrqMask0           = 0xC04u;
static constexpr uint32_t kCciIrqClear0          = 0xC08u;
static constexpr uint32_t kCciIrqStatus0         = 0xC0Cu;

static constexpr uint32_t kCciIrqM1RdDone        = (1u << 12);
static constexpr uint32_t kCciIrqM1Q0Report      = (1u << 16);
static constexpr uint32_t kCciIrqM1Q1Report      = (1u << 20);
static constexpr uint32_t kCciIrqRstDoneAck      = (1u << 24);
static constexpr uint32_t kCciIrqM1HaltAck       = (1u << 26);
static constexpr uint32_t kCciIrqM1Q0Nack        = (1u << 29);
static constexpr uint32_t kCciIrqM1Q1Nack        = (1u << 30);
static constexpr uint32_t kCciIrqM1ErrMask       = 0x60EE6000u;

static constexpr uint32_t kCciCmdSetParam        = 1u;
static constexpr uint32_t kCciCmdReport          = 8u;
static constexpr uint32_t kCciCmdWrite           = 9u;
static constexpr uint32_t kCciCmdRead            = 10u;
static constexpr uint32_t kCciCmdReportIrqEn     = (1u << 8);
static constexpr uint32_t kCciMiscSclStretch     = (1u << 8);

struct CciTiming {
    uint16_t thigh, tlow, tsuSto, tsuSta, thdDat, thdSta, tbuf, trdhld, tsp;
};

/* 37.5 MHz CCI clock, 400 kHz I2C Fast Mode (conservative & reliable for OV02C10) */
static constexpr CciTiming kCciTiming37m5Fast = {
    38u, 56u, 40u, 40u, 22u, 35u, 62u, 6u, 3u
};

/* Pack a CCI write command (<= 10 payload bytes) into up to 3 32-bit FIFO words.
 * Returns number of 32-bit words written to outWords (excluding SET_PARAM and REPORT). */
static inline uint32_t cciPackWriteWords(const uint8_t *buf, uint16_t len, uint32_t outWords[3])
{
    if (!buf || len == 0u || len > 10u) return 0u;
    uint8_t load[12] = {};
    load[0] = static_cast<uint8_t>(kCciCmdWrite | ((len & 0xFu) << 4));
    for (uint16_t i = 0; i < len; ++i)
        load[1u + i] = buf[i];
    const uint32_t totalBytes = 1u + static_cast<uint32_t>(len);
    const uint32_t nWords = (totalBytes + 3u) / 4u;
    for (uint32_t w = 0; w < nWords; ++w) {
        const uint32_t off = w * 4u;
        outWords[w] = static_cast<uint32_t>(load[off]) |
                      (static_cast<uint32_t>(load[off + 1u]) << 8) |
                      (static_cast<uint32_t>(load[off + 2u]) << 16) |
                      (static_cast<uint32_t>(load[off + 3u]) << 24);
    }
    return nWords;
}

/* ---- OmniVision OV02C10 sensor (7-bit I2C addr 0x36 on CCI1 bus 1) ---- */
static constexpr uint8_t  kOv02c10I2cAddr        = 0x36u;
static constexpr uint32_t kOv02c10ChipId         = 0x00560243u;
static constexpr uint16_t kOv02c10RegChipId      = 0x300Au; /* 3 bytes big-endian */
static constexpr uint16_t kOv02c10RegStreamCtrl  = 0x0100u; /* 0 = standby, 1 = streaming */
static constexpr uint16_t kOv02c10RegExposure    = 0x3501u; /* 16-bit big-endian lines */
static constexpr uint16_t kOv02c10RegAnalogGain  = 0x3508u; /* 16-bit big-endian (val << 4) */
static constexpr uint16_t kOv02c10RegDigitalGain = 0x350Au; /* 24-bit big-endian (val << 6) */
static constexpr uint16_t kOv02c10RegVts         = 0x380Eu; /* 16-bit big-endian */
static constexpr uint16_t kOv02c10RegIspXWin     = 0x3810u; /* 16-bit big-endian */
static constexpr uint16_t kOv02c10RegIspYWin     = 0x3812u; /* 16-bit big-endian */
static constexpr uint16_t kOv02c10RegRotate      = 0x3820u; /* bit 3 = hflip(inv), bit 4 = vflip */
static constexpr uint16_t kOv02c10RegTestPattern = 0x4503u; /* bit 7 = enable, bits 1:0 = pattern */
static constexpr uint64_t kOv02c10LinkFreqHz     = 400000000ULL;
static constexpr uint32_t kOv02c10MclkHz         = 19200000u;
static constexpr uint16_t kOv02c10Vts2Lane30Fps  = 2328u; /* 2 * 1164 */

struct SensorRegVal {
    uint16_t reg;
    uint8_t  val;
};

/* OV02C10 1928x1092 @ 30 fps base configuration table */
static constexpr SensorRegVal kOv02c10BaseRegs[] = {
    {0x0301, 0x08}, {0x0303, 0x06}, {0x0304, 0x01}, {0x0305, 0xE0},
    {0x0313, 0x40}, {0x031C, 0x4F}, {0x3020, 0x97}, {0x3022, 0x01},
    {0x3026, 0xB4}, {0x303B, 0x00}, {0x303C, 0x4F}, {0x303D, 0xE6},
    {0x303E, 0x00}, {0x303F, 0x03}, {0x3021, 0x23}, {0x3501, 0x04},
    {0x3502, 0x6C}, {0x3504, 0x0C}, {0x3507, 0x00}, {0x3508, 0x08},
    {0x3509, 0x00}, {0x350A, 0x01}, {0x350B, 0x00}, {0x350C, 0x41},
    {0x3600, 0x84}, {0x3603, 0x08}, {0x3610, 0x57}, {0x3611, 0x1B},
    {0x3613, 0x78}, {0x3623, 0x00}, {0x3632, 0xA0}, {0x3642, 0xE8},
    {0x364C, 0x70}, {0x365F, 0x0F}, {0x3708, 0x30}, {0x3714, 0x24},
    {0x3725, 0x02}, {0x3737, 0x08}, {0x3739, 0x28}, {0x3749, 0x32},
    {0x374A, 0x32}, {0x374B, 0x32}, {0x374C, 0x32}, {0x374D, 0x81},
    {0x374E, 0x81}, {0x374F, 0x81}, {0x3752, 0x36}, {0x3753, 0x36},
    {0x3754, 0x36}, {0x3761, 0x00}, {0x376C, 0x81}, {0x3774, 0x18},
    {0x3776, 0x08}, {0x377C, 0x81}, {0x377D, 0x81}, {0x377E, 0x81},
    {0x37A0, 0x44}, {0x37A6, 0x44}, {0x37AA, 0x0D}, {0x37AE, 0x00},
    {0x37CB, 0x03}, {0x37CC, 0x01}, {0x37D8, 0x02}, {0x37D9, 0x10},
    {0x37E1, 0x10}, {0x37E2, 0x18}, {0x37E3, 0x08}, {0x37E4, 0x08},
    {0x37E5, 0x02}, {0x37E6, 0x08},
    /* Active 1928x1092 window */
    {0x3800, 0x00}, {0x3801, 0x00}, {0x3802, 0x00}, {0x3803, 0x00},
    {0x3804, 0x07}, {0x3805, 0x8F}, {0x3806, 0x04}, {0x3807, 0x47},
    {0x3808, 0x07}, {0x3809, 0x88}, {0x380A, 0x04}, {0x380B, 0x44},
    {0x3814, 0x01}, {0x3815, 0x01}, {0x3816, 0x01}, {0x3817, 0x01},
    {0x3820, 0xA8}, {0x3821, 0x00}, {0x3822, 0x80}, {0x3823, 0x08},
    {0x3824, 0x00}, {0x3825, 0x20}, {0x3826, 0x00}, {0x3827, 0x08},
    {0x382A, 0x00}, {0x382B, 0x08}, {0x382D, 0x00}, {0x382E, 0x00},
    {0x382F, 0x23}, {0x3834, 0x00}, {0x3839, 0x00}, {0x383A, 0xD1},
    {0x383E, 0x03}, {0x393D, 0x29}, {0x393F, 0x6E}, {0x394B, 0x06},
    {0x394C, 0x06}, {0x394D, 0x08}, {0x394F, 0x01}, {0x3950, 0x01},
    {0x3951, 0x01}, {0x3952, 0x01}, {0x3953, 0x01}, {0x3954, 0x01},
    {0x3955, 0x01}, {0x3956, 0x01}, {0x3957, 0x0E}, {0x3958, 0x08},
    {0x3959, 0x08}, {0x395A, 0x08}, {0x395B, 0x13}, {0x395C, 0x09},
    {0x395D, 0x05}, {0x395E, 0x02}, {0x395F, 0x00}, {0x3960, 0x00},
    {0x3961, 0x00}, {0x3962, 0x00}, {0x3963, 0x00}, {0x3964, 0x00},
    {0x3965, 0x00}, {0x3966, 0x00}, {0x3967, 0x00}, {0x3968, 0x01},
    {0x3969, 0x01}, {0x396A, 0x01}, {0x396B, 0x01}, {0x396C, 0x10},
    {0x396D, 0xF0}, {0x396E, 0x11}, {0x396F, 0x00}, {0x3970, 0x37},
    {0x3971, 0x37}, {0x3972, 0x37}, {0x3973, 0x37}, {0x3974, 0x00},
    {0x3975, 0x3C}, {0x3976, 0x3C}, {0x3977, 0x3C}, {0x3978, 0x3C},
    {0x3C00, 0x0F}, {0x3C20, 0x01}, {0x3C21, 0x08}, {0x3F00, 0x8B},
    {0x3F02, 0x0F}, {0x4000, 0xC3}, {0x4001, 0xE0}, {0x4002, 0x00},
    {0x4003, 0x40}, {0x4008, 0x04}, {0x4009, 0x23}, {0x400A, 0x04},
    {0x400B, 0x01}, {0x4077, 0x06}, {0x4078, 0x00}, {0x4079, 0x1A},
    {0x407A, 0x7F}, {0x407B, 0x01}, {0x4080, 0x03}, {0x4081, 0x84},
    {0x4308, 0x03}, {0x4309, 0xFF}, {0x430D, 0x00}, {0x4806, 0x00},
    {0x4813, 0x00}, {0x4837, 0x10}, {0x4857, 0x05}, {0x4500, 0x07},
    {0x4501, 0x00}, {0x4503, 0x00}, {0x450A, 0x04}, {0x450E, 0x00},
    {0x450F, 0x00}, {0x4900, 0x00}, {0x4901, 0x00}, {0x4902, 0x01},
    {0x5001, 0x50}, {0x5006, 0x00}, {0x5080, 0x40}, {0x5181, 0x2B},
    {0x5202, 0xA3}, {0x5206, 0x01}, {0x5207, 0x00}, {0x520A, 0x01},
    {0x520B, 0x00}, {0x365D, 0x00}, {0x4815, 0x40}, {0x4816, 0x12},
    {0x4F00, 0x01},
};

/* OV02C10 2-lane MIPI D-PHY @ 400 MHz link freq (Yoga Slim 7x wiring) */
static constexpr SensorRegVal kOv02c10Lane2Regs[] = {
    {0x301B, 0xF0}, {0x3027, 0xF1}, {0x380C, 0x04}, {0x380D, 0x74},
    {0x380E, 0x09}, {0x380F, 0x18}, {0x394E, 0x0A}, {0x4041, 0x20},
    {0x4884, 0x04}, {0x4800, 0x64}, {0x4D00, 0x03}, {0x4D01, 0xD8},
    {0x4D02, 0xBA}, {0x4D03, 0xA0}, {0x4D04, 0xB7}, {0x4D05, 0x34},
    {0x4D0D, 0x00}, {0x5000, 0xFD}, {0x481F, 0x30},
    /* PLL configuration for 400 MHz link frequency from 19.2 MHz MCLK */
    {0x0303, 0x05}, {0x0305, 0x90}, {0x0316, 0x90}, {0x3016, 0x32},
};

/* ---- CSIPHY4 (4nm 2PH v2.1.2 D-PHY, base 0x0ACEC000, common offset 0x1000) ---- */
static constexpr uint32_t kCsiphyCmnOff          = 0x1000u;
static inline uint32_t csiphyCmnCtrl(uint32_t n) { return kCsiphyCmnOff + 4u * n; }
static constexpr uint32_t kCsiphyCtrl5ClkEn      = (1u << 7);
static constexpr uint32_t kCsiphyCtrl6PwrdnB     = (1u << 0);

enum CsiphyParamType : uint8_t {
    kCsiphyParamDefault   = 0,
    kCsiphyParamSettleLo  = 1,
    kCsiphyParamSkewCal   = 2,
};

struct CsiphyRegEntry {
    uint16_t addr;
    uint8_t  val;
    uint8_t  delayUs;
    CsiphyParamType kind;
};

/* Compute MIPI D-PHY T_hs_settle count from CSI-2 link frequency and PHY timer clock */
static inline uint8_t csiphyCalcSettleCnt(uint64_t linkFreqHz, uint32_t timerClkHz)
{
    if (linkFreqHz == 0ULL || timerClkHz == 0u) return 0x10u;
    const uint64_t uiPs = (1000000000000ULL / linkFreqHz) / 2ULL;
    const uint64_t tHsSettlePs = 85000ULL + 6ULL * uiPs;
    const uint64_t timerPeriodPs = 1000000000000ULL / static_cast<uint64_t>(timerClkHz);
    if (timerPeriodPs == 0ULL) return 0x10u;
    const uint64_t ticks = tHsSettlePs / timerPeriodPs;
    return (ticks > 6ULL) ? static_cast<uint8_t>((ticks - 6ULL) & 0xFFu) : 1u;
}

/* X1E80100 4nm 2PH v2.1.2 D-PHY initialization table (clock lane + 4 data lanes) */
static constexpr CsiphyRegEntry kCsiphyX1eRegs[] = {
    /* Power up 2-phase D-PHY blocks */
    {0x1014, 0xD5, 0, kCsiphyParamDefault},
    {0x101C, 0x7A, 0, kCsiphyParamDefault},
    {0x1018, 0x01, 0, kCsiphyParamDefault},
    /* Lane 0 (0x0000) */
    {0x0094, 0x00, 0, kCsiphyParamDefault}, {0x00A0, 0x00, 0, kCsiphyParamDefault},
    {0x0090, 0x0F, 0, kCsiphyParamDefault}, {0x0098, 0x08, 0, kCsiphyParamDefault},
    {0x0094, 0x07, 1, kCsiphyParamDefault}, {0x0030, 0x00, 0, kCsiphyParamDefault},
    {0x0000, 0x8E, 0, kCsiphyParamDefault}, {0x0038, 0xFE, 0, kCsiphyParamDefault},
    {0x002C, 0x01, 0, kCsiphyParamDefault}, {0x0034, 0x0F, 0, kCsiphyParamDefault},
    {0x001C, 0x0A, 0, kCsiphyParamDefault}, {0x0014, 0x60, 0, kCsiphyParamDefault},
    {0x003C, 0xB8, 0, kCsiphyParamDefault}, {0x0004, 0x0C, 0, kCsiphyParamDefault},
    {0x0020, 0x00, 0, kCsiphyParamDefault}, {0x0008, 0x10, 0, kCsiphyParamSettleLo},
    {0x0010, 0x52, 0, kCsiphyParamDefault},
    /* Clock lane (0x0E00) */
    {0x0E94, 0x00, 0, kCsiphyParamDefault}, {0x0EA0, 0x00, 0, kCsiphyParamDefault},
    {0x0E90, 0x0F, 0, kCsiphyParamDefault}, {0x0E98, 0x08, 0, kCsiphyParamDefault},
    {0x0E94, 0x07, 1, kCsiphyParamDefault}, {0x0E30, 0x00, 0, kCsiphyParamDefault},
    {0x0E28, 0x04, 0, kCsiphyParamDefault}, {0x0E00, 0x80, 0, kCsiphyParamDefault},
    {0x0E0C, 0xFF, 0, kCsiphyParamDefault}, {0x0E38, 0x1F, 0, kCsiphyParamDefault},
    {0x0E2C, 0x01, 0, kCsiphyParamDefault}, {0x0E34, 0x0F, 0, kCsiphyParamDefault},
    {0x0E1C, 0x0A, 0, kCsiphyParamDefault}, {0x0E14, 0x60, 0, kCsiphyParamDefault},
    {0x0E3C, 0xB8, 0, kCsiphyParamDefault}, {0x0E04, 0x0C, 0, kCsiphyParamDefault},
    {0x0E20, 0x00, 0, kCsiphyParamDefault}, {0x0E08, 0x10, 0, kCsiphyParamSettleLo},
    {0x0E10, 0x52, 0, kCsiphyParamDefault},
    /* Lane 1 (0x0400) */
    {0x0494, 0x00, 0, kCsiphyParamDefault}, {0x04A0, 0x00, 0, kCsiphyParamDefault},
    {0x0490, 0x0F, 0, kCsiphyParamDefault}, {0x0498, 0x08, 0, kCsiphyParamDefault},
    {0x0494, 0x07, 1, kCsiphyParamDefault}, {0x0430, 0x00, 0, kCsiphyParamDefault},
    {0x0400, 0x8E, 0, kCsiphyParamDefault}, {0x0438, 0xFE, 0, kCsiphyParamDefault},
    {0x042C, 0x01, 0, kCsiphyParamDefault}, {0x0434, 0x0F, 0, kCsiphyParamDefault},
    {0x041C, 0x0A, 0, kCsiphyParamDefault}, {0x0414, 0x60, 0, kCsiphyParamDefault},
    {0x043C, 0xB8, 0, kCsiphyParamDefault}, {0x0404, 0x0C, 0, kCsiphyParamDefault},
    {0x0420, 0x00, 0, kCsiphyParamDefault}, {0x0408, 0x10, 0, kCsiphyParamSettleLo},
    {0x0410, 0x52, 0, kCsiphyParamDefault},
    /* Lane 2 (0x0800) */
    {0x0894, 0x00, 0, kCsiphyParamDefault}, {0x08A0, 0x00, 0, kCsiphyParamDefault},
    {0x0890, 0x0F, 0, kCsiphyParamDefault}, {0x0898, 0x08, 0, kCsiphyParamDefault},
    {0x0894, 0x07, 1, kCsiphyParamDefault}, {0x0830, 0x00, 0, kCsiphyParamDefault},
    {0x0800, 0x8E, 0, kCsiphyParamDefault}, {0x0838, 0xFE, 0, kCsiphyParamDefault},
    {0x082C, 0x01, 0, kCsiphyParamDefault}, {0x0834, 0x0F, 0, kCsiphyParamDefault},
    {0x081C, 0x0A, 0, kCsiphyParamDefault}, {0x0814, 0x60, 0, kCsiphyParamDefault},
    {0x083C, 0xB8, 0, kCsiphyParamDefault}, {0x0804, 0x0C, 0, kCsiphyParamDefault},
    {0x0820, 0x00, 0, kCsiphyParamDefault}, {0x0808, 0x10, 0, kCsiphyParamSettleLo},
    {0x0810, 0x52, 0, kCsiphyParamDefault},
    /* Lane 3 (0x0C00) */
    {0x0C94, 0x00, 0, kCsiphyParamDefault}, {0x0CA0, 0x00, 0, kCsiphyParamDefault},
    {0x0C90, 0x0F, 0, kCsiphyParamDefault}, {0x0C98, 0x08, 0, kCsiphyParamDefault},
    {0x0C94, 0x07, 1, kCsiphyParamDefault}, {0x0C30, 0x00, 0, kCsiphyParamDefault},
    {0x0C00, 0x8E, 0, kCsiphyParamDefault}, {0x0C38, 0xFE, 0, kCsiphyParamDefault},
    {0x0C2C, 0x01, 0, kCsiphyParamDefault}, {0x0C34, 0x0F, 0, kCsiphyParamDefault},
    {0x0C1C, 0x0A, 0, kCsiphyParamDefault}, {0x0C14, 0x60, 0, kCsiphyParamDefault},
    {0x0C3C, 0xB8, 0, kCsiphyParamDefault}, {0x0C04, 0x0C, 0, kCsiphyParamDefault},
    {0x0C20, 0x00, 0, kCsiphyParamDefault}, {0x0C08, 0x10, 0, kCsiphyParamSettleLo},
    {0x0C10, 0x52, 0, kCsiphyParamDefault},
};

/* ---- CSID_WRAPPER (0x0ACB6000) & CSID_LITE0 (0x0ACC6000, CSID680) ---- */
static constexpr uint32_t kCsidLite0Id           = 2u; /* csid_res_x1e80100: csid0=0, csid1=1, csid_lite0=2, csid_lite1=3 */
static constexpr uint32_t kCsiphy4Index          = 4u; /* PHY_NUM_SEL = 4 + 1 = 5 */

static inline uint32_t csidWrapIoPathCfg0(uint32_t csidId) { return 4u * csidId; }
static constexpr uint32_t kCsidWrapInternalCsid  = (1u << 0);
static constexpr uint32_t kCsidWrapOutputIfeEn   = (1u << 8);

static constexpr uint32_t kCsidHwVersion         = 0x000u;
static constexpr uint32_t kCsidResetCfg          = 0x00Cu;
static constexpr uint32_t kCsidResetCmd          = 0x010u;
static constexpr uint32_t kCsidIrqCmd            = 0x014u;
static constexpr uint32_t kCsidRegUpdateCmd      = 0x018u;

static constexpr uint32_t kCsidTopIrqStatus      = 0x07Cu;
static constexpr uint32_t kCsidTopIrqMask        = 0x080u;
static constexpr uint32_t kCsidTopIrqClear       = 0x084u;
static constexpr uint32_t kCsidTopIrqReset       = (1u << 0);
static constexpr uint32_t kCsidTopIrqBufDone     = (1u << 13);

static constexpr uint32_t kCsidBufDoneIrqStatus  = 0x08Cu;
static constexpr uint32_t kCsidBufDoneIrqMask    = 0x090u;
static constexpr uint32_t kCsidBufDoneIrqClear   = 0x094u;
static constexpr uint32_t kCsidLiteBufDoneRdi0   = (1u << 1); /* offset 1 for lite, + rdi(0) */

static constexpr uint32_t kCsidRxIrqStatus       = 0x09Cu;
static constexpr uint32_t kCsidRxIrqMask         = 0x0A0u;
static constexpr uint32_t kCsidRxIrqClear        = 0x0A4u;

static constexpr uint32_t kCsidRdi0IrqStatus     = 0x0ECu;
static constexpr uint32_t kCsidRdi0IrqMask       = 0x0F0u;
static constexpr uint32_t kCsidRdi0IrqClear      = 0x0F4u;
static constexpr uint32_t kCsidRdi0IrqRupDone    = (1u << 23);

static constexpr uint32_t kCsidRxCfg0            = 0x200u;
static constexpr uint32_t kCsidRxCfg1            = 0x204u;
static constexpr uint32_t kCsidRxTotalPkts       = 0x240u;
static constexpr uint32_t kCsidRxStatsEcc        = 0x244u;
static constexpr uint32_t kCsidRxCrcErrors       = 0x248u;

static constexpr uint32_t kCsidRdi0Cfg0          = 0x500u;
static constexpr uint32_t kCsidRdi0Ctrl          = 0x504u;
static constexpr uint32_t kCsidRdi0Cfg1          = 0x510u;
static constexpr uint32_t kCsidRdi0FrmDropPeriod = 0x544u;
static constexpr uint32_t kCsidRdi0SubsamplePat  = 0x548u;
static constexpr uint32_t kCsidRdi0SubsamplePer  = 0x54Cu;

static constexpr uint32_t kCsidDecodePayloadOnly = 0x0Fu;
static constexpr uint32_t kMipiDtRaw10           = 0x2Bu;

/* Build CSID_CSI2_RX_CFG0 for 2-lane D-PHY on CSIPHY4 (data lanes 0,1) */
static inline uint32_t csidEncodeRxCfg0(uint32_t laneCnt, uint32_t csiphyId)
{
    uint32_t laneAssign = 0u;
    for (uint32_t i = 0; i < laneCnt; ++i)
        laneAssign |= (i << (i * 4u));
    return ((laneCnt - 1u) & 3u) |
           (laneAssign << 4) |
           (((csiphyId + 1u) & 0xFu) << 20);
}

/* Build CSID_RDI_CFG0 for MIPI RAW10 payload-only RDI0 (VC=0, DT=0x2B) */
static inline uint32_t csidEncodeRdi0Cfg0(uint32_t dataType, uint32_t vc, bool enable)
{
    return (kCsidDecodePayloadOnly << 12) |
           ((dataType & 0x3Fu) << 16) |
           ((vc & 0x1Fu) << 22) |
           (enable ? (1u << 31) : 0u);
}

/* Build CSID_RDI_CFG1 for MIPI packed RDI0 */
static constexpr uint32_t kCsidRdi0Cfg1MipiRaw =
    (1u << 0)  | /* TIMESTAMP_STB_FRAME */
    (1u << 2)  | /* BYTE_CNTR_EN */
    (1u << 4)  | /* TIMESTAMP_EN */
    (1u << 5)  | /* DROP_H_EN */
    (1u << 6)  | /* DROP_V_EN */
    (1u << 7)  | /* CROP_H_EN */
    (1u << 8)  | /* CROP_V_EN */
    (1u << 15);  /* PACKING_MIPI */

static constexpr uint32_t kCsidRegUpdateRdi0 = (1u << 4) | (1u << 20);

/* ---- VFE_LITE0 (0x0ACC7000, VFE680 Lite, Write Master 0 = RDI0) ---- */
static constexpr uint32_t kVfeLiteTopIrqMask0    = 0x024u;
static constexpr uint32_t kVfeLiteTopIrqMask1    = 0x028u;
static constexpr uint32_t kVfeLiteBusIrqMask0    = 0x218u;
static constexpr uint32_t kVfeLiteBusIrqMask1    = 0x21Cu;
static constexpr uint32_t kVfeLiteBusViolStatus  = 0x264u;
static constexpr uint32_t kVfeLiteBusOvfStatus   = 0x268u;
static constexpr uint32_t kVfeLiteBusImgViolSt   = 0x270u;

static constexpr uint32_t kVfeLiteWm0Cfg         = 0x400u; /* BIT(0) = EN */
static constexpr uint32_t kVfeLiteWm0ImgAddr     = 0x404u; /* 32-bit IOVA */
static constexpr uint32_t kVfeLiteWm0FrameIncr   = 0x408u; /* stride * height */
static constexpr uint32_t kVfeLiteWm0ImgCfg0     = 0x40Cu; /* (height << 16) | (stride >> 4) */
static constexpr uint32_t kVfeLiteWm0ImgCfg1     = 0x410u; /* 0 */
static constexpr uint32_t kVfeLiteWm0ImgCfg2     = 0x414u; /* stride */
static constexpr uint32_t kVfeLiteWm0PackerCfg   = 0x418u; /* 0 */
static constexpr uint32_t kVfeLiteWm0SubsampPer  = 0x430u; /* 0 */
static constexpr uint32_t kVfeLiteWm0SubsampPat  = 0x434u; /* 1 */
static constexpr uint32_t kVfeLiteWm0DropPer     = 0x438u; /* 0 */
static constexpr uint32_t kVfeLiteWm0DropPat     = 0x43Cu; /* 1 */
static constexpr uint32_t kVfeLiteWm0MmuPrefCfg  = 0x460u; /* 1 */
static constexpr uint32_t kVfeLiteWm0MmuPrefMax  = 0x464u; /* 0xFFFFFFFF */
static constexpr uint32_t kVfeLiteWm0AddrStatus0 = 0x470u;

static inline uint32_t vfeEncodeImgCfg0(uint32_t height, uint32_t stride)
{
    return ((height & 0xFFFFu) << 16) | ((stride >> 4) & 0xFFFFu);
}

/* ---- Apps SMMU (0x15000000) CAMSS Stream ID / Mask pairs ---- */
struct SmmuSidMask {
    uint16_t sid;
    uint16_t mask;
};

/* Exact deduplicated X1E80100 CAMSS SMRs from live Yoga Slim 7x DT (/soc@0/isp@acb7000/iommus):
 * 0x800/0x60, 0x820/0x60, 0x840/0x60, 0x860/0x60 all collapse into {0x0800, 0x0060}; plus {0x18A0, 0x0000}.
 * NEVER install overlapping SMRs or non-CAMSS SIDs on Qualcomm's EL2-trapped Apps SMMU (causes sync hang/SError). */
static constexpr uint32_t kCamssNumSids = 2u;
static constexpr SmmuSidMask kCamssSids[kCamssNumSids] = {
    { 0x0800u, 0x0060u },
    { 0x18A0u, 0x0000u },
};

/* Dedicated 32-bit IOVA window for the 4-slot RAW10 ring (well below 4 GiB) */
static constexpr uint32_t kCamssIovaBase = 0x10000000u;

static inline uint32_t smmuEncodeSmr(uint16_t sid, uint16_t mask)
{
    return 0x80000000u | (static_cast<uint32_t>(mask & 0x7FFFu) << 16) | (sid & 0x7FFFu);
}

} /* namespace x1e_cam_hw */

#endif /* X1E_CAMERA_REGS_H */
