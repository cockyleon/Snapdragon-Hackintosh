// SPDX-License-Identifier: MIT
// Host unit tests for X1ETlmmHidIrq.h (TLMM GPIO Summary IRQ sleep/wake masking & guards).
// Compile & run: clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined test_tlmm_hid_irq.cpp -o /tmp/test_tlmm_hid_irq && /tmp/test_tlmm_hid_irq

#include "X1ETlmmHidIrq.h"

#include <cstdio>
#include <cstring>

static int gFailures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            ++gFailures;                                                                 \
        }                                                                                \
    } while (0)

struct WakeCounter {
    int count = 0;
};

static void wakeCb(void *ctx)
{
    static_cast<WakeCounter *>(ctx)->count++;
}

int main()
{
    // 1. Register + arm + suspendSlot idempotently masks INTR_CFG and clears INTR_STATUS,
    //    blocks armSlot while suspended, and resumes cleanly when allowRearm=true.
    {
        X1ETlmmIrqCore core;
        core.reset();

        uint32_t regs[4] = {0, 1, 0xABCD0000u, 1u};
        WakeCounter wc{};
        int slot = core.registerSlot(67u, regs, true, wakeCb, &wc);
        CHECK(slot == 0);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & ~kX1EIntrLowByteMask) == 0xABCD0000u);
        CHECK(regs[kX1ETlmmRegIntrStatus / 4u] == 0u);

        CHECK(core.armSlot(slot, 1000u));
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == kX1EIntrEnable);
        CHECK(core.slots[slot].armed);

        // Simulate status latched right before sleep.
        regs[kX1ETlmmRegIntrStatus / 4u] = 1u;
        core.suspendSlot(slot);
        CHECK(core.slots[slot].suspended);
        CHECK(core.slots[slot].wasArmedBeforeSleep);
        CHECK(!core.slots[slot].armed);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);
        CHECK(regs[kX1ETlmmRegIntrStatus / 4u] == 0u);

        // Second suspendSlot call (after attention drain) must stay idempotent and preserve wasArmedBeforeSleep.
        regs[kX1ETlmmRegIntrStatus / 4u] = 1u;
        core.suspendSlot(slot);
        CHECK(core.slots[slot].suspended);
        CHECK(core.slots[slot].wasArmedBeforeSleep);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);
        CHECK(regs[kX1ETlmmRegIntrStatus / 4u] == 0u);

        // armSlot must be rejected while suspended.
        CHECK(!core.armSlot(slot, 2000u));
        CHECK(!core.slots[slot].armed);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);

        // handleSummaryIrq must not fire wakeCb for suspended slots.
        regs[kX1ETlmmRegIntrStatus / 4u] = 1u;
        CHECK(core.handleSummaryIrq(3000u) == 0u);
        CHECK(wc.count == 0);

        // Resume with allowRearm=true re-arms because slot was armed prior to sleep.
        CHECK(core.resumeSlot(slot, 4000u, true));
        CHECK(!core.slots[slot].suspended);
        CHECK(core.slots[slot].armed);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == kX1EIntrEnable);

        // Second resumeSlot is a safe no-op.
        CHECK(!core.resumeSlot(slot, 5000u, true));

        // Normal IRQ dispatch works after wake.
        regs[kX1ETlmmRegIntrStatus / 4u] = 1u;
        CHECK(core.handleSummaryIrq(6000u) == 1u);
        CHECK(wc.count == 1);
        CHECK(!core.slots[slot].armed);
        CHECK((regs[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);

        // Unregister restores original config.
        core.unregisterSlot(slot);
        CHECK(!core.slots[slot].registered);
        CHECK(regs[kX1ETlmmRegIntrCfg / 4u] == 0xABCD0000u);
    }

    // 2. Slot that was NOT armed before sleep stays disarmed after resumeSlot(allowRearm=true);
    //    and resumeSlot(allowRearm=false) defers re-arming (e.g. attention still asserted).
    {
        X1ETlmmIrqCore core;
        core.reset();

        uint32_t regsA[4] = {0, 1, 0x12340000u, 0u};
        uint32_t regsB[4] = {0, 1, 0x56780000u, 0u};
        WakeCounter wc{};
        int slotA = core.registerSlot(3u, regsA, true, wakeCb, &wc);
        int slotB = core.registerSlot(51u, regsB, true, wakeCb, &wc);
        CHECK(slotA == 0 && slotB == 1);

        // slotA remains disarmed; slotB is armed.
        CHECK(core.armSlot(slotB, 1000u));
        core.suspendSlot(slotA);
        core.suspendSlot(slotB);
        CHECK(!core.slots[slotA].wasArmedBeforeSleep);
        CHECK(core.slots[slotB].wasArmedBeforeSleep);

        CHECK(!core.resumeSlot(slotA, 2000u, true));
        CHECK(!core.slots[slotA].suspended);
        CHECK(!core.slots[slotA].armed);

        // slotB resumes with allowRearm=false -> stays disarmed until step() calls armSlot().
        CHECK(!core.resumeSlot(slotB, 2000u, false));
        CHECK(!core.slots[slotB].suspended);
        CHECK(!core.slots[slotB].armed);
        CHECK((regsB[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == 0u);

        // Subsequent armSlot succeeds cleanly.
        CHECK(core.armSlot(slotB, 2500u));
        CHECK(core.slots[slotB].armed);
        CHECK((regsB[kX1ETlmmRegIntrCfg / 4u] & kX1EIntrEnable) == kX1EIntrEnable);
    }

    if (gFailures != 0) {
        std::fprintf(stderr, "FAILED %d checks\n", gFailures);
        return 1;
    }
    std::printf("test_tlmm_hid_irq: ALL PASS\n");
    return 0;
}
