// SPDX-License-Identifier: MIT
// Clean-room debounced clamshell (lid Hall sensor) state machine for X1E80100 (Lenovo Yoga Slim 7x).
// Pure header with no IOKit dependencies so host unit tests can exercise all transitions.
#pragma once

#include <stdint.h>

namespace x1e_clamshell {

static constexpr uint32_t kDefaultDebounceTicks = 3u; // 3 * 50 ms = 150 ms

enum class ClamshellAction : uint8_t {
    kNone = 0,
    kInitOpen,
    kInitClosed,
    kClosed,
    kOpened,
    kDisabled,
};

struct X1EClamshellState {
    bool published = false;
    bool reportedOpen = true;
    bool candOpen = true;
    uint32_t candStreak = 0u;
    uint32_t debounceTicks = kDefaultDebounceTicks;
};

static inline void reset(X1EClamshellState &s, uint32_t debounceTicks = kDefaultDebounceTicks)
{
    s.published = false;
    s.reportedOpen = true;
    s.candOpen = true;
    s.candStreak = 0u;
    s.debounceTicks = (debounceTicks >= 1u) ? debounceTicks : kDefaultDebounceTicks;
}

static inline ClamshellAction step(X1EClamshellState &s, bool enabled, bool systemSleeping, bool curOpen)
{
    const uint32_t threshold = (s.debounceTicks >= 1u) ? s.debounceTicks : kDefaultDebounceTicks;
    if (systemSleeping) {
        s.candOpen = curOpen;
        s.candStreak = 0u;
        return ClamshellAction::kNone;
    }
    if (!enabled) {
        if (s.published) {
            reset(s, threshold);
            return ClamshellAction::kDisabled;
        }
        s.candOpen = curOpen;
        s.candStreak = 0u;
        return ClamshellAction::kNone;
    }

    if (!s.published) {
        s.published = true;
        s.reportedOpen = curOpen;
        s.candOpen = curOpen;
        s.candStreak = 0u;
        return curOpen ? ClamshellAction::kInitOpen : ClamshellAction::kInitClosed;
    }

    if (curOpen != s.reportedOpen) {
        if (curOpen == s.candOpen) {
            if (++s.candStreak >= threshold) {
                s.reportedOpen = curOpen;
                s.candStreak = 0u;
                return curOpen ? ClamshellAction::kOpened : ClamshellAction::kClosed;
            }
        } else {
            s.candOpen = curOpen;
            s.candStreak = 1u;
        }
    } else {
        s.candOpen = curOpen;
        s.candStreak = 0u;
    }

    return ClamshellAction::kNone;
}

// Fail-open predicate for internal HID suppression: returns true only when clamshell
// tracking is enabled, initialized, and the debounced state is confirmed closed.
static inline bool isDebouncedClosed(const X1EClamshellState &s, bool enabled)
{
    return enabled && s.published && !s.reportedOpen;
}

// Resync state after S2Idle / system wake. Returns true if the caller should
// notify IOPMrootDomain that the lid is now open.
static inline bool resyncAfterWake(X1EClamshellState &s, bool enabled, bool curOpen)
{
    s.candOpen = curOpen;
    s.candStreak = 0u;
    if (!enabled)
        return false;
    if (curOpen) {
        s.published = true;
        s.reportedOpen = true;
        return true;
    }
    return false;
}

} // namespace x1e_clamshell
