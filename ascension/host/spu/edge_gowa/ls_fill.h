/* Two small loops over the local store that several job modules have, native (2026-12-28): every pass but the last, which the
 * lifted code does (and with it the registers it leaves).
 *   ls_fill16   229:53CC, 204:1AB74, 205:15AFC, 223:4AF4: quadwords from r3 + r126 filled with r5, r3 up to r4
 *   ls_store128 204:1D300: r6's first word at r5 - 124, r5 on by 128 until it is r7 */
#ifndef GOWA_LS_FILL_H
#define GOWA_LS_FILL_H
#include <immintrin.h>

static int ls_fill16(spu_context* ctx)
{
    const uint32_t a = ctx->gpr[3]._u32[0], end = ctx->gpr[4]._u32[0], at = (a + ctx->gpr[126]._u32[0]) & SPU_LS_MASK & ~15u;
    if (end <= a || end - a > SPU_LS_SIZE || SPU_X_IRQ(ctx)) return 0;
    const uint32_t n = ((end - a + 15u) >> 4) - 1u;
    if (!n || at + n * 16u > SPU_LS_SIZE || a + n * 16u < a) return 0;   /* one pass, or round the end: lifted */
    const __m128i v = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ctx->gpr[5]), _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
    uint8_t* p = ctx->ls + at;
    for (uint32_t k = 0; k < n; k++, p += 16) _mm_storeu_si128((__m128i*)p, v);
    for (int j = 0; j < 4; j++) ctx->gpr[3]._u32[j] += n * 16u;
    return 1;
}

static int ls_store128(spu_context* ctx)
{
    const uint32_t a = ctx->gpr[5]._u32[0], d = ctx->gpr[7]._u32[0] - a, v = __builtin_bswap32(ctx->gpr[6]._u32[0]);
    if ((d & 127u) || d < 256u || d > 2048u * 128u || SPU_X_IRQ(ctx)) return 0;
    const uint32_t n = (d >> 7) - 1u;
    for (uint32_t k = 0; k < n; k++) memcpy(ctx->ls + ((a + 128u * k - 124u) & SPU_LS_MASK & ~3u), &v, 4);
    for (int j = 0; j < 4; j++) ctx->gpr[5]._u32[j] += n * 128u;
    return 1;
}
#endif
