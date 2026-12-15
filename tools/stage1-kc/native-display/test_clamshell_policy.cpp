// SPDX-License-Identifier: MIT
// Host unit tests for X1EClamshellPolicy.h (Lenovo Yoga Slim 7x clamshell state machine).
// Compile & run: clang++ -std=c++17 -Wall -Wextra -Werror test_clamshell_policy.cpp -o /tmp/test_clamshell && /tmp/test_clamshell

#include "X1EClamshellPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace x1e_clamshell;

static int gFailures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            ++gFailures;                                                                 \
        }                                                                                \
    } while (0)

int main()
{
    // 1. Fresh state is fail-open (never suppresses HID before first sample).
    {
        X1EClamshellState s;
        reset(s);
        CHECK(!s.published);
        CHECK(!isDebouncedClosed(s, true));
        CHECK(!isDebouncedClosed(s, false));
    }

    // 2. Boot with lid open -> kInitOpen, stays open; 1-2 tick close glitch is rejected.
    {
        X1EClamshellState s;
        reset(s);
        CHECK(step(s, true, false, true) == ClamshellAction::kInitOpen);
        CHECK(!isDebouncedClosed(s, true));
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);

        // 2 ticks closed then open -> rejected (glitch).
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(!isDebouncedClosed(s, true));
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(!isDebouncedClosed(s, true));
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);
        CHECK(!isDebouncedClosed(s, true));

        // 3 consecutive ticks closed -> kClosed + HID suppression active.
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kClosed);
        CHECK(isDebouncedClosed(s, true));
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(isDebouncedClosed(s, true));

        // 2 ticks open then closed -> rejected.
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);
        CHECK(isDebouncedClosed(s, true));
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(isDebouncedClosed(s, true));

        // 3 consecutive ticks open -> kOpened + HID suppression cleared.
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);
        CHECK(step(s, true, false, true) == ClamshellAction::kOpened);
        CHECK(!isDebouncedClosed(s, true));
    }

    // 3. Boot with lid already closed -> kInitClosed immediately.
    {
        X1EClamshellState s;
        reset(s);
        CHECK(step(s, true, false, false) == ClamshellAction::kInitClosed);
        CHECK(isDebouncedClosed(s, true));
    }

    // 4. Disabling clamshell dynamically emits kDisabled once, clears HID suppression,
    //    and re-enabling re-initializes cleanly.
    {
        X1EClamshellState s;
        reset(s);
        CHECK(step(s, true, false, false) == ClamshellAction::kInitClosed);
        CHECK(isDebouncedClosed(s, true));
        CHECK(!isDebouncedClosed(s, false));

        CHECK(step(s, false, false, false) == ClamshellAction::kDisabled);
        CHECK(!s.published);
        CHECK(!isDebouncedClosed(s, false));
        CHECK(step(s, false, false, false) == ClamshellAction::kNone);

        // Re-enable while open -> kInitOpen.
        CHECK(step(s, true, false, true) == ClamshellAction::kInitOpen);
        CHECK(!isDebouncedClosed(s, true));
    }

    // 5. While systemSleeping=true, transitions are paused and wake resync restores open state.
    {
        X1EClamshellState s;
        reset(s);
        CHECK(step(s, true, false, true) == ClamshellAction::kInitOpen);
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kClosed);
        CHECK(isDebouncedClosed(s, true));

        // During S2Idle sleep, polling is suppressed.
        CHECK(step(s, true, true, true) == ClamshellAction::kNone);
        CHECK(step(s, true, true, true) == ClamshellAction::kNone);
        CHECK(step(s, true, true, true) == ClamshellAction::kNone);

        // Post-wake resync with lid open returns true and clears closed state.
        CHECK(resyncAfterWake(s, true, true));
        CHECK(!isDebouncedClosed(s, true));
        CHECK(step(s, true, false, true) == ClamshellAction::kNone);

        // Post-wake resync while lid is still closed returns false.
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kNone);
        CHECK(step(s, true, false, false) == ClamshellAction::kClosed);
        CHECK(!resyncAfterWake(s, true, false));
        CHECK(isDebouncedClosed(s, true));
    }

    if (gFailures != 0) {
        std::fprintf(stderr, "FAILED %d checks\n", gFailures);
        return 1;
    }
    std::printf("test_clamshell_policy: ALL PASS\n");
    return 0;
}
