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
    // Physical debounced Hall sensor state: always tracks lid open/closed (paused only
    // during systemSleeping) independent of whether IOPMrootDomain clamshell reporting is enabled.
    bool physInitialized = false;
    bool physOpen = true;
    bool physCandOpen = true;
    uint32_t physCandStreak = 0u;
};

static inline void reset(X1EClamshellState &s, uint32_t debounceTicks = kDefaultDebounceTicks)
{
    s.published = false;
    s.reportedOpen = true;
    s.candOpen = true;
    s.candStreak = 0u;
    s.debounceTicks = (debounceTicks >= 1u) ? debounceTicks : kDefaultDebounceTicks;
    s.physInitialized = false;
    s.physOpen = true;
    s.physCandOpen = true;
    s.physCandStreak = 0u;
}

static inline ClamshellAction step(X1EClamshellState &s, bool enabled, bool systemSleeping, bool curOpen)
{
    const uint32_t threshold = (s.debounceTicks >= 1u) ? s.debounceTicks : kDefaultDebounceTicks;
    if (systemSleeping) {
        s.candOpen = curOpen;
        s.candStreak = 0u;
        s.physCandOpen = curOpen;
        s.physCandStreak = 0u;
        return ClamshellAction::kNone;
    }

    // 1. Always update physical debounced lid state (used for internal HID suppression even
    //    when debug.x1e_clamshell=0 and userspace x1e-lidd drives display sleep).
    if (!s.physInitialized) {
        s.physInitialized = true;
        s.physOpen = curOpen;
        s.physCandOpen = curOpen;
        s.physCandStreak = 0u;
    } else if (curOpen != s.physOpen) {
        if (curOpen == s.physCandOpen) {
            if (++s.physCandStreak >= threshold) {
                s.physOpen = curOpen;
                s.physCandStreak = 0u;
            }
        } else {
            s.physCandOpen = curOpen;
            s.physCandStreak = 1u;
        }
    } else {
        s.physCandOpen = curOpen;
        s.physCandStreak = 0u;
    }

    // 2. IOPMrootDomain clamshell reporting state machine (gated by enabled).
    if (!enabled) {
        if (s.published) {
            s.published = false;
            s.reportedOpen = true;
            s.candOpen = curOpen;
            s.candStreak = 0u;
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

// Fail-open predicate for internal HID suppression: returns true whenever the physical
// Hall sensor has been sampled and its debounced state is confirmed closed, regardless
// of whether IOPMrootDomain clamshell reporting (debug.x1e_clamshell / x1e-sleep) is enabled.
static inline bool isPhysicalLidClosed(const X1EClamshellState &s)
{
    return s.physInitialized && !s.physOpen;
}

// Legacy predicate: returns true only when IOPMrootDomain clamshell reporting is enabled,
// initialized, and the debounced reported state is closed.
static inline bool isDebouncedClosed(const X1EClamshellState &s, bool enabled)
{
    return enabled && s.published && !s.reportedOpen;
}

// Resync state after S2Idle / system wake. Always refreshes physical lid state;
// returns true if the caller should notify IOPMrootDomain that the lid is now open.
static inline bool resyncAfterWake(X1EClamshellState &s, bool enabled, bool curOpen)
{
    s.candOpen = curOpen;
    s.candStreak = 0u;
    s.physInitialized = true;
    s.physOpen = curOpen;
    s.physCandOpen = curOpen;
    s.physCandStreak = 0u;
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
