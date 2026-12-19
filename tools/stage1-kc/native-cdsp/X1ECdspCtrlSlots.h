/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>

// Caller holds the client lock. An interrupted next2 has lost its host
// waiter, but its DMA buffer belongs to the DSP until INIT_RELEASE.
struct X1ECdspCtrlSlots {
    static constexpr uint32_t count = 8u;
    uint32_t busy = 0u;
    uint32_t abandoned = 0u;

    int acquire() {
        for (uint32_t i = 0; i < count; ++i) {
            if (((busy | abandoned) & (1u << i)) == 0u) {
                busy |= 1u << i;
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void finish(uint32_t slot, bool interrupted) {
        const uint32_t bit = 1u << slot;
        if (interrupted) abandoned |= bit;
        busy &= ~bit;
    }
};
