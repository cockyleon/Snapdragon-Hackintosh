// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EDisplayPacing.h"
#include <cassert>
#include <cstdio>

using namespace x1e_display_pacing;

int main()
{
    // 1. Uninitialized / zero swapID guards: never release when any ID is 0.
    assert(!canReleaseRetiredSwapDuringLatch(0u, 101u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(99u, 0u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(99u, 101u, 0u));
    assert(!canReleaseRetiredSwapDuringLatch(0u, 0u, 0u));

    // 2. Normal triple-buffer window: onScreen=100, latchPending=101.
    //    - 101 (pending latch) MUST stay busy.
    //    - 100 (currently scanning out on DPU) MUST stay busy (zero flicker).
    //    - 102 (queued future swap) MUST stay busy.
    //    - 99, 98, 1 (strictly older retired buffers) are SAFE to release.
    assert(!canReleaseRetiredSwapDuringLatch(101u, 101u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(100u, 101u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(102u, 101u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(105u, 101u, 100u));
    assert(canReleaseRetiredSwapDuringLatch(99u, 101u, 100u));
    assert(canReleaseRetiredSwapDuringLatch(98u, 101u, 100u));
    assert(canReleaseRetiredSwapDuringLatch(1u, 101u, 100u));

    // 3. Intervening cursor swaps cause gaps between main swapIDs (e.g., onScreen=100, latch=105).
    //    - 101..104 are newer than onScreen=100 (not proven off-screen) -> MUST stay busy.
    //    - 105 (latch) and 100 (onScreen) -> MUST stay busy.
    //    - 99 (older than onScreen) -> SAFE to release.
    assert(!canReleaseRetiredSwapDuringLatch(101u, 105u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(104u, 105u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(105u, 105u, 100u));
    assert(!canReleaseRetiredSwapDuringLatch(100u, 105u, 100u));
    assert(canReleaseRetiredSwapDuringLatch(99u, 105u, 100u));

    // 4. 32-bit unsigned wrap-around near UINT32_MAX -> 1.
    //    a) onScreen=2, latch=3: 1 and 0xFFFFFFFF are older (safe); 2, 3, 4 are busy.
    assert(canReleaseRetiredSwapDuringLatch(1u, 3u, 2u));
    assert(canReleaseRetiredSwapDuringLatch(0xFFFFFFFFu, 3u, 2u));
    assert(canReleaseRetiredSwapDuringLatch(0xFFFFFFFEu, 3u, 2u));
    assert(!canReleaseRetiredSwapDuringLatch(2u, 3u, 2u));
    assert(!canReleaseRetiredSwapDuringLatch(3u, 3u, 2u));
    assert(!canReleaseRetiredSwapDuringLatch(4u, 3u, 2u));

    //    b) onScreen=0xFFFFFFFE, latch=0xFFFFFFFF: 0xFFFFFFFD is older (safe); 1 (wrapped future) is busy.
    assert(canReleaseRetiredSwapDuringLatch(0xFFFFFFFDu, 0xFFFFFFFFu, 0xFFFFFFFEu));
    assert(!canReleaseRetiredSwapDuringLatch(0xFFFFFFFEu, 0xFFFFFFFFu, 0xFFFFFFFEu));
    assert(!canReleaseRetiredSwapDuringLatch(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu));
    assert(!canReleaseRetiredSwapDuringLatch(1u, 0xFFFFFFFFu, 0xFFFFFFFEu));

    //    c) Exact half-range boundary (0x80000000): conservatively rejected.
    assert(!canReleaseRetiredSwapDuringLatch(0x00000001u, 0x80000002u, 0x80000001u));
    assert(canReleaseRetiredSwapDuringLatch(0x00000002u, 0x80000002u, 0x80000001u));

    std::printf("test_display_pacing: ALL PASSED\n");
    return 0;
}
