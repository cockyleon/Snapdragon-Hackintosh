/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

extern "C" {
#include "X1ECdspAbi.h"
#include "X1ECdspCore.h"
#include "X1EFastRpcCore.h"
}

static_assert(X1ECdspMethodSurfaceRW == 10 && X1ECdspMethodMemMap == 11 && X1ECdspMethodMemUnmap == 12);
static_assert(sizeof(X1ECdspMemMapIn) == 24 && sizeof(X1ECdspMemMapOut) == 32);
static_assert(sizeof(X1ECdspMemUnmapIn) == 24 && sizeof(X1ECdspMemUnmapOut) == 8);

struct MockPtAlloc {
    std::vector<uint64_t *> pages;
    uint64_t next_pa = 0x100000000ULL;
};

static int mock_alloc_page(void *ctx, uint64_t **out_va, uint64_t *out_pa) {
    auto *m = static_cast<MockPtAlloc *>(ctx);
    uint64_t *p = static_cast<uint64_t *>(aligned_alloc(4096, 4096));
    if (!p) return -12;
    memset(p, 0, 4096);
    m->pages.push_back(p);
    *out_va = p;
    *out_pa = m->next_pa;
    m->next_pa += 4096ULL;
    return 0;
}

static void mock_clean_cache(void *, const void *, size_t) {}

static void test_iova_and_pt() {
    X1ECdspIovaAlloc alloc{};
    x1e_cdsp_iova_init(&alloc, 0x10000000u, 0x40000000u); // 1 GiB window [256MiB .. 1.25GiB)

    uint32_t a1 = x1e_cdsp_iova_alloc(&alloc, 0x4000u, 4096u);
    assert(a1 == 0x10000000u);
    uint32_t a2 = x1e_cdsp_iova_alloc(&alloc, 0x200000u, 0x200000u);
    assert(a2 == 0x10200000u);
    uint32_t a3 = x1e_cdsp_iova_alloc(&alloc, 0x1000u, 4096u);
    assert(a3 == 0x10004000u); // fits in gap!
    x1e_cdsp_iova_free(&alloc, a2);
    uint32_t a4 = x1e_cdsp_iova_alloc(&alloc, 0x400000u, 0x200000u);
    assert(a4 == 0x10200000u); // reuses freed 2M-aligned region

    MockPtAlloc m{};
    X1ECdspPt pt{};
    pt.ops.ctx = &m;
    pt.ops.alloc_pt_page = mock_alloc_page;
    pt.ops.clean_cache = mock_clean_cache;
    assert(mock_alloc_page(&m, &pt.l1_va, &pt.l1_pa) == 0);
    for (int i = 0; i < 4; ++i) {
        pt.l3_va[i] = static_cast<uint64_t **>(calloc(512, sizeof(uint64_t *)));
        pt.l3_pa[i] = static_cast<uint64_t *>(calloc(512, sizeof(uint64_t)));
    }

    // Map 4K + 2M block + 4K mixed contiguous run across 2M boundary:
    // Start at 0x101FE000 (8 KiB before 0x10200000), length = 8K + 2M + 8K, PA = 0x901FE000 (aligned at 0x90200000)
    assert(x1e_cdsp_pt_map_contig_run(&pt, 0x101FE000u, 0x901FE000ULL, 0x204000ULL) == 0);
    // Check L2[0x10000000>>21 = 128] has L3 table for 0x101FE000..0x101FFFFF
    uint32_t l2_pre = 0x101FE000u >> 21;
    assert((pt.l2_va[0][l2_pre] & 3ULL) == X1E_CDSP_PT_PTE_VALID);
    assert(pt.l3_va[0][l2_pre][510] == (0x901FE000ULL | X1E_CDSP_PT_PAGE_WB_IS));
    assert(pt.l3_va[0][l2_pre][511] == (0x901FF000ULL | X1E_CDSP_PT_PAGE_WB_IS));

    // Check L2[0x10200000>>21 = 129] is a 2 MiB Block!
    uint32_t l2_blk = 0x10200000u >> 21;
    assert((pt.l2_va[0][l2_blk] & 3ULL) == X1E_CDSP_PT_BLK_VALID);
    assert(pt.l2_va[0][l2_blk] == (0x90200000ULL | X1E_CDSP_PT_BLOCK_WB_IS));

    // Check L2[0x10400000>>21 = 130] has L3 entries [0..1]
    uint32_t l2_post = 0x10400000u >> 21;
    assert((pt.l2_va[0][l2_post] & 3ULL) == X1E_CDSP_PT_PTE_VALID);
    assert(pt.l3_va[0][l2_post][0] == (0x90400000ULL | X1E_CDSP_PT_PAGE_WB_IS));
    assert(pt.l3_va[0][l2_post][1] == (0x90401000ULL | X1E_CDSP_PT_PAGE_WB_IS));

    // Partial unmap of 2M block must fail safely
    assert(x1e_cdsp_pt_unmap_range(&pt, 0x10200000u, 0x1000u) != 0);
    // Full unmap across 4K + 2M + 4K must succeed cleanly
    assert(x1e_cdsp_pt_unmap_range(&pt, 0x101FE000u, 0x204000ULL) == 0);
    assert(pt.l2_va[0][l2_blk] == 0ULL);
    assert(pt.l3_va[0][l2_pre][510] == 0ULL);
    assert(pt.l3_va[0][l2_post][1] == 0ULL);

    // Unmapping across an unaligned empty 1 GiB L1 gap into a mapped L1[2] page must not overshoot.
    assert(x1e_cdsp_pt_map_contig_run(&pt, 0x80000000u, 0x90500000ULL, 0x1000ULL) == 0);
    assert(pt.l2_va[1] == nullptr);
    assert(pt.l3_va[2][0][0] == (0x90500000ULL | X1E_CDSP_PT_PAGE_WB_IS));
    assert(x1e_cdsp_pt_unmap_range(&pt, 0x7FFFE000u, 0x4000ULL) == 0);
    assert(pt.l3_va[2][0][0] == 0ULL);

    for (int i = 0; i < 4; ++i) {
        free(pt.l3_va[i]);
        free(pt.l3_pa[i]);
    }
    for (uint64_t *p : m.pages) free(p);
    printf("[OK] test_iova_and_pt\n");
}

static void test_pack_invoke() {
    alignas(4096) uint8_t ctrl[65536];
    const uint64_t ctrl_iova = (1ULL << 32) | 0x10000000ULL;

    uint32_t in_scalar[2] = { 0x11223344u, 0x55667788u };
    uint32_t out_scalar[1] = { 0u };
    X1ECdspPackArg args[3] = {};
    // arg[0]: inline in
    args[0].ptr = in_scalar;
    args[0].len = sizeof(in_scalar);
    // arg[1]: zero-copy mapped DMA buffer in
    args[1].len = 1048576u;
    args[1].is_mapped = 1u;
    args[1].mapped_iova = (1ULL << 32) | 0x20000000ULL;
    args[1].mapped_page_size = 1048576u;
    args[1].offset = 4096u;
    // arg[2]: inline out
    args[2].ptr = out_scalar;
    args[2].len = sizeof(out_scalar);

    X1ECdspPackLayout layout{};
    X1ECdspMsg msg{};
    const uint32_t sc = x1e_cdsp_scalars(0u, 4u, 2u, 1u, 0u, 0u);
    assert(x1e_cdsp_pack_invoke(ctrl, ctrl_iova, sizeof(ctrl), 3, 101, 0xCAFEULL, 0x1234u, sc,
                                args, &layout, &msg) == 0);
    assert(msg.client_id == 3);
    assert(msg.handle == 0x1234u);
    assert(msg.sc == sc);
    assert(msg.addr == ctrl_iova);
    assert(layout.aligned_size == 4096u); // Big mapped arg[1] did NOT copy 1 MiB into ctrl!

    // Check rpra[1].pv = mapped_iova + offset
    uint64_t rpra1_pv = 0;
    memcpy(&rpra1_pv, ctrl + 16, 8);
    assert(rpra1_pv == ((1ULL << 32) | 0x20001000ULL));

    // Simulate DSP writing inline output
    uint32_t fake_res = 0xDEADBEEFu;
    memcpy(ctrl + layout.arg_off[2], &fake_res, 4);
    x1e_cdsp_unpack_outputs(ctrl, &layout, args);
    assert(out_scalar[0] == 0xDEADBEEFu);

    // Check INIT_CREATE_ATTR scalar = (7<<24)|(4<<16)
    const uint32_t sc_create = x1e_cdsp_scalars(0u, X1E_CDSP_RMID_INIT_CREATE_ATTR, 4u, 0u, 0u, 0u);
    assert(sc_create == 0x07040000u);

    // Check INIT_MMAP (4, 2 in, 1 out) and INIT_MEM_MAP (10, 3 in, 1 out) pack/unpack with cid=0
    {
        struct __attribute__((packed)) {
            int32_t  client_id;
            int32_t  fd;
            int32_t  offset;
            uint32_t flags;
            uint64_t vaddrin;
            int32_t  num;
            int32_t  data_len;
        } mem_req = { 101, 7, 0, 0x1000u, 0ULL, 16, 0 };
        struct __attribute__((packed)) { uint64_t addr; uint64_t size; } pg = { (2ULL << 32) | 0x30000000ULL, 0x1000ULL };
        uint64_t vadsp_out = 0ULL;
        X1ECdspPackArg margs[4] = {};
        margs[0] = { &mem_req, sizeof(mem_req), 0, 0, 0, 0, 0 };
        margs[1] = { &pg, sizeof(pg), 0, 0, 0, 0, 0 };
        margs[2] = { &pg, 0u, 0, 0, 0, 0, 0 };
        margs[3] = { &vadsp_out, sizeof(vadsp_out), 0, 0, 0, 0, 0 };
        X1ECdspPackLayout ml{};
        X1ECdspMsg mm{};
        const uint32_t sc_mm = x1e_cdsp_scalars(0u, X1E_CDSP_RMID_INIT_MEM_MAP, 3u, 1u, 0u, 0u);
        assert(sc_mm == 0x0A030100u);
        assert(x1e_cdsp_pack_invoke(ctrl, ctrl_iova, sizeof(ctrl), 0, 102, 0xBEEFULL, X1E_CDSP_HANDLE_INIT, sc_mm,
                                    margs, &ml, &mm) == 0);
        assert(mm.client_id == 0 && mm.handle == X1E_CDSP_HANDLE_INIT);
        const uint64_t fake_vadsp = 0x12345000ULL;
        memcpy(ctrl + ml.arg_off[3], &fake_vadsp, sizeof(fake_vadsp));
        x1e_cdsp_unpack_outputs(ctrl, &ml, margs);
        assert(vadsp_out == fake_vadsp);
    }
    printf("[OK] test_pack_invoke\n");
}

struct MockAppsMem {
    int mapCalls = 0;
    int unmapCalls = 0;
    int32_t lastHeap = -1;
    uint32_t lastLflags = 0;
    uint32_t lastRflags = 0;
    uint64_t lastVin = 0;
    int64_t lastLen = 0;
    uint64_t lastUnmapVadsp = 0;
    int64_t lastUnmapLen = 0;
};

static int mock_mem_map(void *ctx, int32_t heapid, uint32_t lflags, uint32_t rflags,
                        uint64_t vin, int64_t len, uint64_t *out_vapps, uint64_t *out_vadsp) {
    auto *m = static_cast<MockAppsMem *>(ctx);
    m->mapCalls++;
    m->lastHeap = heapid;
    m->lastLflags = lflags;
    m->lastRflags = rflags;
    m->lastVin = vin;
    m->lastLen = len;
    *out_vapps = (2ULL << 32) | 0x20001000ULL;
    *out_vadsp = 0x00000000B0010000ULL;
    return 0;
}

static int mock_mem_unmap(void *ctx, uint64_t vadsp, int64_t len) {
    auto *m = static_cast<MockAppsMem *>(ctx);
    m->unmapCalls++;
    m->lastUnmapVadsp = vadsp;
    m->lastUnmapLen = len;
    return 0;
}

static void test_apps_mem_reverse_rpc() {
    uint8_t inWire[256], outWire[512];
    uint32_t outLen = 0;

    // 1. Without mem_map callback, remotectl_open("apps_mem") must return AEE_EUNSUPPORTED
    {
        X1EAppsStdOps noMemOps{};
        uint32_t hdr[2] = { 9u, 255u };
        const char name[] = "apps_mem";
        X1EFrpcOutBuf ib[2] = {
            { reinterpret_cast<uint8_t *>(hdr), sizeof(hdr) },
            { reinterpret_cast<uint8_t *>(const_cast<char *>(name)), sizeof(name) },
        };
        uint32_t inLen = x1e_frpc_encode_outbufs(2u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&noMemOps, X1E_FRPC_HANDLE_REMOTECTL,
                                                x1e_frpc_scalars(0u, 2u, 2u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_EUNSUPPORTED);
    }

    // 2. With mem_map callback, remotectl_open("apps_mem") returns handle 2
    MockAppsMem mem{};
    X1EAppsStdOps ops{};
    ops.ctx = &mem;
    ops.mem_map = mock_mem_map;
    ops.mem_unmap = mock_mem_unmap;
    {
        uint32_t hdr[2] = { 9u, 255u };
        const char name[] = "apps_mem";
        X1EFrpcOutBuf ib[2] = {
            { reinterpret_cast<uint8_t *>(hdr), sizeof(hdr) },
            { reinterpret_cast<uint8_t *>(const_cast<char *>(name)), sizeof(name) },
        };
        uint32_t inLen = x1e_frpc_encode_outbufs(2u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, X1E_FRPC_HANDLE_REMOTECTL,
                                                x1e_frpc_scalars(0u, 2u, 2u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        uint32_t openHandle = 0, dlRet = 0xFFFFFFFFu;
        memcpy(&openHandle, outWire + 8u, 4u);
        memcpy(&dlRet, outWire + 12u, 4u);
        assert(openHandle == 2u && dlRet == 0u);
    }

    // 3. apps_mem_request_map64 (method 2): 32-byte input with 4-byte pad at +12, 16-byte output
    {
        uint8_t req[32];
        memset(req, 0, sizeof(req));
        int32_t heapid = 25;
        uint32_t lflags = 1u, rflags = 0x1000u;
        uint64_t vin = 0ULL;
        int64_t len = 0x1000;
        memcpy(req + 0, &heapid, 4);
        memcpy(req + 4, &lflags, 4);
        memcpy(req + 8, &rflags, 4);
        memcpy(req + 16, &vin, 8);
        memcpy(req + 24, &len, 8);
        X1EFrpcOutBuf ib[1] = { { req, sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 2u, x1e_frpc_scalars(2u, 1u, 1u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(mem.mapCalls == 1 && mem.lastHeap == 25 && mem.lastRflags == 0x1000u && mem.lastLen == 0x1000);
        X1EFrpcInBuf ob[1]{};
        assert(x1e_frpc_decode_inbufs(1u, outWire, outLen, ob, 1u) == 0);
        assert(ob[0].len == 16u);
        uint64_t vapps = 0, vadsp = 0;
        memcpy(&vapps, ob[0].ptr + 0, 8);
        memcpy(&vadsp, ob[0].ptr + 8, 8);
        assert(vapps == ((2ULL << 32) | 0x20001000ULL) && vadsp == 0xB0010000ULL);
    }

    // 4. apps_mem_request_unmap64 (method 3): 16-byte input, 0 output
    {
        uint8_t req[16];
        uint64_t vadsp = 0xB0010000ULL;
        int64_t len = 0x1000;
        memcpy(req + 0, &vadsp, 8);
        memcpy(req + 8, &len, 8);
        X1EFrpcOutBuf ib[1] = { { req, sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 2u, x1e_frpc_scalars(3u, 1u, 0u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS && outLen == 0u);
        assert(mem.unmapCalls == 1 && mem.lastUnmapVadsp == 0xB0010000ULL && mem.lastUnmapLen == 0x1000);
    }

    // 5. apps_mem_request_map (method 0) & request_unmap (method 1) 32-bit variants
    {
        uint32_t req[5] = { 25u, 0u, 0u, 0u, 0x2000u };
        X1EFrpcOutBuf ib[1] = { { reinterpret_cast<uint8_t *>(req), sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 2u, x1e_frpc_scalars(0u, 1u, 1u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        X1EFrpcInBuf ob[1]{};
        assert(x1e_frpc_decode_inbufs(1u, outWire, outLen, ob, 1u) == 0);
        assert(ob[0].len == 8u);
        uint32_t vapps32 = 0, vadsp32 = 0;
        memcpy(&vapps32, ob[0].ptr + 0, 4);
        memcpy(&vadsp32, ob[0].ptr + 4, 4);
        assert(vapps32 == 0x20001000u && vadsp32 == 0xB0010000u);

        uint32_t ureq[2] = { vadsp32, 0x2000u };
        X1EFrpcOutBuf uib[1] = { { reinterpret_cast<uint8_t *>(ureq), sizeof(ureq) } };
        inLen = x1e_frpc_encode_outbufs(1u, uib, inWire, sizeof(inWire));
        rc = x1e_frpc_dispatch_reverse(&ops, 2u, x1e_frpc_scalars(1u, 1u, 0u),
                                       inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS && mem.unmapCalls == 2 && mem.lastUnmapLen == 0x2000);
    }
    // Bad framing and a short reply buffer must not create a live mapping.
    {
        uint32_t req[5] = { 25u, 0u, 0u, 0u, 0x1000u };
        X1EFrpcOutBuf ib[] = {{ reinterpret_cast<uint8_t *>(req), sizeof(req) }};
        const auto len = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        const auto sc = x1e_frpc_scalars(0u, 1u, 1u);
        assert(x1e_frpc_dispatch_reverse(&ops, 2u, sc, inWire, len, outWire, 15, &outLen)
               == X1E_FRPC_AEE_ENOMEMORY);
        assert(x1e_frpc_dispatch_reverse(&ops, 2u, x1e_frpc_scalars(0u, 1u, 0u),
               inWire, len, outWire, sizeof(outWire), &outLen) == X1E_FRPC_AEE_EBADPARM);
        ops.mem_unmap = nullptr;
        assert(x1e_frpc_dispatch_reverse(&ops, 2u, sc, inWire, len, outWire, sizeof(outWire), &outLen)
               == X1E_FRPC_AEE_EUNSUPPORTED);
        assert(mem.mapCalls == 2 && mem.unmapCalls == 2 && outLen == 0);
    }
    printf("[OK] test_apps_mem_reverse_rpc\n");
}

int main() {
    test_iova_and_pt();
    test_pack_invoke();
    test_apps_mem_reverse_rpc();
    printf("ALL CDSP HOST TESTS PASSED!\n");
    return 0;
}
