/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Freestanding Linux/Hexagon test for the W8A8 64-byte output store.
 * clang --target=hexagon -mv73 -mhvx -mhvx-length=128b -O2 -ffunction-sections \
 *   -fdata-sections -fno-stack-protector -Wl,--gc-sections -nostdlib -static \
 *   -fuse-ld=lld test_w8a8_store.c -o /tmp/test_w8a8_store
 * qemu-hexagon-static -cpu v73 /tmp/test_w8a8_store
 * No floating-point or HMX emulation is required. */
#include "npu_skel.c"

static uint8_t pages[8192] __attribute__((aligned(4096)));

static __attribute__((noinline)) void store_row(uint8_t *dst, HVX_Vector row) {
    x1e_w8a8_store_row(dst, row);
}

int test_store(void) {
    /* Linux mprotect(second page, 4096, PROT_NONE). */
    register long r0 asm("r0") = (long)(pages + 4096);
    register long r1 asm("r1") = 4096;
    register long r2 asm("r2") = 0;
    register long r6 asm("r6") = 226;
    asm volatile("trap0(#1)" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r6) : "memory");
    if (r0) return 1;

    HVX_Vector row;
    for (unsigned i = 0; i < 128; ++i) ((uint8_t *)&row)[i] = i + 1;
    for (unsigned off = 0; off < 128; off += 2) {
        for (unsigned i = 0; i < 256; ++i) ((volatile uint8_t *)pages)[i] = 0;
        store_row(pages + off, row);
        for (unsigned i = 0; i < 256; ++i)
            if (pages[i] != (i >= off && i < off + 64 ? i - off + 1 : 0)) return 2;
    }
    for (unsigned r = 0; r < 64; ++r) store_row(pages + 64*r, row);
    for (unsigned i = 0; i < 4096; ++i)
        if (pages[i] != i % 64 + 1) return 3;
    return 0;
}

asm(".global _start\n_start:\ncall test_store\nr6 = #93\ntrap0(#1)\n");
