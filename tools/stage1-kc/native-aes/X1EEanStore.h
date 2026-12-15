// SPDX-License-Identifier: APSL-2.0
// Pure C++ A/B double-buffered NVMe persistence format for X1EEAN (AppleNVMeEAN).
// Zero IOKit dependencies so the serialization, CRC-32 validation, and A/B recovery
// logic can be compiled and exhaustively tested on the Linux host under ASan/UBSan.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define kX1ENvmeEanIoFunction "x1e-nvme-ean-io"

constexpr uint32_t kX1EEanMaxEntries = 16;
constexpr uint32_t kX1EEanMaxBlob = 64 * 1024;
constexpr uint32_t kX1EEanSlotBytes = 256 * 1024;   // 512 LBAs (512 B each) per slot
constexpr uint32_t kX1EEanNumSlots = 2;             // 2 x 256 KiB = 512 KiB total (second half of 1 MiB iSC tail slack)
constexpr uint32_t kX1EEanHeaderBytes = 32;
constexpr uint32_t kX1EEanPayloadCap = kX1EEanSlotBytes - kX1EEanHeaderBytes;
constexpr uint32_t kX1EEanFormatVersion = 1;

struct X1ENvmeEanOps {
    void *ctx;
    int (*read_slot)(void *ctx, uint32_t slot, void *buf, uint32_t len);
    int (*write_slot)(void *ctx, uint32_t slot, const void *buf, uint32_t len);
    bool writable;
};

struct X1EEanEntryView {
    uint32_t key;
    uint32_t length;
    const uint8_t *data;
};

struct X1EEanDecodedHeader {
    uint64_t seq;
    uint32_t count;
    uint32_t payload_bytes;
};

namespace x1e_ean_store {

static inline void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xffu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xffu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xffu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xffu);
}

static inline void put_le64(uint8_t *p, uint64_t v)
{
    put_le32(p, static_cast<uint32_t>(v & 0xffffffffu));
    put_le32(p + 4, static_cast<uint32_t>(v >> 32));
}

static inline uint32_t get_le32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static inline uint64_t get_le64(const uint8_t *p)
{
    return static_cast<uint64_t>(get_le32(p)) |
           (static_cast<uint64_t>(get_le32(p + 4)) << 32);
}

static inline uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    uint32_t c = ~crc;
    for (size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) {
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static inline bool encode_slot(uint8_t *slot_buf,
                               size_t slot_cap,
                               uint64_t seq,
                               const X1EEanEntryView *entries,
                               uint32_t count,
                               uint32_t *out_payload_bytes = nullptr)
{
    if (!slot_buf || slot_cap < kX1EEanSlotBytes || seq == 0 || count > kX1EEanMaxEntries) {
        return false;
    }
    if (count > 0 && !entries) {
        return false;
    }

    uint32_t payload_off = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (entries[i].length > kX1EEanMaxBlob) {
            return false;
        }
        if (entries[i].length > 0 && !entries[i].data) {
            return false;
        }
        const uint32_t rec_bytes = 8u + entries[i].length;
        if (rec_bytes > kX1EEanPayloadCap - payload_off) {
            return false;
        }
        uint8_t *dst = slot_buf + kX1EEanHeaderBytes + payload_off;
        put_le32(dst, entries[i].key);
        put_le32(dst + 4, entries[i].length);
        if (entries[i].length > 0) {
            memcpy(dst + 8, entries[i].data, entries[i].length);
        }
        payload_off += rec_bytes;
    }

    if (kX1EEanHeaderBytes + payload_off < kX1EEanSlotBytes) {
        memset(slot_buf + kX1EEanHeaderBytes + payload_off, 0,
               kX1EEanSlotBytes - (kX1EEanHeaderBytes + payload_off));
    }

    memcpy(slot_buf, "X1EEAN01", 8);
    put_le32(slot_buf + 8, kX1EEanFormatVersion);
    put_le32(slot_buf + 12, count);
    put_le64(slot_buf + 16, seq);
    put_le32(slot_buf + 24, payload_off);
    put_le32(slot_buf + 28, 0);

    uint32_t crc = crc32_update(0, slot_buf, 28);
    crc = crc32_update(crc, slot_buf + kX1EEanHeaderBytes, payload_off);
    put_le32(slot_buf + 28, crc);

    if (out_payload_bytes) {
        *out_payload_bytes = payload_off;
    }
    return true;
}

static inline bool validate_slot(const uint8_t *slot_buf,
                                 size_t slot_len,
                                 X1EEanDecodedHeader *out_hdr)
{
    if (!slot_buf || slot_len < kX1EEanSlotBytes) {
        return false;
    }
    if (memcmp(slot_buf, "X1EEAN01", 8) != 0) {
        return false;
    }
    const uint32_t version = get_le32(slot_buf + 8);
    const uint32_t count = get_le32(slot_buf + 12);
    const uint64_t seq = get_le64(slot_buf + 16);
    const uint32_t payload_bytes = get_le32(slot_buf + 24);
    const uint32_t stored_crc = get_le32(slot_buf + 28);

    if (version != kX1EEanFormatVersion || seq == 0 || count > kX1EEanMaxEntries ||
        payload_bytes > kX1EEanPayloadCap) {
        return false;
    }

    uint32_t calc_crc = crc32_update(0, slot_buf, 28);
    calc_crc = crc32_update(calc_crc, slot_buf + kX1EEanHeaderBytes, payload_bytes);
    if (calc_crc != stored_crc) {
        return false;
    }

    // Verify all records parse cleanly inside payload_bytes and have unique keys.
    uint32_t off = 0;
    uint32_t seen_keys[kX1EEanMaxEntries];
    for (uint32_t i = 0; i < count; ++i) {
        if (payload_bytes - off < 8u) {
            return false;
        }
        const uint8_t *rec = slot_buf + kX1EEanHeaderBytes + off;
        const uint32_t key = get_le32(rec);
        const uint32_t length = get_le32(rec + 4);
        if (length > kX1EEanMaxBlob || length > payload_bytes - off - 8u) {
            return false;
        }
        for (uint32_t j = 0; j < i; ++j) {
            if (seen_keys[j] == key) {
                return false;
            }
        }
        seen_keys[i] = key;
        off += 8u + length;
    }
    if (off != payload_bytes) {
        return false;
    }

    if (out_hdr) {
        out_hdr->seq = seq;
        out_hdr->count = count;
        out_hdr->payload_bytes = payload_bytes;
    }
    return true;
}

template <typename Callback>
static inline bool iterate_slot_entries(const uint8_t *slot_buf,
                                        size_t slot_len,
                                        Callback &&cb)
{
    X1EEanDecodedHeader hdr = {};
    if (!validate_slot(slot_buf, slot_len, &hdr)) {
        return false;
    }
    uint32_t off = 0;
    for (uint32_t i = 0; i < hdr.count; ++i) {
        const uint8_t *rec = slot_buf + kX1EEanHeaderBytes + off;
        const uint32_t key = get_le32(rec);
        const uint32_t length = get_le32(rec + 4);
        const uint8_t *data = rec + 8;
        if (!cb(key, data, length)) {
            return false;
        }
        off += 8u + length;
    }
    return true;
}

// Pick the newer valid slot from A/B buffers; returns 0 or 1, or -1 if neither is valid.
static inline int select_best_slot(const uint8_t *slot0,
                                   const uint8_t *slot1,
                                   X1EEanDecodedHeader *out_hdr = nullptr)
{
    X1EEanDecodedHeader h0 = {}, h1 = {};
    const bool ok0 = slot0 && validate_slot(slot0, kX1EEanSlotBytes, &h0);
    const bool ok1 = slot1 && validate_slot(slot1, kX1EEanSlotBytes, &h1);
    if (!ok0 && !ok1) {
        return -1;
    }
    if (ok0 && (!ok1 || h0.seq >= h1.seq)) {
        if (out_hdr) {
            *out_hdr = h0;
        }
        return 0;
    }
    if (out_hdr) {
        *out_hdr = h1;
    }
    return 1;
}

static inline uint32_t slot_index_for_seq(uint64_t seq)
{
    return static_cast<uint32_t>(seq & 1u);
}

} // namespace x1e_ean_store
