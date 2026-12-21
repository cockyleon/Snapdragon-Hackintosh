// SPDX-License-Identifier: MIT
#include "X1ECpuFreqPolicy.h"
#include <cassert>
#include <cstdio>

using namespace x1e_cpufreq_policy;

static constexpr uint32_t kOppKhz[kNumOpps] = {
    710400u,  806400u,  998400u,  1190400u, 1440000u,
    1670400u, 1920000u, 2188800u, 2515200u, 2707200u,
    2976000u, 3206400u, 3417600u
};

static uint32_t workKhzToUtil1024(uint32_t workKhz, uint32_t curKhz)
{
    if (curKhz == 0u)
        return kUtilScale;
    uint64_t u = (static_cast<uint64_t>(workKhz) * kUtilScale) / curKhz;
    return (u > kUtilScale) ? kUtilScale : static_cast<uint32_t>(u);
}

int main()
{
    const X1ESchedutilParams params = defaultSchedutilParams();

    // 1. Light desktop workload (~342 MHz actual work) starting at 3.42 GHz must settle to
    //    OPP 0 (710 MHz) and remain rock-solid there without frequency ping-pong.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[12];
        st.initialized = true;
        uint32_t curLvl = 12u;
        const uint32_t workKhz = 342000u; // ~10% at 3.42 GHz, ~48% at 710 MHz

        for (int i = 0; i < 40; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                          curLvl, 12u, u, u, false);
        }
        assert(curLvl == 0u);

        // Verify stability at OPP 0 over 50 more ticks (no gov=3-style sawtooth on steady 48% load).
        for (int i = 0; i < 50; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            assert(u >= 480u && u <= 510u); // ~48% busy at 710 MHz
            uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                                 curLvl, 12u, u, u, false);
            assert(next == 0u);
            curLvl = next;
        }
    }

    // 2. Sudden heavy single-core burst (>=70% util) from 710 MHz jumps straight to 3.42 GHz in 1 tick.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                             0u, 12u, 730u, 730u, false);
        assert(next == 12u);
    }

    // 3. Sudden heavy multi-core burst (>=260% cluster sum) jumps straight to 3.42 GHz in 1 tick.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                             0u, 12u, 680u, 2720u, false);
        assert(next == 12u);
    }

    // 4. Sustained medium workload (1.5 GHz real work) converges smoothly to OPP 6 (1920 MHz, ~1.25x headroom).
    {
        X1ESchedutilClusterState st{};
        uint32_t curLvl = 0u;
        const uint32_t workKhz = 1500000u; // 1.5 GHz * 1.25 = 1.875 GHz -> OPP 6 (1920 MHz)
        for (int i = 0; i < 60; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                          curLvl, 12u, u, u, false);
        }
        assert(curLvl == 6u);
    }

    // 5. Down-rate-limit prevents premature drop during brief frame gaps.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[8];
        st.initialized = true;
        uint32_t curLvl = 8u;
        for (uint32_t i = 0; i + 1u < params.downRateLimitTicks; ++i) {
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st, curLvl, 12u, 0u, 0u, false);
            assert(curLvl == 8u);
        }
        // Final idle tick steps down cleanly.
        curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st, curLvl, 12u, 0u, 0u, false);
        assert(curLvl < 8u);
    }

    // 6. Brief HID input assist lifts boosted cluster to OPP 7 (2.19 GHz) and leaves idle clusters at OPP 0.
    {
        X1ESchedutilState full{};
        resetSchedutilState(full);
        uint32_t c0 = schedutilStepCluster(kOppKhz, kNumOpps, params, full.cluster[0], 0u, 12u, 50u, 50u, true);
        uint32_t c1 = schedutilStepCluster(kOppKhz, kNumOpps, params, full.cluster[1], 0u, 12u, 50u, 50u, false);
        assert(c0 == params.inputFloorLvl && c0 == 7u);
        assert(c1 == 0u);
    }

    // 7. Thermal ceiling clamps immediately regardless of downRateLimitTicks or load.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[12];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 12u, 8u, 1024u, 4096u, true);
        assert(next == 8u);
        next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, next, 1u, 1024u, 4096u, true);
        assert(next == 1u);
    }

    // 8. Low-freq pit escape: sudden mid-tick burst (idle 5% -> 48% at 710 MHz) leaps straight to >= 2.52 GHz!
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.prevMaxUtil1024 = 50u;
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 0u, 12u, 490u, 490u, false);
        assert(kOppKhz[next] >= params.lowFreqKickKhz);
    }

    // 9. Near-saturation at mid-freq (84% at 1.67 GHz) ramps at least 2.0x -> >= 3.2 GHz!
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[5];
        st.prevMaxUtil1024 = 860u;
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 5u, 12u, 860u, 860u, false);
        assert(kOppKhz[next] >= 3206400u);
    }

    // 10. effectiveMaxLvl precedence: default battery is uncapped (12); explicit Low Power cap clamps on battery only; thermal always wins.
    {
        assert(effectiveMaxLvl(12u, 12u, kDefaultBattMaxOpp, true,  kNumOpps) == 12u);
        assert(effectiveMaxLvl(12u, 12u, 8u, false, kNumOpps) == 12u);
        assert(effectiveMaxLvl(12u, 12u, 8u, true,  kNumOpps) == 8u);
        assert(effectiveMaxLvl(12u, 7u,  8u, true,  kNumOpps) == 7u);
        assert(effectiveMaxLvl(6u,  12u, 8u, true,  kNumOpps) == 6u);
        assert(effectiveMaxLvl(12u, 99u, 99u, true, kNumOpps) == 12u);
    }

    // 11. Battery eco rejects a single-tick timer spike at 710 MHz (no false jump to 3.42 GHz),
    //     while a 2-tick sustained burst still reaches full 3.42 GHz by default (Race to Sleep, no peak throttling).
    {
        const X1ESchedutilParams eco = batterySchedutilParams();
        const uint32_t battCap = effectiveMaxLvl(12u, 12u, kDefaultBattMaxOpp, true, kNumOpps);
        assert(battCap == 12u);

        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.prevMaxUtil1024 = 50u;
        st.initialized = true;

        // Tick 1: single 88% timer burst in one tick -> must NOT jump to 3.42 GHz or even kickKhz!
        uint32_t t1 = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 0u, battCap, 900u, 900u, false);
        assert(t1 <= 1u); // Only normal 1.25x proportional demand (~780 MHz -> OPP 1), no panic jump

        // Back to idle -> burst counter resets cleanly
        uint32_t tIdle = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, t1, battCap, 100u, 100u, false);
        assert(st.lowFreqBurstTicks == 0u);
        (void)tIdle;

        // Sustained 2-tick 88% burst at OPP 0 -> reaches full 3.42 GHz (no default battery throttle!)
        st.emaDemandKhz = kOppKhz[0];
        uint32_t s1 = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 0u, battCap, 900u, 900u, false);
        assert(s1 <= 1u);
        uint32_t s2 = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, s1, battCap, 900u, 900u, false);
        assert(s2 == 12u);
    }

    // 12. Battery eco heavy multi-core burst (>=280% sum) jumps immediately to full 3.42 GHz by default,
    //     or to an explicit Low Power Mode cap (e.g. OPP 8 = 2.52 GHz) when user configures one.
    {
        const X1ESchedutilParams eco = batterySchedutilParams();
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.initialized = true;
        assert(schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 0u, 12u, 750u, 3000u, false) == 12u);
        st.emaDemandKhz = kOppKhz[0];
        assert(schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 0u, 8u,  750u, 3000u, false) == 8u);
    }

    // 13. Battery eco HID boost lifts to OPP 5 (1.67 GHz) and steps down within 3 idle ticks.
    {
        const X1ESchedutilParams eco = batterySchedutilParams();
        const uint32_t battCap = effectiveMaxLvl(12u, 12u, kDefaultBattMaxOpp, true, kNumOpps);
        X1ESchedutilClusterState st{};
        uint32_t cur = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 0u, battCap, 50u, 50u, true);
        assert(cur == 5u);
        for (uint32_t i = 0; i < eco.downRateLimitTicks; ++i)
            cur = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, cur, battCap, 0u, 0u, false);
        assert(cur < 5u);
    }

    // 14. Optional Low Power Mode cap (OPP 8) clamps immediately when active on battery.
    {
        const X1ESchedutilParams eco = batterySchedutilParams();
        const uint32_t lowPwrCap = effectiveMaxLvl(12u, 12u, 8u, true, kNumOpps);
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[12];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, eco, st, 12u, lowPwrCap, 1024u, 4096u, true);
        assert(next == 8u);
    }

    // 15. Governor tick interval relaxes from 6/16ms (AC) to 16/32ms (battery eco) and 100ms when display off.
    {
        assert(govTickIntervalMs(4, true,  true,  true,  true,  true,  false) == 100u);
        assert(govTickIntervalMs(4, true,  true,  true,  true,  true,  true)  == 100u);
        assert(govTickIntervalMs(4, false, false, false, true,  false, false) == 6u);
        assert(govTickIntervalMs(4, false, false, false, false, false, false) == 16u);
        assert(govTickIntervalMs(4, false, false, false, true,  false, true)  == 16u);
        assert(govTickIntervalMs(4, false, false, false, false, false, true)  == 32u);
        assert(govTickIntervalMs(3, false, true,  false, true,  true,  false) == 8u);
        assert(govTickIntervalMs(3, false, true,  false, true,  true,  true)  == 16u);
        assert(govTickIntervalMs(3, false, false, false, false, false, true)  == 32u);
    }

    std::printf("test_cpufreq_policy: ALL PASSED (15/15)\n");
    return 0;
}
