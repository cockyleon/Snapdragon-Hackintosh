#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

static unsigned simulatedSleep(unsigned seconds);
static int simulatedDelay(unsigned microseconds);
static int simulatedSysctl(const char *name, void *out, size_t *length, void *in, size_t size);

#define main runDaemon
#define sysctlbyname simulatedSysctl
#define sleep simulatedSleep
#define usleep simulatedDelay
#include "x1e-dp0d.c"
#undef usleep
#undef sleep
#undef sysctlbyname
#undef main

enum Scenario { replug, disconnect, failTraining, failAux, changeDuringTraining, manual, otherOwner, moveCable,
                fastest, noExtension, serviceRestart, stalledUSB, failedRateRestart, failedRateInUse,
                savedLowRate, savedLowRateRestart, bootADSP, bootNoADSP, overcurrentUSB, postWakeGwdtBusy,
                sleepDetachAndWake, sleepRaceMidConnect };
static struct {
    enum Scenario scenario;
    int tick, policy, port, changes, armed, heartbeat, sleeping, midSleep;
    int starts, releases, probes, attempts, activations, retrains, mode;
    int recoveries, sleepAttempts;
} sim;

static unsigned simulatedSleep(unsigned seconds)
{
    assert(seconds == 1);
    if (sim.armed || (sim.scenario == postWakeGwdtBusy && sim.heartbeat == 20)) return 0;
    if (sim.midSleep) {
        sim.midSleep = 0;
        return 0;
    }
    assert(sim.heartbeat == 0 || sim.scenario == otherOwner);
    ++sim.tick;
    if (sim.scenario == sleepDetachAndWake) {
        if (sim.tick == 5) {
            /* PreSleep sets systemSleeping=1, hides port, detaches DP0 before tasks suspend */
            sim.sleeping = 1;
            sim.port = 0;
            sim.mode = 0;
        }
        if (sim.tick == 9) {
            /* PostWake clears systemSleeping=0, port still plugged -> auto reconnect */
            sim.sleeping = 0;
            sim.port = 1;
        }
    }
    if (sim.scenario == sleepRaceMidConnect && sim.tick == 10) {
        /* PostWake clears systemSleeping=0, port still plugged -> auto reconnect */
        sim.sleeping = 0;
        sim.port = 1;
    }
    if (sim.scenario == bootADSP && sim.tick == 10) {
        sim.port = 0;
        ++sim.changes;
    }
    if (sim.scenario == bootADSP && sim.tick == 13) {
        sim.port = 6;
        ++sim.changes;
    }
    if (sim.tick == 5) {
        if (sim.scenario == replug) sim.changes += 2;
        if (sim.scenario == disconnect) {
            ++sim.changes;
            sim.port &= 256;
        }
        if (sim.scenario == failedRateInUse) {
            ++sim.changes;
            sim.port |= 512;
        }
    }
    if (sim.scenario == moveCable && (sim.tick == 5 || sim.tick == 10)) {
        sim.port = (sim.port & 256) | (sim.tick == 5 ? 4 : 5);
        sim.changes += 2;
    }
    if (sim.tick == 100) stopping = 1;
    return 0;
}

static int simulatedDelay(unsigned microseconds)
{
    assert((sim.armed || sim.scenario == postWakeGwdtBusy ||
            (sim.scenario == sleepRaceMidConnect && sim.sleeping)) &&
           (sim.heartbeat == 20 || (sim.scenario == sleepRaceMidConnect && sim.sleeping)) &&
           microseconds > 0);
    return 0;
}

static int simulatedSysctl(const char *name, void *out, size_t *length, void *in, size_t size)
{
    if (!strcmp(name, "debug.x1e_dp0_status")) return -1;
    if (!strcmp(name, touchKey) || !strcmp(name, "debug.x1e_boot_wdog") || !strcmp(name, adspKey)) {
        if (!strcmp(name, touchKey)) *(int *)out = 2;
        else if (!strcmp(name, adspKey)) *(int *)out = sim.scenario == bootADSP && sim.tick >= 10 ? 12 : 0;
        else *(int *)out = sim.scenario == bootADSP || sim.scenario == bootNoADSP;
        return 0;
    }
    if (!strcmp(name, usbKey)) {
        if (in) {
            assert(sim.scenario == stalledUSB && sim.heartbeat == 20 && sim.armed);
            assert(sim.activations == 1 && sim.port == 257);
            ++sim.recoveries;
        } else {
            *(int *)out = sim.scenario == stalledUSB ? 0xe0206e1 :
                          sim.scenario == overcurrentUSB ? 0xe1206e1 : 0xe000e03;
        }
        return 0;
    }
    if (!strcmp(name, "debug.x1e_dp0_ctrl")) {
        const int cmd = *(int *)in;
        if (sim.sleeping && cmd != 14 && cmd != 19 && cmd != 15 && cmd != 8) {
            ++sim.sleepAttempts;
            errno = EBUSY;
            return -1;
        }
        assert(in && size == sizeof(int));
        if (!(sim.scenario == sleepRaceMidConnect && sim.sleeping))
            assert((sim.armed || sim.scenario == postWakeGwdtBusy) && sim.heartbeat == 20);
        switch (cmd) {
        case 2:
            if (sim.scenario == bootADSP) assert(sim.tick >= 14 && sim.port == 6);
            if (sim.scenario == bootNoADSP) assert(sim.tick > 16 && sim.tick < 22);
            ++sim.starts;
            if (sim.scenario == sleepRaceMidConnect && sim.starts == 1) {
                /* PreSleep races in right after ctrl=2: sets sleeping=1, detaches port, disarms watchdogs */
                sim.sleeping = 1;
                sim.midSleep = 1;
                sim.port = 0;
                sim.armed = 0;
                sim.heartbeat = 0;
            }
            break;
        case 3:
            ++sim.probes;
            if (sim.scenario == failAux) { errno = EIO; return -1; }
            break;
        case 4:
            ++sim.attempts;
            if (sim.scenario == failTraining) { errno = EIO; return -1; }
            if (sim.scenario == changeDuringTraining && sim.attempts == 1) sim.changes += 2;
            break;
        case 5:
            ++sim.retrains;
            break;
        case 18:
            if (sim.scenario == noExtension) { errno = EINVAL; return -1; }
            sim.mode = 18;
            break;
        case 16:
        case 17:
            sim.mode = *(int *)in;
            break;
        case 13:
            assert(sim.mode && sim.port >= 1 && sim.port <= 6);
            if (sim.scenario == moveCable) {
                const int expected[] = {1, 4, 5};
                assert(sim.activations < 3 && sim.port == expected[sim.activations]);
                assert(sim.releases == sim.activations);
            }
            ++sim.activations;
            sim.port |= 256;
            if (sim.scenario == savedLowRate) sim.mode = 16;
            break;
        case 14:
            sim.port &= 255;
            sim.mode = 0;
            break;
        case 19:
            assert(!(sim.port & 256));
            ++sim.releases;
            break;
        default:
            assert(false);
        }
        return 0;
    }
    int *slot = NULL;
    if (!strcmp(name, autoKey)) slot = &sim.policy;
    if (!strcmp(name, portKey)) slot = &sim.port;
    if (!strcmp(name, changesKey)) slot = &sim.changes;
    if (!strcmp(name, heartbeatKey)) slot = &sim.heartbeat;
    if (!strcmp(name, hardwareKey)) slot = &sim.armed;
    assert(slot);
    if (in) {
        assert(size == sizeof(int));
        if (slot == &sim.armed) {
            if (*(int *)in && sim.sleeping) { errno = EBUSY; return -1; }
            if (*(int *)in) assert(sim.heartbeat == 20);
            if (sim.scenario == postWakeGwdtBusy) {
                assert(*(int *)in == 1);
                errno = EBUSY;
                return -1;
            }
        }
        if (slot == &sim.heartbeat) {
            if (*(int *)in && sim.sleeping) { errno = EBUSY; return -1; }
            if (!*(int *)in) assert(!sim.armed);
        }
        *slot = *(int *)in;
    } else {
        assert(out && *length == sizeof(int));
        *(int *)out = *slot;
    }
    return 0;
}

static void simulate(enum Scenario scenario)
{
    memset(&sim, 0, sizeof(sim));
    sim.scenario = scenario;
    sim.policy = scenario == manual ? 0 : 2;
    sim.heartbeat = scenario == otherOwner ? 135 : 0;
    sim.port = 1;
    if (scenario == fastest || scenario == noExtension || scenario == stalledUSB || scenario == overcurrentUSB ||
        scenario == bootADSP || scenario == bootNoADSP ||
        scenario == failedRateInUse || scenario == failedRateRestart ||
        scenario == savedLowRate || scenario == savedLowRateRestart) sim.policy = 3;
    if (scenario == serviceRestart) {
        sim.policy = 0;
        sim.port = 257;
    }
    if (scenario == failedRateRestart || scenario == savedLowRateRestart) {
        sim.port = 257 | (scenario == failedRateRestart ? 512 : 0);
        sim.changes = 4;
        sim.mode = 16;
    }
    stopping = 0;
    assert(runDaemon() == 0);
    assert(!sim.armed && sim.heartbeat == (scenario == otherOwner ? 135 : 0));
}

int main(void)
{
    simulate(replug);
    assert(sim.starts == 2 && sim.releases == 1 && sim.activations == 2 && sim.mode == 17);
    simulate(disconnect);
    assert(sim.starts == 1 && sim.releases == 1 && sim.port == 0);
    simulate(failTraining);
    assert(sim.attempts == 2 && sim.retrains == 1 && sim.mode == 16 && sim.activations == 1);
    simulate(failAux);
    assert(sim.starts == 3 && sim.probes == 15 && sim.releases == 3 && !sim.activations);
    simulate(changeDuringTraining);
    assert(sim.starts == 2 && sim.releases == 1 && sim.activations == 1);
    simulate(manual);
    assert(!sim.starts);
    simulate(otherOwner);
    assert(!sim.starts);
    simulate(moveCable);
    assert(sim.starts == 3 && sim.releases == 2 && sim.activations == 3 && sim.port == 261);
    simulate(fastest);
    assert(sim.activations == 1 && sim.mode == 18);
    simulate(noExtension);
    assert(sim.activations == 1 && sim.mode == 17);
    simulate(serviceRestart);
    assert(!sim.starts && sim.releases == 1 && sim.port == 1);
    simulate(stalledUSB);
    assert(sim.recoveries == 1 && sim.releases == 0 && sim.activations == 1);
    simulate(savedLowRate);
    assert(sim.starts == 1 && !sim.releases && sim.activations == 1 && sim.mode == 16);
    simulate(savedLowRateRestart);
    assert(!sim.starts && !sim.releases && !sim.activations && sim.mode == 16);
    simulate(failedRateInUse);
    assert(sim.starts == 2 && sim.releases == 1 && sim.activations == 2 && sim.mode == 18);
    simulate(failedRateRestart);
    assert(sim.starts == 1 && sim.releases == 1 && sim.activations == 1 && sim.mode == 18 && sim.port == 257);
    simulate(bootADSP);
    assert(sim.starts == 1 && sim.releases == 0 && sim.activations == 1 && sim.port == 262);
    simulate(bootNoADSP);
    assert(sim.starts == 1 && sim.activations == 1);
    simulate(overcurrentUSB);
    assert(sim.recoveries == 0 && sim.activations == 1);
    simulate(postWakeGwdtBusy);
    assert(sim.starts == 1 && sim.releases == 0 && sim.activations == 1 && sim.mode == 17 && !sim.armed);
    simulate(sleepDetachAndWake);
    assert(sim.starts == 2 && sim.releases == 0 && sim.activations == 2 && sim.sleepAttempts == 0 &&
           sim.mode == 17 && !sim.armed && !sim.heartbeat);
    simulate(sleepRaceMidConnect);
    assert(sim.starts == 2 && sim.releases == 1 && sim.activations == 1 && sim.sleepAttempts == 0 &&
           sim.mode == 17 && !sim.armed && !sim.heartbeat);
    puts("test_dp0d: ALL_PASSED");
    return 0;
}
