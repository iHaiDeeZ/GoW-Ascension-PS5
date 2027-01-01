/* The General jobs' module 229 (jobmod_e9f3f00d551e_e12D8, a lane job): its hot loop, native (2026-12-28).
 * 0x45E0..0x4698: one pass an entry of a list of 32-bit words (the texture streaming's distances): a half float in the high half, a
 * 14-bit fixed-point number and two flags in the low one; the smallest of the one, the smallest of the other and both flags are
 * kept. -1 entries are left out. The native does every pass and goes to 0x469C.
 * It leaves what the lifted loop leaves in every register read after it (0x469C on); anything unusual (constants not as the code loads
 * them, lanes that differ, numbers the PC's floats do not have, a pending interrupt) goes to the lifted code. */
#ifndef GOWA_W229_SCAN_H
#define GOWA_W229_SCAN_H
#include <immintrin.h>

static inline float w229_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t w229_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline uint32_t w229_be32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
/* the SPU's result is +0 where the PC's is -0 (or was a denormal) */
static inline float w229_pos0(float f) { return (w229_u(f) & 0x7F800000u) ? f : 0.0f; }
static inline float w229_fma(float a, float b, float c) { return w229_pos0(_mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c)))); }
static inline int w229_splat(const spu_context* ctx, int r, uint32_t v)
{ return ctx->gpr[r]._u32[0] == v && ctx->gpr[r]._u32[1] == v && ctx->gpr[r]._u32[2] == v && ctx->gpr[r]._u32[3] == v; }
/* the SPU's extended range (infinity or NaN on the PC), and denormals, which a compare here would turn into 0 */
#define W229_ODD(u) (((u) & 0x7F800000u) == 0x7F800000u || (!((u) & 0x7F800000u) && ((u) & 0x7FFFFFu)))

static int w229_45e0(spu_context* ctx)
{
    const uint32_t i0 = ctx->gpr[15]._u32[0], end = ctx->gpr[21]._u32[0], stride = ctx->gpr[22]._u32[0];
    const uint32_t u7 = ctx->gpr[7]._u32[0], u17 = ctx->gpr[17]._u32[0];
    uint32_t ptr = ctx->gpr[10]._u32[0], f18 = ctx->gpr[18]._u32[0], f20 = ctx->gpr[20]._u32[0];
    if (end <= i0 || end - i0 > 0x10000u || ((ptr | stride) & 3u) || f18 > 1u || f20 > 1u ||
        ctx->gpr[28]._u32[0] != 0x07800000u || ctx->gpr[29]._u32[0] != 0x3B800000u || ctx->gpr[27]._u32[0] != 0xFFFFu ||
        ctx->gpr[26]._u32[0] != 0x3FFFu || ctx->gpr[25]._u32[0] != 0x4000u || ctx->gpr[24]._u32[0] != 0x7FFFu ||
        ctx->gpr[19]._u32[0] != 0x8000u || !w229_splat(ctx, 23, 0x00010203u) || !w229_splat(ctx, 7, u7) || !w229_splat(ctx, 17, u17) ||
        W229_ODD(u7) || W229_ODD(u17) || SPU_X_IRQ(ctx))
        return 0;
    const uint8_t* const ls = ctx->ls;
    const uint32_t n = end - i0;
    const float c28 = w229_f(0x07800000u);
    const u128 v28 = ctx->gpr[28];
    const float c92 = w229_f(spu_fi(v28, spu_frest(v28))._u32[0]);   /* 1 / r28 as the SPU gets it */
    float r7 = w229_f(u7), r17 = w229_f(u17);
    for (uint32_t k = 0; k < n; k++, ptr += stride) {
        const uint32_t w = w229_be32(ls + (ptr & SPU_LS_MASK & ~3u));
        if (w == 0xFFFFFFFFu) continue;
        f20 |= w >> 14 & 1u;
        f18 |= w >> 15 & 1u;
        const float m = (float)(int)(w & 0x3FFFu) * (1.0f / 256.0f);
        if (!(r17 > m)) r17 = m;
        const float x = w229_f((w >> 31) << 31 | (w >> 16 & 0x7FFFu) << 13);
        const float q = w229_pos0(x * c92);
        const float v = w229_fma(w229_fma(-q, c28, x), c92, q);
        if (r7 > v) r7 = v;
    }
    for (int j = 0; j < 4; j++) {
        ctx->gpr[7]._u32[j] = w229_u(r7);
        ctx->gpr[17]._u32[j] = w229_u(r17);
        ctx->gpr[18]._u32[j] = f18;
        ctx->gpr[20]._u32[j] = f20;
        ctx->gpr[15]._u32[j] += n;
        ctx->gpr[10]._u32[j] += ctx->gpr[22]._u32[j] * n;
    }
    ctx->gpr[16] = spu_clgt(ctx->gpr[21], ctx->gpr[15]);
    return 1;
}
#endif
