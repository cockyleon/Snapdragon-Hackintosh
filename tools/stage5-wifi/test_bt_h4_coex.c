// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Host ASan/UBSan unit test for X1EBtH4 clean-room 2.4 GHz BLE scan duty-cycle
// coexistence & single-credit online reconfiguration (Bluetooth Core Spec v5.4).

#include "X1EBtH4.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAMES 32
#define MAX_FRAME_LEN 256

struct frame_log {
    size_t count;
    size_t lens[MAX_FRAMES];
    uint8_t data[MAX_FRAMES][MAX_FRAME_LEN];
};

struct mock_ctx {
    struct frame_log uart_tx;
    struct frame_log host_rx;
    uint64_t now_ms;
};

static int g_checks = 0;
#define CHECK(cond)                                                               \
    do {                                                                          \
        g_checks++;                                                               \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

static int mock_emit_uart(void *ctx, const uint8_t *data, size_t len)
{
    struct mock_ctx *m = (struct mock_ctx *)ctx;
    CHECK(m->uart_tx.count < MAX_FRAMES);
    CHECK(len <= MAX_FRAME_LEN);
    memcpy(m->uart_tx.data[m->uart_tx.count], data, len);
    m->uart_tx.lens[m->uart_tx.count] = len;
    m->uart_tx.count++;
    return 0;
}

static int mock_emit_host(void *ctx, const uint8_t *data, size_t len)
{
    struct mock_ctx *m = (struct mock_ctx *)ctx;
    CHECK(m->host_rx.count < MAX_FRAMES);
    CHECK(len <= MAX_FRAME_LEN);
    memcpy(m->host_rx.data[m->host_rx.count], data, len);
    m->host_rx.lens[m->host_rx.count] = len;
    m->host_rx.count++;
    return 0;
}

static uint64_t mock_now_ms(void *ctx)
{
    return ((struct mock_ctx *)ctx)->now_ms;
}

static void feed_cc(struct x1e_bt_h4 *h4, uint16_t opcode, uint8_t status)
{
    uint8_t cc[7] = {
        0x04u, 0x0Eu, 0x04u, 0x01u,
        (uint8_t)(opcode & 0xFFu), (uint8_t)(opcode >> 8), status
    };
    x1e_bt_h4_feed_rx(h4, cc, sizeof(cc));
}

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void init_fixture(struct x1e_bt_h4 *h4, struct mock_ctx *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    struct x1e_bt_h4_ops ops = {
        .ctx = ctx,
        .emit_to_uart = mock_emit_uart,
        .emit_to_host = mock_emit_host,
        .now_ms = mock_now_ms,
        .trace = NULL,
        .lock_rules = NULL,
        .unlock_rules = NULL,
    };
    x1e_bt_h4_init(h4, &ops, true, true, false);
}

// Case 1: A0 real-machine capture [00 40 00 30 00 01 00] (passive 75%: 40ms/30ms) with random-addr injection
static void test_case1_a0_passive_clamp_and_2005(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    x1e_bt_h4_set_coex_2g(&h4, true);

    const uint8_t a0_cmd[11] = {
        0x01u, 0x0Bu, 0x20u, 0x07u,
        0x00u, 0x40u, 0x00u, 0x30u, 0x00u, 0x01u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, a0_cmd, sizeof(a0_cmd));

    // Random address not set yet -> 0x2005 injected first
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 1u) == 0x2005u);

    // Controller completes 0x2005 (suppressed from host) -> deferred clamped 0x200B flushed
    feed_cc(&h4, 0x2005u, 0x00u);
    CHECK(ctx.host_rx.count == 0u);
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.lens[1] == 11u);
    CHECK(rd_le16(ctx.uart_tx.data[1] + 1u) == 0x200Bu);
    CHECK(ctx.uart_tx.data[1][4] == 0x00u);                  // Passive
    CHECK(rd_le16(ctx.uart_tx.data[1] + 5u) == 0x00A0u);     // 160 ticks = 100.0 ms (10% duty)
    CHECK(rd_le16(ctx.uart_tx.data[1] + 7u) == 0x0010u);     // 16 ticks  = 10.0 ms
    CHECK(h4.stats.coex_scan_clamped == 1u);
    CHECK(h4.stats.last_scan_int_raw == 0x0040u && h4.stats.last_scan_win_raw == 0x0030u);
    CHECK(h4.stats.last_scan_int_eff == 0x00A0u && h4.stats.last_scan_win_eff == 0x0010u);

    feed_cc(&h4, 0x200Bu, 0x00u);
    CHECK(ctx.host_rx.count == 1u);
}

// Case 2: Active scan clamped to <= 20% (window <= 16 ticks, interval >= 5 * window)
static void test_case2_active_scan_clamp(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    h4.random_addr_set = true;
    x1e_bt_h4_set_coex_2g(&h4, true);

    const uint8_t cmd[11] = {
        0x01u, 0x0Bu, 0x20u, 0x07u,
        0x01u, 0x20u, 0x00u, 0x18u, 0x00u, 0x01u, 0x00u // Active, int=32, win=24
    };
    x1e_bt_h4_feed_tx(&h4, cmd, sizeof(cmd));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 5u) == 80u);  // 16 * 5 = 80 (20%)
    CHECK(rd_le16(ctx.uart_tx.data[0] + 7u) == 16u);
    CHECK(h4.stats.coex_scan_clamped == 1u);
}

// Case 3: Extended Scan Parameters (0x2041) with 2 PHYs (LE 1M passive + LE Coded active)
static void test_case3_ext_scan_dual_phy(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    h4.random_addr_set = true;
    x1e_bt_h4_set_coex_2g(&h4, true);

    // plen = 3 + 2*5 = 13, Scanning_PHYs = 0x05 (1M + Coded)
    const uint8_t cmd[17] = {
        0x01u, 0x41u, 0x20u, 13u,
        0x01u, 0x00u, 0x05u,
        0x00u, 0x40u, 0x00u, 0x30u, 0x00u, // PHY 0: passive 64/48 -> 160/16
        0x01u, 0x20u, 0x00u, 0x18u, 0x00u  // PHY 1: active  32/24 -> 80/16
    };
    x1e_bt_h4_feed_tx(&h4, cmd, sizeof(cmd));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(ctx.uart_tx.lens[0] == 17u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 8u) == 160u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 10u) == 16u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 13u) == 80u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 15u) == 16u);
    CHECK(h4.stats.coex_scan_clamped == 1u);
}

// Case 4: Online dynamic coex transition 0 -> 1 -> 0 with interleaved host HCI command
static void test_case4_online_reconfig_and_interleave(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    h4.random_addr_set = true;

    // 4a. coex_2g = 0: 75% scan passes untouched
    const uint8_t scan_params[11] = {
        0x01u, 0x0Bu, 0x20u, 0x07u,
        0x00u, 0x40u, 0x00u, 0x30u, 0x00u, 0x01u, 0x00u
    };
    const uint8_t scan_en[6] = {0x01u, 0x0Cu, 0x20u, 0x02u, 0x01u, 0x01u};
    x1e_bt_h4_feed_tx(&h4, scan_params, sizeof(scan_params));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 5u) == 0x0040u && rd_le16(ctx.uart_tx.data[0] + 7u) == 0x0030u);
    feed_cc(&h4, 0x200Bu, 0x00u);

    x1e_bt_h4_feed_tx(&h4, scan_en, sizeof(scan_en));
    CHECK(ctx.uart_tx.count == 2u);
    feed_cc(&h4, 0x200Cu, 0x00u);
    CHECK(ctx.host_rx.count == 2u);

    // 4b. coex_2g transitions 0 -> 1 while scan is active -> online 3-step reconfig
    x1e_bt_h4_set_coex_2g(&h4, true);
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(rd_le16(ctx.uart_tx.data[2] + 1u) == 0x200Cu && ctx.uart_tx.data[2][4] == 0x00u); // step1: disable

    // Host sends an unrelated HCI command (0x0C01 Set Event Mask) mid-reconfig -> must be held!
    const uint8_t host_cmd[12] = {0x01u, 0x01u, 0x0Cu, 0x08u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x3Fu};
    x1e_bt_h4_feed_tx(&h4, host_cmd, sizeof(host_cmd));
    CHECK(ctx.uart_tx.count == 3u); // NOT sent concurrently!

    feed_cc(&h4, 0x200Cu, 0x00u); // step1 CC (suppressed) -> step2: clamped 0x200B
    CHECK(ctx.host_rx.count == 2u);
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(rd_le16(ctx.uart_tx.data[3] + 1u) == 0x200Bu);
    CHECK(rd_le16(ctx.uart_tx.data[3] + 5u) == 0x00A0u && rd_le16(ctx.uart_tx.data[3] + 7u) == 0x0010u);

    feed_cc(&h4, 0x200Bu, 0x00u); // step2 CC (suppressed) -> step3: re-enable with original Filter_Duplicates=1
    CHECK(ctx.host_rx.count == 2u);
    CHECK(ctx.uart_tx.count == 5u);
    CHECK(rd_le16(ctx.uart_tx.data[4] + 1u) == 0x200Cu && ctx.uart_tx.data[4][4] == 0x01u && ctx.uart_tx.data[4][5] == 0x01u);

    feed_cc(&h4, 0x200Cu, 0x00u); // step3 CC (suppressed) -> held host 0x0C01 flushed!
    CHECK(ctx.host_rx.count == 2u);
    CHECK(ctx.uart_tx.count == 6u);
    CHECK(rd_le16(ctx.uart_tx.data[5] + 1u) == 0x0C01u);

    feed_cc(&h4, 0x0C01u, 0x00u); // host command CC reaches host normally
    CHECK(ctx.host_rx.count == 3u);
    CHECK(rd_le16(ctx.host_rx.data[2] + 4u) == 0x0C01u);

    // 4c. coex_2g transitions 1 -> 0 -> online restore to raw 0x0040 / 0x0030
    x1e_bt_h4_set_coex_2g(&h4, false);
    CHECK(ctx.uart_tx.count == 7u && rd_le16(ctx.uart_tx.data[6] + 1u) == 0x200Cu && ctx.uart_tx.data[6][4] == 0x00u);
    feed_cc(&h4, 0x200Cu, 0x00u);
    CHECK(ctx.uart_tx.count == 8u && rd_le16(ctx.uart_tx.data[7] + 1u) == 0x200Bu);
    CHECK(rd_le16(ctx.uart_tx.data[7] + 5u) == 0x0040u && rd_le16(ctx.uart_tx.data[7] + 7u) == 0x0030u);
    feed_cc(&h4, 0x200Bu, 0x00u);
    CHECK(ctx.uart_tx.count == 9u && rd_le16(ctx.uart_tx.data[8] + 1u) == 0x200Cu && ctx.uart_tx.data[8][4] == 0x01u);
    feed_cc(&h4, 0x200Cu, 0x00u);
    CHECK(ctx.host_rx.count == 3u); // all internal CCs hidden from host
    CHECK(h4.stats.coex_reconfigs == 2u);
}

// Case 5: HCI_RESET clears scan state; coex_enabled=false bypasses all clamping
static void test_case5_reset_and_bypass(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);
    h4.random_addr_set = true;
    x1e_bt_h4_set_coex_enabled(&h4, false);
    x1e_bt_h4_set_coex_2g(&h4, true);

    const uint8_t scan_params[11] = {
        0x01u, 0x0Bu, 0x20u, 0x07u,
        0x00u, 0x40u, 0x00u, 0x30u, 0x00u, 0x01u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, scan_params, sizeof(scan_params));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 5u) == 0x0040u && rd_le16(ctx.uart_tx.data[0] + 7u) == 0x0030u);
    CHECK(h4.stats.coex_scan_clamped == 0u);

    const uint8_t hci_reset[4] = {0x01u, 0x03u, 0x0Cu, 0x00u};
    x1e_bt_h4_feed_tx(&h4, hci_reset, sizeof(hci_reset));
    CHECK(!h4.scan_active && !h4.have_legacy_scan_cmd && !h4.have_ext_scan_cmd);
}

// Case 6: Default BCM4355 VSC shim rules (0xFC79/0xFC5A=0x85, 0x0C5A/0x0C5B, SCO/WBS VSCs)
static void test_case6_default_vsc_rules_and_1002(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    const uint8_t fc79[4] = {0x01u, 0x79u, 0xFCu, 0x00u};
    x1e_bt_h4_feed_tx(&h4, fc79, sizeof(fc79));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 1u);
    CHECK(ctx.host_rx.lens[0] == 13u);
    CHECK(rd_le16(ctx.host_rx.data[0] + 4u) == 0xFC79u);
    CHECK(ctx.host_rx.data[0][6] == 0x00u);
    CHECK(ctx.host_rx.data[0][7] == 0x85u); // BCM4355

    const uint8_t fc5a[4] = {0x01u, 0x5Au, 0xFCu, 0x00u};
    x1e_bt_h4_feed_tx(&h4, fc5a, sizeof(fc5a));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 2u);
    CHECK(ctx.host_rx.lens[1] == 15u);
    CHECK(rd_le16(ctx.host_rx.data[1] + 4u) == 0xFC5Au);
    CHECK(ctx.host_rx.data[1][6] == 0x00u && ctx.host_rx.data[1][7] == 0x85u);

    const uint8_t c5a[4] = {0x01u, 0x5Au, 0x0Cu, 0x00u};
    const uint8_t c5b[5] = {0x01u, 0x5Bu, 0x0Cu, 0x01u, 0x01u};
    const uint8_t fc01[10] = {0x01u, 0x01u, 0xFCu, 0x06u, 1, 2, 3, 4, 5, 6};
    const uint8_t fc1c[9] = {0x01u, 0x1Cu, 0xFCu, 0x05u, 0, 0, 0, 0, 0};
    const uint8_t fc1e[9] = {0x01u, 0x1Eu, 0xFCu, 0x05u, 0, 0, 0, 0, 0};
    const uint8_t fc7e[7] = {0x01u, 0x7Eu, 0xFCu, 0x03u, 1, 2, 0};
    const uint8_t unk_vsc[4] = {0x01u, 0x99u, 0xFDu, 0x00u};

    x1e_bt_h4_feed_tx(&h4, c5a, sizeof(c5a));
    x1e_bt_h4_feed_tx(&h4, c5b, sizeof(c5b));
    x1e_bt_h4_feed_tx(&h4, fc01, sizeof(fc01));
    x1e_bt_h4_feed_tx(&h4, fc1c, sizeof(fc1c));
    x1e_bt_h4_feed_tx(&h4, fc1e, sizeof(fc1e));
    x1e_bt_h4_feed_tx(&h4, fc7e, sizeof(fc7e));
    x1e_bt_h4_feed_tx(&h4, unk_vsc, sizeof(unk_vsc));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 9u);
    CHECK(ctx.host_rx.lens[2] == 8u && ctx.host_rx.data[2][6] == 0x00u && ctx.host_rx.data[2][7] == 0x00u);
    CHECK(ctx.host_rx.lens[3] == 7u && ctx.host_rx.data[3][6] == 0x00u);
    CHECK(ctx.host_rx.data[4][6] == 0x00u && ctx.host_rx.data[5][6] == 0x00u);
    CHECK(ctx.host_rx.data[6][6] == 0x00u && ctx.host_rx.data[7][6] == 0x00u);
    CHECK(rd_le16(ctx.host_rx.data[8] + 4u) == 0xFD99u && ctx.host_rx.data[8][6] == 0x01u);

    // 0x1002 RX patching: cmd_mask[18] |= 0x0C (both 0x0C5A & 0x0C5B)
    uint8_t cc_1002[71];
    memset(cc_1002, 0, sizeof(cc_1002));
    cc_1002[0] = 0x04u;
    cc_1002[1] = 0x0Eu;
    cc_1002[2] = 0x44u;
    cc_1002[3] = 0x01u;
    cc_1002[4] = 0x02u;
    cc_1002[5] = 0x10u;
    cc_1002[6] = 0x00u;
    x1e_bt_h4_feed_rx(&h4, cc_1002, sizeof(cc_1002));
    CHECK(ctx.host_rx.count == 10u);
    CHECK((ctx.host_rx.data[9][7u + 18u] & 0x0Cu) == 0x0Cu);
}

// Case 7: 0x2003 LE features + 0x2001 PAwR bit 40 stripping & preservation
static void test_case7_le_event_mask_pawr(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // WCN7850 real capture: le_features[5] = 0x00 (no PAwR)
    uint8_t cc_2003_no_pawr[15] = {
        0x04u, 0x0Eu, 0x0Cu, 0x01u, 0x03u, 0x20u, 0x00u,
        0xFFu, 0x7Fu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_rx(&h4, cc_2003_no_pawr, sizeof(cc_2003_no_pawr));
    CHECK(h4.has_le_features && h4.le_features[5] == 0x00u);

    // macOS bluetoothd sends 0x2001 with params[5]=0xFB (bit 40 set)
    const uint8_t cmd_2001[12] = {
        0x01u, 0x01u, 0x20u, 0x08u,
        0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u, 0xFBu, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, cmd_2001, sizeof(cmd_2001));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(ctx.uart_tx.data[0][4u + 5u] == 0xFAu); // bit 40 cleared
    CHECK(h4.stats.lemask_patched == 1u);

    // If controller reports PAwR support (le_features[5] & 0x18 != 0), keep bit 40 untouched
    uint8_t cc_2003_pawr[15] = {
        0x04u, 0x0Eu, 0x0Cu, 0x01u, 0x03u, 0x20u, 0x00u,
        0xFFu, 0x7Fu, 0x00u, 0x00u, 0x00u, 0x18u, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_rx(&h4, cc_2003_pawr, sizeof(cc_2003_pawr));
    x1e_bt_h4_feed_tx(&h4, cmd_2001, sizeof(cmd_2001));
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.data[1][4u + 5u] == 0xFBu); // bit 40 preserved
    CHECK(h4.stats.lemask_patched == 1u);
}

// Case 8: Enhanced Setup/Accept Sync Conn (0x043D/0x043E) SCO PCM->HCI normalization & 0x200C bool clamp
static void test_case8_sco_path_and_scan_bool_clamp(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    uint8_t cmd_043d[4u + 59u];
    memset(cmd_043d, 0, sizeof(cmd_043d));
    cmd_043d[0] = 0x01u; cmd_043d[1] = 0x3Du; cmd_043d[2] = 0x04u; cmd_043d[3] = 59u;
    cmd_043d[4u + 46u] = 0x02u; // in_fmt
    cmd_043d[4u + 47u] = 0x02u; // out_fmt
    cmd_043d[4u + 48u] = 0x01u; // in_msb
    cmd_043d[4u + 49u] = 0x01u; // out_msb
    cmd_043d[4u + 50u] = 0x01u; // in_path = PCM
    cmd_043d[4u + 51u] = 0x01u; // out_path = PCM
    cmd_043d[4u + 52u] = 0x10u; // in_unit
    cmd_043d[4u + 53u] = 0x10u; // out_unit
    x1e_bt_h4_feed_tx(&h4, cmd_043d, sizeof(cmd_043d));
    CHECK(ctx.uart_tx.count == 1u);
    for (size_t off = 46u; off <= 53u; off++)
        CHECK(ctx.uart_tx.data[0][4u + off] == 0x00u);

    uint8_t cmd_043e[4u + 63u];
    memset(cmd_043e, 0, sizeof(cmd_043e));
    cmd_043e[0] = 0x01u; cmd_043e[1] = 0x3Eu; cmd_043e[2] = 0x04u; cmd_043e[3] = 63u;
    cmd_043e[4u + 54u] = 0x01u; // in_path = PCM (base=4 + 50)
    cmd_043e[4u + 55u] = 0x00u; // out_path = HCI
    cmd_043e[4u + 57u] = 0x08u; // out_unit non-zero -> must clear
    x1e_bt_h4_feed_tx(&h4, cmd_043e, sizeof(cmd_043e));
    CHECK(ctx.uart_tx.count == 2u);
    CHECK(ctx.uart_tx.data[1][4u + 54u] == 0x00u);
    CHECK(ctx.uart_tx.data[1][4u + 57u] == 0x00u);

    const uint8_t bad_200c[6] = {0x01u, 0x0Cu, 0x20u, 0x02u, 0x02u, 0x03u};
    x1e_bt_h4_feed_tx(&h4, bad_200c, sizeof(bad_200c));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(ctx.uart_tx.data[2][4] == 0x01u && ctx.uart_tx.data[2][5] == 0x01u);
}

// Case 9: BT 5.0 Extended Advertising set random-address tracking & 0x2035 injection before 0x2039
static void test_case9_ext_adv_random_addr_tracking(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // 0x2036 on handle 3 with Own_Address_Type=0x01 MUST pass straight through (never inject 0x2005!)
    uint8_t cmd_2036[4u + 25u];
    memset(cmd_2036, 0, sizeof(cmd_2036));
    cmd_2036[0] = 0x01u; cmd_2036[1] = 0x36u; cmd_2036[2] = 0x20u; cmd_2036[3] = 25u;
    cmd_2036[4] = 0x03u;  // handle 3
    cmd_2036[14] = 0x01u; // Own_Address_Type = Random
    x1e_bt_h4_feed_tx(&h4, cmd_2036, sizeof(cmd_2036));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK(rd_le16(ctx.uart_tx.data[0] + 1u) == 0x2036u);
    CHECK(h4.ext_adv_used);
    CHECK((h4.adv_set_needs_rand_mask & (1ULL << 3u)) != 0ULL);

    // Also configure handle 5 with Random addr (no 0x2035 sent for either handle 3 or 5)
    cmd_2036[4] = 0x05u;
    x1e_bt_h4_feed_tx(&h4, cmd_2036, sizeof(cmd_2036));
    CHECK(ctx.uart_tx.count == 2u);
    CHECK((h4.adv_set_needs_rand_mask & (1ULL << 5u)) != 0ULL);

    // Enable both sets (3 and 5) via 0x2039 -> must chain 0x2035(h=3), then 0x2035(h=5), then flush 0x2039!
    const uint8_t cmd_2039[4u + 2u + 8u] = {
        0x01u, 0x39u, 0x20u, 10u,
        0x01u, 0x02u,             // Enable=1, Num_Sets=2
        0x03u, 0x00u, 0x00u, 0x00u,
        0x05u, 0x00u, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, cmd_2039, sizeof(cmd_2039));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(rd_le16(ctx.uart_tx.data[2] + 1u) == 0x2035u);
    CHECK(ctx.uart_tx.data[2][4] == 0x03u);
    CHECK((ctx.uart_tx.data[2][10] & 0xC0u) == 0xC0u); // valid static random address

    // CC for 0x2035(h=3) is suppressed and chains 0x2035(h=5)
    feed_cc(&h4, 0x2035u, 0x00u);
    CHECK(ctx.host_rx.count == 0u);
    CHECK((h4.adv_set_rand_mask & (1ULL << 3u)) != 0ULL);
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(rd_le16(ctx.uart_tx.data[3] + 1u) == 0x2035u);
    CHECK(ctx.uart_tx.data[3][4] == 0x05u);

    // CC for 0x2035(h=5) is suppressed and flushes deferred 0x2039
    feed_cc(&h4, 0x2035u, 0x00u);
    CHECK(ctx.host_rx.count == 0u);
    CHECK((h4.adv_set_rand_mask & (1ULL << 5u)) != 0ULL);
    CHECK(ctx.uart_tx.count == 5u);
    CHECK(rd_le16(ctx.uart_tx.data[4] + 1u) == 0x2039u);

    // Remove handle 3 & clear all adv sets
    const uint8_t cmd_203c[5] = {0x01u, 0x3Cu, 0x20u, 0x01u, 0x03u};
    x1e_bt_h4_feed_tx(&h4, cmd_203c, sizeof(cmd_203c));
    CHECK((h4.adv_set_rand_mask & (1ULL << 3u)) == 0ULL);
    CHECK((h4.adv_set_needs_rand_mask & (1ULL << 3u)) == 0ULL);
    const uint8_t cmd_203d[4] = {0x01u, 0x3Du, 0x20u, 0x00u};
    x1e_bt_h4_feed_tx(&h4, cmd_203d, sizeof(cmd_203d));
    CHECK(h4.adv_set_rand_mask == 0ULL);
    CHECK(h4.adv_set_needs_rand_mask == 0ULL);
}

// Case 10: Legacy Scan (0x200B/0x200C) auto-translation to Extended Scan (0x2041/0x2042) after ext_adv_used
static void test_case10_legacy_scan_to_ext_after_ext_adv(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // Mark random addr already set so 0x2005 is skipped and enter ext_adv_used via 0x2036
    const uint8_t cmd_2005[10] = {0x01u, 0x05u, 0x20u, 0x06u, 1, 2, 3, 4, 5, 0xC6u};
    x1e_bt_h4_feed_tx(&h4, cmd_2005, sizeof(cmd_2005));
    uint8_t cmd_2036[4u + 25u];
    memset(cmd_2036, 0, sizeof(cmd_2036));
    cmd_2036[0] = 0x01u; cmd_2036[1] = 0x36u; cmd_2036[2] = 0x20u; cmd_2036[3] = 25u;
    x1e_bt_h4_feed_tx(&h4, cmd_2036, sizeof(cmd_2036));
    CHECK(h4.ext_adv_used);

    // Host sends legacy 0x200B -> UART gets 0x2041, CC 0x2041 is rewritten back to 0x200B for host
    const uint8_t cmd_200b[11] = {0x01u, 0x0Bu, 0x20u, 0x07u, 0x01u, 0x60u, 0x00u, 0x30u, 0x00u, 0x01u, 0x00u};
    x1e_bt_h4_feed_tx(&h4, cmd_200b, sizeof(cmd_200b));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(rd_le16(ctx.uart_tx.data[2] + 1u) == 0x2041u);
    CHECK(ctx.uart_tx.data[2][4] == 0x01u); // own_addr
    CHECK(ctx.uart_tx.data[2][6] == 0x01u); // 1M PHY
    CHECK(ctx.uart_tx.data[2][7] == 0x01u); // scan_type
    feed_cc(&h4, 0x2041u, 0x00u);
    CHECK(ctx.host_rx.count == 1u);
    CHECK(rd_le16(ctx.host_rx.data[0] + 4u) == 0x200Bu);

    // Host sends legacy 0x200C -> UART gets 0x2042, CC 0x2042 is rewritten back to 0x200C for host
    const uint8_t cmd_200c[6] = {0x01u, 0x0Cu, 0x20u, 0x02u, 0x01u, 0x01u};
    x1e_bt_h4_feed_tx(&h4, cmd_200c, sizeof(cmd_200c));
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(rd_le16(ctx.uart_tx.data[3] + 1u) == 0x2042u);
    CHECK(ctx.uart_tx.data[3][4] == 0x01u && ctx.uart_tx.data[3][5] == 0x01u);
    feed_cc(&h4, 0x2042u, 0x00u);
    CHECK(ctx.host_rx.count == 2u);
    CHECK(rd_le16(ctx.host_rx.data[1] + 4u) == 0x200Cu);
}

// Case 11: Host sends 0x2035 before 0x2036 (WCN7850 returns 0x42) -> replay exact host addr before 0x2039
static void test_case11_2035_before_2036_cached_replay(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    const uint8_t host_addr[6] = {0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u};
    const uint8_t cmd_2035[11] = {
        0x01u, 0x35u, 0x20u, 0x07u, 0x02u,
        host_addr[0], host_addr[1], host_addr[2], host_addr[3], host_addr[4], host_addr[5]
    };
    x1e_bt_h4_feed_tx(&h4, cmd_2035, sizeof(cmd_2035));
    CHECK(ctx.uart_tx.count == 1u);
    CHECK((h4.adv_set_rand_mask & (1ULL << 2u)) == 0ULL); // not marked until CC status == 0x00
    CHECK((h4.adv_set_cached_rand_mask & (1ULL << 2u)) != 0ULL);

    // Controller rejects 0x2035 with 0x42 (Unknown Advertising Identifier) because 0x2036 hasn't run yet
    feed_cc(&h4, 0x2035u, 0x42u);
    CHECK(ctx.host_rx.count == 1u);
    CHECK((h4.adv_set_rand_mask & (1ULL << 2u)) == 0ULL);

    // Host configures set 2 with Own_Address_Type=0x01 and enables without re-sending 0x2035
    uint8_t cmd_2036[4u + 25u];
    memset(cmd_2036, 0, sizeof(cmd_2036));
    cmd_2036[0] = 0x01u; cmd_2036[1] = 0x36u; cmd_2036[2] = 0x20u; cmd_2036[3] = 25u;
    cmd_2036[4] = 0x02u;
    cmd_2036[14] = 0x01u;
    x1e_bt_h4_feed_tx(&h4, cmd_2036, sizeof(cmd_2036));
    feed_cc(&h4, 0x2036u, 0x00u);

    const uint8_t cmd_2039[10] = {0x01u, 0x39u, 0x20u, 0x06u, 0x01u, 0x01u, 0x02u, 0x00u, 0x00u, 0x00u};
    x1e_bt_h4_feed_tx(&h4, cmd_2039, sizeof(cmd_2039));
    CHECK(ctx.uart_tx.count == 3u);
    CHECK(rd_le16(ctx.uart_tx.data[2] + 1u) == 0x2035u);
    CHECK(ctx.uart_tx.data[2][4] == 0x02u);
    CHECK(memcmp(ctx.uart_tx.data[2] + 5u, host_addr, 6u) == 0); // exact cached host address replayed!

    feed_cc(&h4, 0x2035u, 0x00u);
    CHECK((h4.adv_set_rand_mask & (1ULL << 2u)) != 0ULL);
    CHECK(ctx.uart_tx.count == 4u);
    CHECK(rd_le16(ctx.uart_tx.data[3] + 1u) == 0x2039u);
}

// Case 12: Apple Sunrise multiplexed 0xFDD0 VSCs (BCM_4355 via 0x85) & 0xFC1A BD_ADDR
static void test_case12_sunrise_fdd0_vsc_shim(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // 12a. 0xFDD0 [01 17] (_SRS_ReadVerboseConfigVersionInfo) -> status=0x00 + {01 17 85 79 01}
    //      bluetoothd callback 0x100195b08 reads b[0]=0x85 -> chipset 0x0e (BCM_4355).
    const uint8_t srs_ver[6] = {0x01u, 0xD0u, 0xFDu, 0x02u, 0x01u, 0x17u};
    x1e_bt_h4_feed_tx(&h4, srs_ver, sizeof(srs_ver));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 1u);
    CHECK(ctx.host_rx.lens[0] == 12u);
    const uint8_t exp_ver[12] = {
        0x04u, 0x0Eu, 0x09u, 0x01u, 0xD0u, 0xFDu, 0x00u,
        0x01u, 0x17u, 0x85u, 0x79u, 0x01u
    };
    CHECK(memcmp(ctx.host_rx.data[0], exp_ver, sizeof(exp_ver)) == 0);
    CHECK(ctx.host_rx.data[0][9] == 0x85u);
    CHECK(rd_le16(ctx.host_rx.data[0] + 9u) == 0x7985u);
    CHECK(ctx.host_rx.data[0][11] == 0x01u);
    CHECK(h4.stats.last_vsc_opcode == 0xFDD0u);

    // 12b. 0xFDD0 [07 04 ...] (_SRS_WriteWBSEnable) -> status=0x00 + {07 04}
    const uint8_t srs_wbs[9] = {0x01u, 0xD0u, 0xFDu, 0x05u, 0x07u, 0x04u, 0x01u, 0x02u, 0x00u};
    x1e_bt_h4_feed_tx(&h4, srs_wbs, sizeof(srs_wbs));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 2u);
    CHECK(ctx.host_rx.lens[1] == 9u);
    const uint8_t exp_wbs[9] = {
        0x04u, 0x0Eu, 0x06u, 0x01u, 0xD0u, 0xFDu, 0x00u, 0x07u, 0x04u
    };
    CHECK(memcmp(ctx.host_rx.data[1], exp_wbs, sizeof(exp_wbs)) == 0);

    // 12c. 0xFC1A (_SRS_WriteBDAddr) -> status=0x00, payload=0 (non-0xFDD0 bypasses _SRS_SubOpcodeChecker)
    const uint8_t srs_bdaddr[10] = {0x01u, 0x1Au, 0xFCu, 0x06u, 1, 2, 3, 4, 5, 6};
    x1e_bt_h4_feed_tx(&h4, srs_bdaddr, sizeof(srs_bdaddr));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 3u);
    CHECK(ctx.host_rx.lens[2] == 7u);
    CHECK(rd_le16(ctx.host_rx.data[2] + 4u) == 0xFC1Au && ctx.host_rx.data[2][6] == 0x00u);

    // 12d. Unmatched 0xFDD0 with plen == 2 ([01 08] ReadProprietaryLocalFeatures) -> status=0x01 + {01 08}
    const uint8_t srs_prop[6] = {0x01u, 0xD0u, 0xFDu, 0x02u, 0x01u, 0x08u};
    x1e_bt_h4_feed_tx(&h4, srs_prop, sizeof(srs_prop));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 4u);
    CHECK(ctx.host_rx.lens[3] == 9u);
    const uint8_t exp_prop[9] = {
        0x04u, 0x0Eu, 0x06u, 0x01u, 0xD0u, 0xFDu, 0x01u, 0x01u, 0x08u
    };
    CHECK(memcmp(ctx.host_rx.data[3], exp_prop, sizeof(exp_prop)) == 0);

    // 12e. Unmatched 0xFDD0 with plen > 2 ([04 0f aa bb cc dd] ConfigAppleExtAdvReport) -> status=0x01 + {04 0f}
    const uint8_t srs_extadv[10] = {0x01u, 0xD0u, 0xFDu, 0x06u, 0x04u, 0x0Fu, 0xAAu, 0xBBu, 0xCCu, 0xDDu};
    x1e_bt_h4_feed_tx(&h4, srs_extadv, sizeof(srs_extadv));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 5u);
    CHECK(ctx.host_rx.lens[4] == 9u);
    CHECK(ctx.host_rx.data[4][6] == 0x01u && ctx.host_rx.data[4][7] == 0x04u && ctx.host_rx.data[4][8] == 0x0Fu);

    // 12f. Real-machine post-init Sunrise VSCs observed after BCM_4355 (0x85) match:
    //      [06 17] (_SRS_WriteLELocalSupportedFeatures, len=11) &
    //      [06 01] (_SRS_LEAddIrk / BD_VSC_LE_META_ADD_IRK_TO_LIST, len=25)
    //      Both are whitelisted to return status=0x00 + exact 2-byte subopcode echo.
    const uint8_t srs_le_feat[15] = {
        0x01u, 0xD0u, 0xFDu, 11u,
        0x06u, 0x17u, 0x01u, 0xFFu, 0xF9u, 0x01u, 0xFFu, 0xF9u, 0x00u, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, srs_le_feat, sizeof(srs_le_feat));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 6u);
    CHECK(ctx.host_rx.lens[5] == 9u);
    const uint8_t exp_le_feat[9] = {
        0x04u, 0x0Eu, 0x06u, 0x01u, 0xD0u, 0xFDu, 0x00u, 0x06u, 0x17u
    };
    CHECK(memcmp(ctx.host_rx.data[5], exp_le_feat, sizeof(exp_le_feat)) == 0);

    const uint8_t srs_add_irk[29] = {
        0x01u, 0xD0u, 0xFDu, 25u,
        0x06u, 0x01u, 0xB5u, 0x9Eu, 0x58u, 0xBBu, 0x81u, 0xFBu, 0xDBu, 0x3Du, 0x96u, 0x71u,
        0x5Au, 0x29u, 0x30u, 0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x88u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, srs_add_irk, sizeof(srs_add_irk));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 7u);
    CHECK(ctx.host_rx.lens[6] == 9u);
    const uint8_t exp_add_irk[9] = {
        0x04u, 0x0Eu, 0x06u, 0x01u, 0xD0u, 0xFDu, 0x00u, 0x06u, 0x01u
    };
    CHECK(memcmp(ctx.host_rx.data[6], exp_add_irk, sizeof(exp_add_irk)) == 0);

    // 12g. Edge cases: 0xFDD0 with plen < 2 (plen == 0 and plen == 1) -> status=0x01, payload=0 (no OOB read)
    const uint8_t srs_len0[4] = {0x01u, 0xD0u, 0xFDu, 0x00u};
    const uint8_t srs_len1[5] = {0x01u, 0xD0u, 0xFDu, 0x01u, 0x01u};
    x1e_bt_h4_feed_tx(&h4, srs_len0, sizeof(srs_len0));
    x1e_bt_h4_feed_tx(&h4, srs_len1, sizeof(srs_len1));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 9u);
    CHECK(ctx.host_rx.lens[7] == 7u && ctx.host_rx.data[7][6] == 0x01u);
    CHECK(ctx.host_rx.lens[8] == 7u && ctx.host_rx.data[8][6] == 0x01u);

    // 12h. Runtime debug.x1e_bt_vsc_rule precedence (default=00, explicit fdd0 synth/pass, reset)
    CHECK(x1e_bt_h4_apply_vsc_cmd(&h4, "default=00") == 0);
    const uint8_t srs_cid[6] = {0x01u, 0xD0u, 0xFDu, 0x02u, 0x01u, 0x13u};
    x1e_bt_h4_feed_tx(&h4, srs_cid, sizeof(srs_cid));
    CHECK(ctx.host_rx.count == 10u && ctx.host_rx.lens[9] == 9u);
    CHECK(ctx.host_rx.data[9][6] == 0x00u && ctx.host_rx.data[9][7] == 0x01u && ctx.host_rx.data[9][8] == 0x13u);

    CHECK(x1e_bt_h4_apply_vsc_cmd(&h4, "fdd0=00:0117b87902") == 0);
    x1e_bt_h4_feed_tx(&h4, srs_ver, sizeof(srs_ver));
    CHECK(ctx.host_rx.count == 11u && ctx.host_rx.lens[10] == 12u);
    CHECK(rd_le16(ctx.host_rx.data[10] + 9u) == 0x79B8u && ctx.host_rx.data[10][11] == 0x02u);

    CHECK(x1e_bt_h4_apply_vsc_cmd(&h4, "fdd0=pass") == 0);
    x1e_bt_h4_feed_tx(&h4, srs_ver, sizeof(srs_ver));
    CHECK(ctx.uart_tx.count == 1u && ctx.uart_tx.lens[0] == sizeof(srs_ver));
    CHECK(ctx.host_rx.count == 11u);

    CHECK(x1e_bt_h4_apply_vsc_cmd(&h4, "reset") == 0);
    x1e_bt_h4_feed_tx(&h4, srs_ver, sizeof(srs_ver));
    CHECK(ctx.host_rx.count == 12u && memcmp(ctx.host_rx.data[11], exp_ver, sizeof(exp_ver)) == 0);
}

static void test_case13_sunrise_scan_enable_and_subops(void)
{
    struct x1e_bt_h4 h4;
    struct mock_ctx ctx;
    init_fixture(&h4, &ctx);

    // 13a. Whitelisted Sunrise write/clear sub-opcodes return status=0x00 + 2-byte echo.
    const uint8_t srs_afh[7] = {0x01u, 0xD0u, 0xFDu, 0x03u, 0x01u, 0x07u, 0x0Au};
    const uint8_t srs_nocp[7] = {0x01u, 0xD0u, 0xFDu, 0x03u, 0x01u, 0x0Cu, 0x01u};
    const uint8_t srs_clr_adv[6] = {0x01u, 0xD0u, 0xFDu, 0x02u, 0x04u, 0x13u};
    const uint8_t srs_clr_addr[6] = {0x01u, 0xD0u, 0xFDu, 0x02u, 0x04u, 0x16u};
    x1e_bt_h4_feed_tx(&h4, srs_afh, sizeof(srs_afh));
    x1e_bt_h4_feed_tx(&h4, srs_nocp, sizeof(srs_nocp));
    x1e_bt_h4_feed_tx(&h4, srs_clr_adv, sizeof(srs_clr_adv));
    x1e_bt_h4_feed_tx(&h4, srs_clr_addr, sizeof(srs_clr_addr));
    CHECK(ctx.uart_tx.count == 0u);
    CHECK(ctx.host_rx.count == 4u);
    const uint8_t exp_subs[4][2] = {{0x01u, 0x07u}, {0x01u, 0x0Cu}, {0x04u, 0x13u}, {0x04u, 0x16u}};
    for (size_t i = 0; i < 4u; i++) {
        CHECK(ctx.host_rx.lens[i] == 9u);
        CHECK(ctx.host_rx.data[i][2] == 0x06u);
        CHECK(rd_le16(ctx.host_rx.data[i] + 4u) == 0xFDD0u);
        CHECK(ctx.host_rx.data[i][6] == 0x00u);
        CHECK(ctx.host_rx.data[i][7] == exp_subs[i][0] && ctx.host_rx.data[i][8] == exp_subs[i][1]);
    }

    // 13b. Set random addr & 0x2041 extended scan params (as bluetoothd does before 0xFDD0 [04 01])
    const uint8_t cmd_2005[10] = {0x01u, 0x05u, 0x20u, 0x06u, 1, 2, 3, 4, 5, 0xC0u};
    x1e_bt_h4_feed_tx(&h4, cmd_2005, sizeof(cmd_2005));
    feed_cc(&h4, 0x2005u, 0x00u);

    const uint8_t cmd_2041[12] = {0x01u, 0x41u, 0x20u, 0x08u, 0x01u, 0x00u, 0x01u, 0x00u, 0xE0u, 0x01u, 0x30u, 0x00u};
    x1e_bt_h4_feed_tx(&h4, cmd_2041, sizeof(cmd_2041));
    feed_cc(&h4, 0x2041u, 0x00u);

    // 13c. Real-machine _SRS_LESetScanEnable: [04 01 01 02 01 02 01 00 00 00 00]
    //      Must translate to 0x2042 with filter_dup clamped 2->1 (since dur=0, per=0 per BT 5.0 §7.8.65).
    const size_t tx_before = ctx.uart_tx.count;
    const size_t rx_before = ctx.host_rx.count;
    const uint8_t srs_scan_en[15] = {
        0x01u, 0xD0u, 0xFDu, 11u,
        0x04u, 0x01u, 0x01u, 0x02u, 0x01u, 0x02u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, srs_scan_en, sizeof(srs_scan_en));
    CHECK(ctx.uart_tx.count == tx_before + 1u);
    CHECK(ctx.host_rx.count == rx_before); // waits for controller CC
    CHECK(ctx.uart_tx.lens[tx_before] == 10u);
    const uint8_t exp_2042_en[10] = {
        0x01u, 0x42u, 0x20u, 0x06u, 0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    CHECK(memcmp(ctx.uart_tx.data[tx_before], exp_2042_en, sizeof(exp_2042_en)) == 0);
    CHECK(h4.scan_active == true && h4.scan_is_ext == true && h4.host_cmd_inflight == true);

    feed_cc(&h4, 0x2042u, 0x00u);
    CHECK(ctx.host_rx.count == rx_before + 1u);
    CHECK(ctx.host_rx.lens[rx_before] == 9u);
    const uint8_t exp_fdd0_cc_ok[9] = {
        0x04u, 0x0Eu, 0x06u, 0x01u, 0xD0u, 0xFDu, 0x00u, 0x04u, 0x01u
    };
    CHECK(memcmp(ctx.host_rx.data[rx_before], exp_fdd0_cc_ok, sizeof(exp_fdd0_cc_ok)) == 0);
    CHECK(h4.host_cmd_inflight == false && h4.scan_active == true);

    // 13d. 2.4 GHz coex toggle while scan_active via translated [04 01] triggers coex reconfig FSM.
    const size_t tx_coex = ctx.uart_tx.count;
    const size_t rx_coex = ctx.host_rx.count;
    x1e_bt_h4_set_coex_2g(&h4, true);
    CHECK(ctx.uart_tx.count == tx_coex + 1u && rd_le16(ctx.uart_tx.data[tx_coex] + 1u) == 0x2042u);
    CHECK(ctx.uart_tx.data[tx_coex][4] == 0x00u); // step1 disable
    feed_cc(&h4, 0x2042u, 0x00u);
    CHECK(ctx.uart_tx.count == tx_coex + 2u && rd_le16(ctx.uart_tx.data[tx_coex + 1u] + 1u) == 0x2041u);
    feed_cc(&h4, 0x2041u, 0x00u);
    CHECK(ctx.uart_tx.count == tx_coex + 3u && rd_le16(ctx.uart_tx.data[tx_coex + 2u] + 1u) == 0x2042u);
    CHECK(ctx.uart_tx.data[tx_coex + 2u][4] == 0x01u); // step3 re-enable
    feed_cc(&h4, 0x2042u, 0x00u);
    CHECK(ctx.host_rx.count == rx_coex); // internal coex CCs never leak to host

    // 13e. Periodic scan with non-zero dur & per keeps filter_dup=2 intact.
    const size_t tx_per = ctx.uart_tx.count;
    const uint8_t srs_scan_per[15] = {
        0x01u, 0xD0u, 0xFDu, 11u,
        0x04u, 0x01u, 0x01u, 0x02u, 0x01u, 0x02u, 0x01u, 0x10u, 0x00u, 0x20u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, srs_scan_per, sizeof(srs_scan_per));
    const uint8_t exp_2042_per[10] = {
        0x01u, 0x42u, 0x20u, 0x06u, 0x01u, 0x02u, 0x10u, 0x00u, 0x20u, 0x00u
    };
    CHECK(ctx.uart_tx.count == tx_per + 1u && memcmp(ctx.uart_tx.data[tx_per], exp_2042_per, sizeof(exp_2042_per)) == 0);
    feed_cc(&h4, 0x2042u, 0x00u);

    // 13f. Disable scan [04 01 00 ...] clears scan_active and zeroes trailing fields.
    const size_t tx_dis = ctx.uart_tx.count;
    const size_t rx_dis = ctx.host_rx.count;
    const uint8_t srs_scan_dis[15] = {
        0x01u, 0xD0u, 0xFDu, 11u,
        0x04u, 0x01u, 0x00u, 0x02u, 0x01u, 0x02u, 0x01u, 0x10u, 0x00u, 0x20u, 0x00u
    };
    x1e_bt_h4_feed_tx(&h4, srs_scan_dis, sizeof(srs_scan_dis));
    const uint8_t exp_2042_dis[10] = {
        0x01u, 0x42u, 0x20u, 0x06u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    CHECK(ctx.uart_tx.count == tx_dis + 1u && memcmp(ctx.uart_tx.data[tx_dis], exp_2042_dis, sizeof(exp_2042_dis)) == 0);
    CHECK(h4.scan_active == false);
    feed_cc(&h4, 0x2042u, 0x00u);
    CHECK(ctx.host_rx.count == rx_dis + 1u && memcmp(ctx.host_rx.data[rx_dis], exp_fdd0_cc_ok, sizeof(exp_fdd0_cc_ok)) == 0);

    // 13g. Error status from controller on 0x2042 propagates back in 0xFDD0 CC and clears scan_active.
    const size_t rx_err = ctx.host_rx.count;
    x1e_bt_h4_feed_tx(&h4, srs_scan_en, sizeof(srs_scan_en));
    CHECK(h4.scan_active == true);
    feed_cc(&h4, 0x2042u, 0x0Cu);
    CHECK(ctx.host_rx.count == rx_err + 1u && ctx.host_rx.lens[rx_err] == 9u);
    CHECK(rd_le16(ctx.host_rx.data[rx_err] + 4u) == 0xFDD0u);
    CHECK(ctx.host_rx.data[rx_err][6] == 0x0Cu && ctx.host_rx.data[rx_err][7] == 0x04u && ctx.host_rx.data[rx_err][8] == 0x01u);
    CHECK(h4.scan_active == false);
}

int main(void)
{
    test_case1_a0_passive_clamp_and_2005();
    test_case2_active_scan_clamp();
    test_case3_ext_scan_dual_phy();
    test_case4_online_reconfig_and_interleave();
    test_case5_reset_and_bypass();
    test_case6_default_vsc_rules_and_1002();
    test_case7_le_event_mask_pawr();
    test_case8_sco_path_and_scan_bool_clamp();
    test_case9_ext_adv_random_addr_tracking();
    test_case10_legacy_scan_to_ext_after_ext_adv();
    test_case11_2035_before_2036_cached_replay();
    test_case12_sunrise_fdd0_vsc_shim();
    test_case13_sunrise_scan_enable_and_subops();
    printf("PASS: test_bt_h4_coex (%d checks)\n", g_checks);
    return 0;
}
