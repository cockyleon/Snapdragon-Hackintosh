// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1ESurfaceFence.h: Clean-room per-surface, per-ring GPU write fence tracker.
// Design inspired by UniXNU/Adreno740 surfaceFenceProgress (MIT) to prevent
// unrelated background GPU submissions from stalling display flip readiness
// across dual preemption rings.

#ifndef X1E_SURFACE_FENCE_H
#define X1E_SURFACE_FENCE_H

#include <stdint.h>

namespace x1e_gpu {

struct X1ESurfaceFenceReply {
    uint64_t targetFence;      // max(ringFence[0], ringFence[1])
    uint64_t ringFence[2];     // 4.52: per-ring target fence (0 = ring has no write to wait on)
    uint64_t globalFence;
    uint32_t recoveryEpoch;
    uint8_t  matched;
    uint8_t  unmanifestedFallback;
    uint8_t  pad[2];
};

template <typename Elapsed, typename Wait>
bool waitForScanout(const X1ESurfaceFenceReply &reply, uint64_t submitted, uint64_t budgetNs,
                    Elapsed elapsed, Wait wait)
{
    const uint64_t extra = submitted > reply.globalFence ? submitted : 0;
    const uint64_t targets[] = { reply.ringFence[0], reply.ringFence[1], extra };
    for (const uint64_t target : targets) {
        if (!target)
            continue;
        const uint64_t used = elapsed();
        if (used >= budgetNs || !wait(target, budgetNs - used))
            return false;
    }
    return elapsed() < budgetNs;
}

class SurfaceFenceTable {
public:
    static constexpr uint32_t kWays = 4u;
    static constexpr uint32_t kSets = 64u;
    static constexpr uint32_t kSlots = kSets * kWays;
    static constexpr uint32_t kRings = 2u;

    struct Slot {
        uint64_t pa;
        uint64_t fence[kRings];
        uint64_t lastSeq;
    };

    void recordSubmit(const uint64_t *writePas, uint32_t writeCount, bool complete,
                      uint64_t fence, uint32_t ringIdx = 0u)
    {
        const uint32_t r = ringIdx & 1u;
        if (fence > fLastSubmittedFence[r])
            fLastSubmittedFence[r] = fence;
        if ((!complete || (!writePas && writeCount)) && fence > fLastUnmanifestedFence[r])
            fLastUnmanifestedFence[r] = fence;
        if (!writePas || !writeCount)
            return;
        for (uint32_t k = 0; k < writeCount; k++) {
            const uint64_t pa = writePas[k];
            if (!pa) {
                if (fence > fLastUnmanifestedFence[r])
                    fLastUnmanifestedFence[r] = fence;
                continue;
            }
            const uint32_t set = setFor(pa);
            Slot *ways = &fSlots[set * kWays];
            Slot *slot = ways;
            for (uint32_t way = 0; way < kWays; ++way) {
                if (ways[way].pa == pa || !ways[way].pa) {
                    slot = &ways[way];
                    break;
                }
                if (ways[way].lastSeq < slot->lastSeq)
                    slot = &ways[way];
            }
            if (slot->pa != pa) {
                for (uint32_t rr = 0; rr < kRings; rr++) {
                    uint64_t &evicted = fEvicted[set][rr];
                    if (slot->fence[rr] > evicted)
                        evicted = slot->fence[rr];
                    slot->fence[rr] = evicted;
                }
                slot->pa = pa;
            }
            if (fence > slot->fence[r])
                slot->fence[r] = fence;
            slot->lastSeq = ++fSeq;
        }
    }

    void recordRecovery(uint32_t epoch)
    {
        if (epoch == fRecoveryEpoch)
            return;
        fRecoveryEpoch = epoch;
        for (uint32_t r = 0; r < kRings; r++) {
            if (fLastSubmittedFence[r] > fLastUnmanifestedFence[r])
                fLastUnmanifestedFence[r] = fLastSubmittedFence[r];
        }
    }

    void query(uint64_t firstPa, X1ESurfaceFenceReply *out) const
    {
        if (!out)
            return;
        const uint64_t gmax = (fLastSubmittedFence[0] > fLastSubmittedFence[1])
                                  ? fLastSubmittedFence[0]
                                  : fLastSubmittedFence[1];
        out->ringFence[0] = fLastSubmittedFence[0];
        out->ringFence[1] = fLastSubmittedFence[1];
        out->targetFence = gmax;
        out->globalFence = gmax;
        out->recoveryEpoch = fRecoveryEpoch;
        out->matched = 0u;
        out->unmanifestedFallback = 0u;
        out->pad[0] = 0u;
        out->pad[1] = 0u;

        if (!firstPa)
            return;

        const uint32_t start = setFor(firstPa) * kWays;
        for (uint32_t i = start; i < start + kWays; i++) {
            if (fSlots[i].pa == firstPa) {
                out->matched = 1u;
                uint64_t tmax = 0ULL;
                for (uint32_t r = 0; r < kRings; r++) {
                    uint64_t target = fSlots[i].fence[r];
                    if (fLastUnmanifestedFence[r] > target) {
                        target = fLastUnmanifestedFence[r];
                        out->unmanifestedFallback = 1u;
                    }
                    out->ringFence[r] = target;
                    if (target > tmax)
                        tmax = target;
                }
                out->targetFence = tmax;
                return;
            }
        }
    }

    uint64_t overflowFence(uint32_t ringIdx = 0u) const
    {
        uint64_t latest = 0;
        for (const auto &entry : fEvicted)
            if (entry[ringIdx & 1u] > latest)
                latest = entry[ringIdx & 1u];
        return latest;
    }

private:
    static uint32_t setFor(uint64_t physical)
    {
        return static_cast<uint32_t>(((physical >> 12) * 0x9e3779b97f4a7c15ULL) >> 58);
    }

    Slot     fSlots[kSlots]{};
    uint64_t fLastSubmittedFence[kRings]{};
    uint64_t fLastUnmanifestedFence[kRings]{};
    uint64_t fEvicted[kSets][kRings]{};
    uint64_t fSeq = 0ULL;
    uint32_t fRecoveryEpoch = 0u;
};

struct CrossRingDep {
    uint64_t rawFence;      // Read-After-Write on otherRing
    uint64_t warFence;      // Write-After-Read on otherRing
    uint64_t wawFence;      // Write-After-Write on otherRing
    uint64_t unmanFence;    // Unmanifested submit fallback on otherRing

    uint64_t maxFence() const
    {
        uint64_t m = rawFence;
        if (warFence > m) m = warFence;
        if (wawFence > m) m = wawFence;
        if (unmanFence > m) m = unmanFence;
        return m;
    }
};

// Per-surface cross-ring RAW / WAR / WAW dependency tracker for dual-ring GPU preemption.
// Prevents Ring 0 (WindowServer) from compositing an IOSurface before Ring 1 (App) finishes
// writing it (RAW flicker), and prevents Ring 1 from overwriting an IOSurface while Ring 0
// is still sampling it (WAR corruption), without serializing unrelated surfaces across rings.
class CrossRingSurfaceSyncTable {
public:
    static constexpr uint32_t kWays = 4u;
    static constexpr uint32_t kSets = 128u;
    static constexpr uint32_t kSlots = kSets * kWays;
    static constexpr uint32_t kRings = 2u;

    struct Slot {
        uint64_t pa;
        uint64_t writeFence[kRings];
        uint64_t readFence[kRings];
        uint64_t lastSeq;
    };

    void reset(uint32_t epoch = 0u)
    {
        for (uint32_t i = 0; i < kSlots; i++)
            fSlots[i] = Slot{};
        for (uint32_t s = 0; s < kSets; s++) {
            for (uint32_t r = 0; r < kRings; r++) {
                fEvictedWrite[s][r] = 0ULL;
                fEvictedRead[s][r] = 0ULL;
            }
        }
        for (uint32_t r = 0; r < kRings; r++) {
            fLastAnyFence[r] = 0ULL;
            fLastUnmanifestedWrite[r] = 0ULL;
        }
        fSeq = 0ULL;
        fRecoveryEpoch = epoch;
    }

    void recordRecovery(uint32_t epoch)
    {
        if (epoch == fRecoveryEpoch)
            return;
        reset(epoch);
    }

    CrossRingDep queryDependency(uint32_t targetRing,
                                 const uint64_t *readPas, uint32_t readCount,
                                 const uint64_t *writePas, uint32_t writeCount,
                                 bool complete) const
    {
        CrossRingDep dep{};
        const uint32_t other = (targetRing & 1u) ^ 1u;
        if (!complete) {
            dep.unmanFence = fLastAnyFence[other];
            return dep;
        }
        if (readPas && readCount) {
            for (uint32_t k = 0; k < readCount; k++) {
                const uint64_t pa = readPas[k];
                if (!pa)
                    continue;
                uint64_t w = lookupWrite(pa, other);
                if (fLastUnmanifestedWrite[other] > w)
                    w = fLastUnmanifestedWrite[other];
                if (w > dep.rawFence)
                    dep.rawFence = w;
            }
        }
        if (writePas && writeCount) {
            for (uint32_t k = 0; k < writeCount; k++) {
                const uint64_t pa = writePas[k];
                if (!pa)
                    continue;
                uint64_t w = 0ULL, rd = 0ULL;
                lookupWriteRead(pa, other, &w, &rd);
                if (fLastUnmanifestedWrite[other] > w)
                    w = fLastUnmanifestedWrite[other];
                if (w > dep.wawFence)
                    dep.wawFence = w;
                if (rd > dep.warFence)
                    dep.warFence = rd;
            }
        }
        return dep;
    }

    void recordAccesses(uint32_t ringIdx, uint64_t fence,
                        const uint64_t *readPas, uint32_t readCount,
                        const uint64_t *writePas, uint32_t writeCount,
                        bool complete)
    {
        const uint32_t r = ringIdx & 1u;
        if (fence > fLastAnyFence[r])
            fLastAnyFence[r] = fence;
        if (!complete && fence > fLastUnmanifestedWrite[r])
            fLastUnmanifestedWrite[r] = fence;
        if (readPas && readCount) {
            for (uint32_t k = 0; k < readCount; k++) {
                const uint64_t pa = readPas[k];
                if (!pa)
                    continue;
                Slot *slot = touchSlot(pa);
                if (fence > slot->readFence[r])
                    slot->readFence[r] = fence;
            }
        }
        if (writePas && writeCount) {
            for (uint32_t k = 0; k < writeCount; k++) {
                const uint64_t pa = writePas[k];
                if (!pa) {
                    if (fence > fLastUnmanifestedWrite[r])
                        fLastUnmanifestedWrite[r] = fence;
                    continue;
                }
                Slot *slot = touchSlot(pa);
                if (fence > slot->writeFence[r])
                    slot->writeFence[r] = fence;
            }
        }
    }

private:
    static uint32_t setFor(uint64_t physical)
    {
        return static_cast<uint32_t>(((physical >> 12) * 0x9e3779b97f4a7c15ULL) >> 57);
    }

    uint64_t lookupWrite(uint64_t pa, uint32_t ring) const
    {
        const uint32_t set = setFor(pa);
        const uint32_t start = set * kWays;
        for (uint32_t i = start; i < start + kWays; i++) {
            if (fSlots[i].pa == pa)
                return fSlots[i].writeFence[ring];
        }
        return fEvictedWrite[set][ring];
    }

    void lookupWriteRead(uint64_t pa, uint32_t ring, uint64_t *outWrite, uint64_t *outRead) const
    {
        const uint32_t set = setFor(pa);
        const uint32_t start = set * kWays;
        for (uint32_t i = start; i < start + kWays; i++) {
            if (fSlots[i].pa == pa) {
                *outWrite = fSlots[i].writeFence[ring];
                *outRead = fSlots[i].readFence[ring];
                return;
            }
        }
        *outWrite = fEvictedWrite[set][ring];
        *outRead = fEvictedRead[set][ring];
    }

    Slot *touchSlot(uint64_t pa)
    {
        const uint32_t set = setFor(pa);
        Slot *ways = &fSlots[set * kWays];
        Slot *slot = ways;
        for (uint32_t way = 0; way < kWays; ++way) {
            if (ways[way].pa == pa || !ways[way].pa) {
                slot = &ways[way];
                break;
            }
            if (ways[way].lastSeq < slot->lastSeq)
                slot = &ways[way];
        }
        if (slot->pa != pa) {
            if (slot->pa) {
                for (uint32_t rr = 0; rr < kRings; rr++) {
                    if (slot->writeFence[rr] > fEvictedWrite[set][rr])
                        fEvictedWrite[set][rr] = slot->writeFence[rr];
                    if (slot->readFence[rr] > fEvictedRead[set][rr])
                        fEvictedRead[set][rr] = slot->readFence[rr];
                }
            }
            slot->pa = pa;
            for (uint32_t rr = 0; rr < kRings; rr++) {
                slot->writeFence[rr] = fEvictedWrite[set][rr];
                slot->readFence[rr] = fEvictedRead[set][rr];
            }
        }
        slot->lastSeq = ++fSeq;
        return slot;
    }

    Slot     fSlots[kSlots]{};
    uint64_t fLastAnyFence[kRings]{};
    uint64_t fLastUnmanifestedWrite[kRings]{};
    uint64_t fEvictedWrite[kSets][kRings]{};
    uint64_t fEvictedRead[kSets][kRings]{};
    uint64_t fSeq = 0ULL;
    uint32_t fRecoveryEpoch = 0u;
};

} // namespace x1e_gpu

#endif // X1E_SURFACE_FENCE_H
