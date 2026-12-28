/* The particles' program (spu_0002_at_00689000): its hot loops, native (2026-12-28). One function a loop, named by the address of
 * the lifted function it stands at; tools/edge_hooks.py P3/<address>, tests/run_pt3.sh. Off: GOWA_EDGE_OFF=P3 (or P3/6118...).
 *   6118  a particle block kept in its box: position by a matrix, its fraction, by a second matrix, w = inside one of the hulls or not;
 *         where a particle went round the box a new velocity from the random numbers. The whole loop, to the return
 *   6330  ...that new velocity alone, 61E8 ...one point against the hulls alone (for the lifted loop, where 6118 declines)
 *   7708  a block's fastest particle and its sphere (each particle moved on to the time asked for)
 *   50D8  the sphere round the block's positions
 *   41F0  the acceleration times (distance + 1) ^ exponent
 *   48D8  noise: a position by a matrix, its fraction, one step of the random numbers, scaled
 *   89E0  a list of (index, vector): vector * random number added to the index's quadword
 *   5E9C, 8520  n steps of the random numbers
 *   5030  the positions and velocities one step on
 *   40C0, 4328, 4000, 45D8  buffer = vectors * constant, += buffer, = constant (twice)
 * The random numbers: x = x * 75 mod 65537, kept as x / 65536 in floats, four lanes each on its own.
 *
 * All passes are done here and the lifted code goes on at the loop's exit. The registers it reads after that hold what the lifted
 * loop leaves; the rest are the loop's own and dead there: each exit was followed through the lifted code to the next write of every
 * register (tests/test_pt3.c lists them).
 *
 * Floats: the SPU threads round toward zero and read and write denormals as 0, so one operation here is the SPU's as long as nothing
 * reaches 2^128, but for the sign of a zero (the SPU has no -0: + 0.0 at the end). Each loop bounds its inputs so that nothing can
 * (the bound on the inputs, 2^60 mostly, times the steps after it); a pass outside goes to the lifted code or is done with the
 * lifted code's own helpers. The constants of the lifted code before the loop are checked, not taken as given.
 * A buffer that overlaps another, one past the local store's end, a pointer off a quadword (but where a loop only stores or goes one by
 * one: 4000, 45D8, 89E0, 6330 mask it as the lifted code does), a pending interrupt: lifted. */
#ifndef GOWA_PT3_PARTICLES_H
#define GOWA_PT3_PARTICLES_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>

#define P3_INL static inline __attribute__((always_inline))
#define P3_RARE static __attribute__((noinline, cold))
#define P3_LSQ (SPU_LS_MASK & ~15u)
#define P3_2(k) ((int)((uint32_t)(127 + (k)) << 23))   /* the bits of 2^k */
#define P3_LIM P3_2(60)
#define P3_NMAX 0x4000u                                /* passes: more do not fit the local store */

P3_INL uint32_t p3_w(const spu_context* c, int r) { return c->gpr[r]._u32[0]; }
P3_INL __m128i p3_ri(const spu_context* c, int r) { return _mm_load_si128((const __m128i*)&c->gpr[r]); }
P3_INL __m128 p3_rf(const spu_context* c, int r) { return _mm_castsi128_ps(p3_ri(c, r)); }
P3_INL void p3_set(spu_context* c, int r, __m128i v) { _mm_store_si128((__m128i*)&c->gpr[r], v); }
P3_INL void p3_step(spu_context* c, int r, uint32_t d) { p3_set(c, r, _mm_add_epi32(p3_ri(c, r), _mm_set1_epi32((int)d))); }
P3_INL void p3_steps(spu_context* c, int r, int by, uint32_t n) { p3_set(c, r, _mm_add_epi32(p3_ri(c, r), _mm_mullo_epi32(p3_ri(c, by), _mm_set1_epi32((int)n)))); }
/* what a register differs from the constant (every word) */
P3_INL __m128i p3_ne(const spu_context* c, int r, uint32_t v) { return _mm_xor_si128(p3_ri(c, r), _mm_set1_epi32((int)v)); }
P3_INL __m128i p3_ne4(const spu_context* c, int r, uint32_t a, uint32_t b, uint32_t d, uint32_t e)
{ return _mm_xor_si128(p3_ri(c, r), _mm_setr_epi32((int)a, (int)b, (int)d, (int)e)); }
/* the masks that put word 0..3 into a quadword (cwd) */
P3_INL __m128i p3_cwds(const spu_context* c, int r0, int r1, int r2, int r3)
{
    return _mm_or_si128(_mm_or_si128(p3_ne4(c, r0, 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu), p3_ne4(c, r1, 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu)),
                        _mm_or_si128(p3_ne4(c, r2, 0x10111213u, 0x14151617u, 0x00010203u, 0x1C1D1E1Fu), p3_ne4(c, r3, 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x00010203u)));
}
P3_INL int p3_any(__m128i v) { return !_mm_testz_si128(v, v); }
P3_INL __m128i p3_mag(__m128 v) { return _mm_and_si128(_mm_castps_si128(v), _mm_set1_epi32(0x7FFFFFFF)); }
P3_INL __m128i p3_over(__m128 v, int lim) { return _mm_cmpgt_epi32(p3_mag(v), _mm_set1_epi32(lim)); }   /* |v| > lim, a number or not */
P3_INL __m256i p3_mag8(__m256 v) { return _mm256_and_si256(_mm256_castps_si256(v), _mm256_set1_epi32(0x7FFFFFFF)); }
P3_INL __m256i p3_over8(__m256i mag, int lim) { return _mm256_cmpgt_epi32(mag, _mm256_set1_epi32(lim)); }

/* the local store's quadwords as floats */
P3_INL __m128 p3_ld(const uint8_t* p)
{ return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12))); }
P3_INL void p3_st(uint8_t* p, __m128 v)
{ _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12))); }
P3_INL __m256i p3_sw2(__m256i v)
{ return _mm256_shuffle_epi8(v, _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)); }
P3_INL __m256 p3_ld2(const uint8_t* a, const uint8_t* b)
{ return _mm256_castsi256_ps(p3_sw2(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)a)), _mm_loadu_si128((const __m128i*)b), 1))); }
P3_INL __m256 p3_ldp(const uint8_t* a) { return _mm256_castsi256_ps(p3_sw2(_mm256_loadu_si256((const __m256i*)a))); }
P3_INL void p3_stp(uint8_t* p, __m256 v) { _mm256_storeu_si256((__m256i*)p, p3_sw2(_mm256_castps_si256(v))); }
P3_INL void p3_st2(uint8_t* a, uint8_t* b, __m256 v)
{
    const __m256i s = p3_sw2(_mm256_castps_si256(v));
    _mm_storeu_si128((__m128i*)a, _mm256_castsi256_si128(s)); _mm_storeu_si128((__m128i*)b, _mm256_extracti128_si256(s, 1));
}
P3_INL u128 p3_u(__m128 v) { u128 r; memcpy(&r, &v, 16); return r; }
P3_INL __m128 p3_f(u128 v) { __m128 r; memcpy(&r, &v, 16); return r; }
/* eight quadwords s apart as x, y, z, w; with m < 8 the last one again for the rest */
P3_INL void p3_ld8(const uint8_t* p, uint32_t s, uint32_t m, __m256 o[4])
{
    uint32_t a[8];
    for (uint32_t j = 0; j < 8; j++) a[j] = (j < m ? j : m - 1u) * s;
    const __m256 q0 = p3_ld2(p + a[0], p + a[4]), q1 = p3_ld2(p + a[1], p + a[5]), q2 = p3_ld2(p + a[2], p + a[6]), q3 = p3_ld2(p + a[3], p + a[7]);
    const __m256d l0 = _mm256_castps_pd(_mm256_unpacklo_ps(q0, q1)), h0 = _mm256_castps_pd(_mm256_unpackhi_ps(q0, q1));
    const __m256d l1 = _mm256_castps_pd(_mm256_unpacklo_ps(q2, q3)), h1 = _mm256_castps_pd(_mm256_unpackhi_ps(q2, q3));
    o[0] = _mm256_castpd_ps(_mm256_unpacklo_pd(l0, l1)); o[1] = _mm256_castpd_ps(_mm256_unpackhi_pd(l0, l1));
    o[2] = _mm256_castpd_ps(_mm256_unpacklo_pd(h0, h1)); o[3] = _mm256_castpd_ps(_mm256_unpackhi_pd(h0, h1));
}

/* n quadwords from a, s apart: whole quadwords, inside the local store, no wrap */
P3_INL int p3_fits(uint32_t a, uint32_t s, uint32_t n) { return !((a | s) & 15u) && a < SPU_LS_SIZE && s <= SPU_LS_SIZE && (uint64_t)a + (uint64_t)s * (n - 1u) + 16u <= SPU_LS_SIZE; }
P3_INL int p3_apart(uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1) { return a1 <= b0 || b1 <= a0; }

/* ---- the random numbers ---- */
/* x mod 65537 of any word: 65536 is -1 */
P3_INL __m128i p3_mod(__m128i x)
{
    const __m128i d = _mm_sub_epi32(_mm_and_si128(x, _mm_set1_epi32(0xFFFF)), _mm_srli_epi32(x, 16));
    return _mm_add_epi32(d, _mm_and_si128(_mm_srai_epi32(d, 31), _mm_set1_epi32(65537)));
}
P3_INL __m128 p3_unit(__m128i x) { return _mm_mul_ps(_mm_cvtepi32_ps(x), _mm_set1_ps(1.0f / 65536.0f)); }   /* x <= 65536: exact */
P3_INL __m128i p3_next(__m128i x) { return p3_mod(_mm_mullo_epi32(x, _mm_set1_epi32(75))); }
/* the first step, from any float */
P3_INL __m128i p3_draw(u128 r) { const u128 c = spu_cfltu(spu_fa(r, spu_splat_u32(0x37000000u)), 157); return p3_next(_mm_loadu_si128((const __m128i*)&c)); }
/* k steps more: x * 75^k (75^65536 is 1) */
P3_INL __m128i p3_skip(__m128i x, uint32_t k)
{
    static const uint32_t pw[16] = { 75, 5625, 51791, 9345, 33741, 11854, 5988, 7405, 45093, 27687, 49217, 32, 1024, 65521, 256, 65536 };
    int64_t r = 1;
    for (k &= 0xFFFFu; k; k &= k - 1u) {
        const int64_t t = r * pw[__builtin_ctz(k)], d = (t & 0xFFFF) - (t >> 16);
        r = d + (d < 0 ? 65537 : 0);
    }
    if (r == 65536)   /* -1; 65536 * 65536 is no word */
        return _mm_andnot_si128(_mm_cmpeq_epi32(x, _mm_setzero_si128()), _mm_sub_epi32(_mm_set1_epi32(65537), x));
    return p3_mod(_mm_mullo_epi32(x, _mm_set1_epi32((int)r)));
}

/* ---- the reciprocal root and reciprocal of a normal number, the SPU's estimate with its interpolation (frsqest / frest, fi) ---- */
P3_INL float p3_b2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
P3_INL uint32_t p3_f2b(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
P3_INL float p3_fi1(uint32_t a, uint32_t exp, uint32_t est)   /* est: the table's word; the result's exponent stays above 0 */
{
    const uint32_t m = (((est >> 10 & 0x1FFFu) | 0x2000u) << 18) - (((est & 0x3FFu) * (a & 0x7FFFFu) + 1u) >> 1);
    return (int32_t)m >= 0 ? p3_b2f((exp - 1u) << 23 | (m >> 7 & 0x7FFFFFu)) : p3_b2f(exp << 23 | (m >> 8 & 0x7FFFFFu));
}
P3_INL float p3_rsq1(float x) { const uint32_t u = p3_f2b(x); return p3_fi1(u, 190u - ((u >> 23) + 1u) / 2u, spu_frsqest_fraction_lut[u >> 18 & 0x3Fu]); }
P3_INL float p3_rcp1(float x) { const uint32_t u = p3_f2b(x); return p3_fi1(u, 253u - (u >> 23), spu_frest_fraction_lut[u >> 18 & 0x1Fu]); }
P3_INL float p3_fma1(float a, float b, float c) { return _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c))); }
P3_INL float p3_fnms1(float a, float b, float c) { return _mm_cvtss_f32(_mm_fnmadd_ss(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c))); }   /* c - a * b */
/* a step more: x's reciprocal root as the lifted loops make it */
P3_INL float p3_root1(float x) { const float r = p3_rsq1(x); return p3_fma1(p3_fnms1(x, r * r, 1.0f), r * 0.5f, r); }

/* ---- 4000, 45D8: r7 / r8 to r3's quadwords ---- */
P3_INL int p3_fill(spu_context* ctx, int count, int val)
{
    const uint32_t n = p3_w(ctx, 19) - p3_w(ctx, count), d = p3_w(ctx, 3) & P3_LSQ;
    if (!n || n > P3_NMAX || d + n * 16u > SPU_LS_SIZE || SPU_X_IRQ(ctx)) return 0;
    const __m256i v = p3_sw2(_mm256_broadcastsi128_si256(p3_ri(ctx, val)));
    uint8_t *p = ctx->ls + d, *const end = p + n * 16u;
    if (n & 1u) { _mm_storeu_si128((__m128i*)p, _mm256_castsi256_si128(v)); p += 16; }
    for (; p != end; p += 32) _mm256_storeu_si256((__m256i*)p, v);
    p3_step(ctx, count, n); p3_step(ctx, 3, n * 16u);
    return 1;
}
static int pt3_4000(spu_context* ctx) { return p3_fill(ctx, 6, 7); }
static int pt3_45d8(spu_context* ctx) { return p3_fill(ctx, 4, 8); }

/* ---- 40C0: [r4] = [r5 + r51] * r8, r5 on by r7 ---- */
static int pt3_40c0(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 19) - p3_w(ctx, 6), st = p3_w(ctx, 7), s = p3_w(ctx, 5) + p3_w(ctx, 51), d = p3_w(ctx, 4);
    if (!n || n > P3_NMAX || !p3_fits(s, st, n) || !p3_fits(d, 16, n) || !p3_apart(s, s + st * (n - 1u) + 16u, d, d + 16u * n) || SPU_X_IRQ(ctx)) return 0;
    const u128 k = ctx->gpr[8];
    const __m256 c = _mm256_broadcast_ps((const __m128*)&ctx->gpr[8]);
    const uint8_t* p = ctx->ls + s;
    uint8_t *q = ctx->ls + d, *const end = q + 16u * n;
    for (; end - q >= 64; q += 64, p += 4u * st) {
        const __m256 a = _mm256_mul_ps(p3_ld2(p, p + st), c), b = _mm256_mul_ps(p3_ld2(p + 2u * st, p + 3u * st), c);
        const __m256i odd = p3_over8(_mm256_max_epi32(p3_mag8(a), p3_mag8(b)), 0x7F7FFFFE);   /* the helper's test */
        if (__builtin_expect(!_mm256_testz_si256(odd, odd), 0)) {
            for (int j = 0; j < 4; j++) p3_st(q + 16 * j, p3_f(spu_fm(p3_u(p3_ld(p + (uint32_t)j * st)), k)));
            continue;
        }
        p3_stp(q, _mm256_add_ps(a, _mm256_setzero_ps())); p3_stp(q + 32, _mm256_add_ps(b, _mm256_setzero_ps()));
    }
    for (; q != end; q += 16, p += st) p3_st(q, p3_f(spu_fm(p3_u(p3_ld(p)), k)));
    p3_step(ctx, 6, n); p3_steps(ctx, 5, 7, n); p3_step(ctx, 4, n * 16u);
    return 1;
}

/* ---- 4328: [r5 + r40] += [r5 + r29] ---- */
static int pt3_4328(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 19) - p3_w(ctx, 6), d = p3_w(ctx, 5) + p3_w(ctx, 40), s = p3_w(ctx, 5) + p3_w(ctx, 29);
    if (!n || n > P3_NMAX || !p3_fits(s, 16, n) || !p3_fits(d, 16, n) || !p3_apart(s, s + 16u * n, d, d + 16u * n) || SPU_X_IRQ(ctx)) return 0;
    const uint8_t* p = ctx->ls + s;
    uint8_t *q = ctx->ls + d, *const end = q + 16u * n;
    for (; end - q >= 64; q += 64, p += 64) {
        const __m256 a = _mm256_add_ps(p3_ldp(q), p3_ldp(p)), b = _mm256_add_ps(p3_ldp(q + 32), p3_ldp(p + 32));
        const __m256i odd = p3_over8(_mm256_max_epi32(p3_mag8(a), p3_mag8(b)), 0x7F7FFFFE);
        if (__builtin_expect(!_mm256_testz_si256(odd, odd), 0)) {
            for (int j = 0; j < 64; j += 16) p3_st(q + j, p3_f(spu_fa(p3_u(p3_ld(q + j)), p3_u(p3_ld(p + j)))));
            continue;
        }
        p3_stp(q, _mm256_add_ps(a, _mm256_setzero_ps())); p3_stp(q + 32, _mm256_add_ps(b, _mm256_setzero_ps()));
    }
    for (; q != end; q += 16, p += 16) p3_st(q, p3_f(spu_fa(p3_u(p3_ld(q)), p3_u(p3_ld(p)))));
    p3_step(ctx, 6, n); p3_step(ctx, 5, n * 16u);
    return 1;
}

/* ---- 5030: t = min(r85 - position.w, r80); [r8 + r81] = velocity * t + position, [r8 + r86] = [r14] * t + velocity ---- */
static int pt3_5030(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 82) - p3_w(ctx, 9), st = p3_w(ctx, 10), at = p3_w(ctx, 8), a = p3_w(ctx, 14);
    const uint32_t p = at + p3_w(ctx, 87), v = at + p3_w(ctx, 84), po = at + p3_w(ctx, 81), vo = at + p3_w(ctx, 86);
    if (!n || n > P3_NMAX || st < 16u || !p3_fits(p, st, n) || !p3_fits(v, st, n) || !p3_fits(po, st, n) || !p3_fits(vo, st, n) || !p3_fits(a, 16, n)) return 0;
    const uint32_t len = st * (n - 1u) + 16u, ae = a + 16u * n;
    /* two passes at a time: what one writes the next must not read */
    if (po == p + st || po == v + st || vo == p + st || vo == v + st || !p3_apart(po, po + len, a, ae) || !p3_apart(vo, vo + len, a, ae)) return 0;
    if (p3_any(_mm_or_si128(_mm_or_si128(p3_ne(ctx, 12, 0x00010203u), p3_ri(ctx, 11)), p3_ne4(ctx, 13, 0, 0, 0, ~0u))) ||
        p3_any(_mm_or_si128(p3_over(p3_rf(ctx, 85), P3_LIM), p3_over(p3_rf(ctx, 80), P3_LIM))) || SPU_X_IRQ(ctx)) return 0;
    uint8_t* const ls = ctx->ls;
    /* r85, r80: the lanes the lifted loop uses, 0 to 2 */
    const __m256 end = _mm256_broadcast_ps((const __m128*)&ctx->gpr[85]), cap = _mm256_broadcast_ps((const __m128*)&ctx->gpr[80]);
    uint32_t k = 0;
    for (uint32_t o = 0; k < n; k += 2, o += 2u * st) {
        const uint32_t o1 = k + 1u < n ? o + st : o;   /* the last of an odd number: itself twice */
        const __m256 P = p3_ld2(ls + p + o, ls + p + o1), V = p3_ld2(ls + v + o, ls + v + o1);
        const __m256 A = p3_ld2(ls + a + 16u * k, ls + a + 16u * (k + (o1 != o)));
        const __m256i odd = p3_over8(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(P), p3_mag8(V)), p3_mag8(A)), P3_LIM);
        if (__builtin_expect(!_mm256_testz_si256(odd, odd), 0)) break;
        const __m256 left = _mm256_sub_ps(end, _mm256_permute_ps(P, 0xFF));
        __m256 t = _mm256_blendv_ps(cap, left, _mm256_cmp_ps(cap, left, _CMP_GT_OQ));
        t = _mm256_blend_ps(t, _mm256_setzero_ps(), 0x88);
        const __m256 p1 = _mm256_add_ps(_mm256_fmadd_ps(V, t, P), _mm256_setzero_ps()), v1 = _mm256_add_ps(_mm256_fmadd_ps(A, t, V), _mm256_setzero_ps());
        p3_st(ls + po + o, _mm256_castps256_ps128(p1)); p3_st(ls + vo + o, _mm256_castps256_ps128(v1));
        if (o1 != o) { p3_st(ls + po + o1, _mm256_extractf128_ps(p1, 1)); p3_st(ls + vo + o1, _mm256_extractf128_ps(v1, 1)); }
    }
    if (k > n) k = n;
    p3_step(ctx, 9, k); p3_steps(ctx, 8, 10, k); p3_step(ctx, 14, k * 16u);
    return k == n;   /* else the lifted loop does the rest */
}

/* ---- 5E9C, 8520: r15 - r14 steps from r3 ---- */
P3_INL int p3_steps75(spu_context* ctx, __m128i cwds, int out)
{
    const uint32_t n = p3_w(ctx, 15) - p3_w(ctx, 14);
    if (!n || n > 0x1000000u || p3_w(ctx, 12) != 65537u || p3_any(_mm_or_si128(_mm_or_si128(cwds, p3_ne(ctx, 16, 0x37000000u)), p3_ne(ctx, 13, 75))) || SPU_X_IRQ(ctx)) return 0;
    const __m128i v = _mm_castps_si128(p3_unit(p3_skip(p3_draw(ctx->gpr[3]), n - 1u)));
    p3_set(ctx, 3, v); p3_set(ctx, 2, v); p3_set(ctx, out, v); p3_step(ctx, 14, n);
    return 1;
}
static int pt3_5e9c(spu_context* ctx) { return p3_steps75(ctx, p3_cwds(ctx, 20, 21, 17, 18), 12); }
static int pt3_8520(spu_context* ctx) { return p3_steps75(ctx, p3_cwds(ctx, 21, 20, 19, 18), 16); }

/* ---- 89E0: [r56 + 16 * index] += [r14] * random, the indices at r13 ---- */
static int pt3_89e0(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 59) - p3_w(ctx, 16), base = p3_w(ctx, 56);
    uint32_t i = p3_w(ctx, 13), a = p3_w(ctx, 14);
    if (!n || n > 0x10000u || (i & 3u) || p3_w(ctx, 12) != 65537u || SPU_X_IRQ(ctx) ||
        p3_any(_mm_or_si128(_mm_or_si128(p3_cwds(ctx, 21, 20, 19, 18), p3_ne(ctx, 17, 0x37000000u)), p3_ne(ctx, 15, 75)))) return 0;
    uint8_t* const ls = ctx->ls;
    u128 r = ctx->gpr[58];
    __m128i x = p3_draw(r);
    for (uint32_t k = 0;;) {
        uint32_t w; memcpy(&w, ls + (i & SPU_LS_MASK), 4);
        uint8_t* const q = ls + ((base + (__builtin_bswap32(w) << 4)) & P3_LSQ);
        p3_st(q, p3_f(spu_fma(r, p3_u(p3_ld(ls + (a & P3_LSQ))), p3_u(p3_ld(q)))));
        r = p3_u(p3_unit(x));
        if (++k == n) break;
        i += 4; a += 16; x = p3_next(x);
    }
    ctx->gpr[58] = r;
    p3_step(ctx, 16, n); p3_step(ctx, 13, n * 4u); p3_step(ctx, 14, n * 16u);
    return 1;
}

/* ---- the whole number toward zero, of numbers below 2^60 ---- */
P3_INL __m256 p3_whole(__m256 x) { return _mm256_round_ps(x, _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC); }

/* ---- 48D8: the matrix at 0x2D430 times (position + r27), its fraction to the random numbers' x, a step, (x / 65536 - r18) * r23 ---- */
/* one pass with the helpers, for a number out of bounds: the lifted statements, the division apart */
P3_RARE __m128 p3_48d8_pass(const spu_context* ctx, u128 at, const __m128 m[4])
{
    const u128 r32 = spu_fa(at, ctx->gpr[27]);
    const u128 r59 = spu_fma(p3_u(m[3]), spu_splat_u32(r32._u32[3]), spu_fma(p3_u(m[2]), spu_splat_u32(r32._u32[2]),
                     spu_fma(p3_u(m[1]), spu_splat_u32(r32._u32[1]), spu_fm(p3_u(m[0]), spu_splat_u32(r32._u32[0])))));
    const u128 r61 = spu_fs(r59, spu_and(spu_rotmai(r59, -31), ctx->gpr[20]));
    const u128 r68 = spu_sfi(spu_andi(spu_rotmi(r61, -23), 255), 127);
    const u128 r62 = spu_or(spu_and(spu_rotm(ctx->gpr[21], r68), spu_cgti(r68, -31)), spu_xori(spu_rotmai(spu_ai(r68, -1), -31), -1));
    const __m128 x = p3_unit(p3_draw(spu_fs(r59, spu_andc(r61, r62))));
    return p3_f(spu_fm(spu_fs(p3_u(x), ctx->gpr[18]), ctx->gpr[23]));
}
static int pt3_48d8(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 19) - p3_w(ctx, 17), st = p3_w(ctx, 22), s = p3_w(ctx, 15) + p3_w(ctx, 47), d = p3_w(ctx, 12);
    if (!n || n > P3_NMAX || !p3_fits(s, st, n) || !p3_fits(d, 16, n) || !p3_apart(s, s + st * (n - 1u) + 16u, d, d + 16u * n) ||
        !p3_apart(d, d + 16u * n, 0x2D430u, 0x2D470u) || p3_w(ctx, 11) != 65537u || SPU_X_IRQ(ctx)) return 0;
    __m128i bad = _mm_or_si128(_mm_or_si128(p3_cwds(ctx, 28, 30, 31, 26), p3_ne(ctx, 13, 0x00010203u)), p3_ne(ctx, 14, 75));
    bad = _mm_or_si128(_mm_or_si128(bad, p3_ne(ctx, 20, 0x3F7FFFFFu)), _mm_or_si128(p3_ne(ctx, 21, 0x007FFFFFu), p3_ne(ctx, 24, 0x37000000u)));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_over(p3_rf(ctx, 27), P3_LIM), p3_over(p3_rf(ctx, 18), P3_LIM)), p3_over(p3_rf(ctx, 23), P3_LIM)));
    __m128 m[4];
    for (int j = 0; j < 4; j++) { m[j] = p3_ld(ctx->ls + 0x2D430u + 16u * (uint32_t)j); bad = _mm_or_si128(bad, p3_over(m[j], P3_LIM)); }
    if (p3_any(bad)) return 0;
    const __m256 m0 = _mm256_broadcast_ps(&m[0]), m1 = _mm256_broadcast_ps(&m[1]), m2 = _mm256_broadcast_ps(&m[2]), m3 = _mm256_broadcast_ps(&m[3]);
    const __m256 off = _mm256_broadcast_ps((const __m128*)&ctx->gpr[27]), mid = _mm256_broadcast_ps((const __m128*)&ctx->gpr[18]), amp = _mm256_broadcast_ps((const __m128*)&ctx->gpr[23]);
    const __m256 zero = _mm256_setzero_ps(), almost = _mm256_castsi256_ps(_mm256_set1_epi32(0x3F7FFFFF));
    const __m256i lo = _mm256_set1_epi32(0xFFFF);
    const uint8_t* p = ctx->ls + s;
    uint8_t* q = ctx->ls + d;
    for (uint32_t k = 0; k < n; k += 2, p += 2u * st, q += 32) {
        const int two = k + 1u < n;
        const uint8_t* const p1 = two ? p + st : p;
        const __m256 at = p3_ld2(p, p1), v = _mm256_add_ps(at, off);
        const __m256i odd = p3_over8(p3_mag8(v), P3_LIM);
        __m256 out;
        if (__builtin_expect(!_mm256_testz_si256(odd, odd), 0))
            out = _mm256_insertf128_ps(_mm256_castps128_ps256(p3_48d8_pass(ctx, p3_u(p3_ld(p)), m)), p3_48d8_pass(ctx, p3_u(p3_ld(p1)), m), 1);
        else {
            const __m256 t = _mm256_fmadd_ps(m3, _mm256_permute_ps(v, 0xFF), _mm256_fmadd_ps(m2, _mm256_permute_ps(v, 0xAA),
                             _mm256_fmadd_ps(m1, _mm256_permute_ps(v, 0x55), _mm256_mul_ps(m0, _mm256_permute_ps(v, 0x00)))));
            /* the fraction, 0 to 1 (from -2^-24); + 2^-17, * 2^16: 0 to 65536 */
            const __m256 f = _mm256_sub_ps(t, p3_whole(_mm256_sub_ps(t, _mm256_and_ps(_mm256_cmp_ps(t, zero, _CMP_LT_OQ), almost))));
            __m256i x = _mm256_cvttps_epi32(_mm256_mul_ps(_mm256_add_ps(f, _mm256_set1_ps(1.0f / 131072.0f)), _mm256_set1_ps(65536.0f)));
            x = _mm256_mullo_epi32(x, _mm256_set1_epi32(75));
            x = _mm256_sub_epi32(_mm256_and_si256(x, lo), _mm256_srli_epi32(x, 16));
            x = _mm256_add_epi32(x, _mm256_and_si256(_mm256_srai_epi32(x, 31), _mm256_set1_epi32(65537)));
            out = _mm256_add_ps(_mm256_mul_ps(_mm256_sub_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(x), _mm256_set1_ps(1.0f / 65536.0f)), mid), amp), zero);
        }
        if (two) p3_stp(q, out);
        else p3_st(q, _mm256_castps256_ps128(out));
    }
    p3_step(ctx, 17, n); p3_steps(ctx, 15, 22, n); p3_step(ctx, 12, n * 16u);
    return 1;
}

/* ---- the sphere of 50D8 and 7708: s = centre, radius; a point outside moves the centre toward it and makes the radius
 * (distance + radius) / 2 ---- */
/* one point with the helpers: the lifted statements (diff, its squares' sum in every lane) */
P3_INL u128 p3_ball_lifted(u128 s, u128 p)
{
    const u128 one = spu_splat_u32(0x3F800000u), half = spu_splat_u32(0x3F000000u), rad = spu_splat_u32(s._u32[3]);
    const u128 r34 = spu_fs(p, s), r68 = spu_fm(r34, r34);
    const u128 r53 = spu_splat_u32(spu_fa(spu_fa(r68, spu_splat_u32(r68._u32[1])), spu_splat_u32(r68._u32[2]))._u32[0]);
    const u128 r60 = spu_fi(r53, spu_frsqest(r53)), r55 = spu_fm(r60, r53), r59 = spu_fm(r60, half);
    const u128 r50 = spu_fma(spu_fnms(r60, r55, spu_splat_u32(0x3F800001u)), spu_fm(r55, half), r55);
    const u128 r52 = spu_fma(spu_fnms(r53, spu_fm(r60, r60), one), r59, r60);
    const u128 r49 = spu_fi(r50, spu_frest(r50)), r43 = spu_and(spu_fm(r52, r53), spu_fcgt(r53, spu_splat_u32(0x00800000u)));
    if (!spu_fcgt(r43, rad)._u32[0]) return s;
    const u128 r32 = spu_fm(spu_fa(r43, rad), half), r48 = spu_fm(one, r49);
    const u128 r46 = spu_fma(spu_fnms(r48, r50, one), r49, r48);
    u128 r = spu_fma(r34, spu_fm(spu_fs(r32, rad), r46), s);
    r._u32[3] = r32._u32[3];
    return r;
}
/* the centre below 2^60, the radius 0 to 2^62: then nothing below reaches 2^128 for a point below 2^60 */
P3_INL int p3_ball_ok(const float s[4])
{ return ((p3_f2b(s[0]) & 0x7FFFFFFFu) <= (uint32_t)P3_LIM) && ((p3_f2b(s[1]) & 0x7FFFFFFFu) <= (uint32_t)P3_LIM) && ((p3_f2b(s[2]) & 0x7FFFFFFFu) <= (uint32_t)P3_LIM) && (p3_f2b(s[3]) <= (uint32_t)P3_2(62)); }
/* eight points, those of `todo` in order; most are inside: the distance is their root to 1 in 10^6, so below 0.999 radius^2 is inside */
P3_INL void p3_ball8(float s[4], __m256 x, __m256 y, __m256 z, uint32_t todo)
{
    while (todo) {
        const __m256 dx = _mm256_sub_ps(x, _mm256_set1_ps(s[0])), dy = _mm256_sub_ps(y, _mm256_set1_ps(s[1])), dz = _mm256_sub_ps(z, _mm256_set1_ps(s[2]));
        const __m256 d2 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)), _mm256_mul_ps(dz, dz));
        const __m256 far_ = _mm256_and_ps(_mm256_cmp_ps(d2, _mm256_castsi256_ps(_mm256_set1_epi32(0x00800000)), _CMP_GT_OQ), _mm256_cmp_ps(d2, _mm256_set1_ps(s[3] * s[3] * 0.999f), _CMP_GE_OQ));
        const uint32_t next = todo & (uint32_t)_mm256_movemask_ps(far_);
        if (!next) return;
        const int j = __builtin_ctz(next);
        todo &= ~0u << j << 1;   /* those after it are looked at again: the sphere moves */
        float e[8]; _mm256_storeu_ps(e, d2);
        const float q = e[j], r60 = p3_rsq1(q), r55 = r60 * q;
        const float r50 = p3_fma1(p3_fnms1(r60, r55, p3_b2f(0x3F800001u)), r55 * 0.5f, r55), dist = p3_fma1(p3_fnms1(q, r60 * r60, 1.0f), r60 * 0.5f, r60) * q;
        if (!(dist > s[3])) continue;
        const float r49 = p3_rcp1(r50), rad = (dist + s[3]) * 0.5f, k = (rad - s[3]) * p3_fma1(p3_fnms1(r49, r50, 1.0f), r49, r49);
        _mm256_storeu_ps(e, dx); s[0] = p3_fma1(e[j], k, s[0]) + 0.0f;
        _mm256_storeu_ps(e, dy); s[1] = p3_fma1(e[j], k, s[1]) + 0.0f;
        _mm256_storeu_ps(e, dz); s[2] = p3_fma1(e[j], k, s[2]) + 0.0f;
        s[3] = rad;
    }
}

/* ---- 50D8: r13 = the sphere of the points at r14, r20 apart ---- */
static int pt3_50d8(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 82) - p3_w(ctx, 17), st = p3_w(ctx, 20), at = p3_w(ctx, 14);
    if (!n || n > P3_NMAX || !p3_fits(at, st, n) || SPU_X_IRQ(ctx)) return 0;
    __m128i bad = _mm_or_si128(_mm_or_si128(p3_ne(ctx, 16, 0x00010203u), p3_ne(ctx, 19, 0x3F800001u)), _mm_or_si128(p3_ne(ctx, 23, 0x3F800000u), p3_ne(ctx, 21, 0x3F800000u)));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ne(ctx, 15, 0x3F000000u), p3_ne(ctx, 22, 0x00800000u)), _mm_or_si128(p3_ri(ctx, 27), p3_ne4(ctx, 26, 0, 0, 0, ~0u))));
    if (p3_any(bad) || ((p3_w(ctx, 25) & 0xEFEFEFEFu) ^ 0x04050607u) || ((p3_w(ctx, 24) & 0xEFEFEFEFu) ^ 0x08090A0Bu)) return 0;
    const uint8_t* p = ctx->ls + at;
    float s[4]; memcpy(s, &ctx->gpr[13], 16);
    for (uint32_t k = 0; k < n; k += 8, p += 8u * st) {
        const uint32_t m = n - k < 8u ? n - k : 8u;
        __m256 v[4]; p3_ld8(p, st, m, v);
        const __m256i odd = p3_over8(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(v[0]), p3_mag8(v[1])), p3_mag8(v[2])), P3_LIM);
        if (__builtin_expect(_mm256_testz_si256(odd, odd) && p3_ball_ok(s), 1)) { p3_ball8(s, v[0], v[1], v[2], (1u << m) - 1u); continue; }
        u128 b; memcpy(&b, s, 16);
        for (uint32_t j = 0; j < m; j++) b = p3_ball_lifted(b, p3_u(p3_ld(p + j * st)));
        memcpy(s, &b, 16);
    }
    memcpy(&ctx->gpr[13], s, 16);
    p3_step(ctx, 17, n); p3_steps(ctx, 14, 20, n);
    return 1;
}

/* ---- 7708: particles with position.w < 0 are left out; r24 = the largest velocity^2, r18 = the sphere of position + velocity * t +
 * r38 * t * t, t = r29 - position.w (r27 0; else of the positions); r26: none seen yet ---- */
static int pt3_7708(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 30) - p3_w(ctx, 20), st = p3_w(ctx, 28), ap = p3_w(ctx, 17) + p3_w(ctx, 31), av = p3_w(ctx, 17) + p3_w(ctx, 32);
    if (!n || n > P3_NMAX || !p3_fits(ap, st, n) || !p3_fits(av, st, n) || SPU_X_IRQ(ctx)) return 0;
    __m128i bad = _mm_or_si128(_mm_or_si128(p3_ne(ctx, 22, 0x00010203u), p3_ne(ctx, 35, 0x3F800001u)), _mm_or_si128(p3_ne(ctx, 42, 0x3F800000u), p3_ne(ctx, 40, 0x3F800000u)));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ri(ctx, 39), p3_ne(ctx, 41, 0x00800000u)), _mm_or_si128(p3_ri(ctx, 36), p3_ne4(ctx, 37, 0, 0, 0, ~0u))));
    bad = _mm_or_si128(bad, _mm_or_si128(p3_over(p3_rf(ctx, 38), P3_2(30)), p3_over(_mm_set1_ps(p3_b2f(p3_w(ctx, 29))), P3_2(30))));
    int first = (p3_w(ctx, 26) & 0xFFu) != 0u;
    if (!first) bad = _mm_or_si128(bad, p3_ne(ctx, 24, p3_w(ctx, 24)));
    if (p3_any(bad) || ((p3_w(ctx, 34) & 0xEFEFEFEFu) ^ 0x04050607u) || ((p3_w(ctx, 33) & 0xEFEFEFEFu) ^ 0x08090A0Bu)) return 0;
    const uint8_t *p = ctx->ls + ap, *u = ctx->ls + av;
    const int moved = p3_w(ctx, 27) == 0u;
    float s[4]; memcpy(s, &ctx->gpr[18], 16);
    u128 top = ctx->gpr[24];
    const __m256 end = _mm256_set1_ps(p3_b2f(p3_w(ctx, 29))), zero = _mm256_setzero_ps();
    const __m128 g = p3_rf(ctx, 38);
    const __m256 gx = _mm256_broadcastss_ps(g), gy = _mm256_broadcastss_ps(_mm_permute_ps(g, 0x55)), gz = _mm256_broadcastss_ps(_mm_permute_ps(g, 0xAA));
    for (uint32_t k = 0; k < n; k += 8, p += 8u * st, u += 8u * st) {
        const uint32_t m = n - k < 8u ? n - k : 8u;
        __m256 P[4], V[4]; p3_ld8(p, st, m, P); p3_ld8(u, st, m, V);
        const __m256i dead = _mm256_castps_si256(_mm256_cmp_ps(P[3], zero, _CMP_LT_OQ));
        uint32_t todo = (uint32_t)~_mm256_movemask_ps(_mm256_castsi256_ps(dead)) & ((1u << m) - 1u);
        const __m256i mag = _mm256_max_epi32(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(P[0]), p3_mag8(P[1])), _mm256_max_epi32(p3_mag8(P[2]), p3_mag8(P[3]))),
                                             _mm256_max_epi32(_mm256_max_epi32(p3_mag8(V[0]), p3_mag8(V[1])), p3_mag8(V[2])));
        __m256i odd = p3_over8(_mm256_andnot_si256(dead, mag), P3_2(30));
        if (moved) {
            const __m256 t = _mm256_sub_ps(end, P[3]);
            P[0] = _mm256_add_ps(_mm256_fmadd_ps(_mm256_mul_ps(gx, t), t, _mm256_fmadd_ps(V[0], t, P[0])), zero);
            P[1] = _mm256_add_ps(_mm256_fmadd_ps(_mm256_mul_ps(gy, t), t, _mm256_fmadd_ps(V[1], t, P[1])), zero);
            P[2] = _mm256_add_ps(_mm256_fmadd_ps(_mm256_mul_ps(gz, t), t, _mm256_fmadd_ps(V[2], t, P[2])), zero);
            /* below 2^93; the sphere's bound */
            odd = _mm256_or_si256(odd, _mm256_andnot_si256(dead, p3_over8(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(P[0]), p3_mag8(P[1])), p3_mag8(P[2])), P3_LIM)));
        }
        if (!todo) continue;
        const uint32_t t0 = top._u32[0];
        if (__builtin_expect(_mm256_testz_si256(odd, odd) && (first || (p3_ball_ok(s) && t0 <= 0x7F7FFFFFu)), 1)) {
            __m256 q = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(V[0], V[0]), _mm256_mul_ps(V[1], V[1])), _mm256_mul_ps(V[2], V[2]));
            q = _mm256_andnot_ps(_mm256_castsi256_ps(dead), q);
            __m128 h = _mm_max_ps(_mm256_castps256_ps128(q), _mm256_extractf128_ps(q, 1));
            h = _mm_max_ps(h, _mm_movehl_ps(h, h)); h = _mm_max_ss(h, _mm_movehdup_ps(h));
            if (first) {
                const int j = __builtin_ctz(todo);
                float e[8];
                first = 0; todo &= todo - 1u;
                _mm256_storeu_ps(e, P[0]); s[0] = e[j]; _mm256_storeu_ps(e, P[1]); s[1] = e[j]; _mm256_storeu_ps(e, P[2]); s[2] = e[j]; s[3] = 0.0f;
                top = spu_splat_u32(p3_f2b(_mm_cvtss_f32(h)));
            } else if (!(p3_b2f(t0) > _mm_cvtss_f32(h))) top = spu_splat_u32(p3_f2b(_mm_cvtss_f32(h)));
            p3_ball8(s, P[0], P[1], P[2], todo);
            continue;
        }
        /* a number out of bounds: with the helpers, one by one */
        for (uint32_t j = 0; j < m; j++) {
            const u128 a = p3_u(p3_ld(p + j * st)), v = p3_u(p3_ld(u + j * st)), w = spu_splat_u32(a._u32[3]);
            if (spu_fcgt(spu_zero(), w)._u32[0]) continue;
            const u128 vv = spu_fm(v, v), v2 = spu_splat_u32(spu_fa(spu_fa(vv, spu_splat_u32(vv._u32[1])), spu_splat_u32(vv._u32[2]))._u32[0]);
            u128 at = a;
            if (moved) { const u128 t = spu_splat_u32(spu_fs(ctx->gpr[29], w)._u32[0]); at = spu_fma(spu_fm(ctx->gpr[38], t), t, spu_fma(v, t, a)); }
            top = first ? v2 : spu_selb(v2, top, spu_fcgt(top, v2));
            u128 b; memcpy(&b, s, 16);
            if (first) { b = at; b._u32[3] = 0; first = 0; } else b = p3_ball_lifted(b, at);
            memcpy(s, &b, 16);
        }
    }
    memcpy(&ctx->gpr[18], s, 16); ctx->gpr[24] = top;
    return 1;
}

/* ---- 41F0: [r11 + r29] *= (distance of [r13 + r47] from r41, + 1) ^ r39: log2 and exp2 by polynomials, eight at a time ---- */
/* the lifted constants, r20 on */
static const uint32_t p3_pow_c[20] = { 0x3EFFFFFDu, 0xBE2AAA4Fu, 0x3D2AA0E5u, 0xBC08026Du, 0x3AAE4F6Fu, 0xB9142E40u, 0x3F317217u, 0x3F7FFFFFu, 0x3FB8AA10u, 0,
                                       0xBF389E54u, 0x3EF5162Du, 0xBEB1D206u, 0xBE0CD4FDu, 0x3E77ADBDu, 0, 0, 0x3D5541C9u, 0xBC188B0Du, 0 };
/* one pass with the helpers: the lifted statements */
P3_RARE void p3_41f0_pass(const u128* g, const uint8_t* at, uint8_t* to)
{
    const u128 r69 = spu_fs(p3_u(p3_ld(at)), g[41]), r67 = spu_fm(r69, r69);
    const u128 r2 = spu_splat_u32(spu_fa(spu_fa(r67, spu_splat_u32(r67._u32[1])), spu_splat_u32(r67._u32[2]))._u32[0]);
    const u128 r3 = spu_fi(r2, spu_frsqest(r2));
    const u128 r5 = spu_fma(spu_fnms(r2, spu_fm(r3, r3), g[12]), spu_fm(r3, g[44]), r3);
    const u128 r7 = spu_fa(spu_selb(g[18], spu_fm(r5, r2), spu_fcgt(r2, g[43])), g[49]);
    const u128 r75 = spu_andc(r7, g[15]), neg = spu_and(spu_fcgt(g[18], r7), g[35]), nul = spu_fceq(r7, g[17]);
    const u128 r77 = spu_ai(spu_andi(spu_rotmi(r75, -23), 255), -127);
    const u128 m = spu_fs(spu_sf(spu_shli(r77, 23), r75), g[12]), m2 = spu_fm(m, m);
    const u128 r70 = spu_fma(m, spu_fma(m, g[38], g[37]), g[33]), r69b = spu_fma(m, spu_fma(m, g[31], g[30]), g[28]);
    const u128 r66 = spu_fma(m, spu_fma(m, r70, g[34]), g[32]);
    const u128 r79 = spu_fm(g[39], spu_fa(spu_fma(spu_fm(m2, m2), r66, spu_fm(m, r69b)), spu_csflt(r77, 155)));
    const u128 r10 = spu_cflts(spu_fa(r79, spu_andc(g[27], spu_rotmai(r79, -31))), 173);
    const u128 f = spu_fm(spu_fs(spu_csflt(r10, 155), r79), g[26]), f2 = spu_fm(f, f);
    const u128 r70b = spu_fma(f, spu_fma(f, spu_fma(f, g[25], g[24]), g[23]), g[22]), r69c = spu_fma(f, spu_fma(f, spu_fma(f, g[21], g[20]), g[42]), g[12]);
    const u128 r63 = spu_fm(spu_fma(spu_fm(f2, f2), r70b, r69c), spu_shli(spu_ai(r10, 127), 23));
    p3_st(to, p3_f(spu_fm(p3_u(p3_ld(to)), spu_selb(spu_selb(r63, spu_or(r63, g[15]), neg), g[17], nul))));
}
/* the reciprocal root's estimate, eight normal numbers: the table by vpermd, no gather (edge_lut.h) */
P3_INL __m256 p3_rsq8(__m256 x)
{
    const __m256i u = _mm256_castps_si256(x), i = _mm256_srli_epi32(u, 18);
    const uint32_t* const t = spu_frsqest_fraction_lut;
#define P3_ROW(k) _mm256_castsi256_ps(_mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(t + 8 * (k))), i))
    const __m256 b3 = _mm256_castsi256_ps(_mm256_slli_epi32(i, 28)), b4 = _mm256_castsi256_ps(_mm256_slli_epi32(i, 27)), b5 = _mm256_castsi256_ps(_mm256_slli_epi32(i, 26));
    const __m256 lo = _mm256_blendv_ps(_mm256_blendv_ps(P3_ROW(0), P3_ROW(1), b3), _mm256_blendv_ps(P3_ROW(2), P3_ROW(3), b3), b4);
    const __m256 hi = _mm256_blendv_ps(_mm256_blendv_ps(P3_ROW(4), P3_ROW(5), b3), _mm256_blendv_ps(P3_ROW(6), P3_ROW(7), b3), b4);
#undef P3_ROW
    const __m256i e = _mm256_castps_si256(_mm256_blendv_ps(lo, hi, b5));
    const __m256i ex = _mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(_mm256_and_si256(_mm256_srli_epi32(u, 23), _mm256_set1_epi32(0xFF)), _mm256_set1_epi32(1)), 1));
    /* fi: p3_fi1 */
    const __m256i a = _mm256_slli_epi32(_mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(e, 10), _mm256_set1_epi32(0x1FFF)), _mm256_set1_epi32(0x2000)), 18);
    const __m256i s = _mm256_mullo_epi32(_mm256_and_si256(e, _mm256_set1_epi32(0x3FF)), _mm256_and_si256(u, _mm256_set1_epi32(0x7FFFF)));
    const __m256i m = _mm256_sub_epi32(a, _mm256_srli_epi32(_mm256_add_epi32(s, _mm256_set1_epi32(1)), 1));
    const __m256i low = _mm256_cmpgt_epi32(m, _mm256_set1_epi32(-1));
    const __m256i f = _mm256_blendv_epi8(_mm256_srli_epi32(m, 8), _mm256_srli_epi32(m, 7), low);
    return _mm256_castsi256_ps(_mm256_or_si256(_mm256_slli_epi32(_mm256_add_epi32(ex, low), 23), _mm256_and_si256(f, _mm256_set1_epi32(0x7FFFFF))));
}
static int pt3_41f0(spu_context* ctx)
{
    const uint32_t n = p3_w(ctx, 19) - p3_w(ctx, 14), st = p3_w(ctx, 36), s = p3_w(ctx, 13) + p3_w(ctx, 47), d = p3_w(ctx, 11) + p3_w(ctx, 29);
    if (!n || n > P3_NMAX || !p3_fits(s, st, n) || !p3_fits(d, 16, n) || !p3_apart(s, s + st * (n - 1u) + 16u, d, d + 16u * n) || SPU_X_IRQ(ctx)) return 0;
    __m128i bad = _mm_or_si128(_mm_or_si128(p3_ne(ctx, 12, 0x3F800000u), p3_ne(ctx, 15, 0x80000000u)), _mm_or_si128(p3_ri(ctx, 17), p3_ri(ctx, 18)));
    for (int r = 20; r < 39; r++) if (p3_pow_c[r - 20]) bad = _mm_or_si128(bad, p3_ne(ctx, r, p3_pow_c[r - 20]));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ne(ctx, 42, 0xBF800000u), p3_ne(ctx, 43, 0x00800000u)), _mm_or_si128(p3_ne(ctx, 44, 0x3F000000u), p3_ne(ctx, 49, 0x3F800000u))));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ne(ctx, 48, 0x00010203u), p3_ne(ctx, 39, p3_w(ctx, 39))), p3_over(p3_rf(ctx, 39), P3_2(16))));
    bad = _mm_or_si128(bad, _mm_and_si128(p3_over(p3_rf(ctx, 41), P3_LIM), _mm_setr_epi32(-1, -1, -1, 0)));
    if (p3_any(bad) || ((p3_w(ctx, 45) & 0xEFEFEFEFu) ^ 0x04050607u) || ((p3_w(ctx, 46) & 0xEFEFEFEFu) ^ 0x08090A0Bu)) return 0;
    const u128* const g = ctx->gpr;
    const __m256 cx = _mm256_set1_ps(g[41]._f32[0]), cy = _mm256_set1_ps(g[41]._f32[1]), cz = _mm256_set1_ps(g[41]._f32[2]), pw = _mm256_set1_ps(g[39]._f32[0]);
    const __m256 one = _mm256_set1_ps(1.0f), half = _mm256_set1_ps(0.5f), zero = _mm256_setzero_ps();
    const __m256i i127 = _mm256_set1_epi32(127);
#define P3_K(r) _mm256_castsi256_ps(_mm256_set1_epi32((int)p3_pow_c[(r) - 20]))
#define P3_FMA(a, b, c) _mm256_fmadd_ps(a, b, c)
    const uint8_t* p = ctx->ls + s;
    uint8_t* q = ctx->ls + d;
    for (uint32_t k = 0; k < n; k += 8, p += 8u * st, q += 128) {
        const uint32_t m = n - k < 8u ? n - k : 8u;
        __m256 v[4]; p3_ld8(p, st, m, v);
        __m256i odd = p3_over8(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(v[0]), p3_mag8(v[1])), p3_mag8(v[2])), P3_LIM);
        const __m256 dx = _mm256_sub_ps(v[0], cx), dy = _mm256_sub_ps(v[1], cy), dz = _mm256_sub_ps(v[2], cz);
        const __m256 d2 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)), _mm256_mul_ps(dz, dz));
        const __m256 e = p3_rsq8(d2), r5 = P3_FMA(_mm256_fnmadd_ps(d2, _mm256_mul_ps(e, e), one), _mm256_mul_ps(e, half), e);
        /* the distance + 1: 1 to 2^62 */
        const __m256 x = _mm256_add_ps(_mm256_and_ps(_mm256_cmp_ps(d2, _mm256_castsi256_ps(_mm256_set1_epi32(0x00800000)), _CMP_GT_OQ), _mm256_mul_ps(r5, d2)), one);
        const __m256i ex = _mm256_sub_epi32(_mm256_srli_epi32(_mm256_castps_si256(x), 23), i127);
        const __m256 a = _mm256_sub_ps(_mm256_or_ps(_mm256_and_ps(x, _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFF))), one), one), a2 = _mm256_mul_ps(a, a);
        const __m256 h = P3_FMA(a, P3_FMA(a, P3_FMA(a, P3_FMA(a, P3_K(38), P3_K(37)), P3_K(33)), P3_K(34)), P3_K(32));
        const __m256 l = _mm256_mul_ps(a, P3_FMA(a, P3_FMA(a, P3_K(31), P3_K(30)), P3_K(28)));
        const __m256 r79 = _mm256_mul_ps(pw, _mm256_add_ps(P3_FMA(_mm256_mul_ps(a2, a2), h, l), _mm256_cvtepi32_ps(ex)));   /* below 2^23 */
        const __m256i r10 = _mm256_cvttps_epi32(_mm256_add_ps(r79, _mm256_andnot_ps(_mm256_cmp_ps(r79, zero, _CMP_LT_OQ), P3_K(27))));
        const __m256 f = _mm256_mul_ps(_mm256_sub_ps(_mm256_cvtepi32_ps(r10), r79), P3_K(26)), f2 = _mm256_mul_ps(f, f);
        const __m256 h2 = P3_FMA(f, P3_FMA(f, P3_FMA(f, P3_K(25), P3_K(24)), P3_K(23)), P3_K(22));
        const __m256 l2 = P3_FMA(f, P3_FMA(f, P3_FMA(f, P3_K(21), P3_K(20)), _mm256_set1_ps(-1.0f)), one);
        const __m256 r = _mm256_mul_ps(P3_FMA(_mm256_mul_ps(f2, f2), h2, l2), _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_add_epi32(r10, i127), 23)));
        odd = _mm256_or_si256(odd, p3_over8(p3_mag8(r), 0x7F7FFFFE));
        if (__builtin_expect(_mm256_testz_si256(odd, odd), 1)) {
            __m128i big = _mm_setzero_si128();
            __m128 o[8];
            float w[8]; _mm256_storeu_ps(w, r);
            for (uint32_t j = 0; j < m; j++) { o[j] = _mm_mul_ps(p3_ld(q + 16u * j), _mm_set1_ps(w[j])); big = _mm_max_epi32(big, p3_mag(o[j])); }
            if (__builtin_expect(!p3_any(_mm_cmpgt_epi32(big, _mm_set1_epi32(0x7F7FFFFE))), 1)) {
                for (uint32_t j = 0; j < m; j++) p3_st(q + 16u * j, _mm_add_ps(o[j], _mm_setzero_ps()));
                continue;
            }
        }
        for (uint32_t j = 0; j < m; j++) p3_41f0_pass(g, p + j * st, q + 16u * j);
    }
#undef P3_K
#undef P3_FMA
    p3_step(ctx, 14, n); p3_steps(ctx, 13, 36, n); p3_step(ctx, 11, n * 16u);
    return 1;
}

/* ---- the new velocity of a particle that went round (6330): x = the random numbers, old = the velocity (its w is kept) ----
 * The bounds of p3_newvel_odd (r28, r36, r37 to 2^8, r38-r41 to 2^40): r71 below 2^17, r70 and r69 below 2^59, the squares' sum below 2^120. */
P3_INL __m128i p3_newvel_odd(const spu_context* ctx)
{
    __m128i odd = _mm_or_si128(p3_over(p3_rf(ctx, 28), P3_2(8)), _mm_or_si128(p3_over(p3_rf(ctx, 36), P3_2(8)), p3_over(p3_rf(ctx, 37), P3_2(8))));
    odd = _mm_or_si128(odd, _mm_or_si128(p3_over(p3_rf(ctx, 38), P3_2(40)), p3_over(p3_rf(ctx, 39), P3_2(40))));
    return _mm_or_si128(odd, _mm_or_si128(p3_over(p3_rf(ctx, 40), P3_2(40)), p3_over(p3_rf(ctx, 41), P3_2(40))));
}
P3_INL __m128 p3_newvel(const spu_context* ctx, __m128 x, __m128 old)
{
    const __m128 r71 = _mm_fmadd_ps(x, p3_rf(ctx, 36), p3_rf(ctx, 37)), r70 = _mm_fmadd_ps(r71, p3_rf(ctx, 40), p3_rf(ctx, 41)), q = _mm_mul_ps(r70, r70);
    const __m128 r69 = _mm_fmsub_ps(_mm_permute_ps(r71, 0xFF), p3_rf(ctx, 39), p3_rf(ctx, 38));
    const float d2 = _mm_cvtss_f32(_mm_add_ss(_mm_add_ss(q, _mm_movehdup_ps(q)), _mm_movehl_ps(q, q)));
    const __m128 dir = d2 > p3_b2f(0x0DA2425Fu) ? _mm_mul_ps(r70, _mm_set1_ps(p3_root1(d2))) : r70;
    return _mm_blend_ps(_mm_add_ps(_mm_fmadd_ps(r69, _mm_blend_ps(dir, _mm_setzero_ps(), 8), r70), _mm_setzero_ps()), old, 8);
}
/* the constants of both: r27 r29 r42 r43 r48-r52 */
P3_INL __m128i p3_newvel_consts(const spu_context* ctx)
{
    const __m128i a = _mm_or_si128(p3_ne(ctx, 29, 75), p3_ne4(ctx, 42, ~0u, ~0u, ~0u, 0)), b = _mm_or_si128(p3_ne(ctx, 43, 0x37000000u), p3_ne(ctx, 52, 0x0DA2425Fu));
    return _mm_or_si128(_mm_or_si128(a, b), _mm_or_si128(p3_cwds(ctx, 48, 49, 50, 51), _mm_cvtsi32_si128((int)(p3_w(ctx, 27) ^ 65537u))));
}

/* 6330: 1: on at 6318, 2: that was the last one */
static int pt3_6330(spu_context* ctx)
{
    const uint32_t v = p3_w(ctx, 25), p = p3_w(ctx, 21);
    __m128i bad = _mm_or_si128(p3_newvel_consts(ctx), _mm_or_si128(p3_ne(ctx, 12, 0x00010203u), p3_ne4(ctx, 18, 0, 0, 0, ~0u)));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ne(ctx, 16, 0x3F000000u), p3_ne(ctx, 17, 0x3F800000u)), p3_newvel_odd(ctx)));
    if (p3_any(bad) || ((p3_w(ctx, 13) & 0xEFEFEFEFu) ^ 0x04050607u) || ((p3_w(ctx, 14) & 0xEFEFEFEFu) ^ 0x08090A0Bu) || SPU_X_IRQ(ctx)) return 0;
    uint8_t* const to = ctx->ls + (v & P3_LSQ);
    p3_st(to, p3_newvel(ctx, p3_rf(ctx, 28), p3_ld(to)));
    p3_st(ctx->ls + (p & P3_LSQ), p3_rf(ctx, 15));
    p3_set(ctx, 28, _mm_castps_si128(p3_unit(p3_draw(ctx->gpr[28]))));
    p3_step(ctx, 26, 1);
    return p3_w(ctx, 26) == p3_w(ctx, 32) ? 2 : 1;
}

/* ---- 61E8: the point r8 against the hulls: r9 a hull's planes, r2 how many, r17 its byte in the list of the counts (to r20).
 * Inside: no plane has it on its positive side. 1: inside one (6324), 2: in none (6290) ---- */
static int pt3_61e8(spu_context* ctx)
{
    const __m128 pt = p3_rf(ctx, 8);
    const uint8_t* const ls = ctx->ls;
    uint32_t a = p3_w(ctx, 9), c = p3_w(ctx, 17);
    const uint32_t ce = p3_w(ctx, 20);
    int32_t cnt = (int8_t)p3_w(ctx, 2);
    if (p3_any(p3_over(pt, P3_LIM)) || (a & 15u) || a >= SPU_LS_SIZE || SPU_X_IRQ(ctx)) return 0;
    if ((p3_w(ctx, 20) - c) - 1u > 0x1000u) return 0;
    const __m128 x = _mm_permute_ps(pt, 0x00), y = _mm_permute_ps(pt, 0x55), z = _mm_permute_ps(pt, 0xAA), w = _mm_permute_ps(pt, 0xFF);
    /* the constants the lifted loop reads */
    if (((spu_xls_read(ctx, ls, 0xCEB0)._u32[0] & 0xEFEFEFEFu) ^ 0x04050607u) || ((spu_xls_read(ctx, ls, 0xCEC0)._u32[0] & 0xEFEFEFEFu) ^ 0x08090A0Bu) ||
        ((spu_xls_read(ctx, ls, 0xCED0)._u32[0] & 0xEFEFEFEFu) ^ 0x0C0D0E0Fu)) return 0;
    for (;;) {
        if (cnt < 0) return 0;
        if (cnt == 0) return 1;   /* only at the start: no plane */
        const uint32_t e = a + 16u * (uint32_t)cnt;
        if (e + 48u > SPU_LS_SIZE) return 0;   /* four at a time read up to three past the last */
        int out = 0;
        for (; a < e && !out; a += 64) {
            const uint32_t left = (e - a) >> 4, keep = left < 4u ? (1u << left) - 1u : 15u;
            __m128 p0 = p3_ld(ls + a), p1 = p3_ld(ls + a + 16), p2 = p3_ld(ls + a + 32), p3 = p3_ld(ls + a + 48);
            _MM_TRANSPOSE4_PS(p0, p1, p2, p3);
            const __m128i odd = _mm_cmpgt_epi32(_mm_max_epi32(_mm_max_epi32(p3_mag(p0), p3_mag(p1)), _mm_max_epi32(p3_mag(p2), p3_mag(p3))), _mm_set1_epi32(P3_LIM));
            if ((uint32_t)_mm_movemask_ps(_mm_castsi128_ps(odd)) & keep) return 0;
            const __m128 d = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(x, p0), _mm_mul_ps(y, p1)), _mm_mul_ps(z, p2)), _mm_mul_ps(w, p3));
            out = ((uint32_t)_mm_movemask_ps(_mm_cmpgt_ps(d, _mm_setzero_ps())) & keep) != 0u;
        }
        if (!out) return 1;
        a = e;
        if (++c >= ce || !(cnt = (int8_t)ls[c & SPU_LS_MASK])) return 2;
    }
}

/* ---- 6118 ----
 * r21 the positions, r25 the velocities, r33 apart; r26 up to r32. p = M0 (r19) * position, its fraction f; the new position is M1
 * (r19 + 0x40) * f, w = 1999 inside a hull and -1 outside (no hulls: outside). A particle whose p - f is longer than 0.5 went round:
 * a new velocity. Eight at a time, those that went round in order: they take from the same random numbers.
 * The hulls: r24 their counts, a byte each (0 the last), r20 their planes; read once, the loop does not write them. */
#define P3_PLANES 256u
static int pt3_6118(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const uint32_t n = p3_w(ctx, 32) - p3_w(ctx, 26), st = p3_w(ctx, 33), po = p3_w(ctx, 21), vo = p3_w(ctx, 25), ma = p3_w(ctx, 19), mb = p3_w(ctx, 23);
    if (!n || n > P3_NMAX || st < 16u || !p3_fits(po, st, n) || !p3_fits(vo, st, n) || !p3_fits(ma, 16, 5) || !p3_fits(mb, 16, 4) || SPU_X_IRQ(ctx)) return 0;
    const uint32_t len = st * (n - 1u) + 16u, pe = po + len, ve = vo + len;
    if ((vo > po ? vo - po : po - vo) % st == 0u && !p3_apart(po, pe, vo, ve)) return 0;   /* one's position another's velocity */
    if (!p3_apart(po, pe, ma, ma + 0x50u) || !p3_apart(vo, ve, ma, ma + 0x50u) || !p3_apart(po, pe, mb, mb + 0x40u) || !p3_apart(vo, ve, mb, mb + 0x40u) ||
        !p3_apart(po, pe, 0xCEB0u, 0xCEE0u) || !p3_apart(vo, ve, 0xCEB0u, 0xCEE0u)) return 0;
    __m128i bad = _mm_or_si128(p3_newvel_consts(ctx), p3_newvel_odd(ctx));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ne(ctx, 22, 0x00010203u), p3_ne(ctx, 30, 0x3F7FFFFFu)), _mm_or_si128(p3_ne(ctx, 31, 0x007FFFFFu), p3_ne(ctx, 35, 0x3F800000u))));
    bad = _mm_or_si128(bad, _mm_or_si128(_mm_or_si128(p3_ri(ctx, 44), p3_ne(ctx, 45, 0x00800000u)), _mm_or_si128(p3_ne(ctx, 47, 0x3F000000u), p3_ne4(ctx, 46, 0, 0, 0, ~0u))));
    /* the matrices, x to w of each column, and the first position: a cheap refusal */
    __m128 m[8];
    for (uint32_t j = 0; j < 5; j++) m[j] = p3_ld(ls + ma + 16u * j);
    for (uint32_t j = 1; j < 4; j++) m[4 + j] = p3_ld(ls + mb + 16u * j);
    __m128i big = p3_mag(p3_ld(ls + po));
    for (int j = 0; j < 8; j++) big = _mm_max_epi32(big, p3_mag(m[j]));
    bad = _mm_or_si128(bad, _mm_and_si128(_mm_cmpgt_epi32(big, _mm_set1_epi32(P3_LIM)), _mm_setr_epi32(-1, -1, -1, 0)));
    if (p3_any(bad) || ((spu_xls_read(ctx, ls, 0xCEB0)._u32[0] & 0xEFEFEFEFu) ^ 0x04050607u) || ((spu_xls_read(ctx, ls, 0xCEC0)._u32[0] & 0xEFEFEFEFu) ^ 0x08090A0Bu) ||
        ((spu_xls_read(ctx, ls, 0xCED0)._u32[0] & 0xEFEFEFEFu) ^ 0x0C0D0E0Fu)) return 0;
    /* the hulls */
    float pl[P3_PLANES][4];
    uint32_t cnt[16], hulls = 0;
    if (p3_w(ctx, 34) != 0u) {
        const uint32_t c = p3_w(ctx, 24), ce = p3_w(ctx, 20);
        uint32_t k = 0;
        if (c >= SPU_LS_SIZE || ce - c - 1u >= 16u || (ce & 15u)) return 0;
        for (uint32_t j = c; j < ce && ls[j & SPU_LS_MASK]; j++) { k += cnt[hulls++] = ls[j & SPU_LS_MASK]; if (cnt[hulls - 1u] > 127u) return 0; }
        const uint32_t e = ce + 16u * k;
        if (k > P3_PLANES || e > SPU_LS_SIZE || !p3_apart(po, pe, c, e) || !p3_apart(vo, ve, c, e)) return 0;
        big = _mm_setzero_si128();
        for (uint32_t j = 0; j < k; j++) { const __m128 q = p3_ld(ls + ce + 16u * j); big = _mm_max_epi32(big, p3_mag(q)); _mm_storeu_ps(pl[j], q); }
        if (p3_any(_mm_cmpgt_epi32(big, _mm_set1_epi32(P3_LIM)))) return 0;
    }
    __m256 M[8][3];
    for (int j = 0; j < 8; j++) { M[j][0] = _mm256_broadcastss_ps(m[j]); M[j][1] = _mm256_broadcastss_ps(_mm_permute_ps(m[j], 0x55)); M[j][2] = _mm256_broadcastss_ps(_mm_permute_ps(m[j], 0xAA)); }
    const __m256 zero = _mm256_setzero_ps(), almost = _mm256_castsi256_ps(_mm256_set1_epi32(0x3F7FFFFF));
    uint8_t *p = ls + po, *v = ls + vo;
    u128 rn = ctx->gpr[28];
    uint32_t k = 0, went = 0;
    __m128i x = _mm_setzero_si128();   /* the random numbers' whole form, after the first */
    while (k < n) {
        const uint32_t cn = n - k < 8u ? n - k : 8u;
        uint32_t now = cn;
        __m256 a[4], t[3], f[3], o[3];
        p3_ld8(p, st, cn, a);
        for (int j = 0; j < 3; j++) {
            t[j] = _mm256_add_ps(_mm256_fmadd_ps(M[2][j], a[2], _mm256_fmadd_ps(M[1][j], a[1], _mm256_mul_ps(M[0][j], a[0]))), M[3][j]);
            f[j] = _mm256_sub_ps(t[j], p3_whole(_mm256_sub_ps(t[j], _mm256_and_ps(_mm256_cmp_ps(t[j], zero, _CMP_LT_OQ), almost))));
        }
        const __m256i mag = _mm256_max_epi32(_mm256_max_epi32(_mm256_max_epi32(p3_mag8(a[0]), p3_mag8(a[1])), _mm256_max_epi32(p3_mag8(a[2]), p3_mag8(t[0]))), _mm256_max_epi32(p3_mag8(t[1]), p3_mag8(t[2])));
        const uint32_t odd = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(p3_over8(mag, P3_LIM))) & ((1u << cn) - 1u);
        if (__builtin_expect(odd != 0u, 0)) { now = (uint32_t)__builtin_ctz(odd); if (!now) break; }   /* up to it */
        for (int j = 0; j < 3; j++)
            o[j] = _mm256_add_ps(_mm256_fmadd_ps(M[6][j], f[2], _mm256_fmadd_ps(M[5][j], f[1], _mm256_mul_ps(M[4][j], f[0]))), M[7][j]);
        /* in a hull: on no plane's positive side */
        __m256 in = zero;
        const float* q = pl[0];
        for (uint32_t h = 0; h < hulls; h++) {
            __m256 out = in;   /* those already inside one need no look */
            const float* const qe = q + 4u * cnt[h];
            for (const float* r = q; r != qe; r += 4) {
                const __m256 d = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(o[0], _mm256_broadcast_ss(r)), _mm256_mul_ps(o[1], _mm256_broadcast_ss(r + 1))),
                                                             _mm256_mul_ps(o[2], _mm256_broadcast_ss(r + 2))), _mm256_broadcast_ss(r + 3));
                out = _mm256_or_ps(out, _mm256_cmp_ps(d, zero, _CMP_GT_OQ));
                if (_mm256_movemask_ps(out) == 0xFF) break;
            }
            q = qe;
            in = _mm256_or_ps(in, _mm256_andnot_ps(out, _mm256_castsi256_ps(_mm256_set1_epi32(-1))));
            if (_mm256_movemask_ps(in) == 0xFF) break;
        }
        const __m256 w = _mm256_blendv_ps(_mm256_set1_ps(-1.0f), _mm256_castsi256_ps(_mm256_set1_epi32(0x44F9E000)), in);
        /* round: the length of t - f, its root to 1 in 10^6 */
        const __m256 dx = _mm256_sub_ps(t[0], f[0]), dy = _mm256_sub_ps(t[1], f[1]), dz = _mm256_sub_ps(t[2], f[2]);
        const __m256 d2 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)), _mm256_mul_ps(dz, dz));
        uint32_t round = (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(d2, _mm256_set1_ps(0.24f), _CMP_GT_OQ)) & ((1u << now) - 1u);
        if (round) {
            uint32_t near_ = round & (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(d2, _mm256_set1_ps(0.26f), _CMP_LT_OQ));
            for (; near_; near_ &= near_ - 1u) {
                const int j = __builtin_ctz(near_);
                float e[8]; _mm256_storeu_ps(e, d2);
                if (!(p3_root1(e[j]) * e[j] > 0.5f)) round &= ~(1u << j);
            }
            for (; round; round &= round - 1u) {
                uint8_t* const to = v + (uint32_t)__builtin_ctz(round) * st;
                p3_st(to, p3_newvel(ctx, p3_f(rn), p3_ld(to)));
                x = went++ ? p3_next(x) : p3_draw(rn);
                rn = p3_u(p3_unit(x));
            }
        }
        const __m256 x0 = _mm256_add_ps(o[0], zero), y0 = _mm256_add_ps(o[1], zero), z0 = _mm256_add_ps(o[2], zero);
        const __m256 l0 = _mm256_unpacklo_ps(x0, y0), h0 = _mm256_unpackhi_ps(x0, y0), l1 = _mm256_unpacklo_ps(z0, w), h1 = _mm256_unpackhi_ps(z0, w);
        const __m256 q0 = _mm256_shuffle_ps(l0, l1, 0x44), q1 = _mm256_shuffle_ps(l0, l1, 0xEE), q2 = _mm256_shuffle_ps(h0, h1, 0x44), q3 = _mm256_shuffle_ps(h0, h1, 0xEE);
        if (now == 8u) {
            p3_st2(p, p + 4u * st, q0); p3_st2(p + st, p + 5u * st, q1); p3_st2(p + 2u * st, p + 6u * st, q2); p3_st2(p + 3u * st, p + 7u * st, q3);
        } else {
            const __m256 q4[4] = { q0, q1, q2, q3 };
            for (uint32_t j = 0; j < now; j++) p3_st(p + j * st, j < 4u ? _mm256_castps256_ps128(q4[j]) : _mm256_extractf128_ps(q4[j - 4u], 1));
        }
        k += now; p += now * st; v += now * st;
        if (odd) break;
    }
    if (k == n) return 1;   /* the return: nothing of the loop's is read after it */
    ctx->gpr[28] = rn;      /* else the lifted loop from this particle on */
    p3_step(ctx, 26, k); p3_steps(ctx, 21, 33, k); p3_steps(ctx, 25, 33, k);
    return 0;
}
#endif
