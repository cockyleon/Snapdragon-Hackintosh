// SPDX-License-Identifier: MIT
// Host unit tests for X1ENvramChrp.h (compile with -fsanitize=address,undefined).

#include "X1ENvramChrp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void buildChrpImage(uint8_t out[kX1ENvramBankBytes], uint32_t gen, const char *commonKv)
{
    memset(out, 0, kX1ENvramBankBytes);
    auto writeHdr = [](uint8_t *p, const char *name, uint32_t bytes) {
        p[0] = 0x70u;
        p[1] = 0u;
        const uint16_t blocks = static_cast<uint16_t>(bytes / 16u);
        p[2] = static_cast<uint8_t>(blocks & 0xffu);
        p[3] = static_cast<uint8_t>((blocks >> 8) & 0xffu);
        memset(p + 4, 0, 12);
        const size_t n = strlen(name);
        memcpy(p + 4, name, n < 12 ? n : 12);
        p[1] = x1e_nvram::chrpHeaderChecksum(p);
    };

    writeHdr(out + 0, "nvram", 32u);
    out[20] = static_cast<uint8_t>(gen & 0xffu);
    out[21] = static_cast<uint8_t>((gen >> 8) & 0xffu);
    out[22] = static_cast<uint8_t>((gen >> 16) & 0xffu);
    out[23] = static_cast<uint8_t>((gen >> 24) & 0xffu);

    const uint32_t commonAt = 32u;
    const uint32_t commonTotal = 16u + 2048u;
    writeHdr(out + commonAt, "common", commonTotal);
    if (commonKv) {
        const size_t n = strlen(commonKv);
        memcpy(out + commonAt + 16u, commonKv, n);
    }

    const uint32_t systemAt = commonAt + commonTotal;
    const uint32_t systemTotal = 16u + 2048u;
    writeHdr(out + systemAt, "system", systemTotal);

    const uint32_t freeAt = systemAt + systemTotal;
    writeHdr(out + freeAt, "free", kX1ENvramBankBytes - freeAt);

    const uint32_t ad = x1e_nvram::adler32(out + 20u, kX1ENvramBankBytes - 20u);
    out[16] = static_cast<uint8_t>(ad & 0xffu);
    out[17] = static_cast<uint8_t>((ad >> 8) & 0xffu);
    out[18] = static_cast<uint8_t>((ad >> 16) & 0xffu);
    out[19] = static_cast<uint8_t>((ad >> 24) & 0xffu);
}

struct MockDisk {
    uint8_t banks[kX1ENvramBankCount][kX1ENvramBankBytes]{};
    int readCalls = 0;
    int writeCalls = 0;
    int failWrite = 0;
    int failRead = 0;
};

static int mockRead(void *ctx, uint32_t bank, void *buf, uint32_t len)
{
    auto *d = static_cast<MockDisk *>(ctx);
    ++d->readCalls;
    if (d->failRead) return d->failRead;
    assert(bank < kX1ENvramBankCount && len == kX1ENvramBankBytes);
    memcpy(buf, d->banks[bank], len);
    return 0;
}

static int mockWrite(void *ctx, uint32_t bank, const void *buf, uint32_t len)
{
    auto *d = static_cast<MockDisk *>(ctx);
    ++d->writeCalls;
    if (d->failWrite) return d->failWrite;
    assert(bank < kX1ENvramBankCount && len == kX1ENvramBankBytes);
    memcpy(d->banks[bank], buf, len);
    return 0;
}

int main()
{
    // 1. Valid CHRP image & Adler-32 + partition chain checks
    uint8_t img0[kX1ENvramBankBytes];
    uint8_t img1[kX1ENvramBankBytes];
    buildChrpImage(img0, 0u, nullptr);
    uint32_t gen = 99u;
    assert(x1e_nvram::validateChrpBank(img0, sizeof(img0), &gen));
    assert(gen == 0u);

    // Corrupt single byte in payload -> Adler-32 mismatch must reject
    uint8_t bad[kX1ENvramBankBytes];
    memcpy(bad, img0, sizeof(bad));
    bad[5000] ^= 0x01u;
    assert(!x1e_nvram::validateChrpBank(bad, sizeof(bad), &gen));

    // Corrupt header checksum -> reject
    memcpy(bad, img0, sizeof(bad));
    bad[1] ^= 0x10u;
    assert(!x1e_nvram::validateChrpBank(bad, sizeof(bad), &gen));

    // Stale ASCII klog text -> reject
    memset(bad, 'A', sizeof(bad));
    memcpy(bad, "[x1e] stale klog", 16);
    assert(!x1e_nvram::validateChrpBank(bad, sizeof(bad), &gen));

    // Missing common partition -> reject
    memset(bad, 0, sizeof(bad));
    bad[0] = 0x70u;
    bad[2] = 2u;
    memcpy(bad + 4, "nvram", 5);
    bad[1] = x1e_nvram::chrpHeaderChecksum(bad);
    bad[32] = 0x70u;
    const uint16_t freeBlks = (kX1ENvramBankBytes - 32u) / 16u;
    bad[34] = static_cast<uint8_t>(freeBlks & 0xffu);
    bad[35] = static_cast<uint8_t>(freeBlks >> 8);
    memcpy(bad + 36, "free", 4);
    bad[33] = x1e_nvram::chrpHeaderChecksum(bad + 32);
    const uint32_t badAd = x1e_nvram::adler32(bad + 20u, sizeof(bad) - 20u);
    bad[16] = badAd & 0xffu; bad[17] = (badAd >> 8) & 0xffu;
    bad[18] = (badAd >> 16) & 0xffu; bad[19] = (badAd >> 24) & 0xffu;
    assert(!x1e_nvram::validateChrpBank(bad, sizeof(bad), &gen));

    // 2. A/B ping-pong selection
    buildChrpImage(img0, 2u, "test=old");
    buildChrpImage(img1, 4u, "test=new");
    assert(x1e_nvram::pickBestBank(img0, img1, &gen) == 1 && gen == 4u);
    assert(x1e_nvram::pickBestBank(img1, img0, &gen) == 0 && gen == 4u);

    // Corrupt higher-gen bank -> falls back to lower-gen valid bank
    memcpy(bad, img1, sizeof(bad));
    bad[100] ^= 0xffu;
    assert(x1e_nvram::pickBestBank(img0, bad, &gen) == 0 && gen == 2u);
    assert(x1e_nvram::pickBestBank(bad, bad, &gen) == -1);

    // 3. BankControllerCore: stale disk on first boot -> 32-byte probe sees zeros
    MockDisk disk{};
    memset(disk.banks[0], 'X', kX1ENvramBankBytes);
    memset(disk.banks[1], 'Y', kX1ENvramBankBytes);
    x1e_nvram::BankControllerCore ctrl{};
    ctrl.init({&disk, mockRead, mockWrite});

    uint8_t hdr32[32];
    assert(ctrl.select(0u) == 0);
    assert(ctrl.read(0u, hdr32, sizeof(hdr32)) == 0);
    for (uint32_t i = 0; i < sizeof(hdr32); ++i) assert(hdr32[i] == 0u);
    assert(disk.readCalls == 1);
    assert(disk.writeCalls == 0);

    // 4. Atomic write: eraseBank + write do NOT hit disk until sync()
    assert(ctrl.select(1u) == 0);
    assert(ctrl.eraseBank() == 0);
    assert(ctrl.write(0u, img1, kX1ENvramBankBytes) == 0);
    assert(disk.writeCalls == 0);
    assert(ctrl.isDirty(1u));
    assert(ctrl.sync() == 0);
    assert(disk.writeCalls == 1);
    assert(!ctrl.isDirty(1u));
    assert(ctrl.lastGen() == 4u);

    // 5. Cold reboot simulation: new controller reads back Bank 1 (gen=4), Bank 0 still stale->zeros
    x1e_nvram::BankControllerCore ctrl2{};
    ctrl2.init({&disk, mockRead, mockWrite});
    assert(ctrl2.select(1u) == 0);
    assert(ctrl2.read(0u, hdr32, sizeof(hdr32)) == 0);
    assert(hdr32[0] == 0x70u);
    assert(x1e_nvram::readLe32(hdr32 + 20u) == 4u);
    assert(x1e_nvram::pickBestBank(disk.banks[0], disk.banks[1], &gen) == 1 && gen == 4u);

    // 6. Write failure preserves dirty flag and increments errors
    disk.failWrite = -5;
    buildChrpImage(img0, 6u, "test=gen6");
    assert(ctrl2.select(0u) == 0);
    assert(ctrl2.eraseBank() == 0);
    assert(ctrl2.write(0u, img0, kX1ENvramBankBytes) == 0);
    assert(ctrl2.sync() == -5);
    assert(ctrl2.isDirty(0u));
    assert(ctrl2.errors() == 1u);

    // Retry succeeds after disk recovers
    disk.failWrite = 0;
    assert(ctrl2.sync() == 0);
    assert(!ctrl2.isDirty(0u));
    assert(x1e_nvram::pickBestBank(disk.banks[0], disk.banks[1], &gen) == 0 && gen == 6u);

    // 7. Read failure clears buffer, leaves bank unloaded, and recovers on retry
    x1e_nvram::BankControllerCore ctrl3{};
    ctrl3.init({&disk, mockRead, mockWrite});
    disk.failRead = -3;
    assert(ctrl3.select(0u) == 0);
    assert(ctrl3.read(0u, hdr32, sizeof(hdr32)) == -3);
    assert(ctrl3.errors() == 1u);
    disk.failRead = 0;
    assert(ctrl3.read(0u, hdr32, sizeof(hdr32)) == 0);
    assert(hdr32[0] == 0x70u);
    assert(x1e_nvram::readLe32(hdr32 + 20u) == 6u);

    // 8. Bounds guards
    assert(ctrl2.select(2u) != 0);
    assert(ctrl2.read(kX1ENvramBankBytes - 4u, hdr32, 8u) != 0);
    assert(ctrl2.write(kX1ENvramBankBytes - 4u, hdr32, 8u) != 0);

    printf("PASS: test_nvram_chrp (all CHRP validation, A/B selection, atomic sync, error recovery checks)\n");
    return 0;
}
