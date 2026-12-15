// SPDX-License-Identifier: MIT
// x1e-lidd: Userspace fallback clamshell (lid) display-sleep daemon for Lenovo Yoga Slim 7x
// running macOS 27 on Snapdragon X Elite.
//
// Reads TLMM GPIO 92 via sysctl debug.x1e_lid_open (1=open, 0=closed) with 150 ms debounce,
// and triggers standard Apple display sleep (IODisplayWrangler IORequestIdle) on lid close
// and standard Apple display wake (IOPMAssertionDeclareUserActivity) on lid open.
//
// Automatically yields whenever the kernel natively publishes AppleClamshellState on
// IOPMrootDomain or when full S2Idle sleep (debug.x1e_sleep_enable=1) is enabled.

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static const char kLidOpenKey[] = "debug.x1e_lid_open";
static const char kClamshellKey[] = "debug.x1e_clamshell";
static const char kSleepEnableKey[] = "debug.x1e_sleep_enable";
static const char kBrightnessKey[] = "debug.x1e_brightness";

enum {
    kPollOpenIntervalUs = 50000,       // 50 ms when open (matches kernel x1eLidPollTick)
    kPollClosedIntervalUs = 80000,     // 80 ms when closed (3 * 80 ms = 240 ms wake debounce)
    kYieldCheckIntervalUs = 2000000,   // 2 s when kernel native clamshell is active
    kDebounceTicks = 3,                // 3 consecutive samples
    kReassertCooldownMs = 800,         // min interval between anti-spurious-wake re-sleeps
    kClosedIoregCheckMs = 2000,        // fallback IORegistry power check interval while closed
    kNativeCheckMs = 5000,             // native kernel clamshell presence check interval
};

static volatile sig_atomic_t gStopping = 0;

static void handleSignal(int sig)
{
    (void)sig;
    gStopping = 1;
}

static uint64_t nowMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static int readSysctlInt(const char *name, int fallback)
{
    int value = fallback;
    size_t len = sizeof(value);
    if (sysctlbyname(name, &value, &len, NULL, 0) != 0 || len != sizeof(value))
        return fallback;
    return value;
}

static bool kernelHasNativeClamshell(void)
{
    int cs = readSysctlInt(kClamshellKey, -1);
    if (cs >= 0)
        return cs != 0;

    io_registry_entry_t rd = IOServiceGetMatchingService(
        kIOMainPortDefault, IOServiceMatching("IOPMrootDomain"));
    if (rd == IO_OBJECT_NULL)
        return false;
    CFTypeRef prop = IORegistryEntryCreateCFProperty(rd, CFSTR("AppleClamshellState"),
                                                     kCFAllocatorDefault, 0);
    IOObjectRelease(rd);
    if (!prop)
        return false;
    CFRelease(prop);
    return true;
}

// Inspect AppleParavirtDisplay nodes in IORegistry (works in both LaunchAgent and root LaunchDaemon).
static void queryDisplayStates(bool *outInternalPowered, bool *outExternalOnline)
{
    bool internalPowered = true;
    bool externalOnline = false;
    bool foundInternal = false;

    io_iterator_t iter = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,
                                     IOServiceMatching("AppleParavirtDisplay"),
                                     &iter) == KERN_SUCCESS) {
        io_registry_entry_t svc = IO_OBJECT_NULL;
        while ((svc = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
            CFTypeRef extProp = IORegistryEntryCreateCFProperty(svc, CFSTR("external"),
                                                                kCFAllocatorDefault, 0);
            bool isExternal = (extProp && CFGetTypeID(extProp) == CFBooleanGetTypeID() &&
                               CFBooleanGetValue((CFBooleanRef)extProp));
            if (extProp)
                CFRelease(extProp);

            if (isExternal) {
                CFTypeRef onlineProp = IORegistryEntryCreateCFProperty(
                    svc, CFSTR("X1EExternalOnline"), kCFAllocatorDefault, 0);
                if (onlineProp && CFGetTypeID(onlineProp) == CFBooleanGetTypeID() &&
                    CFBooleanGetValue((CFBooleanRef)onlineProp)) {
                    externalOnline = true;
                }
                if (onlineProp)
                    CFRelease(onlineProp);
            } else if (!foundInternal) {
                foundInternal = true;
                CFTypeRef dbg = IORegistryEntryCreateCFProperty(
                    svc, CFSTR("IOMFB Debug Info"), kCFAllocatorDefault, 0);
                if (dbg && CFGetTypeID(dbg) == CFDictionaryGetTypeID()) {
                    CFDictionaryRef pinfo = (CFDictionaryRef)CFDictionaryGetValue(
                        (CFDictionaryRef)dbg, CFSTR("IOMFB power info"));
                    if (pinfo && CFGetTypeID(pinfo) == CFDictionaryGetTypeID()) {
                        CFTypeRef ctrl = CFDictionaryGetValue(
                            pinfo, CFSTR("IOMFB power info controller"));
                        if (ctrl && CFGetTypeID(ctrl) == CFBooleanGetTypeID()) {
                            internalPowered = CFBooleanGetValue((CFBooleanRef)ctrl);
                        }
                    }
                }
                if (dbg)
                    CFRelease(dbg);
            }
            IOObjectRelease(svc);
        }
        IOObjectRelease(iter);
    }

    if (outInternalPowered)
        *outInternalPowered = internalPowered;
    if (outExternalOnline)
        *outExternalOnline = externalOnline;
}

// Standard Apple display sleep on Apple Silicon / IOMobileFramebuffer (macOS 27):
// Invokes Apple-signed `/usr/bin/pmset displaysleepnow`, which calls SkyLight's
// entitled SLSDisplayManagerRequestDisplaysIdle() -> powerd -> WindowServer -> IOMFB.
static bool requestStandardDisplaySleep(void)
{
    char *argv[] = { (char *)"/usr/bin/pmset", (char *)"displaysleepnow", NULL };
    pid_t pid = -1;
    int sp = posix_spawn(&pid, "/usr/bin/pmset", NULL, NULL, argv, environ);
    if (sp != 0) {
        fprintf(stderr, "x1e-lidd: posix_spawn pmset failed: %s\n", strerror(sp));
        return false;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Standard Apple display wake: identical to `caffeinate -u` / powerd lid-open wake.
static bool requestStandardDisplayWake(void)
{
    IOPMAssertionID aid = kIOPMNullAssertionID;
    IOReturn rc = IOPMAssertionDeclareUserActivity(
        CFSTR("X1E Lid Open"), kIOPMUserActiveLocal, &aid);
    if (rc != kIOReturnSuccess) {
        fprintf(stderr, "x1e-lidd: IOPMAssertionDeclareUserActivity failed (0x%x)\n", rc);
        return false;
    }
    if (aid != kIOPMNullAssertionID)
        IOPMAssertionRelease(aid);
    return true;
}

static void printStatus(void)
{
    int lid = readSysctlInt(kLidOpenKey, -1);
    int s2idle = readSysctlInt(kSleepEnableKey, -1);
    int bri = readSysctlInt(kBrightnessKey, -1);
    bool nativeCs = kernelHasNativeClamshell();
    bool internalPwr = true, extOnline = false;
    queryDisplayStates(&internalPwr, &extOnline);
    printf("lid_open=%d kernel_clamshell=%d s2idle=%d internal_display_on=%d external_online=%d brightness=%d\n",
           lid, nativeCs ? 1 : 0, s2idle, internalPwr ? 1 : 0, extOnline ? 1 : 0, bri);
}

int main(int argc, char **argv)
{
    bool sleepWithExternal = false;
    bool verbose = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--status") == 0) {
            printStatus();
            return 0;
        } else if (strcmp(argv[i], "--once-sleep") == 0) {
            return requestStandardDisplaySleep() ? 0 : 1;
        } else if (strcmp(argv[i], "--once-wake") == 0) {
            return requestStandardDisplayWake() ? 0 : 1;
        } else if (strcmp(argv[i], "--sleep-with-external") == 0) {
            sleepWithExternal = true;
        } else if (strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else {
            fprintf(stderr,
                    "Usage: %s [--status] [--once-sleep] [--once-wake] [--sleep-with-external] [--verbose]\n",
                    argv[0]);
            return 2;
        }
    }

    signal(SIGINT, handleSignal);
    signal(SIGTERM, handleSignal);
    setvbuf(stderr, NULL, _IOLBF, 0);

    bool initialized = false;
    bool reportedOpen = true;
    bool candOpen = true;
    int candStreak = 0;
    bool yielding = false;
    uint64_t lastSleepReqMs = 0;
    uint64_t lastClosedIoregMs = 0;
    uint64_t lastNativeCheckMs = 0;
    bool nativeActive = false;

    fprintf(stderr, "x1e-lidd: started (sleepWithExternal=%d)\n", sleepWithExternal ? 1 : 0);

    while (!gStopping) {
        const uint64_t tNow = nowMs();
        if (lastNativeCheckMs == 0 || (tNow - lastNativeCheckMs) >= kNativeCheckMs) {
            lastNativeCheckMs = tNow;
            nativeActive = kernelHasNativeClamshell() || (readSysctlInt(kSleepEnableKey, 0) != 0);
        }

        if (nativeActive) {
            if (!yielding) {
                fprintf(stderr, "x1e-lidd: kernel native clamshell/sleep active -> yielding\n");
                yielding = true;
                initialized = false;
                candStreak = 0;
            }
            usleep(kYieldCheckIntervalUs);
            continue;
        }
        if (yielding) {
            fprintf(stderr, "x1e-lidd: kernel native clamshell inactive -> resuming userspace monitor\n");
            yielding = false;
        }

        int lidRaw = readSysctlInt(kLidOpenKey, -1);
        if (lidRaw < 0) {
            usleep(500000);
            continue;
        }
        const bool curOpen = (lidRaw != 0);

        if (!initialized) {
            initialized = true;
            reportedOpen = curOpen;
            candOpen = curOpen;
            candStreak = 0;
            fprintf(stderr, "x1e-lidd: initialized (GPIO92 lid=%s)\n", curOpen ? "open" : "closed");
            if (!curOpen) {
                bool internalPwr = true, extOnline = false;
                queryDisplayStates(&internalPwr, &extOnline);
                if (internalPwr && (sleepWithExternal || !extOnline)) {
                    fprintf(stderr, "x1e-lidd: lid closed at start -> standard Apple display sleep\n");
                    if (requestStandardDisplaySleep())
                        lastSleepReqMs = tNow;
                }
            }
        } else if (curOpen != reportedOpen) {
            if (curOpen == candOpen) {
                if (++candStreak >= kDebounceTicks) {
                    reportedOpen = curOpen;
                    candStreak = 0;
                    if (!curOpen) {
                        bool internalPwr = true, extOnline = false;
                        queryDisplayStates(&internalPwr, &extOnline);
                        if (extOnline && !sleepWithExternal) {
                            fprintf(stderr, "x1e-lidd: lid CLOSED (external display online -> skipping global display sleep)\n");
                        } else {
                            fprintf(stderr, "x1e-lidd: lid CLOSED -> standard Apple display sleep\n");
                            if (requestStandardDisplaySleep())
                                lastSleepReqMs = tNow;
                        }
                    } else {
                        fprintf(stderr, "x1e-lidd: lid OPENED -> standard Apple display wake\n");
                        (void)requestStandardDisplayWake();
                        lastSleepReqMs = 0;
                    }
                }
            } else {
                candOpen = curOpen;
                candStreak = 1;
            }
        } else {
            candOpen = curOpen;
            candStreak = 0;
            // While lid remains closed, guard against spurious HID wake (touchscreen/keyboard
            // bump while closing lid on kernels without SnapI2CHID lid suppression).
            // Fast path checks debug.x1e_brightness first to avoid IORegistry serialization.
            if (!reportedOpen && (tNow - lastSleepReqMs) >= kReassertCooldownMs) {
                const int bri = readSysctlInt(kBrightnessKey, -1);
                if (bri != 0 || (tNow - lastClosedIoregMs) >= kClosedIoregCheckMs) {
                    lastClosedIoregMs = tNow;
                    bool internalPwr = true, extOnline = false;
                    queryDisplayStates(&internalPwr, &extOnline);
                    if (internalPwr && (sleepWithExternal || !extOnline)) {
                        if (verbose)
                            fprintf(stderr, "x1e-lidd: display woke while lid closed -> re-entering display sleep\n");
                        if (requestStandardDisplaySleep())
                            lastSleepReqMs = tNow;
                    }
                }
            }
        }

        usleep((initialized && !reportedOpen) ? kPollClosedIntervalUs : kPollOpenIntervalUs);
    }

    fprintf(stderr, "x1e-lidd: exiting\n");
    return 0;
}
