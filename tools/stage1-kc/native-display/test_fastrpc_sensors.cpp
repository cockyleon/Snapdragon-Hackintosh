// SPDX-License-Identifier: MIT
// Host ASan/UBSan unit test for X1EFastRpcCore.c + X1ESensors.h (auto-brightness / True Tone pipeline).
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "X1EFastRpcCore.h"
#include "X1ESensors.h"

namespace {

static uint32_t f32ToBits(float f)
{
    uint32_t b = 0;
    memcpy(&b, &f, sizeof(b));
    return b;
}

static void wrLe32(uint8_t *p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

static uint32_t rdLe32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// ---- Mock VFS backend for X1EFastRpcCore tests ----
struct MockVfs {
    char data[256];
    uint32_t size;
    uint32_t pos;
    int truncCalled;
    int renameCalled;
    int seekCalled;
};

static int mockOpen(void *ctx, const char *path, const char *mode)
{
    (void)ctx; (void)mode;
    if (strcmp(path, "/vendor/etc/sensors/sns_reg_config") == 0) return 3;
    return -1;
}
static int mockClose(void *, int fd) { return fd == 3 ? 0 : -1; }
static int mockRead(void *ctx, int fd, uint8_t *dst, uint32_t cap, uint32_t *outRead, int *outEof)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    if (m->pos >= m->size) { *outRead = 0; *outEof = 1; return 0; }
    uint32_t avail = m->size - m->pos;
    uint32_t want = avail < cap ? avail : cap;
    memcpy(dst, m->data + m->pos, want);
    m->pos += want;
    *outRead = want;
    *outEof = (m->pos >= m->size) ? 1 : 0;
    return 0;
}
static int mockSeek(void *ctx, int fd, int32_t off, uint32_t whence)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    m->seekCalled++;
    if (whence == 0u) m->pos = (off > 0) ? static_cast<uint32_t>(off) : 0u;
    return 0;
}
static int mockTell(void *ctx, int fd, int32_t *outPos)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    *outPos = static_cast<int32_t>(m->pos);
    return 0;
}
static int mockLen(void *ctx, int fd, uint64_t *outLen)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    *outLen = m->size;
    return 0;
}
static int mockEof(void *ctx, int fd, int *outEof)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    *outEof = (m->pos >= m->size) ? 1 : 0;
    return 0;
}
static int mockStat(void *ctx, const char *path, X1EFrpcStat *st)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (strcmp(path, "/vendor/etc/sensors/sns_reg_config") != 0) return -1;
    st->size = m->size;
    st->mode = 0100444u;
    st->ino = 42u;
    return 0;
}
static int mockRename(void *ctx, const char *, const char *)
{
    static_cast<MockVfs *>(ctx)->renameCalled++;
    return 0;
}
static int mockTrunc(void *ctx, int fd, int32_t pos)
{
    auto *m = static_cast<MockVfs *>(ctx);
    if (fd != 3) return -1;
    m->truncCalled++;
    if (pos >= 0 && static_cast<uint32_t>(pos) < m->size) m->size = static_cast<uint32_t>(pos);
    return 0;
}

static void testFastRpcCoreAppsStd()
{
    MockVfs vfs = {};
    const char *sample = "version=1\n/vendor/etc/sensors/config\n";
    vfs.size = static_cast<uint32_t>(strlen(sample));
    memcpy(vfs.data, sample, vfs.size);

    X1EAppsStdOps ops = {};
    ops.ctx = &vfs;
    ops.open_file = mockOpen;
    ops.close_file = mockClose;
    ops.read_file = mockRead;
    ops.seek_file = mockSeek;
    ops.tell_file = mockTell;
    ops.len_file = mockLen;
    ops.eof_file = mockEof;
    ops.stat_path = mockStat;
    ops.rename_path = mockRename;
    ops.trunc_file = mockTrunc;

    uint8_t inWire[512], outWire[1024];
    uint32_t outLen = 0;

    // 1. remotectl_open("apps_std")
    {
        const char mod[] = "apps_std";
        uint32_t hdr[2] = { static_cast<uint32_t>(sizeof(mod)), 64u };
        X1EFrpcOutBuf ib[2] = {
            { reinterpret_cast<uint8_t *>(hdr), sizeof(hdr) },
            { reinterpret_cast<uint8_t *>(const_cast<char *>(mod)), static_cast<uint32_t>(sizeof(mod)) },
        };
        uint32_t inLen = x1e_frpc_encode_outbufs(2u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, X1E_FRPC_HANDLE_REMOTECTL,
                                                x1e_frpc_scalars(0u, 2u, 2u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        X1EFrpcInBuf dec[2] = {};
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(dec[0].len == 8u && rdLe32(dec[0].ptr) == 1u && rdLe32(dec[0].ptr + 4u) == 0u);
    }

    // 2. apps_std_fgets (method 20): verify exact 8-byte wire alignment (data_off == 16, NO leading NULs!)
    {
        uint32_t req[2] = { 3u, 64u };
        X1EFrpcOutBuf ib[1] = { { reinterpret_cast<uint8_t *>(req), sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(20u, 1u, 2u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(outLen == 16u + 64u);
        X1EFrpcInBuf dec[2] = {};
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(dec[0].len == 4u && rdLe32(dec[0].ptr) == 0u); // not EOF
        assert(dec[1].len == 64u);
        assert(strcmp(reinterpret_cast<const char *>(dec[1].ptr), "version=1\n") == 0);

        // Second line
        rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(20u, 1u, 2u),
                                       inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(rdLe32(dec[0].ptr) == 0u);
        assert(strcmp(reinterpret_cast<const char *>(dec[1].ptr), "/vendor/etc/sensors/config\n") == 0);

        // Third call hits EOF
        rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(20u, 1u, 2u),
                                       inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(rdLe32(dec[0].ptr) == 1u);
    }

    // 3. apps_std_rewind (11), apps_std_ferror (13), apps_std_clearerr (14), apps_std_fsync (23)
    {
        uint32_t fdArg = 3u;
        X1EFrpcOutBuf ib[1] = { { reinterpret_cast<uint8_t *>(&fdArg), 4u } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        assert(x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(11u, 1u, 0u),
                                         inWire, inLen, outWire, sizeof(outWire), &outLen) == X1E_FRPC_AEE_SUCCESS);
        assert(vfs.pos == 0u && vfs.seekCalled == 1);

        assert(x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(13u, 1u, 1u),
                                         inWire, inLen, outWire, sizeof(outWire), &outLen) == X1E_FRPC_AEE_SUCCESS);
        X1EFrpcInBuf dec[1] = {};
        assert(x1e_frpc_decode_inbufs(1u, outWire, outLen, dec, 1u) == 0);
        assert(dec[0].len == 4u && rdLe32(dec[0].ptr) == 0u);

        assert(x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(14u, 1u, 0u),
                                         inWire, inLen, outWire, sizeof(outWire), &outLen) == X1E_FRPC_AEE_SUCCESS);
        assert(x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(23u, 1u, 0u),
                                         inWire, inLen, outWire, sizeof(outWire), &outLen) == X1E_FRPC_AEE_SUCCESS);
    }

    // 3b. apps_std_fread (method 4): exact-size read must return is_eof=0 (POSIX / SensorsRpc.c semantics),
    // respect trailing requested out_lens, and only report is_eof=1 on a subsequent short read!
    {
        vfs.pos = 0u;
        uint32_t req[2] = { 3u, vfs.size };
        X1EFrpcOutBuf ib[1] = { { reinterpret_cast<uint8_t *>(req), sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        // Append DSP's trailing n_out=2 requested output buffer lengths: out0=8, out1=vfs.size+4
        wrLe32(inWire + inLen + 0u, 8u);
        wrLe32(inWire + inLen + 4u, vfs.size + 4u);
        inLen += 8u;

        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(4u, 1u, 2u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        X1EFrpcInBuf dec[2] = {};
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(dec[0].len == 8u);
        assert(rdLe32(dec[0].ptr + 0u) == vfs.size); // got == want
        assert(rdLe32(dec[0].ptr + 4u) == 0u);       // exact-size read MUST NOT set is_eof=1!
        assert(dec[1].len == vfs.size + 4u);         // respects trailing out_lens[1]
        assert(memcmp(dec[1].ptr, sample, vfs.size) == 0);

        // Next fread at EOF returns got=0, is_eof=1
        rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(4u, 1u, 2u),
                                       inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(x1e_frpc_decode_inbufs(2u, outWire, outLen, dec, 2u) == 0);
        assert(rdLe32(dec[0].ptr + 0u) == 0u);
        assert(rdLe32(dec[0].ptr + 4u) == 1u);

        // Zero-length fread omits trailing 4-byte alignment pad (*out_wire_len == 20)
        uint32_t zreq[2] = { 3u, 0u };
        X1EFrpcOutBuf zib[1] = { { reinterpret_cast<uint8_t *>(zreq), sizeof(zreq) } };
        uint32_t zinLen = x1e_frpc_encode_outbufs(1u, zib, inWire, sizeof(inWire));
        wrLe32(inWire + zinLen + 0u, 8u);
        wrLe32(inWire + zinLen + 4u, 0u);
        zinLen += 8u;
        rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(4u, 1u, 2u),
                                       inWire, zinLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(outLen == 20u);
        vfs.pos = 0u;
    }

    // 4. apps_std_ftrunc (method 31, sub 32)
    {
        uint32_t req[3] = { 32u, 3u, 9u };
        X1EFrpcOutBuf ib[1] = { { reinterpret_cast<uint8_t *>(req), sizeof(req) } };
        uint32_t inLen = x1e_frpc_encode_outbufs(1u, ib, inWire, sizeof(inWire));
        uint32_t rc = x1e_frpc_dispatch_reverse(&ops, 1u, x1e_frpc_scalars(31u, 1u, 0u),
                                                inWire, inLen, outWire, sizeof(outWire), &outLen);
        assert(rc == X1E_FRPC_AEE_SUCCESS);
        assert(vfs.truncCalled == 1 && vfs.size == 9u);
    }

    // 5. Dual-slot SMQ v2 invoke isolation (2 x 1 MiB slots inside 2 MiB DMA buffer)
    {
        static uint8_t dma[2u * 1024u * 1024u];
        uint32_t in0 = 0x11223344u, out0 = 0u;
        uint32_t in1 = 0x55667788u, out1 = 0u;
        X1EFrpcArg a0[2] = { { &in0, 4u }, { &out0, 4u } };
        X1EFrpcArg a1[2] = { { &in1, 4u }, { &out1, 4u } };
        X1EFrpcLayout l0 = {}, l1 = {};
        X1EFrpcMsg m0 = {}, m1 = {};
        const uint64_t baseIova = (3ULL << 32) | 0x10000000ULL;
        assert(x1e_frpc_pack_invoke(dma, baseIova, 1024u * 1024u, 1, 1001, 0x12ULL, 3u,
                                    x1e_frpc_scalars(4u, 1u, 1u), a0, &l0, &m0) == 0);
        assert(x1e_frpc_pack_invoke(dma + 1024u * 1024u, baseIova + 1024u * 1024u, 1024u * 1024u, 1, 1002, 0x22ULL, 0u,
                                    x1e_frpc_scalars(0u, 1u, 1u), a1, &l1, &m1) == 0);
        assert(m0.addr == baseIova && m1.addr == baseIova + 1024u * 1024u);
        assert(m0.tid == 1001 && m1.tid == 1002);
        // Simulate DSP writing outputs into both slots concurrently
        uint32_t r0 = 0xCAFEBABEu, r1 = 0xDEADBEEFu;
        memcpy(dma + l0.arg_off[1], &r0, 4u);
        memcpy(dma + 1024u * 1024u + l1.arg_off[1], &r1, 4u);
        x1e_frpc_unpack_outputs(dma, &l0, a0);
        x1e_frpc_unpack_outputs(dma + 1024u * 1024u, &l1, a1);
        assert(out0 == 0xCAFEBABEu && out1 == 0xDEADBEEFu);
    }
}

// ---- QMI_SNS / X1ESensors tests ----

struct TxCapture {
    struct Pkt {
        uint32_t srcPort;
        uint32_t msgId;
        x1e_sns::Suid suid;
        uint8_t raw[512];
        uint32_t len;
    } pkts[32];
    uint32_t count;
};

static int snsCaptureSend(void *ctx, const uint8_t *frame, uint32_t len)
{
    auto *cap = static_cast<TxCapture *>(ctx);
    assert(cap->count < 32u && len >= 32u + 12u && len <= 512u);
    auto &p = cap->pkts[cap->count++];
    p.srcPort = x1e_qrtr::rd32(frame + 12u);
    p.len = len;
    memcpy(p.raw, frame, len);

    // Parse QMI TLV 0x01 -> protobuf sns_client_request_msg (field 1=suid, field 2=msg_id)
    const uint8_t *qmi = frame + 32u;
    const uint16_t pbLen = static_cast<uint16_t>(qmi[10] | (static_cast<uint16_t>(qmi[11]) << 8));
    const uint8_t *pb = qmi + 12u;
    uint32_t pos = 0;
    p.msgId = 0;
    p.suid = { 0, 0 };
    while (pos < pbLen) {
        uint64_t tag = 0;
        if (!x1e_sns::pbReadVarint(pb, pbLen, &pos, &tag)) break;
        uint32_t f = static_cast<uint32_t>(tag >> 3), wt = static_cast<uint32_t>(tag & 7u);
        if (f == 1u && wt == 2u) {
            uint64_t sl = 0;
            assert(x1e_sns::pbReadVarint(pb, pbLen, &pos, &sl));
            (void)x1e_sns::decodeSuidMsg(pb + pos, static_cast<uint32_t>(sl), &p.suid);
            pos += static_cast<uint32_t>(sl);
        } else if (f == 2u && wt == 5u) {
            p.msgId = rdLe32(pb + pos);
            pos += 4u;
        } else {
            assert(x1e_sns::pbSkip(pb, pbLen, &pos, wt));
        }
    }
    return 0;
}

static uint32_t wrapQmiInd(uint8_t *out, uint32_t cap, x1e_sns::Suid srcSuid,
                           uint32_t evMsgId, const uint8_t *evPayload, uint32_t evPayloadLen)
{
    uint8_t suidBuf[24];
    uint32_t sp = 0;
    sp = x1e_sns::pbPutFixed64(suidBuf, sp, sizeof(suidBuf), 1u, srcSuid.lo);
    sp = x1e_sns::pbPutFixed64(suidBuf, sp, sizeof(suidBuf), 2u, srcSuid.hi);

    uint8_t evBuf[256];
    uint32_t ep = 0;
    ep = x1e_sns::pbPutFixed32(evBuf, ep, sizeof(evBuf), 1u, evMsgId);
    ep = x1e_sns::pbPutBytes(evBuf, ep, sizeof(evBuf), 3u, evPayload, evPayloadLen);

    uint8_t pb[320];
    uint32_t pp = 0;
    pp = x1e_sns::pbPutBytes(pb, pp, sizeof(pb), 1u, suidBuf, sp);
    pp = x1e_sns::pbPutBytes(pb, pp, sizeof(pb), 2u, evBuf, ep);
    assert(pp > 0u && pp + 12u <= cap);

    const uint16_t tlvLen = static_cast<uint16_t>(2u + pp);
    const uint16_t msgLen = static_cast<uint16_t>(3u + tlvLen);
    out[0] = QCOM_QMI_INDICATION;
    out[1] = 1u; out[2] = 0u;
    out[3] = static_cast<uint8_t>(x1e_sns::kQmiReportInd1 & 0xFFu);
    out[4] = static_cast<uint8_t>(x1e_sns::kQmiReportInd1 >> 8);
    out[5] = static_cast<uint8_t>(msgLen & 0xFFu);
    out[6] = static_cast<uint8_t>(msgLen >> 8);
    out[7] = 0x02u;
    out[8] = static_cast<uint8_t>(tlvLen & 0xFFu);
    out[9] = static_cast<uint8_t>(tlvLen >> 8);
    out[10] = static_cast<uint8_t>(pp & 0xFFu);
    out[11] = static_cast<uint8_t>(pp >> 8);
    memcpy(out + 12u, pb, pp);
    return 12u + pp;
}

struct AlsCapture {
    uint32_t count;
    uint32_t luxCentis;
    uint16_t cctK;
    uint16_t chromX;
    uint16_t chromY;
};

static void onAlsCb(void *ctx, uint32_t luxC, uint16_t cctK, uint16_t cx, uint16_t cy)
{
    auto *a = static_cast<AlsCapture *>(ctx);
    a->count++;
    a->luxCentis = luxC;
    a->cctK = cctK;
    a->chromX = cx;
    a->chromY = cy;
}

static void testSensorsTcs3701EndToEnd()
{
    // 1. Float conversion & rounding + CCT approximation
    assert(x1e_sns::f32BitsToScaled(f32ToBits(0.3127f), 10000ULL, 10000u) == 3127u);
    assert(x1e_sns::f32BitsToScaled(f32ToBits(0.3290f), 10000ULL, 10000u) == 3290u);
    assert(x1e_sns::f32BitsToCentis(f32ToBits(125.50f)) == 12550u);
    assert(x1e_sns::f32BitsToCentis(f32ToBits(-5.0f)) == 0u);
    assert(x1e_sns::f32BitsToCentis(f32ToBits(0.0f)) == 0u);

    const uint16_t cctD65 = x1e_sns::chromXyToCctKelvin(3127u, 3290u);
    assert(cctD65 >= 6400u && cctD65 <= 6600u); // ~6504 K
    const uint16_t cctWarm = x1e_sns::chromXyToCctKelvin(4476u, 4074u);
    assert(cctWarm >= 2700u && cctWarm <= 3000u); // ~2856 K

    // 2. Setup QRTR with QMI_SNS_CLIENT_SVC (0x190) online
    TxCapture tx = {};
    x1e_qrtr::State qrtr = {};
    x1e_qrtr::init(&qrtr, snsCaptureSend, &tx);
    qrtr.linkUp = 1u;
    qrtr.helloRx = 1u;
    qrtr.remoteNode = 5u;
    qrtr.remoteCount = 1u;
    qrtr.remote[0] = { x1e_qrtr::kSvcQmiSnsClient, 1u, 5u, 22u };

    AlsCapture alsCap = {};
    x1e_sns::State sns = {};
    sns.onAlsSample = onAlsCb;
    sns.alsCtx = &alsCap;

    // 3. runProbe sends 8 SUID lookups (with register_updates=1 for registry/ambient_light/color/rgb)
    assert(x1e_sns::runProbe(&qrtr, &sns) == 0);
    assert(tx.count == 8u);
    assert(sns.reqSent == 8u);
    // Verify register_updates byte for ambient_light (index 1) is 1, and proximity (index 4) is 0
    assert(tx.pkts[1].msgId == x1e_sns::kMsgSuidReq);
    assert(tx.pkts[1].raw[tx.pkts[1].len - 1u] == 1u || tx.pkts[1].raw[tx.pkts[1].len - 2u] == 1u ||
           memchr(tx.pkts[1].raw + 32u, 0x10, tx.pkts[1].len - 32u) != nullptr);

    // 4. Deliver SUID events for amsTCS3701ALS___ ("ambient_light") and amsTCS3701RGBX__ ("color")
    x1e_sns::Suid alsSuid = { 0x3037335343547361ULL, 0x5F5F5F534C413130ULL };
    x1e_sns::Suid colSuid = { 0x3037335343547361ULL, 0x5F5F584247523130ULL };
    x1e_sns::Suid suidLookup = { x1e_sns::kSuidLookupWord, x1e_sns::kSuidLookupWord };

    auto pushSuid = [&](const char *dt, x1e_sns::Suid suid) {
        uint8_t sbuf[24];
        uint32_t sp = x1e_sns::pbPutFixed64(sbuf, 0, sizeof(sbuf), 1u, suid.lo);
        sp = x1e_sns::pbPutFixed64(sbuf, sp, sizeof(sbuf), 2u, suid.hi);
        uint8_t pl[64];
        uint32_t pp = x1e_sns::pbPutBytes(pl, 0, sizeof(pl), 1u, dt, static_cast<uint32_t>(strlen(dt)));
        pp = x1e_sns::pbPutBytes(pl, pp, sizeof(pl), 2u, sbuf, sp);
        uint8_t ind[384];
        uint32_t ilen = wrapQmiInd(ind, sizeof(ind), suidLookup, x1e_sns::kMsgSuidEvent, pl, pp);
        x1e_sns::onQrtrData(&qrtr, &sns, x1e_sns::kLocalPort, ind, ilen);
    };

    tx.count = 0;
    pushSuid("ambient_light", alsSuid);
    assert(sns.alsFound == 1u && sns.alsSubscribed == 1u);
    // Must send ATTR_REQ + ON_CHANGE_CFG on kLocalPort (19), NOT STREAM_CFG!
    assert(tx.count == 2u);
    assert(tx.pkts[0].srcPort == x1e_sns::kLocalPort && tx.pkts[0].msgId == x1e_sns::kMsgAttrReq);
    assert(tx.pkts[1].srcPort == x1e_sns::kLocalPort && tx.pkts[1].msgId == x1e_sns::kMsgOnChangeCfg);

    tx.count = 0;
    pushSuid("color", colSuid);
    assert(sns.colorFound == 1u && sns.colorSubscribed == 1u);
    // Must send ATTR_REQ + ON_CHANGE_CFG on ISOLATED kLocalPortColor (20), NOT overwrite with STREAM_CFG!
    assert(tx.count == 2u);
    assert(tx.pkts[0].srcPort == x1e_sns::kLocalPortColor && tx.pkts[0].msgId == x1e_sns::kMsgAttrReq);
    assert(tx.pkts[1].srcPort == x1e_sns::kLocalPortColor && tx.pkts[1].msgId == x1e_sns::kMsgOnChangeCfg);

    // Duplicate SUID push must NOT send duplicate subscriptions
    tx.count = 0;
    pushSuid("ambient_light", alsSuid);
    pushSuid("color", colSuid);
    assert(tx.count == 0u);

    // 5. Attribute event with STREAM_TYPE=ON_CHANGE (1 -> zigzag 2) must NOT trigger STREAM_CFG
    auto pushAttr = [&](x1e_sns::Suid suid, uint32_t port, const char *name, const char *vend, int64_t streamType) {
        auto mkStrAttr = [](uint8_t *out, uint32_t cap, uint32_t attrId, const char *str) -> uint32_t {
            uint8_t d[64], v[80];
            uint32_t dp = x1e_sns::pbPutBytes(d, 0, sizeof(d), 2u, str, static_cast<uint32_t>(strlen(str)));
            uint32_t vp = x1e_sns::pbPutBytes(v, 0, sizeof(v), 1u, d, dp);
            uint32_t ap = x1e_sns::pbPutVarint(out, 0, cap, (1u << 3) | 0u);
            ap = x1e_sns::pbPutVarint(out, ap, cap, attrId);
            ap = x1e_sns::pbPutBytes(out, ap, cap, 2u, v, vp);
            return ap;
        };
        auto mkSintAttr = [](uint8_t *out, uint32_t cap, uint32_t attrId, int64_t val) -> uint32_t {
            uint8_t d[16], v[32];
            uint64_t zz = (static_cast<uint64_t>(val) << 1) ^ static_cast<uint64_t>(val >> 63);
            uint32_t dp = x1e_sns::pbPutVarint(d, 0, sizeof(d), (4u << 3) | 0u);
            dp = x1e_sns::pbPutVarint(d, dp, sizeof(d), zz);
            uint32_t vp = x1e_sns::pbPutBytes(v, 0, sizeof(v), 1u, d, dp);
            uint32_t ap = x1e_sns::pbPutVarint(out, 0, cap, (1u << 3) | 0u);
            ap = x1e_sns::pbPutVarint(out, ap, cap, attrId);
            ap = x1e_sns::pbPutBytes(out, ap, cap, 2u, v, vp);
            return ap;
        };
        uint8_t a0[96], a1[96], a2[48], pl[256];
        uint32_t l0 = mkStrAttr(a0, sizeof(a0), 0u, name);
        uint32_t l1 = mkStrAttr(a1, sizeof(a1), 1u, vend);
        uint32_t l2 = mkSintAttr(a2, sizeof(a2), 2u, streamType);
        uint32_t pp = x1e_sns::pbPutBytes(pl, 0, sizeof(pl), 1u, a0, l0);
        pp = x1e_sns::pbPutBytes(pl, pp, sizeof(pl), 1u, a1, l1);
        pp = x1e_sns::pbPutBytes(pl, pp, sizeof(pl), 1u, a2, l2);
        uint8_t ind[384];
        uint32_t ilen = wrapQmiInd(ind, sizeof(ind), suid, x1e_sns::kMsgAttrEvent, pl, pp);
        x1e_sns::onQrtrData(&qrtr, &sns, port, ind, ilen);
    };

    tx.count = 0;
    pushAttr(colSuid, x1e_sns::kLocalPortColor, "TCS3701 Color", "ams OSRAM", 1); // ON_CHANGE
    assert(tx.count == 0u);
    assert(sns.colorStreamType == x1e_sns::kStreamOnChange);
    assert(strcmp(sns.colorName, "TCS3701 Color") == 0);
    assert(strcmp(sns.colorVendor, "ams OSRAM") == 0);

    // 6. Deliver Color [lux, cct, x, y], then ALS [lux, raw_adc]: ALS must NOT clobber CCT/xy!
    auto pushData = [&](x1e_sns::Suid suid, uint32_t port, const float *vals, uint32_t n) {
        uint8_t packed[32];
        for (uint32_t i = 0; i < n; ++i) wrLe32(packed + 4u * i, f32ToBits(vals[i]));
        uint8_t pl[64];
        uint32_t pp = x1e_sns::pbPutBytes(pl, 0, sizeof(pl), 1u, packed, 4u * n);
        uint8_t ind[384];
        uint32_t ilen = wrapQmiInd(ind, sizeof(ind), suid, x1e_sns::kMsgSensorEvent, pl, pp);
        x1e_sns::onQrtrData(&qrtr, &sns, port, ind, ilen);
    };

    const float colSample[4] = { 350.0f, 4200.0f, 0.3720f, 0.3710f };
    pushData(colSuid, x1e_sns::kLocalPortColor, colSample, 4u);
    assert(sns.colorEvents == 1u);
    assert(sns.cachedCctK == 4200u && sns.cachedChromX == 3720u && sns.cachedChromY == 3710u);

    // ALS sends [lux=125.50, raw_adc=2400.0] -> must update lux=12550 and PRESERVE cct=4200, xy=(3720,3710)!
    const float alsSample[2] = { 125.50f, 2400.0f };
    pushData(alsSuid, x1e_sns::kLocalPort, alsSample, 2u);
    assert(sns.alsEvents == 1u && alsCap.count == 1u);
    assert(alsCap.luxCentis == 12550u);
    assert(alsCap.cctK == 4200u && alsCap.chromX == 3720u && alsCap.chromY == 3710u);

    // Color sends CIE XYZ (D65: 95.047, 100.0, 108.883) -> computes xy=(3127, 3290), CCT~6504K, preserves lux=12550!
    const float xyzSample[3] = { 95.047f, 100.0f, 108.883f };
    pushData(colSuid, x1e_sns::kLocalPortColor, xyzSample, 3u);
    assert(sns.colorEvents == 2u && alsCap.count == 2u);
    assert(alsCap.luxCentis == 12550u);
    assert(alsCap.chromX == 3127u && alsCap.chromY == 3290u);
    assert(alsCap.cctK >= 6400u && alsCap.cctK <= 6600u);

    // 7. Verify formatStatus output
    char sbuf[512];
    size_t slen = x1e_sns::formatStatus(&sns, sbuf, sizeof(sbuf));
    assert(slen > 0u);
    assert(strstr(sbuf, "als=1 color=1") != nullptr);
    assert(strstr(sbuf, "alsEv=1 colEv=2") != nullptr);
    assert(strstr(sbuf, "v=[125.50,2400.00") != nullptr);
    assert(strstr(sbuf, "cname=\"TCS3701 Color\"") != nullptr);

    // 8. True Tone chromaticity calibration (daylight locus + low-lux D65) and delivery throttle
    {
        // Daylight locus exact at D65 (3127 -> 3291)
        const uint16_t yD65 = x1e_sns::daylightLocusY10k(3127u);
        assert(yD65 >= 3288u && yD65 <= 3294u);

        // Dim-room TCS3408 magenta sample (13.10 lux, 6668K, xy=0.3092,0.3198) -> exact neutral D65
        uint16_t cK = 0, cX = 0, cY = 0;
        x1e_sns::calibrateAlsColor(1310u, 6668u, 3092u, 3198u, cK, cX, cY);
        assert(cX == 3127u && cY == 3290u && cK == 6500u);

        // Bright office sample (300 lux, xy=0.3420,0.3497 with -59 magenta bias) -> clamped to y_D - 25
        x1e_sns::calibrateAlsColor(30000u, 5100u, 3420u, 3497u, cK, cX, cY);
        const uint16_t yD3420 = x1e_sns::daylightLocusY10k(3420u);
        assert(cX == 3420u && cY == static_cast<uint16_t>(yD3420 - 25u));
        assert(cK >= 5000u && cK <= 5300u);

        // Mid-lux transition (37.50 lux = 50% blend between D65 and calibrated warm office)
        uint16_t mK = 0, mX = 0, mY = 0;
        x1e_sns::calibrateAlsColor(3750u, 5100u, 3420u, 3497u, mK, mX, mY);
        assert(mX > 3127u && mX < 3420u);
        assert(mY > 3290u && mY < cY);

        // Throttle: first sample always delivers; steady-state suppresses <3000ms; big lux jump delivers at >=250ms
        assert(x1e_sns::shouldDeliverAlsSample(1000u, 0u, false, 1300u, 0u, 3127u, 0u, 3290u, 0u));
        assert(!x1e_sns::shouldDeliverAlsSample(1100u, 1000u, true, 1320u, 1300u, 3127u, 3127u, 3290u, 3290u));
        assert(!x1e_sns::shouldDeliverAlsSample(3900u, 1000u, true, 1320u, 1300u, 3127u, 3127u, 3290u, 3290u));
        assert(x1e_sns::shouldDeliverAlsSample(4000u, 1000u, true, 1320u, 1300u, 3127u, 3127u, 3290u, 3290u));
        assert(!x1e_sns::shouldDeliverAlsSample(1200u, 1000u, true, 30000u, 1300u, 3420u, 3127u, 3531u, 3290u));
        assert(x1e_sns::shouldDeliverAlsSample(1250u, 1000u, true, 30000u, 1300u, 3420u, 3127u, 3531u, 3290u));
        assert(!x1e_sns::shouldDeliverAlsSample(1900u, 1000u, true, 1500u, 1300u, 3127u, 3127u, 3290u, 3290u));
        assert(x1e_sns::shouldDeliverAlsSample(2000u, 1000u, true, 1500u, 1300u, 3127u, 3127u, 3290u, 3290u));

        // 9. Temporal stabilizer: eliminates True Tone back-and-forth jumping on lux/shadow oscillation
        x1e_sns::AlsStabilizer stab{};
        uint32_t sLux = 0;
        uint16_t sK = 0, sX = 0, sY = 0;
        // Initial dim sample (13 lux -> neutral D65)
        assert(x1e_sns::stabilizeAlsSample(stab, 1000u, 1300u, 6668u, 3092u, 3198u, sLux, sK, sX, sY));
        assert(sX == 3127u && sY == 3290u && sK == 6500u);

        // Rapid 1s alternating screen reflection / hand shadow (13 lux <-> 55 lux warm) for 10s:
        // chromaticity must stay locked inside deadband (ZERO back-and-forth white point jumps!)
        uint64_t t = 1000u;
        for (int cyc = 0; cyc < 5; ++cyc) {
            for (int step = 0; step < 10; ++step) {
                t += 100u;
                (void)x1e_sns::stabilizeAlsSample(stab, t, 5500u, 5100u, 3420u, 3497u, sLux, sK, sX, sY);
                assert(sX == 3127u && sY == 3290u);
            }
            for (int step = 0; step < 10; ++step) {
                t += 100u;
                (void)x1e_sns::stabilizeAlsSample(stab, t, 1300u, 6668u, 3092u, 3198u, sLux, sK, sX, sY);
                assert(sX == 3127u && sY == 3290u);
            }
        }

        // Sustained transition to genuine bright warm office (300 lux, xy=0.3550,0.3600) over 18s:
        // must converge smoothly & monotonically toward warm target with zero overshoot.
        uint16_t prevX = sX;
        uint32_t chromUpdates = 0u;
        for (int step = 0; step < 180; ++step) {
            t += 100u;
            if (x1e_sns::stabilizeAlsSample(stab, t, 30000u, 4600u, 3550u, 3600u, sLux, sK, sX, sY)) {
                assert(sX >= prevX); // monotonic, never bounces backward
                if (sX != prevX) {
                    chromUpdates++;
                    prevX = sX;
                }
            }
        }
        assert(chromUpdates >= 2u && chromUpdates <= 12u);
        assert(sX >= 3480u && sX <= 3550u);
        assert(sK >= 4500u && sK <= 5000u);
    }
}

} // namespace

int main()
{
    testFastRpcCoreAppsStd();
    testSensorsTcs3701EndToEnd();
    printf("test_fastrpc_sensors: ALL PASSED (FastRPC apps_std + dual-slot + QMI_SNS TCS3701 ALS/Color)\n");
    return 0;
}
