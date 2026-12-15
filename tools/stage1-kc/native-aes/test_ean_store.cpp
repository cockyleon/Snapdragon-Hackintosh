// SPDX-License-Identifier: APSL-2.0
// Host ASan/UBSan unit tests for X1EEanStore A/B NVMe persistence format.
#include "X1EEanStore.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

static void test_empty_and_basic_roundtrip()
{
    std::vector<uint8_t> s0(kX1EEanSlotBytes, 0);
    std::vector<uint8_t> s1(kX1EEanSlotBytes, 0xff);
    X1EEanDecodedHeader hdr = {};
    assert(x1e_ean_store::select_best_slot(s0.data(), s1.data(), &hdr) == -1);

    const uint8_t blobA[] = {0xde, 0xad, 0xbe, 0xef, 0x42};
    const uint8_t blobB[] = {0x10, 0x20, 0x30};
    X1EEanEntryView entries[2] = {
        {0x78415254u, sizeof(blobA), blobA},
        {0x534B4559u, sizeof(blobB), blobB},
    };
    uint32_t payload = 0;
    assert(x1e_ean_store::encode_slot(s1.data(), s1.size(), 1, entries, 2, &payload));
    assert(payload == (8 + sizeof(blobA)) + (8 + sizeof(blobB)));
    assert(x1e_ean_store::slot_index_for_seq(1) == 1);
    assert(x1e_ean_store::select_best_slot(s0.data(), s1.data(), &hdr) == 1);
    assert(hdr.seq == 1 && hdr.count == 2 && hdr.payload_bytes == payload);

    std::vector<uint32_t> keys;
    std::vector<std::vector<uint8_t>> datas;
    bool ok = x1e_ean_store::iterate_slot_entries(s1.data(), s1.size(), [&](uint32_t k, const uint8_t *d, uint32_t l) {
        keys.push_back(k);
        datas.emplace_back(d, d + l);
        return true;
    });
    assert(ok);
    assert(keys.size() == 2);
    assert(keys[0] == 0x78415254u && datas[0].size() == sizeof(blobA) && memcmp(datas[0].data(), blobA, sizeof(blobA)) == 0);
    assert(keys[1] == 0x534B4559u && datas[1].size() == sizeof(blobB) && memcmp(datas[1].data(), blobB, sizeof(blobB)) == 0);
}

static void test_ab_power_loss_fallback()
{
    std::vector<uint8_t> s0(kX1EEanSlotBytes, 0);
    std::vector<uint8_t> s1(kX1EEanSlotBytes, 0);

    const uint8_t v1[] = {1, 2, 3, 4};
    const uint8_t v2[] = {5, 6, 7, 8, 9};
    X1EEanEntryView e1 = {10, sizeof(v1), v1};
    X1EEanEntryView e2 = {10, sizeof(v2), v2};

    assert(x1e_ean_store::encode_slot(s1.data(), s1.size(), 1, &e1, 1));
    assert(x1e_ean_store::encode_slot(s0.data(), s0.size(), 2, &e2, 1));

    X1EEanDecodedHeader hdr = {};
    assert(x1e_ean_store::select_best_slot(s0.data(), s1.data(), &hdr) == 0);
    assert(hdr.seq == 2);

    // Simulate torn write / bit-flip in newer slot 0 -> must recover slot 1 (seq 1).
    s0[kX1EEanHeaderBytes + 9] ^= 0x01;
    assert(!x1e_ean_store::validate_slot(s0.data(), s0.size(), &hdr));
    assert(x1e_ean_store::select_best_slot(s0.data(), s1.data(), &hdr) == 1);
    assert(hdr.seq == 1);
}

static void test_empty_entry_list_and_bounds()
{
    std::vector<uint8_t> buf(kX1EEanSlotBytes, 0);
    assert(x1e_ean_store::encode_slot(buf.data(), buf.size(), 5, nullptr, 0));
    X1EEanDecodedHeader hdr = {};
    assert(x1e_ean_store::validate_slot(buf.data(), buf.size(), &hdr));
    assert(hdr.seq == 5 && hdr.count == 0 && hdr.payload_bytes == 0);

    // Zero-length entry is allowed.
    X1EEanEntryView z = {99, 0, nullptr};
    assert(x1e_ean_store::encode_slot(buf.data(), buf.size(), 6, &z, 1));
    assert(x1e_ean_store::validate_slot(buf.data(), buf.size(), &hdr));
    assert(hdr.count == 1 && hdr.payload_bytes == 8);

    // Duplicate key rejected by validator even if CRC were recomputed.
    X1EEanEntryView dup[2] = {{42, 0, nullptr}, {42, 0, nullptr}};
    assert(x1e_ean_store::encode_slot(buf.data(), buf.size(), 7, dup, 2));
    assert(!x1e_ean_store::validate_slot(buf.data(), buf.size(), &hdr));

    // Oversized total payload (> 256 KiB - 32 B) rejected cleanly.
    std::vector<uint8_t> big(kX1EEanMaxBlob, 0xab);
    X1EEanEntryView too_big[5];
    for (int i = 0; i < 5; ++i) {
        too_big[i] = {static_cast<uint32_t>(i + 1), kX1EEanMaxBlob, big.data()};
    }
    assert(!x1e_ean_store::encode_slot(buf.data(), buf.size(), 8, too_big, 5));
}

int main()
{
    test_empty_and_basic_roundtrip();
    test_ab_power_loss_fallback();
    test_empty_entry_list_and_bounds();
    printf("test_ean_store: ALL PASSED\n");
    return 0;
}
