/* rsx_tex_decode_halves (rsx_tex_decode.h) against the loops of rsx_live_draw.c it replaces: every size to 1024 x 1024 swizzled, odd sizes and
 * pitches linear, unaligned sources; byte for byte, and nothing written past the end. */
#include <stdio.h>
#include <time.h>
#include "rsx_tex_decode.h"
static u32 morton_index(u32 x, u32 y, u32 lw, u32 lh) { u32 idx = 0, shift = 0; while (lw || lh) { if (lw) { idx |= (x & 1) << shift; x >>= 1; shift++; lw--; } if (lh) { idx |= (y & 1) << shift; y >>= 1; shift++; lh--; } } return idx; }
static u32 lg(u32 v) { u32 r = 0; while (v > 1) { v >>= 1; r++; } return r; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
int main(void)
{
    static u8 src[40u << 20], a[34u << 20], b[34u << 20]; u64 r = 88172645463325252ull; long n = 0, bad = 0; double to = 0, tn = 0;
    for (size_t i = 0; i < sizeof src; i += 8) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; memcpy(src + i, &r, 8); }
    for (int k = 0; k < 1500; k++) {
        r ^= r << 13; r ^= r >> 7; r ^= r << 17;
        const u32 per = (r & 1) ? 2 : 4, linear = (r >> 1) & 1; u32 w = 1u << ((r >> 8) % 11), h = 1u << ((r >> 16) % 11);
        if (k < 121) { w = 1u << (k % 11); h = 1u << (k / 11); }
        if (linear) { w = 1 + (r >> 24) % 1000; h = 1 + (r >> 40) % 600; }
        const u32 size = per * 2, pitch = linear ? w * size + 2 * ((r >> 50) % 40) : w * size, off = 2 * ((r >> 56) & 31), lw = lg(w), lh = lg(h); const u8* s = src + off;
        double t0 = now();
        for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) { const u8* q = linear ? s + (size_t)y * pitch + (size_t)x * size : s + (size_t)morton_index(x, y, lw, lh) * size; u8* d = a + ((size_t)y * w + x) * size; for (u32 c = 0; c < per; c++) { d[c * 2] = q[c * 2 + 1]; d[c * 2 + 1] = q[c * 2]; } }
        double t1 = now(); memset(b, 0xCD, (size_t)w * h * size + 64);
        if (!rsx_tex_decode_halves(per, linear, s, pitch, w, h, lw, lh, b)) bad += 1000;
        double t2 = now(); if (memcmp(a, b, (size_t)w * h * size)) bad++;
        for (int i = 0; i < 64; i++) if (b[(size_t)w * h * size + i] != 0xCD) { bad++; break; }
        if (!linear) { to += t1 - t0; tn += t2 - t1; } n++;
    }
    printf("%ld levels, %ld different; swizzled ones %.0f -> %.0f us in all (%.1fx)\n", n, bad, to, tn, to / tn); return bad != 0;
}
