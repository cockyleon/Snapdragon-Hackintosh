// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EGpuDcvsPolicy.h"
#include <cassert>
#include <cstdio>

using namespace x1e_dcvs;

static constexpr uint32_t kOppMHz[kNumOpps] = {
    0, 300, 390, 550, 687, 744, 800, 925, 1000, 1100, 1175, 1250, 1375, 1500
};

static X1EDcvsParams makeDefaultParams()
{
    X1EDcvsParams p{};
    p.minOpp = 2u;       // 390 MHz
    p.maxOpp = 11u;      // 1250 MHz
    p.wakeOpp = 6u;      // 800 MHz
    p.targetPct = 50u;
    p.swapFloorOpp = 6u; // 800 MHz
    p.oppLock = 0u;
    p.swapHoldNs = 120000000ULL;
    p.idleFloorNs = 80000000ULL;
    p.wakeBoostNs = 50000000ULL;
    return p;
}

int main()
{
    const auto params = makeDefaultParams();
    constexpr uint64_t kTickNs = 10000000ULL; // 10 ms

    // 1. Regression test: GPU starting at 1250 MHz (OPP 11) with light periodic desktop swaps
    // (e.g., 9% busy, 1 swap every 30 ms) must step down to swapFloorOpp (OPP 6 = 800 MHz)
    // instead of being pinned at 1250 MHz forever by swapActive resetting downCount.
    {
        X1EDcvsState st{};
        st.curOpp = 11u;
        uint64_t t = 1000000000ULL;
        for (int i = 0; i < 60; ++i) {
            t += kTickNs;
            X1EDcvsSample s{};
            s.nowNs = t;
            s.dtNs = kTickNs;
            s.busyNs = 900000ULL; // 9% busy
            s.swapDelta = (i % 3 == 0) ? 1ULL : 0ULL;
            s.ringBusy = false;
            auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
            st.curOpp = dec.wantOpp;
            assert(dec.swapFloorActive);
            assert(st.curOpp >= params.swapFloorOpp);
        }
        assert(st.curOpp == params.swapFloorOpp); // settled at 800 MHz, not trapped at 1250 MHz
    }

    // 2. When swaps stop and GPU goes idle, GPU drops from swapFloor (800 MHz) down to minOpp (390 MHz).
    {
        X1EDcvsState st{};
        st.curOpp = 6u;
        uint64_t t = 2000000000ULL;
        st.idleSinceNs = t;
        st.lastSwapNs = t;
        st.hasLastSwap = true;
        for (int i = 0; i < 25; ++i) {
            t += kTickNs;
            X1EDcvsSample s{};
            s.nowNs = t;
            s.dtNs = kTickNs;
            s.busyNs = 0ULL;
            s.swapDelta = 0ULL;
            s.ringBusy = false;
            auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
            st.curOpp = dec.wantOpp;
        }
        assert(st.curOpp == params.minOpp);
    }

    // 3. Heavy load (>85% busy) jumps immediately to maxOpp (1250 MHz).
    {
        X1EDcvsState st{};
        st.curOpp = 2u;
        X1EDcvsSample s{};
        s.nowNs = 3000000000ULL;
        s.dtNs = kTickNs;
        s.busyNs = 9000000ULL; // 90% busy
        s.swapDelta = 1ULL;
        s.ringBusy = true;
        auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
        assert(dec.wantOpp == params.maxOpp);
    }

    std::printf("test_gpu_dcvs: ALL PASSED\n");
    return 0;
}
