// Clean-room software IOAESAccelerator kext for Snapdragon X Elite (X1E80100)
// Satisfies AppleImage4, AppleVirtualPlatformXART, and FairPlayIOKit IOAESAccelerator
// dependencies on macOS 27 (AES-CBC, AES-ECB, AES-CTR, plus deterministic UID/GID/nonce
// key selectors) using XNU's standard libkern AES routines.

#include "IOAESAcceleratorABI.h"

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <libkern/crypto/aes.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wextern-c-compat"
#include <libkern/crypto/crypto_internal.h>
#pragma clang diagnostic pop
#include <mach/kmod.h>
#include <sys/sysctl.h>

namespace {

constexpr unsigned kImage4NonceSelector = 2212;
constexpr size_t kChunkBytes = 4096;
// Match AppleS8000AESAccelerator::getSupportedOptions() base capability mask:
// bit 0 (basic), bit 2 (CTR op 4/5), bit 3 (selectors 4000..4004), bit 4 (selectors 3100..3101).
// Bit 1 (performImmediateAES) stays clear.
constexpr unsigned kX1ESupportedOptions = 0x1du;

uint64_t gAesCalls = 0;
uint64_t gAesCbcCalls = 0;
uint64_t gAesEcbCalls = 0;
uint64_t gAesCtrCalls = 0;
uint64_t gAesHwKeyCalls = 0;
uint64_t gAesSwKeyCalls = 0;
uint64_t gAesErrors = 0;
uint32_t gAesLastOp = 0;
uint32_t gAesLastSel = 0;
uint32_t gAesLastBits = 0;
int32_t gAesLastErr = 0;
bool gAesSysctlRegistered = false;

int x1eAesStatusSysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req) {
    char buf[224];
    snprintf(buf, sizeof(buf),
             "calls=%llu cbc=%llu ecb=%llu ctr=%llu hw=%llu sw=%llu errs=%llu last_op=%u last_sel=%u last_bits=%u last_err=0x%x",
             (unsigned long long)__atomic_load_n(&gAesCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesCbcCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesEcbCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesCtrCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesHwKeyCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesSwKeyCalls, __ATOMIC_RELAXED),
             (unsigned long long)__atomic_load_n(&gAesErrors, __ATOMIC_RELAXED),
             (unsigned)__atomic_load_n(&gAesLastOp, __ATOMIC_RELAXED),
             (unsigned)__atomic_load_n(&gAesLastSel, __ATOMIC_RELAXED),
             (unsigned)__atomic_load_n(&gAesLastBits, __ATOMIC_RELAXED),
             (unsigned)__atomic_load_n(&gAesLastErr, __ATOMIC_RELAXED));
    return sysctl_handle_string(oidp, buf, sizeof(buf), req);
}

void secureZero(void *ptr, size_t len) {
    volatile uint8_t *p = static_cast<volatile uint8_t *>(ptr);
    while (len--) {
        *p++ = 0;
    }
}

bool fillSyntheticDeviceKey(const IOAESKeyData *req, uint32_t sel, IOAESKeyData *synthetic) {
    if (sel == 0) {
        return false;
    }
    synthetic->bits = (req->bits == 128 || req->bits == 192 || req->bits == 256) ? req->bits : 256;
    synthetic->selector = 0;
    for (size_t i = 0; i < sizeof(synthetic->bytes); ++i) {
        synthetic->bytes[i] = static_cast<uint8_t>(
            0xA5u ^ (i * 0x3Du) ^ ((sel >> ((i & 3u) * 8u)) & 0xFFu) ^ ((i & 1u) ? 0x08u : 0xA4u));
    }
    return true;
}

void incrementCtr128(uint8_t ctr[16]) {
    for (int i = 15; i >= 0; --i) {
        if (++ctr[i] != 0) {
            break;
        }
    }
}

int runAesChunk(const uint8_t *inBuf, uint8_t *outBuf, size_t len,
                uint8_t ivState[16], const IOAESKeyData &key, IOAESOperation op) {
    int rc = 0;

    if (op == kX1EAESEncrypt || op == kX1EAESDecrypt) {
        uint8_t nextChain[16];
        if (op == kX1EAESDecrypt) {
            memcpy(nextChain, inBuf + len - 16, 16);
            aes_decrypt_ctx decCtx;
            rc = aes_decrypt_key(key.bytes, static_cast<int>(key.bits / 8), &decCtx);
            if (rc == 0) {
                rc = aes_decrypt_cbc(inBuf, ivState, static_cast<unsigned int>(len / 16), outBuf, &decCtx);
            }
            secureZero(&decCtx, sizeof(decCtx));
        } else {
            aes_encrypt_ctx encCtx;
            rc = aes_encrypt_key(key.bytes, static_cast<int>(key.bits / 8), &encCtx);
            if (rc == 0) {
                rc = aes_encrypt_cbc(inBuf, ivState, static_cast<unsigned int>(len / 16), outBuf, &encCtx);
                if (rc == 0) {
                    memcpy(nextChain, outBuf + len - 16, 16);
                }
            }
            secureZero(&encCtx, sizeof(encCtx));
        }
        if (rc == 0) {
            memcpy(ivState, nextChain, 16);
        }
        secureZero(nextChain, sizeof(nextChain));
        return rc;
    }

    if (op == kX1EAESEncryptECB || op == kX1EAESDecryptECB) {
        if (op == kX1EAESDecryptECB) {
            aes_decrypt_ctx decCtx;
            rc = aes_decrypt_key(key.bytes, static_cast<int>(key.bits / 8), &decCtx);
            for (size_t off = 0; rc == 0 && off < len; off += 16) {
                rc = aes_decrypt(inBuf + off, outBuf + off, &decCtx);
            }
            secureZero(&decCtx, sizeof(decCtx));
        } else {
            aes_encrypt_ctx encCtx;
            rc = aes_encrypt_key(key.bytes, static_cast<int>(key.bits / 8), &encCtx);
            for (size_t off = 0; rc == 0 && off < len; off += 16) {
                rc = aes_encrypt(inBuf + off, outBuf + off, &encCtx);
            }
            secureZero(&encCtx, sizeof(encCtx));
        }
        return rc;
    }

    // AES-CTR (op == kX1EAESEncryptCTR || op == kX1EAESDecryptCTR)
    aes_encrypt_ctx encCtx;
    uint8_t keystream[16];
    rc = aes_encrypt_key(key.bytes, static_cast<int>(key.bits / 8), &encCtx);
    for (size_t off = 0; rc == 0 && off < len; off += 16) {
        rc = aes_encrypt(ivState, keystream, &encCtx);
        if (rc != 0) {
            break;
        }
        const size_t blockBytes = (len - off < 16) ? (len - off) : 16;
        for (size_t j = 0; j < blockBytes; ++j) {
            outBuf[off + j] = static_cast<uint8_t>(inBuf[off + j] ^ keystream[j]);
        }
        incrementCtr128(ivState);
    }
    secureZero(keystream, sizeof(keystream));
    secureZero(&encCtx, sizeof(encCtx));
    return rc;
}

} // namespace

SYSCTL_OID_MANUAL(_debug, OID_AUTO, x1e_aes_status,
                  CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
                  nullptr, 0, x1eAesStatusSysctl, "A",
                  "X1E software IOAESAccelerator status and counters");

class X1ESoftwareAES : public IOAESAccelerator {
    OSDeclareDefaultStructors(X1ESoftwareAES)

public:
    bool start(IOService *provider) override;
    IOWorkLoop *getWorkLoop() const override { return IOService::getWorkLoop(); }
    IOReturn callPlatformFunction(const OSSymbol *sym, bool waitForFunction,
                                  void *p1, void *p2, void *p3, void *p4) override {
        return IOService::callPlatformFunction(sym, waitForFunction, p1, p2, p3, p4);
    }
    const char *getAlgorithmName() override { return "AES-CBC"; }
    bool isKeySupported(unsigned /*selector*/) override {
        return true;
    }
    unsigned getSupportedOptions() override { return kX1ESupportedOptions; }

    IOReturn performAES(void *srcAddr, void *dstAddr, task_t task,
                        uint64_t byteCount, IOAESIV *iv,
                        IOAESOperation op, IOAESKeyData *key,
                        IOAESCompletion completion, void *refcon) override;
    IOReturn performAES(IOMemoryDescriptor *srcDesc, IOMemoryDescriptor *dstDesc,
                        uint64_t byteCount, IOAESIV *iv,
                        IOAESOperation op, IOAESKeyData *key,
                        uint64_t srcOffset, uint64_t dstOffset,
                        IOAESCompletion completion, void *refcon) override;
};

OSDefineMetaClassAndStructors(X1ESoftwareAES, IOAESAccelerator)

bool X1ESoftwareAES::start(IOService *provider) {
    if (!g_crypto_funcs || !g_crypto_funcs->ccaes_cbc_encrypt || !g_crypto_funcs->ccaes_cbc_decrypt) {
        IOLog("[x1e-aes] corecrypto CBC callbacks not ready\n");
        return false;
    }
    if (!IOService::start(provider)) {
        return false;
    }
    setProperty("NativeAESSoftwareKeysOnly", true);
    if (!gAesSysctlRegistered) {
        sysctl_register_oid(&sysctl__debug_x1e_aes_status);
        gAesSysctlRegistered = true;
    }
    registerService();
    IOLog("[x1e-aes] X1ESoftwareAES registered (CBC/ECB/CTR, opts=0x%x, selector %u)\n",
          kX1ESupportedOptions, kImage4NonceSelector);
    return true;
}

IOReturn X1ESoftwareAES::performAES(IOMemoryDescriptor *srcDesc, IOMemoryDescriptor *dstDesc,
                                    uint64_t byteCount, IOAESIV *iv,
                                    IOAESOperation op, IOAESKeyData *key,
                                    uint64_t srcOffset, uint64_t dstOffset,
                                    IOAESCompletion completion, void *refcon) {
    __atomic_fetch_add(&gAesCalls, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&gAesLastOp, static_cast<uint32_t>(op), __ATOMIC_RELAXED);
    const uint32_t rawSel = key ? key->selector : 0u;
    __atomic_store_n(&gAesLastSel, rawSel, __ATOMIC_RELAXED);
    __atomic_store_n(&gAesLastBits, key ? key->bits : 0u, __ATOMIC_RELAXED);

    auto fail = [&](IOReturn err) -> IOReturn {
        __atomic_fetch_add(&gAesErrors, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&gAesLastErr, err, __ATOMIC_RELAXED);
        return err;
    };

    const bool isCbc = (op == kX1EAESEncrypt || op == kX1EAESDecrypt);
    const bool isEcb = (op == kX1EAESEncryptECB || op == kX1EAESDecryptECB);
    const bool isCtr = (op == kX1EAESEncryptCTR || op == kX1EAESDecryptCTR);
    if (!isCbc && !isEcb && !isCtr) {
        return fail(kIOReturnUnsupported);
    }
    if (!srcDesc || !dstDesc || !key || byteCount == 0 || (!isCtr && (byteCount & 15u) != 0)) {
        return fail(kIOReturnBadArgument);
    }

    if (isCbc) {
        __atomic_fetch_add(&gAesCbcCalls, 1, __ATOMIC_RELAXED);
    } else if (isEcb) {
        __atomic_fetch_add(&gAesEcbCalls, 1, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_add(&gAesCtrCalls, 1, __ATOMIC_RELAXED);
    }

    IOAESKeyData localKey{};
    const IOAESKeyData *activeKey = key;
    if (fillSyntheticDeviceKey(key, rawSel, &localKey)) {
        activeKey = &localKey;
        __atomic_fetch_add(&gAesHwKeyCalls, 1, __ATOMIC_RELAXED);
    } else {
        if (key->bits != 128 && key->bits != 192 && key->bits != 256) {
            return fail(kIOReturnBadArgument);
        }
        __atomic_fetch_add(&gAesSwKeyCalls, 1, __ATOMIC_RELAXED);
    }

    const IOByteCount srcLen = srcDesc->getLength();
    const IOByteCount dstLen = dstDesc->getLength();
    if (srcOffset > srcLen || byteCount > srcLen - srcOffset ||
        dstOffset > dstLen || byteCount > dstLen - dstOffset) {
        secureZero(&localKey, sizeof(localKey));
        return fail(kIOReturnBadArgument);
    }

    uint8_t *scratch = static_cast<uint8_t *>(IOMalloc(kChunkBytes));
    if (!scratch) {
        secureZero(&localKey, sizeof(localKey));
        return fail(kIOReturnNoMemory);
    }

    IOReturn kr = srcDesc->prepare();
    if (kr != kIOReturnSuccess) {
        IOFree(scratch, kChunkBytes);
        secureZero(&localKey, sizeof(localKey));
        return fail(kr);
    }
    kr = dstDesc->prepare();
    if (kr != kIOReturnSuccess) {
        srcDesc->complete();
        IOFree(scratch, kChunkBytes);
        secureZero(&localKey, sizeof(localKey));
        return fail(kr);
    }

    uint8_t ivState[16];
    if (iv) {
        memcpy(ivState, iv->bytes, sizeof(ivState));
    } else {
        memset(ivState, 0, sizeof(ivState));
    }

    uint64_t offset = 0;
    while (offset < byteCount) {
        const size_t step = static_cast<size_t>((byteCount - offset > kChunkBytes) ? kChunkBytes : (byteCount - offset));
        if (srcDesc->readBytes(srcOffset + offset, scratch, step) != step ||
            runAesChunk(scratch, scratch, step, ivState, *activeKey, op) != 0 ||
            dstDesc->writeBytes(dstOffset + offset, scratch, step) != step) {
            kr = kIOReturnIOError;
            break;
        }
        offset += step;
    }

    if (kr == kIOReturnSuccess && iv &&
        op != kX1EAESEncryptECB && op != kX1EAESDecryptECB) {
        memcpy(iv->bytes, ivState, sizeof(ivState));
    }
    if (kr != kIOReturnSuccess) {
        __atomic_fetch_add(&gAesErrors, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&gAesLastErr, kr, __ATOMIC_RELAXED);
    }

    dstDesc->complete();
    srcDesc->complete();
    secureZero(scratch, kChunkBytes);
    IOFree(scratch, kChunkBytes);
    secureZero(ivState, sizeof(ivState));
    secureZero(&localKey, sizeof(localKey));

    if (completion) {
        completion(refcon, kr);
        return kIOReturnSuccess;
    }
    return kr;
}

IOReturn X1ESoftwareAES::performAES(void *srcAddr, void *dstAddr, task_t task,
                                    uint64_t byteCount, IOAESIV *iv,
                                    IOAESOperation op, IOAESKeyData *key,
                                    IOAESCompletion completion, void *refcon) {
    if (!task || !srcAddr || !dstAddr || byteCount == 0) {
        return kIOReturnBadArgument;
    }
    IOMemoryDescriptor *srcDesc = IOMemoryDescriptor::withAddressRange(
        reinterpret_cast<mach_vm_address_t>(srcAddr), byteCount, kIODirectionOut, task);
    IOMemoryDescriptor *dstDesc = IOMemoryDescriptor::withAddressRange(
        reinterpret_cast<mach_vm_address_t>(dstAddr), byteCount, kIODirectionIn, task);
    if (!srcDesc || !dstDesc) {
        if (srcDesc) srcDesc->release();
        if (dstDesc) dstDesc->release();
        return kIOReturnNoMemory;
    }
    const IOReturn kr = performAES(srcDesc, dstDesc, byteCount, iv, op, key, 0, 0, completion, refcon);
    srcDesc->release();
    dstDesc->release();
    return kr;
}

extern "C" {
kern_return_t x1e_native_aes_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
kern_return_t x1e_native_aes_stop(kmod_info_t *, void *) { return KERN_SUCCESS; }
}
