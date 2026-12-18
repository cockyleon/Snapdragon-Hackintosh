// SPDX-License-Identifier: MIT
//
// X1ENvramChrp.h: Pure C++17 CHRP v1 NVRAM bank validation and 2-bank
// IONVRAMController state machine for Yoga Slim 7x (X1E80100).
//
// Disk layout inside the 1 MiB tail slack of the iSC partition (nvme0n1p8):
//   [kLogRingFirstLba + 0    .. +959 ] : 480 KiB klog ring (X1ELOG01)
//   [kLogRingFirstLba + 960  .. +975 ] :   8 KiB NVRAM Bank 0 (iSC LastBlock - 1087)
//   [kLogRingFirstLba + 976  .. +991 ] :   8 KiB NVRAM Bank 1 (iSC LastBlock - 1071)
//   [kLogRingFirstLba + 992  .. +1023] :  16 KiB spare
//   [kLogRingFirstLba + 1024 .. +2047] : 512 KiB X1EEAN A/B store (untouched)
//
// Clean-room implementation based on Apple XNU IODTNVRAM CHRP v1 format.
// Zero IOKit/XNU dependencies so host ASan/UBSan unit tests run directly.

#ifndef X1E_NVRAM_CHRP_H
#define X1E_NVRAM_CHRP_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static constexpr uint32_t kX1ENvramBankBytes      = 8192u;
static constexpr uint32_t kX1ENvramBankLbas       = kX1ENvramBankBytes / 512u; // 16 LBAs
static constexpr uint32_t kX1ENvramBankCount      = 2u;
static constexpr uint32_t kX1ENvramLogRingBytes   = 480u * 1024u;              // 960 LBAs
static constexpr uint32_t kX1ENvramLbaOffset      = kX1ENvramLogRingBytes / 512u; // +960
static constexpr uint32_t kX1ENvramIscTailLbas    = 2048u;                     // 1 MiB tail
// Relative to iSC partition LastBlock (block 0..LastBlock, size >= 2048 LBAs):
static constexpr uint64_t kX1ENvramIscBank0FromEnd = 1087ULL; // LastBlock - 1087
static constexpr uint64_t kX1ENvramIscBank1FromEnd = 1071ULL; // LastBlock - 1071

namespace x1e_nvram {

static inline uint16_t readLe16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static inline uint32_t readLe32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static inline uint8_t chrpHeaderChecksum(const uint8_t hdr[16])
{
    uint32_t sum = hdr[0];
    for (uint32_t i = 2; i < 16; ++i) {
        sum += hdr[i];
    }
    while (sum > 0xffu) {
        sum = (sum & 0xffu) + (sum >> 8);
    }
    return static_cast<uint8_t>(sum);
}

static inline uint32_t adler32(const uint8_t *data, uint32_t len)
{
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (uint32_t i = 0; i < len; ++i) {
        s1 += data[i];
        if (s1 >= 65521u) {
            s1 -= 65521u;
        }
        s2 += s1;
        if (s2 >= 65521u) {
            s2 -= 65521u;
        }
    }
    return (s2 << 16) | s1;
}

static inline bool nameMatches(const uint8_t field[12], const char *expected)
{
    size_t i = 0;
    while (expected[i] != '\0' && i < 12) {
        if (field[i] != static_cast<uint8_t>(expected[i])) {
            return false;
        }
        ++i;
    }
    if (expected[i] != '\0') {
        return false;
    }
    // Remaining bytes in the 12-byte CHRP name field must be NUL.
    for (; i < 12; ++i) {
        if (field[i] != 0) {
            return false;
        }
    }
    return true;
}

// Validate a complete 8192-byte Apple CHRP v1 NVRAM bank image.
// Checks header signature, 8-bit end-around checksum, "nvram" name, length == 32,
// Adler-32 over [20..8191] (matching XNU IONVRAMCHRPHandler::unserializeImage),
// and complete CHRP partition chain spanning exactly 8192 bytes with a "common" partition.
static inline bool validateChrpBank(const uint8_t *buf, uint32_t len, uint32_t *outGen)
{
    if (!buf || len != kX1ENvramBankBytes) {
        return false;
    }
    if (buf[0] != 0x70u) {
        return false;
    }
    if (chrpHeaderChecksum(buf) != buf[1]) {
        return false;
    }
    const uint16_t hdrBlocks = readLe16(buf + 2);
    if (hdrBlocks != 2u) {
        return false;
    }
    if (!nameMatches(buf + 4, "nvram")) {
        return false;
    }
    const uint32_t storedAdler = readLe32(buf + 16);
    const uint32_t calcAdler = adler32(buf + 20, len - 20u);
    if (storedAdler != calcAdler) {
        return false;
    }

    // Walk CHRP partition chain from offset 0; must end cleanly at `len`.
    uint32_t off = 0u;
    bool hasCommon = false;
    uint32_t parts = 0u;
    while (off < len) {
        if (len - off < 16u || parts >= 64u) {
            return false;
        }
        const uint8_t *hdr = buf + off;
        if (chrpHeaderChecksum(hdr) != hdr[1]) {
            return false;
        }
        const uint32_t partBlocks = readLe16(hdr + 2);
        const uint32_t partBytes = partBlocks * 16u;
        if (partBlocks == 0u || partBytes > (len - off)) {
            return false;
        }
        if (off > 0u && nameMatches(hdr + 4, "common")) {
            hasCommon = true;
        }
        off += partBytes;
        ++parts;
    }
    if (off != len || !hasCommon) {
        return false;
    }
    if (outGen) {
        *outGen = readLe32(buf + 20);
    }
    return true;
}

// Pick the highest-generation valid bank between bank 0 and bank 1.
// Returns 0 or 1 on success, or -1 if neither bank is valid.
static inline int pickBestBank(const uint8_t *bank0, const uint8_t *bank1, uint32_t *outGen)
{
    uint32_t g0 = 0u;
    uint32_t g1 = 0u;
    const bool v0 = validateChrpBank(bank0, kX1ENvramBankBytes, &g0);
    const bool v1 = validateChrpBank(bank1, kX1ENvramBankBytes, &g1);
    if (!v0 && !v1) {
        return -1;
    }
    if (v0 && !v1) {
        if (outGen) *outGen = g0;
        return 0;
    }
    if (!v0 && v1) {
        if (outGen) *outGen = g1;
        return 1;
    }
    // Match IONVRAMCHRPHandler::findCurrentBank(): bankGen >= maxGen picks bank 1 on tie.
    if (g1 >= g0) {
        if (outGen) *outGen = g1;
        return 1;
    }
    if (outGen) *outGen = g0;
    return 0;
}

struct BackendOps {
    void *ctx;
    int (*readBank)(void *ctx, uint32_t bank, void *buf, uint32_t len);
    int (*writeBank)(void *ctx, uint32_t bank, const void *buf, uint32_t len);
};

// RAM-buffered 2-bank IONVRAMController core:
// - `eraseBank()` and `write()` mutate the selected bank's 8 KiB RAM buffer and mark it dirty.
// - `sync()` atomically writes the dirty bank to NVMe (single 16-LBA write + Flush), ensuring
//   no partially written bank image ever lands on disk.
// - `read()` lazy-loads from NVMe into the bank cache; if a disk bank fails full CHRP+Adler-32
//   validation (e.g. stale klog on first boot), it presents zeros so IONVRAMCHRPHandler's
//   32-byte header check never misidentifies stale data as a valid bank.
class BankControllerCore {
public:
    void init(const BackendOps &ops)
    {
        ops_ = ops;
        selected_ = 0u;
        for (uint32_t i = 0; i < kX1ENvramBankCount; ++i) {
            memset(banks_[i], 0, kX1ENvramBankBytes);
            loaded_[i] = false;
            dirty_[i] = false;
        }
        reads_ = 0u;
        writes_ = 0u;
        syncs_ = 0u;
        errors_ = 0u;
        lastGen_ = 0u;
    }

    int select(uint32_t bank)
    {
        if (bank >= kX1ENvramBankCount) {
            ++errors_;
            return -1;
        }
        selected_ = bank;
        return 0;
    }

    int eraseBank()
    {
        if (selected_ >= kX1ENvramBankCount) {
            ++errors_;
            return -1;
        }
        memset(banks_[selected_], 0, kX1ENvramBankBytes);
        loaded_[selected_] = true;
        dirty_[selected_] = true;
        return 0;
    }

    int read(uint32_t offset, uint8_t *out, uint32_t length)
    {
        if (!out || offset > kX1ENvramBankBytes || length > (kX1ENvramBankBytes - offset)) {
            ++errors_;
            return -1;
        }
        if (length == 0u) {
            return 0;
        }
        const uint32_t b = selected_;
        if (!loaded_[b]) {
            if (!ops_.readBank) {
                ++errors_;
                return -2;
            }
            // Read directly into heap-backed banks_[b] (caller holds X1ENVRAMController::lock_,
            // and loaded_[b] is false) to avoid placing an 8 KiB buffer on the 16 KiB kernel stack.
            const int rc = ops_.readBank(ops_.ctx, b, banks_[b], kX1ENvramBankBytes);
            if (rc != 0) {
                memset(banks_[b], 0, kX1ENvramBankBytes);
                ++errors_;
                return rc;
            }
            uint32_t gen = 0u;
            if (validateChrpBank(banks_[b], kX1ENvramBankBytes, &gen)) {
                if (gen > lastGen_) {
                    lastGen_ = gen;
                }
            } else {
                // Present zeroed buffer for uninitialized/corrupt banks so 32-byte header
                // probes in findCurrentBank() always agree with full Adler-32 validation.
                memset(banks_[b], 0, kX1ENvramBankBytes);
            }
            loaded_[b] = true;
        }
        memcpy(out, banks_[b] + offset, length);
        ++reads_;
        return 0;
    }

    int write(uint32_t offset, const uint8_t *in, uint32_t length)
    {
        if (!in || offset > kX1ENvramBankBytes || length > (kX1ENvramBankBytes - offset)) {
            ++errors_;
            return -1;
        }
        if (length == 0u) {
            return 0;
        }
        const uint32_t b = selected_;
        if (!loaded_[b]) {
            if (offset == 0u && length == kX1ENvramBankBytes) {
                loaded_[b] = true;
            } else {
                uint8_t dummy = 0;
                const int rc = read(0u, &dummy, 1u);
                if (rc != 0) {
                    return rc;
                }
            }
        }
        memcpy(banks_[b] + offset, in, length);
        dirty_[b] = true;
        ++writes_;
        return 0;
    }

    int sync()
    {
        if (!ops_.writeBank) {
            ++errors_;
            return -2;
        }
        int lastRc = 0;
        for (uint32_t b = 0; b < kX1ENvramBankCount; ++b) {
            if (!dirty_[b]) {
                continue;
            }
            const int rc = ops_.writeBank(ops_.ctx, b, banks_[b], kX1ENvramBankBytes);
            if (rc != 0) {
                ++errors_;
                lastRc = rc;
                continue;
            }
            dirty_[b] = false;
            ++syncs_;
            uint32_t gen = 0u;
            if (validateChrpBank(banks_[b], kX1ENvramBankBytes, &gen)) {
                lastGen_ = gen;
            }
        }
        return lastRc;
    }

    uint32_t selectedBank() const { return selected_; }
    uint32_t reads() const { return reads_; }
    uint32_t writes() const { return writes_; }
    uint32_t syncs() const { return syncs_; }
    uint32_t errors() const { return errors_; }
    uint32_t lastGen() const { return lastGen_; }
    bool isDirty(uint32_t b) const { return b < kX1ENvramBankCount && dirty_[b]; }

private:
    BackendOps ops_{};
    uint8_t banks_[kX1ENvramBankCount][kX1ENvramBankBytes]{};
    bool loaded_[kX1ENvramBankCount]{};
    bool dirty_[kX1ENvramBankCount]{};
    uint32_t selected_ = 0u;
    uint32_t reads_ = 0u;
    uint32_t writes_ = 0u;
    uint32_t syncs_ = 0u;
    uint32_t errors_ = 0u;
    uint32_t lastGen_ = 0u;
};

} // namespace x1e_nvram

#endif // X1E_NVRAM_CHRP_H
