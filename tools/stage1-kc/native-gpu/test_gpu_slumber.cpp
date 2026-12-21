// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EGpuSlumberPolicy.h"
#include <cassert>
#include <cstdio>

using namespace x1e_slumber;

static X1EGpuSlumberInput makeIdleInput()
{
    X1EGpuSlumberInput in{};
    in.slumberEnabled = true;
    in.currentlySlumbering = false;
    in.systemSleeping = false;
    in.displayOff = false;
    in.ringBusy = false;
    in.submitPending = false;
    in.inputActive = false;
    in.swapActive = false;
    in.computeActive = false;
    in.oppLock = -1;
    in.ddrBwFloorIdx = 0;
    in.idleDurationMs = 0;
    in.consecutiveFailures = 0;
    in.hasUserActivity = true;
    return in;
}

int main()
{
    const X1EGpuSlumberConfig cfg{ 1u, kDefaultIdleThresholdMs };

    // The display-off interval and forced system sleep both need the guard.
    for (uint32_t stage = 1u; stage <= 4u; ++stage) {
        assert(!holdGxForClientTest(false, stage));
        assert(holdGxForClientTest(true, stage) == (stage == 1u));
    }
    {
        auto in = makeIdleInput();
        in.displayOff = true;
        const X1EGpuSlumberConfig held{0u, cfg.idleThresholdMs};
        assert(evaluateSlumberAction(held, in) == X1EGpuSlumberAction::kNone);
        in.currentlySlumbering = true;
        assert(evaluateSlumberAction(held, in) == X1EGpuSlumberAction::kWake);
    }

    // 1. Active rendering / ringBusy / swap / oppLock / DDR floor blocks runtime Slumber.
    {
        auto in = makeIdleInput();
        in.idleDurationMs = 5000;
        in.ringBusy = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in = makeIdleInput();
        in.idleDurationMs = 5000;
        in.swapActive = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in = makeIdleInput();
        in.idleDurationMs = 5000;
        in.computeActive = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in = makeIdleInput();
        in.idleDurationMs = 5000;
        in.oppLock = 1;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in = makeIdleInput();
        in.idleDurationMs = 5000;
        in.ddrBwFloorIdx = kDdrBwFloorBlockIdx;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);
    }

    // 2. Idle < 3000 ms holds minOpp (avoids 6-12ms warm wake on short reading pauses);
    //    >= 3000 ms enters Slumber; displayOff uses a 500 ms debounce floor (or smaller cfg threshold).
    {
        static_assert(kDefaultIdleThresholdMs == 3000u, "expected 3000ms default slumber threshold");
        static_assert(kDisplayOffIdleThresholdMs == 500u, "expected 500ms display-off debounce threshold");
        auto in = makeIdleInput();
        in.idleDurationMs = 500;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.idleDurationMs = 2999;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.idleDurationMs = 3000;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kEnter);

        in = makeIdleInput();
        in.displayOff = true;
        in.idleDurationMs = 10;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.idleDurationMs = 499;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.idleDurationMs = 500;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kEnter);

        const X1EGpuSlumberConfig shortCfg{ 1u, 200u };
        in.idleDurationMs = 199;
        assert(evaluateSlumberAction(shortCfg, in) == X1EGpuSlumberAction::kNone);
        in.idleDurationMs = 200;
        assert(evaluateSlumberAction(shortCfg, in) == X1EGpuSlumberAction::kEnter);

        assert(sanitizeIdleThresholdMs(0u) == kMinIdleThresholdMs);
        assert(sanitizeIdleThresholdMs(500u) == 500u);
        assert(sanitizeIdleThresholdMs(3000u) == 3000u);
        assert(sanitizeIdleThresholdMs(99999u) == kMaxIdleThresholdMs);
    }

    // 3. Input pre-wake, submit wake, swap wake, compute wake, and DDR floor wake.
    {
        auto in = makeIdleInput();
        in.currentlySlumbering = true;
        in.idleDurationMs = 5000;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.inputActive = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kWake);

        in.inputActive = false;
        in.submitPending = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kWake);

        in.submitPending = false;
        in.swapActive = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kWake);

        in.swapActive = false;
        in.ddrBwFloorIdx = kDdrBwFloorBlockIdx;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kWake);
    }

    // 4. Timestamp interpolation stays strictly monotonic across slumber and clock skew guard.
    {
        const uint64_t t0 = interpolateAlwaysOnCounter(1000000ULL, 500000ULL, 500000ULL);
        const uint64_t t1 = interpolateAlwaysOnCounter(1000000ULL, 500000ULL, 519200ULL);
        const uint64_t t2 = interpolateAlwaysOnCounter(1000000ULL, 500000ULL, 499999ULL);
        assert(t0 == 1000000ULL);
        assert(t1 == 1019200ULL);
        assert(t2 == 1000000ULL);
    }

    // 5. Three consecutive failures trip circuit breaker; systemSleeping overrides all.
    {
        auto in = makeIdleInput();
        in.currentlySlumbering = true;
        in.consecutiveFailures = 3u;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kWake);

        in.currentlySlumbering = false;
        in.idleDurationMs = 10000;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.systemSleeping = true;
        in.oppLock = 11;
        in.ddrBwFloorIdx = 10;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kEnter);

        in.currentlySlumbering = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);
    }

    // 6. Early boot guard: never enter runtime Slumber before the first user-space GPU submit,
    //    even if displayOff is transiently true or idleDurationMs exceeds the threshold.
    {
        auto in = makeIdleInput();
        in.hasUserActivity = false;
        in.idleDurationMs = 15000;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        in.displayOff = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kNone);

        // System sleep still overrides if explicitly requested.
        in.systemSleeping = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kEnter);

        // Once first user-space submit arrives, runtime Slumber is armed again.
        in.systemSleeping = false;
        in.hasUserActivity = true;
        assert(evaluateSlumberAction(cfg, in) == X1EGpuSlumberAction::kEnter);
    }

    // 7. Wake precondition: never assert CM3 reset while GX is already powered ON.
    {
        assert(evaluateWakePrecondition(/*gxPowered=*/false, false, false) == X1EGmuWakePrecondition::kBootCm3);
        assert(evaluateWakePrecondition(/*gxPowered=*/false, false, true)  == X1EGmuWakePrecondition::kBootCm3);
        assert(evaluateWakePrecondition(/*gxPowered=*/true,  true,  false) == X1EGmuWakePrecondition::kReuseLiveGx);
        assert(evaluateWakePrecondition(/*gxPowered=*/true,  true,  true)  == X1EGmuWakePrecondition::kPowerDownFirst);
        assert(evaluateWakePrecondition(/*gxPowered=*/true,  false, false) == X1EGmuWakePrecondition::kPowerDownFirst);
        assert(evaluateWakePrecondition(/*gxPowered=*/true,  false, true)  == X1EGmuWakePrecondition::kPowerDownFirst);
    }

    // 8. HFI F2H response ring: zero-clear consumed dwords and never drop a valid ACK behind a stale pad word.
    {
        constexpr uint32_t kRsz = 1024u;
        uint32_t ring[kRsz] = {};

        // Normal 3-dword ACK at 720..722 + 16-byte pad slot 723 (w=724), with stale 0x8 sitting in 723.
        const uint32_t ackHdr = (1u << 20) | (3u << 8) | 128u;
        const uint32_t reqHdr = (42u << 20) | (4u << 8) | 30u;
        ring[720] = ackHdr;
        ring[721] = reqHdr;
        ring[722] = 0u;
        ring[723] = 0x8u; // stale non-zero pad from an earlier lap

        // Also place a SECOND valid ACK immediately after the pad at 724..726 (w=728).
        const uint32_t ackHdr2 = (2u << 20) | (3u << 8) | 128u;
        const uint32_t reqHdr2 = (43u << 20) | (4u << 8) | 30u;
        ring[724] = ackHdr2;
        ring[725] = reqHdr2;
        ring[726] = 0u;
        ring[727] = 0u;

        // Step 1: consume ACK1 (720..722) and verify those slots are zero-cleared.
        auto s1 = consumeHfiRspStep(ring, kRsz, 720u, 728u);
        assert(s1.kind == HfiRspStepKind::kMessage);
        assert(s1.nextRidx == 723u && s1.msgId == 128u && s1.dwords == 3u && s1.retHdr == reqHdr && s1.errCode == 0u);
        assert(ring[720] == 0u && ring[721] == 0u && ring[722] == 0u);

        // Step 2: hit stale 0x8 at 16-byte pad slot 723 -> must advance 1 dword to 724 (NOT resync to 728!).
        auto s2 = consumeHfiRspStep(ring, kRsz, s1.nextRidx, 728u);
        assert(s2.kind == HfiRspStepKind::kPadStale);
        assert(s2.nextRidx == 724u && ring[723] == 0u);

        // Step 3: ACK2 at 724..726 is preserved and consumed cleanly.
        auto s3 = consumeHfiRspStep(ring, kRsz, s2.nextRidx, 728u);
        assert(s3.kind == HfiRspStepKind::kMessage);
        assert(s3.nextRidx == 727u && s3.retHdr == reqHdr2 && s3.errCode == 0u);

        // Step 4: trailing 0x0 pad at 727 -> advances to 728.
        auto s4 = consumeHfiRspStep(ring, kRsz, s3.nextRidx, 728u);
        assert(s4.kind == HfiRspStepKind::kPadZero && s4.nextRidx == 728u);

        // Step 5: ring wrap-around across 1022..0 (3-dword ACK).
        ring[1022] = ackHdr;
        ring[1023] = reqHdr;
        ring[0]    = 0x1234u;
        auto sw = consumeHfiRspStep(ring, kRsz, 1022u, 2u);
        assert(sw.kind == HfiRspStepKind::kMessage && sw.nextRidx == 1u && sw.retHdr == reqHdr && sw.errCode == 0x1234u);
        assert(ring[1022] == 0u && ring[1023] == 0u && ring[0] == 0u);

        // Step 6: genuine corrupt header (rDwords > avail) resyncs and zero-clears [ridx..rwidx).
        ring[10] = (9u << 8) | 128u;
        ring[11] = 0xDEADBEEFu;
        auto sc = consumeHfiRspStep(ring, kRsz, 10u, 12u);
        assert(sc.kind == HfiRspStepKind::kCorruptResync && sc.nextRidx == 12u);
        assert(ring[10] == 0u && ring[11] == 0u);
    }

    std::printf("test_gpu_slumber: ALL PASSED\n");
    return 0;
}
