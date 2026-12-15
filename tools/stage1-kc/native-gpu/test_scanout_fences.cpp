#include "X1EAdrenoPreempt.h"
#include "X1ESurfaceFence.h"
#include <cassert>
#include <cstdio>

using namespace x1e_gpu;

static void checkTable()
{
    SurfaceFenceTable table;
    X1ESurfaceFenceReply reply{};
    const uint64_t desktop = 0x1000;
    const uint64_t background = 0x8000;
    table.recordSubmit(&desktop, 1, true, 1, 0);
    table.recordSubmit(&background, 1, true, 2, 1);
    table.query(desktop, &reply);
    assert(reply.matched && reply.ringFence[0] == 1 && !reply.ringFence[1]);
    table.query(0, &reply);
    assert(!reply.matched && reply.ringFence[0] == 1 && reply.ringFence[1] == 2);
    table.recordRecovery(1);
    table.recordSubmit(&background, 1, true, 3, 1);
    table.recordRecovery(1);
    table.query(desktop, &reply);
    assert(reply.unmanifestedFallback && reply.ringFence[1] == 2);
    table.recordRecovery(2);
    table.query(desktop, &reply);
    assert(reply.ringFence[1] == 3);
    const uint64_t missing = 0;
    table.recordSubmit(&missing, 1, true, 4, 0);
    table.recordSubmit(nullptr, 0, false, 5, 1);
    table.query(desktop, &reply);
    assert(reply.ringFence[0] == 4 && reply.ringFence[1] == 5);

    uint64_t lastWrite[1024][2]{};
    uint32_t random = 13;
    for (uint64_t fence = 6; fence < 100000; ++fence) {
        random = 1664525u * random + 1013904223u;
        const uint32_t index = random >> 22;
        const uint64_t page = (index + 1ULL) << 21;
        const uint32_t ring = random & 1u;
        lastWrite[index][ring] = fence;
        table.recordSubmit(&page, 1, true, fence, ring);
        table.query(page, &reply);
        assert(reply.matched && reply.targetFence == fence);
        assert(reply.ringFence[ring] == fence);
        assert(reply.ringFence[ring ^ 1u] >= lastWrite[index][ring ^ 1u]);
    }
    assert(table.overflowFence(0) && table.overflowFence(1));
}

static void checkDeadlines()
{
    X1ESurfaceFenceReply reply{};
    reply.ringFence[0] = 10;
    reply.ringFence[1] = 12;
    reply.globalFence = 12;
    uint64_t elapsed = 5;
    uint32_t calls = 0;
    auto now = [&]() { return elapsed; };
    auto wait = [&](uint64_t target, uint64_t remaining) {
        assert(remaining == 100 - elapsed);
        assert(target == (calls ? 12 : 10));
        ++calls;
        elapsed += 40;
        return true;
    };
    assert(waitForScanout(reply, 10, 100, now, wait));
    assert(calls == 2);
    calls = 0;
    elapsed = 60;
    assert(!waitForScanout(reply, 10, 100, now, wait));
    assert(calls == 1);
    elapsed = 0;
    calls = 0;
    auto failNewer = [&](uint64_t target, uint64_t) {
        ++calls;
        return target != 12;
    };
    assert(!waitForScanout(reply, 10, 100, now, failNewer) && calls == 2);
    reply.ringFence[0] = 0;
    calls = 0;
    assert(!waitForScanout(reply, 10, 100, now, failNewer) && calls == 1);
    reply = {};
    assert(!waitForScanout(reply, 12, 100, now, failNewer));
}

static void checkCrossRingSync()
{
    CrossRingSurfaceSyncTable xring;
    const uint64_t electronSurf = 0x100000ULL;
    const uint64_t scanoutSurf  = 0x200000ULL;
    const uint64_t otherAppSurf = 0x300000ULL;

    // 1. Electron (Ring 1) writes electronSurf at fence 10
    xring.recordAccesses(1u, 10u, nullptr, 0u, &electronSurf, 1u, true);

    // 2. Unrelated WindowServer (Ring 0) read of otherAppSurf -> NO dependency on Ring 1!
    CrossRingDep dep = xring.queryDependency(0u, &otherAppSurf, 1u, &scanoutSurf, 1u, true);
    assert(dep.maxFence() == 0ULL);

    // 3. WindowServer (Ring 0) composites electronSurf -> RAW dependency on Ring 1 fence 10!
    dep = xring.queryDependency(0u, &electronSurf, 1u, &scanoutSurf, 1u, true);
    assert(dep.rawFence == 10ULL && dep.warFence == 0ULL && dep.wawFence == 0ULL && dep.maxFence() == 10ULL);
    xring.recordAccesses(0u, 11u, &electronSurf, 1u, &scanoutSurf, 1u, true);

    // 4. Electron (Ring 1) immediately overwrites electronSurf -> WAR dependency on Ring 0 fence 11!
    dep = xring.queryDependency(1u, nullptr, 0u, &electronSurf, 1u, true);
    assert(dep.warFence == 11ULL && dep.rawFence == 0ULL && dep.maxFence() == 11ULL);
    xring.recordAccesses(1u, 12u, nullptr, 0u, &electronSurf, 1u, true);

    // 5. Ring 0 writes electronSurf -> WAW dependency on Ring 1 fence 12!
    dep = xring.queryDependency(0u, nullptr, 0u, &electronSurf, 1u, true);
    assert(dep.wawFence == 12ULL && dep.maxFence() == 12ULL);

    // 6. Unmanifested submit on Ring 1 -> conservative barrier for Ring 0 readers
    xring.recordAccesses(1u, 20u, nullptr, 0u, nullptr, 0u, false);
    dep = xring.queryDependency(0u, &otherAppSurf, 1u, nullptr, 0u, true);
    assert(dep.rawFence == 20ULL);

    // 7. Recovery epoch clears stale cross-ring dependencies
    xring.recordRecovery(1u);
    dep = xring.queryDependency(0u, &electronSurf, 1u, &scanoutSurf, 1u, true);
    assert(dep.maxFence() == 0ULL);

    // 8. Eviction stress test: never under-reports cross-ring write/read fence
    uint64_t lastW[1024][2]{};
    uint64_t lastR[1024][2]{};
    uint32_t rng = 42u;
    for (uint64_t f = 1; f <= 20000; ++f) {
        rng = 1664525u * rng + 1013904223u;
        const uint32_t idx = rng >> 22;
        const uint64_t pa = (idx + 1ULL) << 16;
        const uint32_t r = rng & 1u;
        const uint32_t other = r ^ 1u;
        if ((rng >> 8) & 1u) {
            dep = xring.queryDependency(r, nullptr, 0u, &pa, 1u, true);
            assert(dep.wawFence >= lastW[idx][other]);
            assert(dep.warFence >= lastR[idx][other]);
            xring.recordAccesses(r, f, nullptr, 0u, &pa, 1u, true);
            lastW[idx][r] = f;
        } else {
            dep = xring.queryDependency(r, &pa, 1u, nullptr, 0u, true);
            assert(dep.rawFence >= lastW[idx][other]);
            xring.recordAccesses(r, f, &pa, 1u, nullptr, 0u, true);
            lastR[idx][r] = f;
        }
    }
}

int main()
{
    checkTable();
    checkDeadlines();
    checkCrossRingSync();
    FenceRingMap mapping;
    uint32_t ring = 99;
    assert(!mapping.ringOf(0, &ring));
    mapping.record(0, 1);
    assert(mapping.ringOf(0, &ring) && ring == 1);
    mapping.record(FenceRingMap::kSize, 0);
    assert(!mapping.ringOf(0, &ring));
    assert(mapping.ringOf(FenceRingMap::kSize, &ring) && ring == 0);
    mapping.record(UINT32_MAX, 1);
    assert(mapping.ringOf(UINT32_MAX, &ring) && ring == 1);
    mapping.reset();
    assert(!mapping.ringOf(UINT32_MAX, &ring));
    puts("PASS dual ring deadlines, slot eviction, recovery epochs and fence rollover");
}
