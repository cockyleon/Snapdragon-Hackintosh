// SPDX-License-Identifier: APSL-2.0
// Bare-metal X1E80100 persistent EAN adaptation of xnulinux's XnuEAN (APSL-2.0).
// Provides an AppleNVMeEAN backing store for AppleVirtualPlatformXART persisted in
// two CRC-32-protected 256 KiB A/B slots inside the unused tail of the iSC partition
// via X1ENVMeBlock, and publishes AppleVirtualPlatformSealedRegisters after AppleKeyStore
// starts so AppleVPKeyStore / AppleVPCredentialManager retain keys across reboots.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <kern/thread.h>
#include <libkern/OSByteOrder.h>
#include <mach/kmod.h>
#include <ptrauth.h>
#include <sys/sysctl.h>

#include "X1EEanStore.h"

extern "C" uint64_t xnuKvtophys(vm_offset_t va) __asm("_kvtophys");
extern "C" void xnuPhysWriteWord(uint64_t paddr, unsigned int data) __asm("_ml_phys_write_word_64");
extern "C" void xnuInvalidateIcache(vm_offset_t va, size_t length) __asm("_InvalidatePoU_IcacheRegion");

extern "C" void appleEanGetSize(void) __asm("__ZN12AppleNVMeEAN10eanGetSizeEj");
extern "C" void appleEanRead(void) __asm("__ZN12AppleNVMeEAN7eanReadEjPvj");
extern "C" void appleEanWrite(void) __asm("__ZN12AppleNVMeEAN8eanWriteEjPvj");
extern "C" void appleEanSwap(void) __asm("__ZN12AppleNVMeEAN7eanSwapEjj");
extern "C" void appleSealedRegisterUpdate(void) __asm("__ZN35AppleVirtualPlatformSealedRegisters20sealedRegisterUpdateEPKhyS1_m");

namespace {
struct Entry { uint32_t key, length; uint8_t *data; };
Entry gEntries[kX1EEanMaxEntries];
IOLock *gLock = nullptr;
IOLock *gPersistLock = nullptr;

X1ENvmeEanOps gNvmeOps = {};
uint8_t *gStageBuf = nullptr;
uint64_t gSeq = 0;
uint32_t gLoadedEntries = 0;
int gLoadedSlot = -1;
uint32_t gPersistWrites = 0;
uint32_t gPersistFails = 0;
uint32_t gReadCalls = 0;
uint32_t gWriteCalls = 0;
bool gSysctlRegistered = false;

Entry *find(uint32_t key)
{
    for (auto &e : gEntries)
        if (e.data && e.key == key)
            return &e;
    return nullptr;
}

uint32_t countEntriesLocked()
{
    uint32_t n = 0;
    for (const auto &e : gEntries)
        if (e.data)
            ++n;
    return n;
}

void persistCurrentState()
{
    if (!gPersistLock || !gStageBuf || !gNvmeOps.writable || !gNvmeOps.write_slot)
        return;

    IOLockLock(gPersistLock);

    uint64_t nextSeq = 0;
    uint32_t count = 0;
    uint32_t payloadBytes = 0;
    bool encoded = false;

    IOLockLock(gLock);
    X1EEanEntryView views[kX1EEanMaxEntries];
    for (const auto &e : gEntries) {
        if (e.data && count < kX1EEanMaxEntries) {
            views[count].key = e.key;
            views[count].length = e.length;
            views[count].data = e.data;
            ++count;
        }
    }
    nextSeq = gSeq + 1;
    encoded = x1e_ean_store::encode_slot(gStageBuf, kX1EEanSlotBytes, nextSeq, views, count, &payloadBytes);
    if (encoded)
        gSeq = nextSeq;
    IOLockUnlock(gLock);

    if (!encoded) {
        ++gPersistFails;
        IOLog("[x1e-ean] persist encode failed (count=%u, >%u B)\n", count, kX1EEanPayloadCap);
        IOLockUnlock(gPersistLock);
        return;
    }

    const uint32_t slot = x1e_ean_store::slot_index_for_seq(nextSeq);
    const int rc = gNvmeOps.write_slot(gNvmeOps.ctx, slot, gStageBuf, kX1EEanSlotBytes);
    if (rc == 0) {
        ++gPersistWrites;
    } else {
        ++gPersistFails;
        IOLog("[x1e-ean] persist write slot=%u seq=%llu failed rc=%d\n", slot, nextSeq, rc);
    }

    IOLockUnlock(gPersistLock);
}

void loadPersistedState()
{
    if (!gNvmeOps.read_slot)
        return;

    uint8_t *slot0 = static_cast<uint8_t *>(IOMallocData(kX1EEanSlotBytes));
    uint8_t *slot1 = static_cast<uint8_t *>(IOMallocData(kX1EEanSlotBytes));
    if (!slot0 || !slot1) {
        if (slot0) IOFreeData(slot0, kX1EEanSlotBytes);
        if (slot1) IOFreeData(slot1, kX1EEanSlotBytes);
        IOLog("[x1e-ean] persist load skipped (no memory)\n");
        return;
    }

    const int rc0 = gNvmeOps.read_slot(gNvmeOps.ctx, 0, slot0, kX1EEanSlotBytes);
    const int rc1 = gNvmeOps.read_slot(gNvmeOps.ctx, 1, slot1, kX1EEanSlotBytes);
    X1EEanDecodedHeader bestHdr = {};
    const int best = x1e_ean_store::select_best_slot(rc0 == 0 ? slot0 : nullptr,
                                                     rc1 == 0 ? slot1 : nullptr,
                                                     &bestHdr);
    if (best < 0) {
        IOLog("[x1e-ean] NVMe A/B store empty/clean (rc0=%d rc1=%d rw=%d)\n", rc0, rc1, gNvmeOps.writable ? 1 : 0);
        IOFreeData(slot0, kX1EEanSlotBytes);
        IOFreeData(slot1, kX1EEanSlotBytes);
        return;
    }

    const uint8_t *src = (best == 0) ? slot0 : slot1;
    uint32_t loaded = 0;
    IOLockLock(gLock);
    bool ok = x1e_ean_store::iterate_slot_entries(src, kX1EEanSlotBytes, [&](uint32_t key, const uint8_t *data, uint32_t length) {
        if (loaded >= kX1EEanMaxEntries)
            return false;
        uint8_t *copy = static_cast<uint8_t *>(IOMallocData(length ? length : 1));
        if (!copy)
            return false;
        if (length)
            memcpy(copy, data, length);
        gEntries[loaded].key = key;
        gEntries[loaded].length = length;
        gEntries[loaded].data = copy;
        ++loaded;
        return true;
    });
    if (ok) {
        gSeq = bestHdr.seq;
        gLoadedEntries = loaded;
        gLoadedSlot = best;
    } else {
        for (auto &e : gEntries) {
            if (e.data) {
                IOFreeData(e.data, e.length ? e.length : 1);
                e.data = nullptr;
                e.key = 0;
                e.length = 0;
            }
        }
        loaded = 0;
    }
    IOLockUnlock(gLock);

    IOFreeData(slot0, kX1EEanSlotBytes);
    IOFreeData(slot1, kX1EEanSlotBytes);
    IOLog("[x1e-ean] loaded %u persisted entries (%u B, seq=%llu, slot=%d, rw=%d)\n",
          loaded, bestHdr.payload_bytes, bestHdr.seq, best, gNvmeOps.writable ? 1 : 0);
}

int x1eEanStatusSysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    char buf[192];
    IOLockLock(gLock);
    const uint32_t curEntries = countEntriesLocked();
    const uint64_t seq = gSeq;
    IOLockUnlock(gLock);
    snprintf(buf, sizeof(buf),
             "rw=%d loaded=%u slot=%d entries=%u seq=%llu reads=%u writes=%u persisted=%u fails=%u",
             gNvmeOps.writable ? 1 : 0, gLoadedEntries, gLoadedSlot, curEntries,
             (unsigned long long)seq, gReadCalls, gWriteCalls, gPersistWrites, gPersistFails);
    return sysctl_handle_string(oidp, buf, sizeof(buf), req);
}
} // namespace

// SYSCTL_OID_MANUAL sets CTLFLAG_OID2 (required on ARM64; omitting it panics in
// sysctl_register_oid with "Old style sysctl without a version number isn't supported")
// without CTLFLAG_PERMANENT (which panics after startup lockdown).
SYSCTL_OID_MANUAL(_debug, OID_AUTO, x1e_ean_status,
                  CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
                  nullptr, 0, x1eEanStatusSysctl, "A",
                  "X1E persistent AppleNVMeEAN backing store status");

extern "C" uint32_t x1e_ean_get_size(void *, uint32_t key)
{
    IOLockLock(gLock);
    Entry *e = find(key);
    uint32_t size = e ? e->length : 0;
    IOLockUnlock(gLock);
    return size;
}

extern "C" IOReturn x1e_ean_read(void *, uint32_t key, void *buffer, uint32_t length)
{
    IOLockLock(gLock);
    ++gReadCalls;
    Entry *e = find(key);
    IOReturn result = kIOReturnNotFound;
    if (e && buffer) {
        memcpy(buffer, e->data, length < e->length ? length : e->length);
        result = kIOReturnSuccess;
    }
    IOLockUnlock(gLock);
    return result;
}

extern "C" IOReturn x1e_ean_write(void *, uint32_t key, void *buffer, uint32_t length)
{
    if (length > kX1EEanMaxBlob || (length && !buffer))
        return kIOReturnBadArgument;
    uint8_t *copy = (uint8_t *)IOMallocData(length ? length : 1);
    if (!copy)
        return kIOReturnNoMemory;
    if (length)
        memcpy(copy, buffer, length);
    IOLockLock(gLock);
    ++gWriteCalls;
    Entry *e = find(key);
    if (!e)
        for (auto &slot : gEntries)
            if (!slot.data) {
                e = &slot;
                break;
            }
    IOReturn result = kIOReturnNoSpace;
    if (e) {
        if (e->data)
            IOFreeData(e->data, e->length ? e->length : 1);
        e->key = key;
        e->length = length;
        e->data = copy;
        copy = nullptr;
        result = kIOReturnSuccess;
    }
    IOLockUnlock(gLock);
    if (copy)
        IOFreeData(copy, length ? length : 1);
    if (result == kIOReturnSuccess)
        persistCurrentState();
    return result;
}

extern "C" IOReturn x1e_ean_swap(void *, uint32_t a, uint32_t b)
{
    IOLockLock(gLock);
    Entry *ea = find(a), *eb = find(b);
    const bool changed = (ea != nullptr) || (eb != nullptr);
    if (ea)
        ea->key = b;
    if (eb)
        eb->key = a;
    IOLockUnlock(gLock);
    if (changed)
        persistCurrentState();
    return kIOReturnSuccess;
}

extern "C" uint32_t x1e_sealed_register_update(void *, const uint8_t *, uint64_t, const uint8_t *, size_t length)
{
    return length <= 512;
}

class X1EEAN : public IOService {
    OSDeclareDefaultStructors(X1EEAN)
    IOService *fEan = nullptr, *fSealed = nullptr;
    static bool redirect(void (*from)(void), const void *to, const char *what);
    static void publishSealedRegisters(void *self, wait_result_t);

public:
    bool start(IOService *provider) override;
};

OSDefineMetaClassAndStructors(X1EEAN, IOService)

bool X1EEAN::redirect(void (*from)(void), const void *to, const char *what)
{
    uintptr_t src = (uintptr_t)ptrauth_strip((void *)from, ptrauth_key_function_pointer);
    uintptr_t dst = (uintptr_t)ptrauth_strip((void *)to, ptrauth_key_function_pointer);
    intptr_t delta = (intptr_t)(dst - src);
    if (delta & 3 || delta >= (1 << 27) || delta < -(1 << 27)) {
        IOLog("[x1e-ean] %s out of branch range (%p -> %p)\n", what, (void *)src, (void *)dst);
        return false;
    }
    uint64_t pa = xnuKvtophys(src);
    if (!pa)
        return false;
    xnuPhysWriteWord(pa, 0x14000000u | (((uint32_t)(delta >> 2)) & 0x03ffffffu));
    xnuInvalidateIcache(src, 4);
    return true;
}

bool X1EEAN::start(IOService *provider)
{
    if (!IOService::start(provider))
        return false;
    gLock = IOLockAlloc();
    gPersistLock = IOLockAlloc();
    gStageBuf = static_cast<uint8_t *>(IOMallocData(kX1EEanSlotBytes));
    if (!gLock || !gPersistLock || !gStageBuf)
        return false;
    if (!redirect(appleEanGetSize, (const void *)&x1e_ean_get_size, "eanGetSize") ||
        !redirect(appleEanRead, (const void *)&x1e_ean_read, "eanRead") ||
        !redirect(appleEanWrite, (const void *)&x1e_ean_write, "eanWrite") ||
        !redirect(appleEanSwap, (const void *)&x1e_ean_swap, "eanSwap"))
        return false;

    // Attach to X1ENVMeBlock's raw A/B EAN slots (published before IOBSD) and restore
    // any persisted AppleVirtualPlatformXART blobs BEFORE exposing AppleNVMeEAN.
    if (OSObject *res = provider ? provider->copyProperty("X1ENVMeRaw") : nullptr) {
        if (IOService *nvme = OSDynamicCast(IOService, res)) {
            if (const OSSymbol *fn = OSSymbol::withCString(kX1ENvmeEanIoFunction)) {
                X1ENvmeEanOps ops = {};
                if (nvme->callPlatformFunction(fn, false, &ops, nullptr, nullptr, nullptr) == kIOReturnSuccess &&
                    ops.read_slot != nullptr) {
                    gNvmeOps = ops;
                    loadPersistedState();
                }
                fn->release();
            }
        }
        res->release();
    } else {
        IOLog("[x1e-ean] X1ENVMeRaw unavailable; falling back to volatile in-memory EAN\n");
    }

    OSObject *object = OSMetaClass::allocClassWithName("AppleNVMeEAN");
    fEan = OSDynamicCast(IOService, object);
    if (!fEan || !fEan->init(nullptr) || !fEan->attach(this)) {
        IOLog("[x1e-ean] cannot make AppleNVMeEAN (%p)\n", object);
        OSSafeReleaseNULL(object);
        fEan = nullptr;
        return false;
    }
    fEan->registerService();

    if (redirect(appleSealedRegisterUpdate, (const void *)&x1e_sealed_register_update, "sealedRegisterUpdate")) {
        thread_t thread;
        retain();
        if (kernel_thread_start(&X1EEAN::publishSealedRegisters, this, &thread) == KERN_SUCCESS)
            thread_deallocate(thread);
        else
            release();
    }
    registerService();
    IOLog("[x1e-ean] AppleNVMeEAN registered (%s, loaded=%u)\n",
          gNvmeOps.writable ? "NVMe A/B persistent" : "in-memory fallback", gLoadedEntries);
    return true;
}

void X1EEAN::publishSealedRegisters(void *arg, wait_result_t)
{
    X1EEAN *self = (X1EEAN *)arg;
    OSDictionary *match = IOService::serviceMatching("AppleKeyStore");
    IOService *aks = match ? IOService::waitForMatchingService(match) : nullptr;
    OSSafeReleaseNULL(match);
    OSSafeReleaseNULL(aks);
    if (!gSysctlRegistered) {
        sysctl_register_oid(&sysctl__debug_x1e_ean_status);
        gSysctlRegistered = true;
    }
    OSObject *sealed = OSMetaClass::allocClassWithName("AppleVirtualPlatformSealedRegisters");
    self->fSealed = OSDynamicCast(IOService, sealed);
    if (self->fSealed && self->fSealed->init(nullptr) && self->fSealed->attach(self)) {
        self->fSealed->registerService();
        IOLog("[x1e-ean] AppleVirtualPlatformSealedRegisters registered (after AppleKeyStore)\n");
    } else {
        IOLog("[x1e-ean] cannot make AppleVirtualPlatformSealedRegisters (%p)\n", sealed);
        OSSafeReleaseNULL(sealed);
        self->fSealed = nullptr;
    }
    self->release();
    thread_terminate(current_thread());
}

extern "C" {
kern_return_t x1e_ean_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
kern_return_t x1e_ean_stop(kmod_info_t *, void *) { return KERN_SUCCESS; }
}
