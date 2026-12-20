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

    std::printf("test_gpu_slumber: ALL PASSED\n");
    return 0;
}
