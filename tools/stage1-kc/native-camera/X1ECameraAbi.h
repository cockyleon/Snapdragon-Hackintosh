/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1ECameraAbi.h — Shared memory ABI between kernel IOService X1ECamera
 * (Qualcomm X1E80100 CAMSS + CCI1 + OmniVision OV02C10 on Lenovo Yoga Slim 7x)
 * and user-space CoreMediaIO Camera Extension / diagnostic tools.
 */
#ifndef X1E_CAMERA_ABI_H
#define X1E_CAMERA_ABI_H

#include <stdint.h>

#define X1E_CAMERA_CLASS            "X1ECamera"
#define X1E_CAMERA_MAGIC            0x5831434Du  /* 'X1CM' */
#define X1E_CAMERA_VERSION          1u

/* OV02C10 active RAW10 frame geometry (MIPI CSI-2 packed 10-bit GRBG Bayer) */
#define X1E_CAMERA_RAW_WIDTH        1928u
#define X1E_CAMERA_RAW_HEIGHT       1092u
#define X1E_CAMERA_RAW_BPP_NUM      10u
#define X1E_CAMERA_RAW_BPP_DEN      8u
/* 1928 * 10 / 8 = 2410 bytes, 16-byte aligned for VFE680 bus writer = 2416 bytes */
#define X1E_CAMERA_RAW_STRIDE       2416u
/* 2416 * 1092 = 2,638,272 bytes, rounded up to 4 KiB page boundary = 2,641,920 bytes */
#define X1E_CAMERA_SLOT_BYTES       2641920u
#define X1E_CAMERA_RING_SLOTS       4u
#define X1E_CAMERA_RING_TOTAL_BYTES (X1E_CAMERA_SLOT_BYTES * X1E_CAMERA_RING_SLOTS)

/* Output crop dimensions after userspace SoftISP demosaic */
#define X1E_CAMERA_OUT_WIDTH        1920u
#define X1E_CAMERA_OUT_HEIGHT       1080u
#define X1E_CAMERA_TARGET_FPS       30u

/* Bayer pixel format tags */
#define X1E_CAMERA_FMT_MIPI_SGRBG10 0x30315247u  /* 'GR10' MIPI CSI-2 packed RAW10 GRBG */

/* IOConnectMapMemory types */
enum {
    X1ECameraMemoryControl = 0,
    X1ECameraMemoryRing    = 1
};

/* IOConnectCallScalarMethod selectors */
enum {
    X1ECameraMethodStart       = 0,  /* Bring up hardware & start RAW10 streaming */
    X1ECameraMethodStop        = 1,  /* Stop streaming & power down sensor/PHY/IFE */
    X1ECameraMethodSetControls = 2,  /* input: [0]=exposure_lines, [1]=analog_gain, [2]=digital_gain, [3]=test_pattern */
    X1ECameraMethodGetStatus   = 3,  /* output: [0]=state_flags, [1]=stage, [2]=chip_id, [3]=frame_seq, [4]=last_err */
    X1ECameraMethodSetFlip     = 4   /* input: [0]=hflip (0/1), [1]=vflip (0/1) */
};

/* State flags in X1ECameraControl::state */
enum {
    X1ECameraStateReady       = 1u << 0,  /* Service & ring memory allocated */
    X1ECameraStatePowered     = 1u << 1,  /* RPMh rails + GCC/CAMCC clocks + GDSC up */
    X1ECameraStateSensorOk    = 1u << 2,  /* CCI1 active & OV02C10 chip ID verified */
    X1ECameraStatePipelineOk  = 1u << 3,  /* SMMU + CSIPHY4 + CSID_LITE0 + VFE_LITE0 ready */
    X1ECameraStateStreaming   = 1u << 4,  /* Sensor & VFE actively streaming frames */
    X1ECameraStateTestPattern = 1u << 5,  /* Sensor hardware color bar test pattern active */
    X1ECameraStateFault       = 1u << 31  /* Non-fatal error latched in last_err */
};

/* OV02C10 control bounds (verified from OV02C10 sensor specification) */
#define X1E_CAMERA_EXP_MIN          4u
#define X1E_CAMERA_EXP_MAX          2320u /* 2 * VTS_MIN(1164) - 8 */
#define X1E_CAMERA_EXP_DEFAULT      1132u
#define X1E_CAMERA_AGAIN_MIN        0x10u /* 1.0x */
#define X1E_CAMERA_AGAIN_MAX        0xF8u /* 15.5x */
#define X1E_CAMERA_AGAIN_DEFAULT    0x20u /* 2.0x */
#define X1E_CAMERA_DGAIN_MIN        0x0400u /* 1.0x */
#define X1E_CAMERA_DGAIN_MAX        0x3FFFu /* ~16.0x */
#define X1E_CAMERA_DGAIN_DEFAULT    0x0400u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t raw_width;
    uint32_t raw_height;
    uint32_t raw_stride;
    uint32_t slot_bytes;
    uint32_t ring_slots;
    uint32_t pixel_format;

    volatile uint32_t state;
    volatile uint32_t stage;         /* 0=idle, 1=clks/rails, 2=cci/sensor, 3=smmu/camss, 4=streaming */
    volatile int32_t  last_err;      /* 0=OK, negative stage/error code */
    volatile uint32_t chip_id;       /* Expected 0x00560243 for OV02C10 */

    volatile uint64_t frame_seq;     /* Monotonically increasing completed frame counter */
    volatile uint64_t frame_host_ts; /* mach_absolute_time() of most recent completed frame */
    volatile uint32_t latest_slot;   /* Ring index [0..ring_slots-1] holding latest completed frame */
    volatile uint32_t dropped_frames;

    /* Per-slot metadata updated by kernel upon VFE/CSID BUF_DONE */
    volatile uint64_t slot_seq[X1E_CAMERA_RING_SLOTS];
    volatile uint64_t slot_ts[X1E_CAMERA_RING_SLOTS];

    /* Active sensor controls (written via SetControls, applied cleanly by capture thread) */
    volatile uint32_t req_exposure;
    volatile uint32_t req_analog_gain;
    volatile uint32_t req_digital_gain;
    volatile uint32_t req_test_pattern;
    volatile uint32_t req_hflip;
    volatile uint32_t req_vflip;
    volatile uint32_t ctrl_gen;      /* Bumped by setter; kernel applies when != ctrl_applied_gen */
    volatile uint32_t ctrl_applied_gen;

    /* Hardware telemetry for debug.x1e_cam_status */
    volatile uint32_t csid_pkts;
    volatile uint32_t csid_ecc_err;
    volatile uint32_t csid_crc_err;
    volatile uint32_t vfe_bus_viol;
    volatile uint32_t vfe_bus_ovf;
    volatile uint32_t smmu_cb;
    volatile uint32_t smmu_fsr;
    volatile uint32_t rail_mask;
    volatile uint32_t clients;
    volatile uint32_t reserved0;
} X1ECameraControl;

#endif /* X1E_CAMERA_ABI_H */
