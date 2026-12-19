// SPDX-License-Identifier: MIT
// Run test_x1e_s2idle.sh. Only the XNU/ARM interfaces are simulated; no
// register, clock, interrupt controller, watchdog or block device is accessed.
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "x1e_s2idle.h"
#define __arm64__ 1
#define BCM2837 1
#define FALSE false
#define MAX_CPUS 16
#define LCK_GRP_DECLARE(g,s) int g __unused
#define LCK_MTX_DECLARE(m,g) pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER
#define lck_mtx_lock(m) do { assert(!preempt_off && irq_enabled); assert(!pthread_mutex_lock(m)); } while (0)
#define lck_mtx_unlock(m) assert(!pthread_mutex_unlock(m))
#define CNTV_CTL_EL0_ENABLE 1u
#define CNTV_CTL_EL0_IMASKED 2u
#define THREAD_NULL NULL
#define THREAD_CONTINUE_NULL NULL
#define PROCESSOR_NULL NULL
#define PROCESSOR_OFF_LINE 0
#define KERN_SUCCESS 0
#define USEC_PER_SEC 1000000u
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#define STARTUP(a,b,c)
#define PE_parse_boot_argn(...) false
#define os_atomic_load(p,order) atomic_load_explicit(p, memory_order_##order)
#define os_atomic_store(p,v,order) atomic_store_explicit(p,v,memory_order_##order)
#define __builtin_arm_rsr64(reg) read_reg(reg)
#define __builtin_arm_wsr64(reg,v) write_reg(reg,v)
#define __builtin_arm_yield() sched_yield()
#define __builtin_arm_wfe() sched_yield()
#define __builtin_arm_sev() ((void)0)
#define __builtin_arm_isb(x) ((void)0)
#define __builtin_arm_dsb(x) ((void)0)
#define __builtin_arm_wfi() mock_wfi()
#define assert_wait(...) ((void)0)
#define clear_wait(...) ((void)0)
#define thread_block(...) ((void)0)
#define thread_set_thread_name(...) ((void)0)
#define delay(us) do { counter += 960; sched_yield(); } while (0)
#define thread_wakeup(...) launch_workers()
#define timer_resync_deadlines() assert(!irq_enabled)
#define ClearIdlePop(x) assert(!irq_enabled)
#define commpage_update_timebase() assert(!irq_enabled)
#define ml_get_boot_cpu_number() 0
#define ml_get_max_cpu_number() 11
#define cpu_number() cpu_id
#define ml_get_interrupts_enabled() irq_enabled
#define preemption_enabled() (!preempt_off)
#define disable_preemption() do { assert(!preempt_off); preempt_off = true; } while (0)
#define enable_preemption() do { assert(preempt_off); preempt_off = false; } while (0)
#define kernel_thread_start_priority(fn,arg,pri,t) create_worker(fn,arg,t)

typedef bool boolean_t;
typedef int wait_result_t;
typedef void *thread_t;
typedef unsigned long clock_sec_t;
typedef unsigned int clock_usec_t;
typedef struct { uint64_t cpu_base_timebase; int state; } cpu_data_t, *processor_t;
static cpu_data_t cpus[12];
static processor_t master_processor = cpus;
static _Thread_local bool irq_enabled = true, preempt_off;
static _Thread_local int cpu_id;
static _Thread_local uint64_t ctl = 1;
static uint64_t rtclock_base_abstime, counter, tval, freq = 19200000;
static uint32_t pending = 27;
static int fail_create = -1, fail_park = -1, fail_freeze = -1;
static int nworkers, wfi_count, flushes, quiesces, resumes;
static pthread_t workers[12];
static char logbuf[65536];
static size_t loglen;
static uint32_t gpio[3][1024], core[3072], cnfg[4096], obs[8192], ctrl[1024], refresh[1024];
static unsigned maps;
static uint64_t fail_map;
static void (*event)(void);
static void launch_workers(void);

static processor_t cpu_to_processor(int i) { assert(i >= 0 && i <= 11); return &cpus[i]; }
static cpu_data_t *cpu_datap(int i) { return cpu_to_processor(i); }
static processor_t thread_bind(processor_t p) { assert(p == cpus); return cpus; }
static bool ml_set_interrupts_enabled(bool on)
{
	bool old = irq_enabled;
	irq_enabled = on;
	return old;
}

static int create_worker(void (*fn)(void *, int), void *arg, thread_t *out)
{
	assert(fn);
	if ((int)(uintptr_t)arg == fail_create) return -1;
	*out = arg;
	return 0;
}

static uint64_t ml_get_hwclock(void) { return counter * 5 / 4; }
static uint64_t mach_absolute_time(void) { return rtclock_base_abstime + ml_get_hwclock(); }
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks * 1000 / 24; }
static void clock_get_calendar_microtime(clock_sec_t *s, clock_usec_t *us) { *s = 100; *us = 999000; }

static uint64_t read_reg(const char *reg)
{
	if (!strcmp(reg, "CNTV_CTL_EL0")) return ctl;
	assert(!cpu_id);
	if (!strcmp(reg, "CNTVCT_EL0")) return ++counter;
	if (!strcmp(reg, "CNTFRQ_EL0")) return freq;
	if (!strcmp(reg, "S3_0_C12_C12_2")) return pending;
	assert(0 && "unexpected register (including destructive GIC IAR)");
	return 0;
}

static void write_reg(const char *reg, uint64_t v)
{
	assert(!irq_enabled);
	if (!strcmp(reg, "CNTV_CTL_EL0")) ctl = v;
	else {
		assert(!strcmp(reg, "CNTV_TVAL_EL0") && v > 0 && v <= INT32_MAX);
		tval = v;
	}
}

static void mock_wfi(void)
{
	assert(!cpu_id && !irq_enabled && preempt_off && ctl == 1 && tval);
	counter += tval;
	assert(++wfi_count <= 500);
	if (event) event();
}

static uintptr_t ml_io_map(uint64_t addr, uint32_t bytes)
{
	assert(!preempt_off && irq_enabled);
	if (addr == fail_map) return 0;
	// Independent values from the Lenovo 83ED device tree, in DT order.
#define MAP(pa,block,bit) case pa: assert(bytes == sizeof(block)); maps |= bit; return (uintptr_t)(block)
	switch (addr) {
	MAP(0x0f15c000, gpio[0], 1);
	MAP(0x0f143000, gpio[1], 2);
	MAP(0x0f103000, gpio[2], 4);
	MAP(0x0c400000, core, 8);
	MAP(0x0c42d000, cnfg, 16);
	MAP(0x0c440000, obs, 32);
	MAP(0x1c840000, ctrl, 64);
	MAP(0x1c850000, refresh, 128);
	default: assert(0 && "unrecognized mapping"); return 0;
	}
#undef MAP
}

void x1e_klog_putc(char c)
{
	assert(loglen + 1 < sizeof(logbuf));
	logbuf[loglen++] = c;
}
static void flush(void)
{
	assert(irq_enabled && !preempt_off);
	flushes++;
}
/* The sleep implementation must not depend on the panic hook. */

#include "x1e_s2idle.c"

// The real park function runs on one pthread per online non-boot CPU.
static void *worker(void *arg)
{
	cpu_id = (int)(uintptr_t)arg;
	uint32_t gen = atomic_load(&x1e_park_gen);
	if ((gen & 3u) != 1u) return NULL;
	if (cpu_id == fail_freeze) {
		atomic_store(&x1e_park_ack[cpu_id], gen);
		while (atomic_load(&x1e_park_gen) != gen + 2) sched_yield();
		atomic_store(&x1e_park_ack[cpu_id], gen + 2);
	} else {
		x1e_park_here(cpu_id, gen);
	}
	assert(irq_enabled && !preempt_off && ctl == 1);
	return NULL;
}

static void launch_workers(void)
{
	assert(!nworkers);
	for (int i = 1; i <= 11; i++) {
		if (i != fail_park && (atomic_load(&x1e_park_want) & (1u << i))) {
			assert(!pthread_create(&workers[nworkers++], NULL, worker, (void *)(uintptr_t)i));
		}
	}
}

static void quiesce(void) { assert(!irq_enabled && preempt_off); quiesces++; }
static void active(void) { assert(!irq_enabled && preempt_off); resumes++; }

static int attempt(uint32_t stage, uint32_t flags)
{
	assert(x1e_sleep_set_stage(stage) && x1e_sleep_set_flags(flags));
	wfi_count = 0;
	int reason = x1e_s2idle_enter(stage, quiesce, active);
	while (nworkers) assert(!pthread_join(workers[--nworkers], NULL));
	assert(irq_enabled && !preempt_off && ctl == 1 && quiesces == resumes);
	assert(x1e_s2idle_last_reason() == reason);
	assert(x1e_current.stage == stage && x1e_current.flags == (stage == 4 ? flags : 0));
	return reason;
}

static void open_lid(void) { gpio[0][1] = 1; }
static void press_kbd(void) { gpio[1][1] = 0; }
static void tap_pad(void) { gpio[2][1] = 0; }
static void press_key(void) { obs[8 * 9 + 6] = 0x80; }
static void check_short_wdt(void)
{
	assert(ctrl[0] == 1 && ctrl[2] == 24000000u * 45 && ctrl[3] == 123);
}
static void check_wdt(void)
{
	assert(ctrl[0] == 1 && ctrl[2] == freq * 45 && ctrl[3] == 0);
	if (wfi_count == 1 || wfi_count > 100) assert(refresh[0] == 0);
	if (wfi_count == 1) refresh[0] = 42;
}
static void spmi_error(void) { obs[8 * 9 + 2] = 3; }

int main(void)
{
	char status[512];
	unsigned long sec;
	unsigned int us;
	x1e_sleep_init();
	assert(!x1e_sleep_enabled() && x1e_sleep_get_stage() == 3 && x1e_sleep_get_flags() == 0);
	assert(!x1e_sleep_set_stage(0) && !x1e_sleep_set_stage(5) && !x1e_sleep_set_flags(4));
	assert(!x1e_sleep_set_flags(UINT32_MAX) && !x1e_sleep_set_stage(UINT32_MAX));
	assert(x1e_s2idle_enter(4, quiesce, active) == X1E_WAKE_ABORTED);
	size_t len = x1e_sleep_format(status, sizeof(status));
	assert(len == strlen(status) && !maps && !flushes);
	x1e_sleep_set_max_secs(UINT32_MAX);
	assert(x1e_sleep_get_max_secs() == 86400u);
	x1e_sleep_set_max_secs(0);
	x1e_sleep_set_enabled(1);
	x1e_sleep_checkpoint("no-driver");
	assert(!flushes);
	__atomic_store_n(&x1e_sleep_flush_fn, flush, __ATOMIC_RELEASE);
	irq_enabled = false;
	x1e_sleep_checkpoint("irq-masked");
	irq_enabled = true;
	preempt_off = true;
	x1e_sleep_checkpoint("preempt-disabled");
	preempt_off = false;
	assert(!flushes);
	x1e_sleep_checkpoint("thread");
	assert(flushes == 1);
	for (int i = 0; i < 12; i++) cpus[i].state = 1;
	for (int i = 0; i < 3; i++) gpio[i][1] = 1;
	assert(attempt(1, 3) == X1E_WAKE_CLIENTS && maps == 0 && !wfi_count);
	fail_map = 0xf143000;
	assert(attempt(2, 3) == X1E_WAKE_ABORTED && maps == 5);
	fail_map = 0;
	assert(attempt(2, 3) == X1E_WAKE_GPIO && maps == 7 && !wfi_count);
	assert(!x1e_s2idle_take_wake_utc(&sec, &us) && !quiesces && !atomic_load(&x1e_park_gen));

	// Missing an online CPU must abort instead of adjusting a running CPU's clock.
	fail_create = 11;
	assert(attempt(3, 3) == X1E_WAKE_ABORTED && x1e_current.missing == 0x800);
	fail_create = -1;
	assert(attempt(3, 3) == X1E_WAKE_TIMER && maps == 7 && !quiesces);
	assert(atomic_load(&x1e_park_want) == 0xffe && x1e_current.ms == 3000);
	assert(x1e_s2idle_take_wake_utc(&sec, &us) && sec == 103 && us == 999000);
	assert(!x1e_s2idle_take_wake_utc(&sec, &us));
	x1e_sleep_set_max_secs(10);
	for (int i = 0; i < 3; i++) {
		assert(attempt(3, 0) == X1E_WAKE_TIMER && x1e_current.ms == 10000);
		assert(wfi_count == 200 && x1e_current.polls == 200);
		assert(x1e_s2idle_take_wake_utc(&sec, &us) && sec == 110 && us == 999000);
		for (int j = 0; j < 12; j++) assert(cpus[j].cpu_base_timebase == rtclock_base_abstime);
	}
	assert(x1e_current.total_ms == 33000 && !quiesces && flushes > 0);
	assert(strstr(logbuf, "step=park\n") && strstr(logbuf, "wfi\n") && strstr(logbuf, "step=resumed\n"));

	cpus[10].state = PROCESSOR_OFF_LINE;
	gpio[0][1] = 0;
	event = open_lid;
	assert(attempt(3, 0) == X1E_WAKE_LID && wfi_count == 2 && atomic_load(&x1e_park_want) == 0xbfe);
	cpus[10].state = 1;
	event = press_kbd;
	assert(attempt(3, 0) == X1E_WAKE_KEYBOARD && wfi_count == 1);
	gpio[1][1] = 1;
	event = tap_pad;
	assert(attempt(3, 0) == X1E_WAKE_KEYBOARD);
	gpio[0][1] = 0;
	gpio[2][1] = 1;
	assert(attempt(3, 0) == X1E_WAKE_TIMER); // closed lid suppresses touch
	gpio[0][1] = gpio[2][1] = 1;
	event = NULL;
	pending = 1008;
	assert(attempt(3, 0) == X1E_WAKE_IRQ && x1e_current.irq == 1008);
	pending = 0;
	assert(attempt(3, 0) == X1E_WAKE_IRQ && x1e_current.irq == 0);
	pending = 27;
	assert(attempt(4, 0) == X1E_WAKE_TIMER && maps == 7 && quiesces == 1);

	// SPMI EE0 channel 9 must win over an earlier duplicate mapping.
	core[0] = 0x70000000;
	core[1] = 1025;
	assert(attempt(4, 1) == X1E_WAKE_ABORTED && maps == 15);
	core[1] = 10;
	core[0x800 + 2] = core[0x800 + 9] = 0x1300;
	cnfg[2] = 3;
	obs[8 * 9 + 2] = 1;
	event = press_key;
	assert(attempt(4, 1) == X1E_WAKE_POWER_KEY && maps == 63 && wfi_count == 1);
	assert(obs[8 * 9] == 0x08000100 && obs[8 * 2] == 0);
	assert(attempt(4, 1) == X1E_WAKE_TIMER); // held at entry
	obs[8 * 9 + 6] = 0;
	event = NULL;

	// Distinct frames; a running owner's state must not be changed or pinged.
	ctrl[0] = 1;
	ctrl[2] = 99;
	ctrl[3] = 123;
	ctrl[0xfcc / 4] = 1u << 16;
	refresh[0] = 42;
	assert(attempt(4, 2) == X1E_WAKE_ABORTED && maps == 255);
	assert(ctrl[0] == 1 && ctrl[2] == 99 && ctrl[3] == 123 && refresh[0] == 42);
	ctrl[0] = 0;
	event = check_wdt;
	assert(attempt(4, 2) == X1E_WAKE_TIMER && refresh[0] == 0);
	assert(!ctrl[0] && ctrl[2] == 99 && ctrl[3] == 123);
	ctrl[0xfcc / 4] = 0; // v0: WOR is 32 bits, leave the next word alone.
	freq = 24000000;
	event = check_short_wdt;
	assert(attempt(4, 2) == X1E_WAKE_TIMER && !ctrl[0] && ctrl[2] == 99 && ctrl[3] == 123);
	freq = 19200000;
	ctrl[0xfcc / 4] = 2u << 16;
	assert(attempt(4, 2) == X1E_WAKE_ABORTED && !ctrl[0] && ctrl[2] == 99);
	ctrl[0xfcc / 4] = 1u << 16;
	event = spmi_error;
	assert(attempt(4, 3) == X1E_WAKE_ABORTED && !ctrl[0] && ctrl[2] == 99 && ctrl[3] == 123);
	obs[8 * 9 + 2] = 1;
	event = NULL;
	fail_freeze = 8;
	assert(attempt(4, 2) == X1E_WAKE_ABORTED && x1e_current.missing == 0x100);
	assert(!ctrl[0] && ctrl[2] == 99 && !wfi_count && !x1e_current.ms);
	fail_freeze = -1;
	fail_park = 11;
	assert(attempt(4, 2) == X1E_WAKE_ABORTED && x1e_current.missing == 0x800);
	assert(!ctrl[0] && ctrl[2] == 99 && !wfi_count && !x1e_current.polls);
	fail_park = -1;

	// A previous stage 4 attempt left mappings cached. Poison them, including
	// the read side, to catch telemetry, stale power-key and periodic ping paths.
	void *guard = mmap(NULL, 4096, PROT_NONE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
	assert(guard != MAP_FAILED);
	x1e_spmi_core = x1e_spmi_cnfg = x1e_spmi_obsv = x1e_gwdt_ctrl = x1e_gwdt_refresh = guard;
	assert(attempt(4, 0) == X1E_WAKE_TIMER);
	assert(attempt(3, 3) == X1E_WAKE_TIMER && x1e_current.ms == 10000);
	x1e_gpio92 = x1e_gpio67 = x1e_gpio3 = guard;
	assert(attempt(1, 3) == X1E_WAKE_CLIENTS);
	len = x1e_sleep_format(status, sizeof(status));
	assert(len == strlen(status));
	assert(strstr(status, "last_reason=clients") && strstr(status, "last_flags=0") && strstr(status, "pwrkey=-1"));
	assert(x1e_sleep_format(status, 3) == 2 && !status[2]);
	x1e_sleep_set_enabled(0);
	assert(x1e_s2idle_enter(4, quiesce, active) == X1E_WAKE_ABORTED);
	assert(!munmap(guard, 4096));
	return 0;
}
