/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Portable model of the W8A8 packing and accumulator conversion. No DSP required. */
#include "npu_w8a8_tiles.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(unsigned m, unsigned n, unsigned k, unsigned raw, unsigned trans) {
    unsigned nk = (k + 31) / 32, np = (n + 31) & ~31u, mp = (m + 63) & ~63u;
    uint8_t *a = malloc((m+1)*k), *at = malloc(mp*nk*32);
    int8_t *b = malloc(n*k), *bt = malloc(np*nk*32);
    int32_t *sum = malloc(np*sizeof(*sum));
    assert(a && at && b && bt && sum);
    memset(at, 0xaa, mp*nk*32);
    for (unsigned i = 0; i < m*k; ++i)
        a[k+i] = raw ? (i*5u)%13u : (uint8_t)(((int)(i%9)-4)*31.75f + 128.5f);
    for (unsigned i = 0; i < n*k; ++i) b[i] = (int)((i*3u)%7u)-3;
    x1e_w8a8_pack_u8_tiles(at, a, 1, m, k);
    unsigned l1 = x1e_w8a8_pack_s8_tiles(bt, b, n, k, trans, sum);
    unsigned p = x1e_w8a8_shift(l1, raw);
    double worst = 0;
    for (unsigned r = 0; r < mp; ++r) {
        for (unsigned c = 0; c < np; ++c) {
            int acc = x1e_w8a8_bias(p, sum[c], raw);
            double ref = 0;
            for (unsigned t = 0; t < nk*32; ++t) {
                unsigned u = at[((r/64)*nk+t/32)*2048+(r%64)*32+t%32];
                int w = bt[((c/32)*nk+t/32)*1024+(t%32)/4*128+(c%32)*4+t%4];
                assert(u == (r<m && t<k ? a[(r+1)*k+t] : 0));
                assert(w == (c<n && t<k ? b[trans ? c*k+t : t*n+c] : 0));
                acc += (int)u*w;
                if (r<m && t<k) ref += (raw ? (double)u : ((int)((r*k+t)%9)-4)*0.25)*w;
            }
            if (r >= m || c >= n) continue;
            assert(acc >= 0 && (acc >> p) < 65536);
            double result = ((acc >> p) - 32768) * (1<<p) / (raw ? 1.0 : 127.0);
            double err = fabs(result-ref)*(raw ? 0.002 : 0.02);
            if (err > worst) worst = err;
        }
    }
    printf("%ux%ux%u u8=%u trans=%u shift=%u model_err=%.6f\n",m,n,k,raw,trans,p,worst);
    assert(worst < 0.05);
    free(sum); free(bt); free(b); free(at); free(a);
}
int main(void) {
    check(64,32,32,0,1);
    check(67,35,37,0,0);
    check(65,33,1024,1,1);
    check(1,1,1,1,0);
    assert(x1e_w8a8_shift(0,0) == 0);
    assert(x1e_w8a8_shift(128,1) == 1);
    assert(x1e_w8a8_bias(0,-128,0) == 49152);
    return 0;
}
