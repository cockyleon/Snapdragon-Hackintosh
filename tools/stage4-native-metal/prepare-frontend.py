"""为独立构建生成带有视频帧生命周期保护的 Metal 前端。"""

import argparse
from pathlib import Path


def replace_once(source, marker, replacement):
    if source.count(marker) != 1:
        raise ValueError(f"Metal 源码版本不匹配，未找到唯一位置 {marker[:70]!r}")
    return source.replace(marker, replacement, 1)


def prepare(source, output):
    if source.resolve() == output.resolve():
        raise ValueError("请使用独立输出目录")
    text = source.read_text()
    if "IOSurfaceIncrementUseCount(" in text:
        raise ValueError("前端已管理 IOSurface 使用计数，请先核对生命周期")
    marker = "    uintptr_t _retainedRecent[64];"
    text = replace_once(text, marker, marker + "\n    id _x1eVideoLease;\n    BOOL _x1eHasMultiPlane;\n    BOOL _x1eInlineSafeWaitsAtCommit;")
    marker = "    cb->_retainedRecent[idx] = p;\n    [cb->_retainedObjects addObject:obj];"
    text = replace_once(text, marker, """    cb->_retainedRecent[idx] = p;
    [cb->_retainedObjects addObject:obj];
    if (__builtin_expect(!cb->_x1eHasMultiPlane, 1)) {
        static Class const sTexCls = [NMV2Texture class];
        static Class const sBufCls = [NMV2Buffer class];
        const Class oCls = object_getClass(obj);
        IOSurfaceRef srf = nullptr;
        if (oCls == sTexCls) {
            __unsafe_unretained NMV2Texture *t = (NMV2Texture *)obj;
            for (unsigned d = 0; t && d < 8; ++d) {
                srf = t->_iosurface;
                if (!srf && t->_parentBuffer) srf = t->_parentBuffer->_iosurface;
                if (srf) break;
                t = t->_parentTexture;
            }
        } else if (oCls == sBufCls) {
            srf = ((NMV2Buffer *)obj)->_iosurface;
        }
        if (srf && IOSurfaceGetPlaneCount(srf) >= 2)
            cb->_x1eHasMultiPlane = YES;
    }""")
    marker = "static inline BOOL nm_v2_ws_ring0_only_enabled(void) {\n    static std::atomic<uint64_t> sLastNs{0ULL};\n    static std::atomic<uint32_t> sEn{1u};\n    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);"
    text = replace_once(text, marker, """// X1E XR10 compatibility shim: Adreno X1-85 hardware lacks native Apple XR10 (552..555)
// pixel formats, so QuartzCore -[CAMetalLayer setPixelFormat:] throws CAMetalLayerInvalid
// ('unsupported extended range format') in macOS 27 arm64e apps like Photos.app (Tungsten).
// In non-WindowServer client processes, transparently remap linear XR10 (552/554) to
// MTLPixelFormatRGBA16Float (115, preserving extended range & P3 gamut) and sRGB XR10
// (553/555) to MTLPixelFormatBGRA8Unorm_sRGB (81, preserving sRGB transfer curve; override
// via X1E_XR10_SRGB_FORMAT=115). Killswitch: /Library/GPUBundles/NativeAdrenoMetal.noxr10shim
// or X1E_DISABLE_XR10_SHIM=1.
static BOOL x1e_xr10_shim_enabled(void) {
    static int sEnabled = -1;
    static dispatch_once_t sOnce;
    dispatch_once(&sOnce, ^{
        if (nm_v2_is_window_server_proc()) { sEnabled = 0; return; }
        const char *prog = getprogname();
        if (prog && (strcmp(prog, "WindowServer") == 0 || strcmp(prog, "backboardd") == 0)) {
            sEnabled = 0;
            return;
        }
        const char *env = getenv("X1E_DISABLE_XR10_SHIM");
        if (env && env[0] == '1') { sEnabled = 0; return; }
        if (access("/Library/GPUBundles/NativeAdrenoMetal.noxr10shim", F_OK) == 0) {
            sEnabled = 0;
            return;
        }
        sEnabled = 1;
    });
    return sEnabled == 1;
}

static MTLPixelFormat x1e_xr10_remap_pixel_format(MTLPixelFormat fmt) {
    if (!x1e_xr10_shim_enabled()) return fmt;
    const NSUInteger raw = (NSUInteger)fmt;
    if (raw == 552u || raw == 554u) {
        return MTLPixelFormatRGBA16Float; // 115: linear extended range
    }
    if (raw == 553u || raw == 555u) {
        static MTLPixelFormat sSrgbTarget = MTLPixelFormatBGRA8Unorm_sRGB; // 81
        static dispatch_once_t sSrgbOnce;
        dispatch_once(&sSrgbOnce, ^{
            const char *env = getenv("X1E_XR10_SRGB_FORMAT");
            if (env && atoi(env) == 115) sSrgbTarget = MTLPixelFormatRGBA16Float;
        });
        return sSrgbTarget;
    }
    return fmt;
}

static void x1e_xr10_log_once(const char *where, NSUInteger fromFmt, NSUInteger toFmt) {
    static std::atomic<uint32_t> sLogged{0u};
    if (sLogged.fetch_add(1u, std::memory_order_relaxed) < 8u) {
        nm_v2_oslog_err("x1e-xr10: %s remapped MTLPixelFormat %lu -> %lu (proc=%s)",
                        where, (unsigned long)fromFmt, (unsigned long)toFmt,
                        getprogname() ?: "?");
    }
}

static void (*gX1EOrigCAMetalLayerSetPixelFormat)(id, SEL, MTLPixelFormat) = nullptr;
static void (*gX1EOrigMTKViewSetColorPixelFormat)(id, SEL, MTLPixelFormat) = nullptr;
static void (*gX1EOrigMTKViewSetColorPixelFormatAtIndex)(id, SEL, MTLPixelFormat, NSUInteger) = nullptr;
static void x1e_xr10_compat_try_hook(void);

static void x1e_swz_CAMetalLayer_setPixelFormat(id self, SEL _cmd, MTLPixelFormat fmt) {
    x1e_xr10_compat_try_hook();
    MTLPixelFormat eff = x1e_xr10_remap_pixel_format(fmt);
    if (eff != fmt) x1e_xr10_log_once("CAMetalLayer.setPixelFormat:", (NSUInteger)fmt, (NSUInteger)eff);
    if (gX1EOrigCAMetalLayerSetPixelFormat) {
        gX1EOrigCAMetalLayerSetPixelFormat(self, _cmd, eff);
    }
}

static void x1e_swz_MTKView_setColorPixelFormat(id self, SEL _cmd, MTLPixelFormat fmt) {
    MTLPixelFormat eff = x1e_xr10_remap_pixel_format(fmt);
    if (eff != fmt) x1e_xr10_log_once("MTKView.setColorPixelFormat:", (NSUInteger)fmt, (NSUInteger)eff);
    if (gX1EOrigMTKViewSetColorPixelFormat) {
        gX1EOrigMTKViewSetColorPixelFormat(self, _cmd, eff);
    }
}

static void x1e_swz_MTKView_setColorPixelFormatAtIndex(id self, SEL _cmd, MTLPixelFormat fmt, NSUInteger idx) {
    MTLPixelFormat eff = x1e_xr10_remap_pixel_format(fmt);
    if (eff != fmt) x1e_xr10_log_once("MTKView.setColorPixelFormat:atIndex:", (NSUInteger)fmt, (NSUInteger)eff);
    if (gX1EOrigMTKViewSetColorPixelFormatAtIndex) {
        gX1EOrigMTKViewSetColorPixelFormatAtIndex(self, _cmd, eff, idx);
    }
}

static void x1e_xr10_compat_try_hook(void) {
    if (!x1e_xr10_shim_enabled()) return;
    static std::atomic<uint32_t> sLayerDone{0u};
    static std::atomic<uint32_t> sMtkDone{0u};
    if (sLayerDone.load(std::memory_order_acquire) == 0u) {
        Class cls = objc_getClass("CAMetalLayer");
        if (cls && sLayerDone.exchange(1u, std::memory_order_acq_rel) == 0u) {
            Method m = class_getInstanceMethod(cls, @selector(setPixelFormat:));
            if (m) {
                gX1EOrigCAMetalLayerSetPixelFormat =
                    (void (*)(id, SEL, MTLPixelFormat))method_setImplementation(
                        m, (IMP)x1e_swz_CAMetalLayer_setPixelFormat);
            }
        }
    }
    if (sMtkDone.load(std::memory_order_acquire) == 0u) {
        Class cls = objc_getClass("MTKView");
        if (cls && sMtkDone.exchange(1u, std::memory_order_acq_rel) == 0u) {
            Method m1 = class_getInstanceMethod(cls, @selector(setColorPixelFormat:));
            if (m1) {
                gX1EOrigMTKViewSetColorPixelFormat =
                    (void (*)(id, SEL, MTLPixelFormat))method_setImplementation(
                        m1, (IMP)x1e_swz_MTKView_setColorPixelFormat);
            }
            Method m2 = class_getInstanceMethod(cls, @selector(setColorPixelFormat:atIndex:));
            if (m2) {
                gX1EOrigMTKViewSetColorPixelFormatAtIndex =
                    (void (*)(id, SEL, MTLPixelFormat, NSUInteger))method_setImplementation(
                        m2, (IMP)x1e_swz_MTKView_setColorPixelFormatAtIndex);
            }
        }
    }
}

// X1E ca-free-wakeup=1 port for NativeAdrenoMetalV2 (WindowServer only):
// Prevents SkyLight from dropping a full frame (90 Hz -> 45 Hz) when a heavy animation frame
// slightly exceeds the 11.11 ms VBL grid. Controlled by boot-arg ca-free-wakeup=1 and
// droidvm-display-hz= (fallback vsync=, default 90). Killswitch: /Library/GPUBundles/NativeAdrenoMetal.nofreewakeup.
static std::atomic<uint64_t> gX1EFreeWakeUpdateBeganNs{0ULL};
static std::atomic<uint64_t> gX1EFreeWakeLastAskNs{0ULL};
static double gX1EFreeWakeRefreshSec = 1.0 / 90.0;
static double (*gX1EOrigNextWakeupTime)(id, SEL) = nullptr;
static uint64_t (*gX1EOrigBeginExternalUpdate)(id, SEL, void *, uint64_t) = nullptr;

static const char *x1e_find_bootarg_token(const char *args, const char *tok) {
    if (!args || !tok) return nullptr;
    const size_t tlen = strlen(tok);
    const char *p = args;
    while ((p = strstr(p, tok)) != nullptr) {
        const bool leftOk = (p == args) || p[-1] == ' ' || p[-1] == '\\t';
        if (leftOk) return p;
        p += tlen;
    }
    return nullptr;
}

static uint64_t x1e_swz_beginExternalUpdate(id self, SEL _cmd, void *update, uint64_t software) {
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const uint64_t askedNs = gX1EFreeWakeLastAskNs.load(std::memory_order_relaxed);
    const uint64_t startNs = (askedNs != 0ULL && nowNs >= askedNs && (nowNs - askedNs) < 3000000ULL) ? askedNs : nowNs;
    gX1EFreeWakeUpdateBeganNs.store(startNs, std::memory_order_relaxed);
    return gX1EOrigBeginExternalUpdate ? gX1EOrigBeginExternalUpdate(self, _cmd, update, software) : 0ULL;
}

static double x1e_swz_nextWakeupTime(id self, SEL _cmd) {
    const double grid = gX1EOrigNextWakeupTime ? gX1EOrigNextWakeupTime(self, _cmd) : 0.0;
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    gX1EFreeWakeLastAskNs.store(nowNs, std::memory_order_relaxed);
    const uint64_t beganNs = gX1EFreeWakeUpdateBeganNs.load(std::memory_order_relaxed);
    if (grid <= 0.0 || beganNs == 0ULL || nowNs < beganNs) return grid;
    const double now = (double)nowNs * 1e-9;
    const double start = (double)beganNs * 1e-9;
    if (now - start > 1.0) return grid;
    const double refresh = gX1EFreeWakeRefreshSec;
    const double due = start + refresh - 0.0005;
    const double ahead = start + 1.25 * refresh + 0.001;
    if (now < due) return (due < grid) ? due : grid;
    return (now > ahead) ? now : ahead;
}

static void x1e_free_wakeup_install_once(void) {
    static dispatch_once_t sOnce;
    dispatch_once(&sOnce, ^{
        if (!nm_v2_is_window_server_proc()) return;
        if (access("/Library/GPUBundles/NativeAdrenoMetal.nofreewakeup", F_OK) == 0) return;
        char args[1100] = {};
        size_t sz = sizeof(args) - 1u;
        if (sysctlbyname("kern.bootargs", args, &sz, nullptr, 0) != 0) return;
        const char *fw = x1e_find_bootarg_token(args, "ca-free-wakeup=1");
        if (!fw || (fw[16] != '\\0' && fw[16] != ' ' && fw[16] != '\\t')) return;
        unsigned hz = 90u;
        if (const char *at = x1e_find_bootarg_token(args, "droidvm-display-hz=")) {
            const int v = atoi(at + 19);
            if (v >= 30 && v <= 240) hz = (unsigned)v;
        } else if (const char *at2 = x1e_find_bootarg_token(args, "vsync=")) {
            const int v = atoi(at2 + 6);
            if (v >= 30 && v <= 240) hz = (unsigned)v;
        }
        gX1EFreeWakeRefreshSec = 1.0 / (double)hz;
        Class display = objc_getClass("CAWindowServerDisplay");
        SEL wakeSel = sel_registerName("nextWakeupTime");
        SEL beginSel = sel_registerName("beginExternalUpdate:usingSoftwareRenderer:");
        Method wake = display ? class_getInstanceMethod(display, wakeSel) : nullptr;
        Method begin = display ? class_getInstanceMethod(display, beginSel) : nullptr;
        if (!wake || !begin || method_getTypeEncoding(wake)[0] != 'd' || method_getNumberOfArguments(begin) != 4) {
            nm_v2_oslog_err("x1e-free-wakeup: CAWindowServerDisplay lacks expected selectors");
            return;
        }
        gX1EOrigBeginExternalUpdate =
            (uint64_t (*)(id, SEL, void *, uint64_t))method_setImplementation(begin, (IMP)x1e_swz_beginExternalUpdate);
        gX1EOrigNextWakeupTime =
            (double (*)(id, SEL))method_setImplementation(wake, (IMP)x1e_swz_nextWakeupTime);
        nm_v2_oslog_err("x1e-free-wakeup: enabled at %u Hz (%.2f ms)", hz, gX1EFreeWakeRefreshSec * 1e3);
    });
}

static inline BOOL nm_v2_ws_ring0_only_enabled(void) {
    static std::atomic<uint64_t> sLastNs{0ULL};
    static std::atomic<uint32_t> sEn{1u};
    static thread_local uint32_t sTick = 0u;
    if ((sTick++ & 63u) != 0u && sLastNs.load(std::memory_order_relaxed) != 0ULL)
        return sEn.load(std::memory_order_relaxed) != 0u;
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);""")
    marker = "static inline BOOL nm_v2_x1e_pass_ts_take_shot(void) {\n    if (!nm_v2_is_window_server_proc()) return NO;\n    static std::atomic<uint64_t> sLastNs{0ULL};\n    static std::atomic<int> sLastTok{0};\n    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);"
    text = replace_once(text, marker, """static inline BOOL nm_v2_x1e_pass_ts_take_shot(void) {
    if (!nm_v2_is_window_server_proc()) return NO;
    static std::atomic<uint64_t> sLastNs{0ULL};
    static std::atomic<int> sLastTok{0};
    static thread_local uint32_t sTick = 0u;
    if ((sTick++ & 63u) != 0u && sLastNs.load(std::memory_order_relaxed) != 0ULL)
        return NO;
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);""")
    marker = "@implementation NMV2CommandBuffer\n"
    text = replace_once(text, marker, """
@interface X1EVideoLease : NSObject {
@public
    std::vector<IOSurfaceRef> surfaces;
}
@end

@implementation X1EVideoLease
- (void)dealloc {
    for (IOSurfaceRef surface : surfaces) {
        IOSurfaceDecrementUseCount(surface);
        CFRelease(surface);
    }
}
@end

static X1EVideoLease *x1e_video_lease(NSArray *objects) NS_RETURNS_RETAINED {
    static Class const textureClass = [NMV2Texture class];
    static Class const bufferClass = [NMV2Buffer class];
    X1EVideoLease *lease = nil;
    for (__unsafe_unretained id object in objects) {
        IOSurfaceRef surface = nullptr;
        const Class type = object_getClass(object);
        if (type == textureClass) {
            __unsafe_unretained NMV2Texture *texture = (NMV2Texture *)object;
            for (unsigned depth = 0; texture && depth < 8; ++depth) {
                surface = texture->_iosurface;
                if (!surface && texture->_parentBuffer) surface = texture->_parentBuffer->_iosurface;
                if (surface) break;
                texture = texture->_parentTexture;
            }
        } else if (type == bufferClass) {
            surface = ((NMV2Buffer *)object)->_iosurface;
        }
        if (!surface || IOSurfaceGetPlaneCount(surface) < 2) continue;
        if (!lease) lease = [X1EVideoLease new];
        if (!lease) break;
        auto &held = lease->surfaces;
        if (std::find(held.begin(), held.end(), surface) != held.end()) continue;
        held.push_back(surface);
        CFRetain(surface);
        IOSurfaceIncrementUseCount(surface);
    }
    return lease;
}

// 5.37: 异步影子写回登记表。每个尚未完成写回的影子 CB 登记其涉及 IOSurface 的“整面”范围；
// 后续 CB 在提交线程上若触及重叠范围（直接访问 / 影子根 / 影子 present），先等对应写回完成，
// 保持与 5.36 同步路径一致的可见性，并避免写回的 CPU cache scope 反过来等待后续 CB 的 lease。
struct X1EPendingShadowRetire {
    uint64_t id;
    std::vector<NMV2PhysRange> ranges;
};
static std::atomic<uint32_t> gX1EPendingRetireCount{0u};
static NSCondition *x1e_retire_cond(void) {
    static NSCondition *cond = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ cond = [[NSCondition alloc] init]; });
    return cond;
}
static std::vector<X1EPendingShadowRetire> &x1e_retire_list(void) {
    static std::vector<X1EPendingShadowRetire> *list = new std::vector<X1EPendingShadowRetire>();
    return *list;
}
static NMV2PhysRange x1e_whole_surface_range(NMV2IoSurfaceShadowRoot *r) {
    NMV2PhysRange w = r->_physRange;
    const uint64_t rel = w.relOffset;
    uint64_t total = rel + w.byteExtent;
    if (r->_iosurface) {
        const uint64_t alloc = (uint64_t)IOSurfaceGetAllocSize(r->_iosurface);
        if (alloc > total) total = alloc;
    }
    if (w.cpuBaseAddr != 0ULL && w.cpuBaseAddr >= rel) w.cpuBaseAddr -= rel;
    if (w.vmObjectId != 0ULL) {
        if (w.vmObjectOffset >= rel) w.vmObjectOffset -= rel;
        else w.vmObjectId = 0ULL;
    }
    w.relOffset = 0ULL;
    w.byteExtent = total;
    return w;
}
static uint64_t x1e_retire_register(std::vector<NMV2PhysRange> &&ranges) {
    static uint64_t sNextId = 0ULL;
    NSCondition *cond = x1e_retire_cond();
    [cond lock];
    const uint64_t rid = ++sNextId;
    x1e_retire_list().push_back(X1EPendingShadowRetire{rid, std::move(ranges)});
    gX1EPendingRetireCount.fetch_add(1u, std::memory_order_acq_rel);
    [cond unlock];
    return rid;
}
static void x1e_retire_unregister(uint64_t rid) {
    NSCondition *cond = x1e_retire_cond();
    [cond lock];
    auto &list = x1e_retire_list();
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == rid) {
            list.erase(list.begin() + (ptrdiff_t)i);
            gX1EPendingRetireCount.fetch_sub(1u, std::memory_order_acq_rel);
            break;
        }
    }
    [cond broadcast];
    [cond unlock];
}
static void x1e_retire_wait_overlapping(const std::vector<NMV2PhysRange> &mine, BOOL waitAll) {
    if (!waitAll && mine.empty()) return;
    static std::atomic<uint64_t> sWaits{0ULL};
    NSCondition *cond = x1e_retire_cond();
    BOOL waited = NO;
    [cond lock];
    for (;;) {
        BOOL hit = NO;
        for (const X1EPendingShadowRetire &p : x1e_retire_list()) {
            if (waitAll) { hit = YES; break; }
            for (const NMV2PhysRange &a : p.ranges) {
                for (const NMV2PhysRange &b : mine) {
                    if (nm_v2_phys_ranges_may_overlap(a, b)) { hit = YES; break; }
                }
                if (hit) break;
            }
            if (hit) break;
        }
        if (!hit) break;
        waited = YES;
        [cond wait];
    }
    [cond unlock];
    if (waited) sWaits.fetch_add(1ULL, std::memory_order_relaxed);
}

// 5.37: 完成执行器上按 FIFO 等待异步写回；正常情况下写回在 GPU 完成后几毫秒内结束。
// 若 250 ms 内未完成（例如跨队列 CB 的 lease 需要排在本块之后的完成回调才能释放），
// 把本块重新排到执行器队尾让出，保证活性，绝不永久阻塞 rt-completion。
static std::atomic<uint64_t> gX1ERetireYields{0ULL};
static void x1e_complete_after_retire(NMV2DeviceState *st, dispatch_semaphore_t done, dispatch_block_t complete) {
    [st _dispatchCompletion:^{
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 250LL * NSEC_PER_MSEC)) != 0) {
            const uint64_t n = gX1ERetireYields.fetch_add(1ULL, std::memory_order_relaxed) + 1ULL;
            if (n == 1ULL || (n & 63ULL) == 0ULL) {
                nm_v2_diag_logf("x1e async shadow retire: completion yield #%llu", (unsigned long long)n);
            }
            x1e_complete_after_retire(st, done, complete);
            return;
        }
        complete();
    }];
}

""" + marker)
    marker = "        auto collectEntries = [&](NSArray<NMV2ShadowSyncEntry *> *list) {"
    text = replace_once(text, marker, """
        if (protectVideo && _x1eHasMultiPlane && (_hasGpuCommands || _segments.count))
            _x1eVideoLease = x1e_video_lease(_retainedObjects);
""" + marker)
    marker = "    _commitRegState = 1u;\n    [_waitCond unlock];"
    text = replace_once(text, marker, marker + """
    static const bool protectVideo =
        access("/Library/GPUBundles/NativeAdrenoMetal.novideolease", F_OK) != 0;""")
    marker = "        _completing = YES;\n        _gpuEndTime = nowSec;"
    text = replace_once(text, marker, marker + """
        if (!fenceRetired && _x1eVideoLease)
            [_retainedObjects addObject:_x1eVideoLease];""")
    marker = "    // Signal encoded events whether or not the command buffer succeeded"
    text = replace_once(text, marker, "    _x1eVideoLease = nil;\n" + marker)

    # Inline fast-path for WindowServer CBs whose encodeWaitForEvent values are already signaled.
    # Evaluates event readiness BEFORE acquiring _queueCond to preserve strict lock hierarchy.
    marker = "    const BOOL hasDirectShadowOverlap = [cb _hasAnyDirectShadowOverlapForDeviceState:commitSt];\n"
    text = replace_once(text, marker, marker + """
    static const bool allowSatisfiedWaitInline =
        access("/Library/GPUBundles/NativeAdrenoMetal.noinlinewait", F_OK) != 0;
    BOOL cbInlineSafeWaits = NO;
    if (allowSatisfiedWaitInline && preferInline && !hasDirectShadowOverlap &&
        ![self _isOnSubmitQueue]) {
        BOOL hasCpuBlitSeg = NO;
        BOOL hasWaits = NO;
        NMV2_LOCK(cb) {
            hasWaits = cb->_hasEventWaits;
            for (NMV2CmdSegment *seg in cb->_segments) {
                if (seg && seg->_kind == kNMV2SegCpuBlit) {
                    hasCpuBlitSeg = YES;
                    break;
                }
            }
        }
        if (hasWaits && !hasCpuBlitSeg && !nm_v2_cb_has_unsatisfied_event_wait(cb)) {
            cbInlineSafeWaits = YES;
        }
    }
""")
    marker = "            cb->_hasShadowAtCommit = hasShadow;\n"
    text = replace_once(text, marker, marker + """            cb->_x1eInlineSafeWaitsAtCommit = (cbInlineSafeWaits && !hasShadow);
""")
    marker = "                    if (item->_waitFlagAtCommit || item->_hasSegmentsAtCommit || item->_hasShadowAtCommit) {"
    text = replace_once(text, marker, """                    const BOOL blockedByWork =
                        item->_hasShadowAtCommit ||
                        ((item->_waitFlagAtCommit || item->_hasSegmentsAtCommit) && !item->_x1eInlineSafeWaitsAtCommit);
                    if (blockedByWork) {""")

    # 5.37: 提交线程上的重叠守卫（见登记表注释）。只有触及仍在异步写回中的 IOSurface 的 CB 才等待。
    marker = "    // Share one monotonic wait budget across all segments + tail wait of this command buffer.\n"
    text = replace_once(text, marker, """    if (gX1EPendingRetireCount.load(std::memory_order_acquire) != 0u) {
        std::vector<NMV2PhysRange> x1eMine;
        BOOL x1eWaitAll = (tailDeferredUboCopies.count > 0);
        for (const NMV2DirectAccessRecord &d : tailDirectAccesses) x1eMine.push_back(d.range);
        for (NMV2ShadowSyncEntry *e in tailExplicitShadowSyncs) {
            if (e && e->_root) x1eMine.push_back(e->_root->_physRange);
        }
        for (NMV2CmdSegment *seg in segs) {
            if (!seg) continue;
            if (seg->_kind == kNMV2SegCpuBlit || seg->_deferredUboCopies.count > 0) x1eWaitAll = YES;
            for (const NMV2DirectAccessRecord &d : seg->_directAccesses) x1eMine.push_back(d.range);
            for (NMV2ShadowSyncEntry *e in seg->_shadowSyncs) {
                if (e && e->_root) x1eMine.push_back(e->_root->_physRange);
            }
        }
        NMV2_LOCK(self) {
            for (NMV2PendingPresent *p in _presentedDrawables) {
                if (!p || !p->_texture) continue;
                if (p->_texture->_iosurfaceShadowRoot) x1eMine.push_back(p->_texture->_iosurfaceShadowRoot->_physRange);
                if (p->_texture->_plane1ShadowRoot) x1eMine.push_back(p->_texture->_plane1ShadowRoot->_physRange);
            }
        }
        x1e_retire_wait_overlapping(x1eMine, x1eWaitAll);
    }
""" + marker)

    # 5.37: 影子根（非 64B 对齐 IOSurface）CB 的“等 GPU 完成 + 写回 + 释放预约”从串行提交线程挪到
    # 独立串行 retire 队列，提交线程不再阻塞在 nm_v2_wait_fence 上（5.36 采样中 rt-submit 18/83）。
    # 顺序保证：
    #   1) 完成回调仍在此刻按 FIFO 投递到 completion 执行器，回调里先等 retire 信号量，再 _completeWithWaitCode，
    #      所以 present / completedHandler / 事件信号的先后与原来一致，且全部发生在写回之后；
    #   2) 预约（_reserved）与直接访问 lease 一直持有到 retire 完成，后续触及同一影子根的 CB 在
    #      _acquireShadowReservationsForEntries 里等待（原有互斥语义），无关 CB 照常提交；
    #   3) retire 队列只等待 GPU fence 与 _shadowCond，不依赖提交线程或 completion 执行器，无环。
    # 零重启回退开关：/Library/GPUBundles/NativeAdrenoMetal.noasyncshadow
    marker = "    if (needSyncRetire) {\n        int32_t finalRc = commitRc;\n        BOOL allRetired = allSubmittedFencesRetired;\n"
    text = replace_once(text, marker, """    static const bool x1eAsyncShadowRetire =
        access("/Library/GPUBundles/NativeAdrenoMetal.noasyncshadow", F_OK) != 0;
    if (needSyncRetire && x1eAsyncShadowRetire && submittedFence != 0 && st && st->_dev &&
        st->_completionQueue) {
        static dispatch_queue_t sX1EShadowRetireQ = nil;
        static dispatch_once_t sX1EShadowRetireOnce;
        dispatch_once(&sX1EShadowRetireOnce, ^{
            dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(
                DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
            sX1EShadowRetireQ = dispatch_queue_create("org.x1e.NativeAdrenoMetalV2.shadow-retire", attr);
        });
        static std::atomic<uint64_t> sX1EAsyncRetireCount{0ULL};
        const uint64_t asyncN = sX1EAsyncRetireCount.fetch_add(1ULL, std::memory_order_relaxed) + 1ULL;
        if (asyncN == 1ULL || asyncN == 64ULL || (asyncN & 4095ULL) == 0ULL) {
            nm_v2_diag_logf("x1e async shadow retire #%llu fence=%llu resHeld=%d shadowPresent=%d",
                            (unsigned long long)asyncN, (unsigned long long)submittedFence,
                            (int)tailReservationsHeld, (int)hasShadowedPresent);
        }
        dispatch_semaphore_t retireDone = dispatch_semaphore_create(0);
        __block int32_t asyncFinalRc = commitRc;
        __block BOOL asyncAllRetired = allSubmittedFencesRetired;
        const uint64_t asyncFence = submittedFence;
        const uint64_t asyncDeadlineNs = sharedWaitDeadlineNs;
        const uint64_t asyncLeaseId = tailDirectLeaseId;
        const BOOL asyncResHeld = tailReservationsHeld;
        const BOOL asyncAllSegRetired = allSubmittedFencesRetired;
        const int32_t asyncCommitRc = commitRc;
        NSArray<NMV2ShadowSyncEntry *> *asyncTailSyncs = mergedTailShadowSyncs;
        NMV2DeviceState *asyncSt = st;
        std::vector<NMV2PhysRange> retireRanges;
        for (NMV2ShadowSyncEntry *e in mergedTailShadowSyncs) {
            if (e && e->_root) retireRanges.push_back(x1e_whole_surface_range(e->_root));
        }
        NMV2_LOCK(self) {
            for (NMV2PendingPresent *p in _presentedDrawables) {
                if (!p || !p->_texture) continue;
                if (p->_texture->_iosurfaceShadowRoot)
                    retireRanges.push_back(x1e_whole_surface_range(p->_texture->_iosurfaceShadowRoot));
                if (p->_texture->_plane1ShadowRoot)
                    retireRanges.push_back(x1e_whole_surface_range(p->_texture->_plane1ShadowRoot));
            }
        }
        const uint64_t retireId = x1e_retire_register(std::move(retireRanges));
        tailDirectLeaseId = 0ULL;
        tailReservationsHeld = NO;
        dispatch_async(sX1EShadowRetireQ, ^{
            int32_t finalRc = asyncCommitRc;
            BOOL allRetired = asyncAllSegRetired;
            if (asyncSt->_dev) {
                const uint64_t now = nm_v2_uptime_ns();
                const uint64_t left = (now < asyncDeadlineNs) ? (asyncDeadlineNs - now) : 1ULL;
                const int32_t wrc = nm_v2_wait_fence(asyncSt->_dev, asyncFence, left);
                const BOOL tailRetired = (wrc == NM_V2_OK);
                allRetired = (asyncAllSegRetired && tailRetired);
                finalRc = (wrc == NM_V2_ERR_TIMEOUT)
                    ? NM_V2_ERR_TIMEOUT
                    : ((asyncCommitRc != NM_V2_OK) ? asyncCommitRc : wrc);
            } else {
                allRetired = NO;
                finalRc = NM_V2_ERR_BACKEND;
            }
            if (asyncLeaseId != 0ULL) {
                [asyncSt _retireOrDeferDirectLease:asyncLeaseId
                                          waitCode:finalRc
                                      fenceRetired:allRetired
                                             fence:asyncFence];
            }
            if (asyncResHeld && asyncTailSyncs.count > 0) {
                NSError *wbErr = nil;
                const BOOL wbOk = [asyncSt _finalizeShadowEntriesAfterRetire:asyncTailSyncs
                                                                   commitOk:tailCommitOk
                                                               fenceRetired:allRetired
                                                                   outError:&wbErr];
                if (finalRc == NM_V2_OK && tailCommitOk && allRetired && !wbOk) {
                    finalRc = wbErr ? (int32_t)wbErr.code : NM_V2_ERR_BACKEND;
                    if (wbErr) {
                        NMV2_LOCK(self) {
                            if (!_error) _error = wbErr;
                        }
                    }
                }
            }
            NSArray<NMV2IoSurfaceShadowRoot *> *committedWrites = nil;
            uint64_t committedDirectWriteId = 0ULL;
            NMV2_LOCK(self) {
                committedWrites = _committedShadowWriteRoots;
                _committedShadowWriteRoots = nil;
                committedDirectWriteId = _committedDirectWriteId;
                _committedDirectWriteId = 0ULL;
            }
            if (committedWrites.count > 0 || committedDirectWriteId != 0ULL) {
                [asyncSt _finishCommittedShadowWrites:committedWrites
                               committedDirectWriteId:committedDirectWriteId];
            }
            asyncFinalRc = finalRc;
            asyncAllRetired = allRetired;
            x1e_retire_unregister(retireId);
            dispatch_semaphore_signal(retireDone);
        });
        x1e_complete_after_retire(st, retireDone, ^{
            [self _completeWithWaitCode:asyncFinalRc
                           fenceRetired:asyncAllRetired
                            deviceState:asyncSt
                        tailShadowSyncs:nil
                   tailReservationsHeld:NO
                           tailCommitOk:tailCommitOk
                      tailDirectLeaseId:0ULL];
        });
    } else if (needSyncRetire) {
        int32_t finalRc = commitRc;
        BOOL allRetired = allSubmittedFencesRetired;
""")
    mtlb_hdr_marker = '#define NM_V2_HAS_AIR_COMPILER 1\n#include "../../cpp/air-to-nir/include/air_to_nir/air_to_nir_cabi.h"'
    text = replace_once(text, mtlb_hdr_marker, mtlb_hdr_marker + """
#if __has_include(<air_to_nir/mtlb_parser.hpp>)
#include <air_to_nir/mtlb_parser.hpp>
#define NM_V2_HAS_MTLB_PARSER 1
#elif __has_include("../../cpp/air-to-nir/include/air_to_nir/mtlb_parser.hpp")
#include "../../cpp/air-to-nir/include/air_to_nir/mtlb_parser.hpp"
#define NM_V2_HAS_MTLB_PARSER 1
#else
#define NM_V2_HAS_MTLB_PARSER 0
#endif""")
    mtlb_marker = """    NmAirFunctionDesc *funcs = nullptr;
    uint32_t count = 0;
    const NmAirStatus st = nm_air_metallib_list_functions(
        (const uint8_t *)compactData.bytes, compactData.length, 0, &funcs, &count);
    if (st != NM_AIR_OK || !funcs || count == 0) {
        if (funcs) nm_air_metallib_free_functions(funcs);
        if (error) {
            *error = nm_make_error(NM_V2_ERR_UNSUPPORTED,
                                   [NSString stringWithFormat:@"nm_air_metallib_list_functions failed (status=%d)", (int)st]);
        }
        return nil;
    }
    NMV2Library *lib = [[NMV2Library alloc] init];
    lib->_device = (id<MTLDevice>)self;
    lib->_metallibData = compactData;
    lib->_functions = [[NSMutableDictionary alloc] initWithCapacity:count];
    for (uint32_t i = 0; i < count; ++i) {
        NSString *fnName = [NSString stringWithUTF8String:funcs[i].name];
        if (!fnName || fnName.length == 0) continue;
        NMV2Function *fn = [[NMV2Function alloc] init];
        fn->_device = (id<MTLDevice>)self;
        fn->_name = fnName;
        fn->_metallibData = lib->_metallibData;
        switch (funcs[i].stage) {
            case NM_AIR_STAGE_VERTEX:   fn->_functionType = MTLFunctionTypeVertex; break;
            case NM_AIR_STAGE_FRAGMENT: fn->_functionType = MTLFunctionTypeFragment; break;
            case NM_AIR_STAGE_COMPUTE:  fn->_functionType = MTLFunctionTypeKernel; break;
            default:                    fn->_functionType = MTLFunctionTypeVisible; break;
        }
        memcpy(fn->_bitCodeHash, funcs[i].sha256, 32);
        lib->_functions[fnName] = fn;
    }
    nm_air_metallib_free_functions(funcs);
    if (lib->_functions.count == 0) {
        if (error) *error = nm_make_error(NM_V2_ERR_UNSUPPORTED, @"metallib contained zero valid functions");
        return nil;
    }
    return lib;"""
    text = replace_once(text, mtlb_marker, """#if NM_V2_HAS_MTLB_PARSER
    // Parse MTLB directly via nm::air::parse_mtlb to preserve untruncated std::string function
    // names (NmAirFunctionDesc::name is char[256], which truncates CoreImage HDR tone-map
    // stitched kernel names >255 chars and causes newFunctionWithName: -> nil).
    nm::air::MtlbArchive arc;
    std::string mtlbErr;
    if (!nm::air::parse_mtlb((const uint8_t *)compactData.bytes, compactData.length, false, arc, mtlbErr)) {
        if (error) {
            *error = nm_make_error(NM_V2_ERR_UNSUPPORTED,
                                   [NSString stringWithFormat:@"nm::air::parse_mtlb failed: %s", mtlbErr.c_str()]);
        }
        return nil;
    }
    NMV2Library *lib = [[NMV2Library alloc] init];
    lib->_device = (id<MTLDevice>)self;
    lib->_metallibData = compactData;
    lib->_functions = [[NSMutableDictionary alloc] initWithCapacity:arc.functions.size()];
    for (const auto &entry : arc.functions) {
        if (entry.name.empty()) continue;
        NSString *fnName = [[NSString alloc] initWithBytes:entry.name.data()
                                                    length:entry.name.size()
                                                  encoding:NSUTF8StringEncoding];
        if (!fnName || fnName.length == 0) continue;
        NMV2Function *fn = [[NMV2Function alloc] init];
        fn->_device = (id<MTLDevice>)self;
        fn->_name = fnName;
        fn->_metallibData = lib->_metallibData;
        switch (entry.type) {
            case NM_AIR_STAGE_VERTEX:   fn->_functionType = MTLFunctionTypeVertex; break;
            case NM_AIR_STAGE_FRAGMENT: fn->_functionType = MTLFunctionTypeFragment; break;
            case NM_AIR_STAGE_COMPUTE:  fn->_functionType = MTLFunctionTypeKernel; break;
            default:                    fn->_functionType = MTLFunctionTypeVisible; break;
        }
        memcpy(fn->_bitCodeHash, entry.sha256, 32);
        lib->_functions[fnName] = fn;
    }
    return lib;
#else
    NmAirFunctionDesc *funcs = nullptr;
    uint32_t count = 0;
    const NmAirStatus st = nm_air_metallib_list_functions(
        (const uint8_t *)compactData.bytes, compactData.length, 0, &funcs, &count);
    if (st != NM_AIR_OK || (count > 0 && !funcs)) {
        if (funcs) nm_air_metallib_free_functions(funcs);
        if (error) {
            *error = nm_make_error(NM_V2_ERR_UNSUPPORTED,
                                   [NSString stringWithFormat:@"nm_air_metallib_list_functions failed (status=%d)", (int)st]);
        }
        return nil;
    }
    NMV2Library *lib = [[NMV2Library alloc] init];
    lib->_device = (id<MTLDevice>)self;
    lib->_metallibData = compactData;
    lib->_functions = [[NSMutableDictionary alloc] initWithCapacity:count];
    for (uint32_t i = 0; i < count; ++i) {
        NSString *fnName = [NSString stringWithUTF8String:funcs[i].name];
        if (!fnName || fnName.length == 0) continue;
        NMV2Function *fn = [[NMV2Function alloc] init];
        fn->_device = (id<MTLDevice>)self;
        fn->_name = fnName;
        fn->_metallibData = lib->_metallibData;
        switch (funcs[i].stage) {
            case NM_AIR_STAGE_VERTEX:   fn->_functionType = MTLFunctionTypeVertex; break;
            case NM_AIR_STAGE_FRAGMENT: fn->_functionType = MTLFunctionTypeFragment; break;
            case NM_AIR_STAGE_COMPUTE:  fn->_functionType = MTLFunctionTypeKernel; break;
            default:                    fn->_functionType = MTLFunctionTypeVisible; break;
        }
        memcpy(fn->_bitCodeHash, funcs[i].sha256, 32);
        lib->_functions[fnName] = fn;
    }
    if (funcs) nm_air_metallib_free_functions(funcs);
    return lib;
#endif""")
    old_bga = """    if (surfFourCC == 0x26424741u /* '&BGA' */ && planeCount == 1 && plane == 0 && bpr >= 16u && (bpr % 16u) == 0u &&
        (rawMtlFmt == (uint64_t)MTLPixelFormatBGRA8Unorm || rawMtlFmt == (uint64_t)MTLPixelFormatBGRA8Unorm_sRGB)) {
        const size_t pw = IOSurfaceGetWidth(iosurface);
        const size_t linear = bpr / 16u;
        const uint64_t planeRel0 = (planeBase && surfBase && (uintptr_t)planeBase >= (uintptr_t)surfBase)
            ? (uint64_t)((uintptr_t)planeBase - (uintptr_t)surfBase) : UINT64_MAX;
        if (pw > 0 && linear >= pw * 4u && linear < ((pw + 15u) & ~(size_t)15u) * 4u + 64u && planeRel0 < (uint64_t)allocSize &&
            (uint64_t)linear * (uint64_t)planeHeight <= (uint64_t)allocSize - planeRel0) {
            bpr = linear;
        }
    }"""
    new_bga = """    if (planeCount == 1 && plane == 0 && bpr >= 16u && (bpr % 16u) == 0u) {
        size_t agxLosslessBpp = 0u;
        if (surfFourCC == 0x26424741u /* '&BGA' */ &&
            (rawMtlFmt == (uint64_t)MTLPixelFormatBGRA8Unorm || rawMtlFmt == (uint64_t)MTLPixelFormatBGRA8Unorm_sRGB)) {
            agxLosslessBpp = 4u;
        } else if (surfFourCC == 0x26526841u /* '&RhA' */ &&
                   rawMtlFmt == (uint64_t)MTLPixelFormatRGBA16Float) {
            agxLosslessBpp = 8u;
        } else if (surfFourCC == 0x266c3172u /* '&l1r' */ &&
                   rawMtlFmt == (uint64_t)MTLPixelFormatBGR10A2Unorm) {
            agxLosslessBpp = 4u;
        }
        if (agxLosslessBpp != 0u) {
            const size_t pw = IOSurfaceGetWidth(iosurface);
            const size_t linear = bpr / 16u;
            const uint64_t planeRel0 = (planeBase && surfBase && (uintptr_t)planeBase >= (uintptr_t)surfBase)
                ? (uint64_t)((uintptr_t)planeBase - (uintptr_t)surfBase) : UINT64_MAX;
            if (pw > 0 && linear >= pw * agxLosslessBpp &&
                linear < ((pw + 15u) & ~(size_t)15u) * agxLosslessBpp + 64u &&
                planeRel0 < (uint64_t)allocSize &&
                (uint64_t)linear * (uint64_t)planeHeight <= (uint64_t)allocSize - planeRel0) {
                bpr = linear;
            }
        }
    }"""
    text = replace_once(text, old_bga, new_bga)
    # Relax G4e Sidecar UBWC 4.0 scanout FourCC check: macOS 27.3 WindowServer main 2944x1840
    # scanout IOSurface uses '&BGA' (0x26424741) in addition to 'BGRA' (0x42475241).
    old_ubwc_fourcc = """            IOSurfaceGetWidth(iosurface) == 2944u && IOSurfaceGetHeight(iosurface) == 1840u &&
            surfFourCC == 0x42475241u /* 'BGRA' */ &&
            (fmt == NM_FMT_BGRA8_UNORM || fmt == NM_FMT_BGRA8_UNORM_SRGB)) {"""
    new_ubwc_fourcc = """            IOSurfaceGetWidth(iosurface) == 2944u && IOSurfaceGetHeight(iosurface) == 1840u &&
            (surfFourCC == 0x42475241u /* 'BGRA' */ || surfFourCC == 0x26424741u /* '&BGA' */) &&
            (fmt == NM_FMT_BGRA8_UNORM || fmt == NM_FMT_BGRA8_UNORM_SRGB)) {"""
    text = replace_once(text, old_ubwc_fourcc, new_ubwc_fourcc)
    # 64x thread_local throttle for x1e_ws_async_commit check to avoid per-commit clock_gettime traps.
    old_ws_async_clk = """            static std::atomic<uint64_t> sWsAsyncLastCheckNs{0ULL};
            static std::atomic<uint32_t> sWsAsyncMode{0u};
            const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            const uint64_t lastNs = sWsAsyncLastCheckNs.load(std::memory_order_relaxed);
            if (lastNs == 0ULL || (nowNs - lastNs) >= 2000000000ULL) {"""
    new_ws_async_clk = """            static std::atomic<uint64_t> sWsAsyncLastCheckNs{0ULL};
            static std::atomic<uint32_t> sWsAsyncMode{0u};
            static thread_local uint32_t sWsAsyncTick = 0u;
            const uint64_t lastNs = sWsAsyncLastCheckNs.load(std::memory_order_relaxed);
            const uint64_t nowNs = (lastNs == 0ULL || (sWsAsyncTick++ & 63u) == 0u)
                ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : lastNs;
            if (lastNs == 0ULL || (nowNs - lastNs) >= 2000000000ULL) {"""
    text = replace_once(text, old_ws_async_clk, new_ws_async_clk)
    old_desc_fmt = "    const uint16_t fmt = nm_v2_map_mtl_pixel_format((uint64_t)desc.pixelFormat);"
    new_desc_fmt = "    const uint16_t fmt = nm_v2_map_mtl_pixel_format((uint64_t)x1e_xr10_remap_pixel_format(desc.pixelFormat));"
    if text.count(old_desc_fmt) < 1:
        raise ValueError("Metal 源码版本不匹配，未找到 desc.pixelFormat 映射位置")
    text = text.replace(old_desc_fmt, new_desc_fmt)
    marker = "        const uint16_t mapped = nm_v2_map_mtl_pixel_format((uint64_t)ca.pixelFormat);"
    text = replace_once(text, marker, "        const uint16_t mapped = nm_v2_map_mtl_pixel_format((uint64_t)x1e_xr10_remap_pixel_format(ca.pixelFormat));")
    marker = "- (id<MTLCommandQueue>)newCommandQueue {\n    NMV2DeviceState *st = nm_v2_state(self);"
    text = replace_once(text, marker, "- (id<MTLCommandQueue>)newCommandQueue {\n    x1e_xr10_compat_try_hook();\n    NMV2DeviceState *st = nm_v2_state(self);")
    dev_marker = "@implementation NativeAdrenoMetalDevice\n\n- (instancetype)initWithAcceleratorPort:(io_service_t)port {"
    text = replace_once(text, dev_marker, """#include "X1ENpuOffload.hpp"
static bool nm_v2_x1e_cmdbuf_clean(id cmdBuf) {
    if (!cmdBuf || ![cmdBuf isKindOfClass:[NMV2CommandBuffer class]]) return false;
    return !((NMV2CommandBuffer *)cmdBuf)->_hasGpuCommands;
}

@implementation NativeAdrenoMetalDevice

- (instancetype)initWithAcceleratorPort:(io_service_t)port {
    x1e_xr10_compat_try_hook();
    x1e_free_wakeup_install_once();
    x1e_metal_npu::x1e_npu_offload_install_once(nm_v2_x1e_cmdbuf_clean);""")
    output.write_text(text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.source, args.output)
