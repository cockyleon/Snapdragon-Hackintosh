/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef X1E_W8A8_TILES_H
#define X1E_W8A8_TILES_H
#include <stddef.h>
#include <stdint.h>

/* HMX :cm uses contiguous 32-byte rows in both the input and output planes.
 * The two VTCM bias banks and the output shift follow the v73 convention
 * documented by ggml-hexagon (MIT), hmx-utils.h and hmx-w8a8-utils.h. */
static inline void x1e_w8a8_pack_u8_tiles(uint8_t *dst, const uint8_t *src,
                                         uint32_t start, uint32_t rows, uint32_t K) {
    const uint32_t nk = (K + 31u) / 32u;
    for (uint32_t r = 0; r < rows; ++r) {
        uint8_t *base = dst + (size_t)(r / 64u) * nk * 2048u + (r % 64u) * 32u;
        const uint8_t *row = src + (size_t)(start + r) * K;
        for (uint32_t k = 0; k < K; k += 32u) {
            uint8_t *tile = base + (size_t)(k / 32u) * 2048u;
            if (K - k >= 32u) {
                __builtin_memcpy(tile, row + k, 32u);
            } else {
                __builtin_memset(tile, 0, 32u);
                __builtin_memcpy(tile, row + k, K - k);
            }
        }
    }
    if (rows % 64u) {
        for (uint32_t t = 0; t < nk; ++t)
            __builtin_memset(dst + ((size_t)(rows / 64u) * nk + t) * 2048u + (rows % 64u) * 32u,
                             0, (64u - rows % 64u) * 32u);
    }
}

/* Four consecutive K bytes per output lane. Pack and measure the actual
 * column bound together so small weights do not lose the low ten bits. */
static inline uint32_t x1e_w8a8_pack_s8_tiles(int8_t *dst, const int8_t *src,
                                             uint32_t N, uint32_t K, uint32_t trans,
                                             int32_t *sums) {
    const uint32_t nk = (K + 31u) / 32u;
    uint32_t max_l1 = 0;
    for (uint32_t n = 0; n < ((N + 31u) & ~31u); ++n) {
        int32_t sum = 0;
        uint32_t l1 = 0;
        int8_t *col = dst + (size_t)(n / 32u) * nk * 1024u + (n % 32u) * 4u;
        for (uint32_t k = 0; k < nk * 32u; k += 4u) {
            int8_t v[4] = {0};
            if (n < N && trans && k + 4u <= K) {
                __builtin_memcpy(v, src + (size_t)n * K + k, 4u);
            } else if (n < N) {
                for (uint32_t i = 0; i < 4u && k + i < K; ++i)
                    v[i] = trans ? src[(size_t)n * K + k + i] : src[(size_t)(k + i) * N + n];
            }
            __builtin_memcpy(col + (size_t)(k / 4u) * 128u, v, 4u);
            for (unsigned i = 0; i < 4u; ++i) {
                sum += v[i];
                l1 += (uint32_t)(v[i] < 0 ? -v[i] : v[i]);
            }
        }
        sums[n] = sum;
        if (l1 > max_l1) max_l1 = l1;
    }
    return max_l1;
}

static inline uint32_t x1e_w8a8_shift(uint32_t l1, uint32_t raw_u8) {
    uint32_t p = 0;
    while (l1 >= ((raw_u8 ? 128u : 256u) << p)) ++p;
    return p;
}

static inline int32_t x1e_w8a8_bias(uint32_t p, int32_t sum, uint32_t raw_u8) {
    return (32768 << p) + ((1 << p) >> 1) - (raw_u8 ? 0 : 128 * sum);
}
#endif
