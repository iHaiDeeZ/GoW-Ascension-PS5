/* The particles' program (spu_0000_at_00671880, the task set's image 1): its hot loops, native (2026-12-28).
 *   70EC  a particle's tests (dead, not born, transparent), its outline moved into the view, the six planes and the
 *         fade by its size on the screen, until one is left (on to 0x9CE8) or the batch is done (on to 0x6E30)
 *   D230  a colour through the tone curve (with 0xCFD8, 0xD04C, 0xD158, 0xD120), a whole call
 *   7F58  a particle's 2x2 turn (sine and cosine) and size
 *   5698  a particle's start values, its random scatter (0x5920) and its age
 *   5920  the scatter: random numbers (k * 75 mod 65537) times a vector, added to a particle's fields
 *   CB90  position and speed by a 4x4 matrix
 *   54D8  the random numbers moved on n steps
 *   8188  the turn's speed, 8320 the fade by depth, 6670 the colour's scale, 4B78 4C10 4C68 index and word copies
 * All but 70EC and D230 do every pass but the last, which the lifted code does (and with it the registers it leaves).
 * The arithmetic is the lifted code's, operation for operation: either its own helpers, or the plain operation with
 * the largest magnitude of all results kept: at FLT_MAX or above (what the lifted check sends to the exact path) the
 * pass is left to the lifted code or done again with the helpers, before anything of it was stored. A result's zero is
 * made +0 where it is stored or its bits are looked at; between two operations its sign changes nothing.
 * tests/run_pt1.sh: bit for bit the lifted code. */
#ifndef GOWA_PT1_PARTICLES_H
#define GOWA_PT1_PARTICLES_H
#include <immintrin.h>

#define PT1_LSQ (SPU_LS_MASK & ~15u)
#define PT1_REC 160u                    /* bytes of a particle */
#define PT1_NMAX (SPU_LS_SIZE / PT1_REC)
#define PT1_BE32 SPU_LS_SHUFFLE_BSWAP32
#define PT1_BE32X2 _mm256_broadcastsi128_si256(PT1_BE32)

static inline uint32_t pt1_be(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static inline void pt1_wbe(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline __m128i pt1_rd(const uint8_t* ls, uint32_t ea) { return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + (ea & PT1_LSQ))), PT1_BE32); }
static inline void pt1_wr(uint8_t* ls, uint32_t ea, __m128i v) { _mm_storeu_si128((__m128i*)(ls + (ea & PT1_LSQ)), _mm_shuffle_epi8(v, PT1_BE32)); }
static inline __m128i pt1_g(const spu_context* ctx, int r) { return _mm_loadu_si128((const __m128i*)&ctx->gpr[r]); }
static inline void pt1_s(spu_context* ctx, int r, __m128i v) { _mm_storeu_si128((__m128i*)&ctx->gpr[r], v); }
static inline uint32_t pt1_w(const spu_context* ctx, int r) { return ctx->gpr[r]._u32[0]; }
static inline void pt1_add(spu_context* ctx, int r, uint32_t d) { pt1_s(ctx, r, _mm_add_epi32(pt1_g(ctx, r), _mm_set1_epi32((int)d))); }
/* register r = r + n * register s, by lane */
static inline void pt1_addn(spu_context* ctx, int r, int s, uint32_t n)
{ pt1_s(ctx, r, _mm_add_epi32(pt1_g(ctx, r), _mm_mullo_epi32(pt1_g(ctx, s), _mm_set1_epi32((int)n)))); }
static inline int pt1_same(__m128i a, __m128i b) { a = _mm_xor_si128(a, b); return _mm_testz_si128(a, a); }
static inline int pt1_is(const spu_context* ctx, int r, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{ return pt1_same(pt1_g(ctx, r), _mm_setr_epi32((int)a, (int)b, (int)c, (int)d)); }
static inline int pt1_splat(const spu_context* ctx, int r, uint32_t v) { return pt1_same(pt1_g(ctx, r), _mm_set1_epi32((int)v)); }
/* the word at ea as lqd + rotqby give it: a pointer off a word's start goes round its quadword */
static inline uint32_t pt1_word(const uint8_t* ls, uint32_t ea)
{
    if (__builtin_expect(!(ea & 3u), 1)) return pt1_be(ls + (ea & SPU_LS_MASK));
    const uint8_t* q = ls + (ea & PT1_LSQ);
    return (uint32_t)q[ea & 15u] << 24 | (uint32_t)q[(ea + 1u) & 15u] << 16 | (uint32_t)q[(ea + 2u) & 15u] << 8 | q[(ea + 3u) & 15u];
}
/* do [a, a + na) and [b, b + nb) meet (no wrap: both inside the local store) */
static inline int pt1_meet(uint32_t a, uint32_t na, uint32_t b, uint32_t nb) { return a < b + nb && b < a + na; }

/* the largest magnitude of the results so far */
#define PT1_ABS4(x) _mm_and_si128(_mm_castps_si128(x), _mm_set1_epi32(0x7FFFFFFF))
#define PT1_ABS8(x) _mm256_and_si256(_mm256_castps_si256(x), _mm256_set1_epi32(0x7FFFFFFF))
#define PT1_K4(acc, x) ((acc) = _mm_max_epi32((acc), PT1_ABS4(x)))
#define PT1_K8(acc, x) ((acc) = _mm256_max_epi32((acc), PT1_ABS8(x)))
static inline int pt1_bad4(__m128i acc) { acc = _mm_cmpgt_epi32(acc, _mm_set1_epi32(0x7F7FFFFE)); return !_mm_testz_si128(acc, acc); }
static inline int pt1_bad8(__m256i acc) { acc = _mm256_cmpgt_epi32(acc, _mm256_set1_epi32(0x7F7FFFFE)); return !_mm256_testz_si256(acc, acc); }
static inline __m128 pt1_pos0(__m128 x) { return _mm_add_ps(x, _mm_setzero_ps()); }
static inline float pt1_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t pt1_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
#define PT1_BADU(u) (((u) & 0x7FFFFFFFu) > 0x7F7FFFFEu)
static inline float pt1_fma(float a, float b, float c) { return _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c))); }

/* frest and frsqest by lane, from the helpers' tables */
static inline __m128i pt1_frest(__m128i x)
{
    const __m128i e = _mm_and_si128(_mm_srli_epi32(x, 23), _mm_set1_epi32(255));
    const __m128i f = _mm_i32gather_epi32((const int*)spu_frest_fraction_lut, _mm_and_si128(_mm_srli_epi32(x, 18), _mm_set1_epi32(31)), 4);
    __m128i r = _mm_max_epi32(_mm_sub_epi32(_mm_set1_epi32(253), e), _mm_setzero_si128());
    r = _mm_blendv_epi8(r, _mm_set1_epi32(255), _mm_cmpeq_epi32(e, _mm_setzero_si128()));
    return _mm_or_si128(_mm_or_si128(_mm_slli_epi32(r, 23), f), _mm_and_si128(x, _mm_set1_epi32((int)0x80000000u)));
}
static inline __m128i pt1_frsqest(__m128i x)   /* x: no lane with exponent 0 */
{
    const __m128i e = _mm_and_si128(_mm_srli_epi32(x, 23), _mm_set1_epi32(255));
    const __m128i f = _mm_i32gather_epi32((const int*)spu_frsqest_fraction_lut, _mm_and_si128(_mm_srli_epi32(x, 18), _mm_set1_epi32(63)), 4);
    return _mm_or_si128(_mm_slli_epi32(_mm_sub_epi32(_mm_set1_epi32(190), _mm_srli_epi32(_mm_add_epi32(e, _mm_set1_epi32(1)), 1)), 23), f);
}
static inline __m128i pt1_fi(__m128i a, __m128i b) { return spu_xv(spu_fi(spu_xu(a), spu_xu(b))); }
/* 1 / x as the program makes it: the estimate, fi, one Newton step */
static inline __m128 pt1_recip(__m128 x, __m128i* acc)
{
    const __m128i xi = _mm_castps_si128(x);
    const __m128 e = _mm_castsi128_ps(pt1_fi(xi, pt1_frest(xi)));
    const __m128 r = _mm_fnmadd_ps(e, x, _mm_set1_ps(1.0f)), y = _mm_fmadd_ps(r, e, e);
    PT1_K4(*acc, e); PT1_K4(*acc, r); PT1_K4(*acc, y);
    return y;
}

/* ---- 0x70EC ---- */
/* the outline's area fade (LS[r1 + 0x73] set): the lengths of the triangles' cross products over the screen, an eighth
 * each, summed. w: the corners in the view (4 lanes a corner), m: the projection's rows. Its bits in *out; 0: a number
 * out of the plain operations' range, the lifted code does this particle. */
static __attribute__((noinline)) int pt1_area(const float (*w)[4], uint32_t nv, const __m128* m, uint32_t* out)
{
    float ex[16], ey[16], len[16];
    __m128i acc = _mm_setzero_si128();
    __m128 p0x = _mm_setzero_ps(), p0y = p0x;
    for (uint32_t j = 0; j < nv; j += 4) {
        const uint32_t l = nv - 1u;
#define PT1_C(k) _mm_loadu_ps(w[j + (k) < l ? j + (k) : l])
        __m128 x = PT1_C(0), y = PT1_C(1), z = PT1_C(2), q = PT1_C(3);
#undef PT1_C
        _MM_TRANSPOSE4_PS(x, y, z, q);
        __m128 c[3];
        for (int k = 0; k < 3; k++) {   /* clip x, y, w */
            const int i = k < 2 ? k : 3;
            const __m128 a = _mm_mul_ps(_mm_set1_ps(((const float*)&m[0])[i]), x);
            const __m128 b = _mm_fmadd_ps(_mm_set1_ps(((const float*)&m[1])[i]), y, a);
            const __m128 d = _mm_fmadd_ps(_mm_set1_ps(((const float*)&m[2])[i]), z, b);
            c[k] = _mm_add_ps(_mm_set1_ps(((const float*)&m[3])[i]), d);
            PT1_K4(acc, a); PT1_K4(acc, b); PT1_K4(acc, d); PT1_K4(acc, c[k]);
        }
        const __m128 iw = pt1_recip(c[2], &acc);
        if (!j) {
            p0x = _mm_mul_ps(iw, c[0]); p0y = _mm_mul_ps(iw, c[1]);
            p0x = _mm_shuffle_ps(p0x, p0x, 0); p0y = _mm_shuffle_ps(p0y, p0y, 0);
            PT1_K4(acc, p0x); PT1_K4(acc, p0y);
        }
        const __m128 gx = _mm_fmsub_ps(iw, c[0], p0x), gy = _mm_fmsub_ps(iw, c[1], p0y);
        PT1_K4(acc, gx); PT1_K4(acc, gy);
        _mm_storeu_ps(ex + j, gx); _mm_storeu_ps(ey + j, gy);
    }
    if (pt1_bad4(acc)) return 0;
    for (uint32_t j = nv; j < 16; j++) ex[j] = ey[j] = 0.0f;
    for (uint32_t j = 2; j < nv; j += 4) {
        const __m128 px = _mm_loadu_ps(ex + j - 1), py = _mm_loadu_ps(ey + j - 1), qx = _mm_loadu_ps(ex + j), qy = _mm_loadu_ps(ey + j);
        const __m128 a = _mm_mul_ps(px, qy), c = _mm_fnmadd_ps(qx, py, a), d = _mm_mul_ps(c, c);
        PT1_K4(acc, a); PT1_K4(acc, c); PT1_K4(acc, d);
        const __m128 on = _mm_cmpgt_ps(d, _mm_castsi128_ps(_mm_set1_epi32(0x00800000)));   /* else the length is 0 */
        const __m128 one = _mm_set1_ps(1.0f), v = _mm_blendv_ps(one, d, on);
        const __m128 e = _mm_castsi128_ps(pt1_fi(_mm_castps_si128(v), pt1_frsqest(_mm_castps_si128(v))));
        const __m128 e2 = _mm_mul_ps(e, e), eh = _mm_mul_ps(e, _mm_set1_ps(0.5f));
        const __m128 r = _mm_fnmadd_ps(v, e2, one), s = _mm_fmadd_ps(r, eh, e), t = _mm_mul_ps(s, v);
        PT1_K4(acc, e); PT1_K4(acc, e2); PT1_K4(acc, r); PT1_K4(acc, s); PT1_K4(acc, t);
        _mm_storeu_ps(len + j - 2, _mm_andnot_ps(_mm_set1_ps(-0.0f), _mm_and_ps(t, on)));
    }
    float sum = _mm_cvtss_f32(_mm_mul_ss(_mm_set_ss(len[0]), _mm_set_ss(0.125f)));
    PT1_K4(acc, _mm_set_ss(sum));
    for (uint32_t j = 1; j < nv - 2u; j++) { sum = pt1_fma(len[j], 0.125f, sum); PT1_K4(acc, _mm_set_ss(sum)); }
    if (pt1_bad4(acc)) return 0;
    *out = pt1_u(sum);
    return 1;
}

/* what is the same for all particles of a call and needed only by one that is drawn */
typedef struct pt1_view {
    __m256 fxy, fz, far4near4;          /* the planes' factors by lane; the far limit (lanes 0, 1), the near one (2, 3) */
    __m128 m[4];
    float r101, r115, r120, r121;
    int fade, clamp;                    /* LS[r1 + 0x73], r122 is not zero */
} pt1_view;

/* the bits as an ordered float: the SPU's largest exponent is beyond every plain number */
static inline __m128 pt1_lim(__m128i v)
{
    const __m128i e = _mm_set1_epi32(0x7F800000);
    return _mm_castsi128_ps(_mm_blendv_epi8(v, _mm_and_si128(v, _mm_set1_epi32((int)0xFF800000u)), _mm_cmpeq_epi32(_mm_and_si128(v, e), e)));
}

static __attribute__((noinline)) int pt1_70ec_view(const spu_context* ctx, uint32_t p1, uint32_t rec, uint32_t nrec, pt1_view* v)
{
    const uint8_t* const ls = ctx->ls;
    const uint32_t p97 = pt1_w(ctx, 97), cam = pt1_be(ls + p1 + 0xC0u) & PT1_LSQ, vp = pt1_be(ls + p1 + 0x3F0u) & PT1_LSQ;
    if (cam > SPU_LS_SIZE - 0x140u || ls[p97 + 0x158u]) return 0;   /* the latter: 0x9788's work */
    /* what is read once must not be written on the way: the particles, r1's frame, the corners, the count */
    if (pt1_meet(rec, nrec, cam + 0x40u, 0x100u) || pt1_meet(rec, nrec, 0x10B90u, 0xC0u) || pt1_meet(rec, nrec, p97 + 0x150u, 16u) ||
        pt1_meet(p1, 0x430u, cam + 0x40u, 0x100u) || pt1_meet(p1, 0x430u, 0x10B90u, 0xC0u) || pt1_meet(p1, 0x430u, p97 + 0x150u, 16u) ||
        pt1_meet(cam + 0x40u, 0x100u, 0x10B90u, 0xC0u) || pt1_meet(cam + 0x40u, 0x100u, p97 + 0xA00u, 16u) ||
        pt1_meet(p97 + 0x150u, 16u, 0x10B90u, 0xC0u) || pt1_meet(p97 + 0xA00u, 16u, 0x10B90u, 0xC0u))
        return 0;
    const __m128 a = _mm_castsi128_ps(pt1_rd(ls, cam + 0x100u)), b = _mm_castsi128_ps(pt1_rd(ls, cam + 0x110u));
    __m128 f = pt1_lim(pt1_rd(ls, cam + 0x120u)), n = pt1_lim(pt1_rd(ls, cam + 0x130u));
    f = _mm_max_ps(f, _mm_shuffle_ps(f, f, 0x4E)); f = _mm_max_ps(f, _mm_shuffle_ps(f, f, 0xB1));
    n = _mm_min_ps(n, _mm_shuffle_ps(n, n, 0x4E)); n = _mm_min_ps(n, _mm_shuffle_ps(n, n, 0xB1));
    v->fxy = _mm256_broadcast_ps(&(const __m128){ b[0], b[0], a[1], a[1] });
    v->fz = _mm256_broadcast_ps(&(const __m128){ b[2], b[2], a[2], a[2] });
    v->far4near4 = _mm256_broadcast_ps(&(const __m128){ f[0], f[0], n[0], n[0] });
    v->r101 = pt1_f(pt1_w(ctx, 101)); v->r115 = pt1_f(pt1_w(ctx, 115)); v->r120 = pt1_f(pt1_w(ctx, 120)); v->r121 = pt1_f(pt1_w(ctx, 121));
    v->clamp = (pt1_w(ctx, 122) & 0x7F800000u) != 0;
    v->fade = ls[p1 + 0x73u] != 0;
    if (v->fade) {
        if (vp > SPU_LS_SIZE - 0x40u || pt1_meet(rec, nrec, vp, 0x40u) || pt1_meet(p1, 0x430u, vp, 0x40u) || pt1_meet(vp, 0x40u, 0x10B90u, 0xC0u) ||
            pt1_meet(vp, 0x40u, p97 + 0xA00u, 16u) || pt1_meet(rec, nrec, 0x10B60u, 16u) || pt1_meet(rec, nrec, 0x10970u, 32u) ||
            pt1_meet(p1, 0x430u, 0x10B60u, 16u) || pt1_meet(p1, 0x430u, 0x10970u, 32u) || pt1_meet(p97 + 0xA00u, 16u, 0x10B60u, 16u) ||
            pt1_meet(p97 + 0xA00u, 16u, 0x10970u, 32u) || pt1_w(ctx, 111) != 0x3F000000u || pt1_w(ctx, 114) != 0x80000000u ||
            !pt1_is(ctx, 112, ~0u, ~0u, ~0u, 0u) || !pt1_is(ctx, 113, 0u, 0u, 0u, ~0u) ||
            (pt1_be(ls + 0x10970u) & 0xEFEFEFEFu) != 0x04050607u || (pt1_be(ls + 0x10980u) & 0xEFEFEFEFu) != 0x08090A0Bu ||
            (pt1_be(ls + 0x10B60u) & 0x1F1F1F1Fu) != 0x04050607u || (pt1_be(ls + 0x10B64u) & 0x1F1F1F1Fu) != 0x08090A0Bu ||
            (pt1_be(ls + 0x10B68u) & 0x1F1F1F1Fu) != 0x00010203u)
            return 0;
        v->m[0] = _mm_castsi128_ps(pt1_rd(ls, cam + 0x40u));
        for (uint32_t k = 1; k < 4; k++) v->m[k] = _mm_castsi128_ps(pt1_rd(ls, vp + 16u * k));
    }
    return 1;
}

/* returns 1: on to 0x9CE8, 2: on to 0x6E30, 0: the lifted code goes on with the particle r82 is at */
static int pt1_70ec(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 84) - pt1_w(ctx, 118), p1 = pt1_w(ctx, 1), rec = pt1_w(ctx, 82), p97 = pt1_w(ctx, 97);
    if (SPU_X_IRQ(ctx) || n - 1u >= PT1_NMAX || ((p1 | rec | p97) & 15u) || p1 > SPU_LS_SIZE - 0x430u || p97 > SPU_LS_SIZE - 0xA10u ||
        rec > SPU_LS_SIZE - n * PT1_REC || (pt1_w(ctx, 123) & 3u) || pt1_meet(rec, n * PT1_REC, p1, 0x430u) ||
        pt1_meet(rec, n * PT1_REC, p97 + 0xA00u, 16u) || pt1_meet(p1, 0x430u, p97 + 0xA00u, 16u))
        return 0;
    uint8_t* const ls = ctx->ls;
    const __m128i r1 = pt1_g(ctx, 1), r82 = pt1_g(ctx, 82), r123 = pt1_g(ctx, 123);
    const uint32_t born = pt1_be(ls + p1 + 0x140u) + pt1_w(ctx, 99), stride = pt1_w(ctx, 104), r123w = pt1_w(ctx, 123);
    uint8_t *p = ls + rec, *const cnt = ls + p97 + 0xA08u;
    __m128i r2 = _mm_setzero_si128(), r116, r117;
    uint32_t k, alpha;
    int seen = 0;
    pt1_view v;
    for (k = 0; k < n; k++, p += PT1_REC) {
        const uint32_t age = pt1_be(p + 0x80u);
        if (pt1_be(p + 0x90u) || age > 0x807FFFFFu || pt1_be(ls + ((born + k * stride) & PT1_LSQ) + 12u) > 0x807FFFFFu) goto dead;
        const float al = pt1_f(pt1_be(p + 0x5Cu)) * pt1_f(pt1_be(p + 0x88u));
        alpha = pt1_u(al);
        if (PT1_BADU(alpha)) break;
        const __m128i at = _mm_add_epi32(r82, _mm_set1_epi32((int)(k * PT1_REC + 80u)));
        if ((int32_t)alpha < 0x3B7F9724) { pt1_wr(ls, p1 + 0x230u, at); goto dead; }
        if (!seen) { if (!pt1_70ec_view(ctx, p1, rec, n * PT1_REC, &v)) break; seen = 1; }
        /* the picture: r121 * age + its start, held in 0..1 if r122 is set, its fraction times r120 */
        float t = pt1_fma(v.r121, pt1_f(age), pt1_f(pt1_be(p + 0x78u)));
        if (PT1_BADU(pt1_u(t))) break;
        if (v.clamp) { if (0.0f > t) t = 0.0f; if (!(1.0f > t)) t = pt1_f(0x3F7FFF58u); }
        t = v.r120 * (t - _mm_cvtss_f32(_mm_floor_ss(_mm_setzero_ps(), _mm_set_ss(t))));
        if ((pt1_u(t) & 0x7FFFFFFFu) >= 0x4F000000u) break;
        /* its corners: a table of starts, the corners are what is between two of them */
        const uint32_t pic = (uint32_t)(int32_t)t << 2, ea = (r123w + pic) & SPU_LS_MASK, eb = (ea + 4u) & SPU_LS_MASK;
        const uint32_t c0 = pt1_be(ls + ea), pc = r123w + (c0 << 2);
        const int32_t d = (int32_t)(pt1_be(ls + eb) - c0), nv = (d < 0 ? d + 3 : d) >> 2;
        if (nv < 3 || nv > 12 || pc > SPU_LS_SIZE - 8u * (uint32_t)nv || pt1_meet(pc & ~15u, 8u * (uint32_t)nv + 16u, p1, 0x430u) ||
            pt1_meet(pc & ~15u, 8u * (uint32_t)nv + 16u, 0x10B90u, 0xC0u) || pt1_meet(ea & ~15u, 16u, p1, 0x430u) || pt1_meet(eb & ~15u, 16u, p1, 0x430u))
            break;
        const __m256 ma = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), PT1_BE32)));
        const __m256 mb = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 0x10)), PT1_BE32)));
        const __m256 mc = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 0x30)), PT1_BE32)));
        const __m256i su = _mm256_setr_epi8(3, 2, 1, 0, 3, 2, 1, 0, 3, 2, 1, 0, 3, 2, 1, 0, 11, 10, 9, 8, 11, 10, 9, 8, 11, 10, 9, 8, 11, 10, 9, 8);
        const __m256i sv = _mm256_or_si256(su, _mm256_set1_epi8(4));
        float w[14][4] __attribute__((aligned(32)));
        __m256i acc = _mm256_setzero_si256();
        uint32_t in1 = 0, in2 = 0, in3 = 0;
        for (int j = 0; j < nv; j += 2) {   /* two corners at a time (the last one twice if they are odd) */
            __m128i uv = _mm_loadl_epi64((const __m128i*)(ls + pc + 8 * j));
            uv = _mm_unpacklo_epi64(uv, j + 1 < nv ? _mm_loadl_epi64((const __m128i*)(ls + pc + 8 * j + 8)) : uv);
            const __m256i uv2 = _mm256_broadcastsi128_si256(uv);
            const __m256 a = _mm256_mul_ps(ma, _mm256_castsi256_ps(_mm256_shuffle_epi8(uv2, su)));
            const __m256 b = _mm256_fmadd_ps(mb, _mm256_castsi256_ps(_mm256_shuffle_epi8(uv2, sv)), a);
            const __m256 c = _mm256_add_ps(_mm256_add_ps(b, mc), _mm256_setzero_ps());
            PT1_K8(acc, a); PT1_K8(acc, b); PT1_K8(acc, c);
            _mm256_store_ps(w[j], c);
            /* the planes: lanes x x y y against z, a corner a half */
            const __m256 z = _mm256_shuffle_ps(c, c, 0xAA), xy = _mm256_mul_ps(_mm256_shuffle_ps(c, c, 0x50), v.fxy), zz = _mm256_mul_ps(z, v.fz);
            PT1_K8(acc, xy); PT1_K8(acc, zz);
            in1 |= (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(zz, xy, _CMP_GT_OQ));
            in2 |= (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(zz, _mm256_xor_ps(xy, _mm256_set1_ps(-0.0f)), _CMP_GT_OQ));
            in3 |= (uint32_t)_mm256_movemask_ps(_mm256_blend_ps(_mm256_cmp_ps(v.far4near4, z, _CMP_GT_OQ), _mm256_cmp_ps(z, v.far4near4, _CMP_GT_OQ), 0xCC));
        }
        if (pt1_bad8(acc)) break;
        if (v.fade) {
            uint32_t ar;
            if (!pt1_area((const float(*)[4])w, (uint32_t)nv, v.m, &ar)) break;
            const float a = v.r101 - pt1_f(ar);
            float b = pt1_fma(v.r115, a, 1.0f);
            if (PT1_BADU(pt1_u(a)) || PT1_BADU(pt1_u(b))) break;
            if (!(b > 1.0f)) { if (0.0f > b) b = 0.0f; } else b = 1.0f;
            alpha = pt1_u(al * b + 0.0f);
            if (PT1_BADU(alpha)) break;
        }
        /* what the lifted code leaves in r1's frame */
        const __m128i ei = _mm_add_epi32(r123, _mm_set1_epi32((int)pic));
        r117 = spu_xv(spu_rotqby(spu_xu(pt1_rd(ls, ea)), spu_xu(ei)));
        const __m128i ej = _mm_add_epi32(ei, _mm_set1_epi32(4)), next = spu_xv(spu_rotqby(spu_xu(pt1_rd(ls, eb)), spu_xu(ej)));
        const __m128i dv = _mm_sub_epi32(next, r117), q = _mm_srai_epi32(_mm_add_epi32(dv, _mm_and_si128(_mm_srai_epi32(dv, 31), _mm_set1_epi32(3))), 2);
        r116 = _mm_add_epi32(r123, _mm_slli_epi32(r117, 2));
        pt1_wr(ls, p1 + 0x230u, at);
        pt1_wr(ls, p1 + 0x400u, spu_xv(spu_cwd(spu_xu(r1), 0)));
        pt1_wr(ls, p1 + 0x410u, spu_xv(spu_cwd(spu_xu(r1), 4)));
        pt1_wr(ls, p1 + 0x420u, spu_xv(spu_cwd(spu_xu(r1), 8)));
        for (uint32_t j = 0; j < 5; j++) pt1_wr(ls, p1 + 0x220u - 16u * j, _mm_add_epi32(r116, _mm_set1_epi32((int)(4u * j + 4u))));
        pt1_wr(ls, p1 + 0x300u, q);
        pt1_wr(ls, p1 + 0x3E0u, _mm_cmpgt_epi32(q, _mm_set1_epi32(3)));
        for (int j = 0; j < nv; j++) pt1_wr(ls, 0x10B90u + 16u * (uint32_t)j, _mm_load_si128((const __m128i*)w[j]));
        if (v.fade && (int32_t)alpha < 0x3B7F9724) goto dead;
        pt1_wr(ls, p1 + 0x20u, _mm_setzero_si128());
        if ((in1 & 0x33u) && (in1 & 0xCCu) && (in2 & 0x33u) && (in2 & 0xCCu) && (in3 & 0x33u) && (in3 & 0xCCu)) {   /* in view */
            for (int j = 0; j < 3; j++) ctx->gpr[61 + j] = spu_cwd(spu_xu(r1), 4 * j);
            pt1_s(ctx, 106, _mm_set1_epi32((int)alpha));
            pt1_s(ctx, 116, r116);
            pt1_s(ctx, 117, r117);
            pt1_add(ctx, 118, k); pt1_add(ctx, 82, k * PT1_REC); pt1_addn(ctx, 99, 104, k);
            return 1;
        }
        goto count;
dead:
        pt1_wbe(p + 0x90u, 1u);
count:
        r2 = pt1_rd(ls, p97 + 0xA00u);
        pt1_wbe(cnt, pt1_be(cnt) + 1u);
    }
    pt1_add(ctx, 118, k); pt1_add(ctx, 82, k * PT1_REC); pt1_addn(ctx, 99, 104, k);
    if (k < n) return 0;
    pt1_s(ctx, 2, r2);
    return 2;
}

/* ---- 0xD230: r4 the colour, r6 its scale, r5 (low byte) and r3 the curve; the colour in r3 ---- */
static int pt1_d230(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const uint32_t sp = pt1_w(ctx, 1), at = pt1_w(ctx, 3) + 60u;
    if (SPU_X_IRQ(ctx) || (sp & 15u) || sp < 0xA0u || sp > SPU_LS_SIZE - 0x20u || (at & 3u) ||
        (pt1_be(ls + 0x10970u) & 0xEFEFEFEFu) != 0x04050607u || (pt1_be(ls + 0x10980u) & 0xEFEFEFEFu) != 0x08090A0Bu)
        return 0;
    const __m128i r4 = pt1_g(ctx, 4), xyz = _mm_setr_epi32(-1, -1, -1, 0);
    const __m128 r6 = _mm_castsi128_ps(pt1_g(ctx, 6)), one = _mm_set1_ps(1.0f), zero = _mm_setzero_ps();
    const __m128 col = _mm_mul_ps(_mm_castsi128_ps(r4), r6), lum = _mm_mul_ps(col, _mm_castsi128_ps(pt1_rd(ls, 0x30FE0u)));
    __m128i acc = _mm_setzero_si128();
    PT1_K4(acc, col); PT1_K4(acc, lum);
    acc = _mm_and_si128(acc, xyz);
    const __m128 d0 = _mm_add_ss(lum, _mm_movehdup_ps(lum)), d1 = _mm_add_ss(d0, _mm_movehl_ps(lum, lum));
    PT1_K4(acc, _mm_move_ss(zero, d0)); PT1_K4(acc, _mm_move_ss(zero, d1));
    if (pt1_bad4(acc)) return 0;
    __m128i out = r4;
    const uint32_t lo = sp - 0x90u;   /* what the lifted code writes below and at r1: lo .. lo + 0xB0 */
    const int curve = _mm_cvtsi128_si32(_mm_castps_si128(d1)) >= 0x3A83126E;
    if (curve) {
        const uint32_t tab = (pt1_w(ctx, 5) & 255u) * 176u + pt1_be(ls + (at & SPU_LS_MASK));
        if (((at - lo) & SPU_LS_MASK) < 0xB0u || (((tab & PT1_LSQ) - lo + 0x20u) & SPU_LS_MASK) < 0xD0u) return 0;
        const __m128 a = _mm_castsi128_ps(pt1_rd(ls, tab)), b = _mm_castsi128_ps(pt1_rd(ls, tab + 0x10u)), c = _mm_castsi128_ps(pt1_rd(ls, tab + 0x20u));
#define PT1_L(v, k) _mm_shuffle_ps(v, v, (k) * 0x55)
        /* the brightness and the exposure by it */
        const __m128 l0 = _mm_mul_ps(PT1_L(col, 1), _mm_castsi128_ps(_mm_set1_epi32(0x3F2B851E)));
        const __m128 l1 = _mm_fmadd_ps(PT1_L(col, 0), _mm_castsi128_ps(_mm_set1_epi32(0x3E8A3D70)), l0);
        const __m128 l = _mm_fmadd_ps(PT1_L(col, 2), _mm_castsi128_ps(_mm_set1_epi32(0x3D75C28F)), l1);
        __m128 e = _mm_fmadd_ps(l, PT1_L(b, 0), PT1_L(b, 1));
        PT1_K4(acc, l0); PT1_K4(acc, l1); PT1_K4(acc, l); PT1_K4(acc, e); PT1_K4(acc, PT1_L(a, 3));
        e = _mm_max_ps(_mm_min_ps(e, one), zero);
        const __m128 s = _mm_fmadd_ps(e, PT1_L(b, 2), PT1_L(b, 3));
        PT1_K4(acc, s);
        /* (x * max(a.x, 0) + ...) and (x * |a.x| + ...): the curve's two halves */
        const __m128 ax = PT1_L(a, 0), axp = _mm_and_ps(ax, _mm_cmpgt_ps(ax, zero)), axm = _mm_andnot_ps(_mm_set1_ps(-0.0f), ax);
        __m128 v;
        if (_mm_comigt_ss(PT1_L(a, 3), zero)) {   /* each colour by itself (0xD158) */
            const __m128 x0 = _mm_add_ps(col, _mm_castsi128_ps(_mm_set1_epi32(0x38D1B717))), x = _mm_mul_ps(x0, s);
            const __m128 d2 = _mm_fmadd_ps(x, axp, PT1_L(c, 0)), n2 = _mm_fmadd_ps(x, axm, PT1_L(a, 1));
            const __m128 d3 = _mm_fmadd_ps(x, d2, PT1_L(c, 1)), n3 = _mm_fmadd_ps(x, n2, PT1_L(a, 2));
            __m128i k = _mm_setzero_si128();
            PT1_K4(k, x0); PT1_K4(k, x); PT1_K4(k, d2); PT1_K4(k, n2); PT1_K4(k, d3); PT1_K4(k, n3);
            const __m128 q = _mm_fmsub_ps(n3, pt1_recip(d3, &k), PT1_L(c, 2));
            v = _mm_mul_ps(q, PT1_L(c, 3));
            PT1_K4(k, q); PT1_K4(k, v);
            acc = _mm_max_epi32(acc, _mm_and_si128(k, xyz));
        } else {   /* the colour by its brightness (0xD04C) */
            const __m128 x = _mm_mul_ps(l, s), x2 = _mm_mul_ps(x, x);
            /* lane 0 the brightness, 1 the divisor, 2 the dividend */
            const __m128 y0 = _mm_mul_ps(x, _mm_shuffle_ps(c, a, _MM_SHUFFLE(1, 1, 0, 0)));
            const __m128 y1 = _mm_fmadd_ps(x2, _mm_blend_ps(axp, axm, 4), y0);
            const __m128 y2 = _mm_add_ps(_mm_blend_ps(y1, l, 1), _mm_blend_ps(_mm_shuffle_ps(c, a, _MM_SHUFFLE(2, 2, 1, 1)), _mm_castsi128_ps(_mm_set1_epi32(0x358637BD)), 1));
            __m128i k = _mm_setzero_si128();
            const __m128 r = pt1_recip(y2, &k);
            const __m128 q = _mm_fmsub_ss(_mm_movehdup_ps(r), _mm_movehl_ps(y2, y2), PT1_L(c, 2)), t = _mm_mul_ss(q, PT1_L(c, 3)), u = _mm_mul_ss(r, t);
            v = _mm_mul_ps(col, _mm_shuffle_ps(u, u, 0));
            k = _mm_blend_epi16(k, _mm_setzero_si128(), 0xF0);   /* the two reciprocals */
            PT1_K4(acc, x); PT1_K4(acc, x2);
            k = _mm_max_epi32(k, _mm_and_si128(_mm_max_epi32(_mm_max_epi32(PT1_ABS4(y0), PT1_ABS4(y1)), PT1_ABS4(y2)), xyz));
            PT1_K4(k, _mm_move_ss(zero, q)); PT1_K4(k, _mm_move_ss(zero, t)); PT1_K4(k, _mm_move_ss(zero, u));
            acc = _mm_max_epi32(acc, _mm_max_epi32(k, _mm_and_si128(PT1_ABS4(v), xyz)));
        }
#undef PT1_L
        __m128i k = _mm_setzero_si128();
        const __m128 o = _mm_mul_ps(pt1_recip(r6, &k), v);
        PT1_K4(k, o);
        if (pt1_bad4(_mm_max_epi32(acc, _mm_and_si128(k, xyz)))) return 0;
        out = _mm_blend_epi16(_mm_castps_si128(pt1_pos0(o)), r4, 0xC0);   /* the alpha as it came */
        pt1_wr(ls, sp - 0x90u, _mm_add_epi32(pt1_g(ctx, 1), _mm_set1_epi32(-96)));
    }
    pt1_wr(ls, sp - 0x10u, pt1_g(ctx, 80));
    pt1_wr(ls, sp - 0x20u, pt1_g(ctx, 81));
    pt1_wr(ls, sp - 0x30u, pt1_g(ctx, 82));
    pt1_wr(ls, sp + 0x10u, pt1_g(ctx, 0));
    pt1_wr(ls, sp - 0x60u, pt1_g(ctx, 1));
    pt1_s(ctx, 3, out);
    return 1;
}

/* the words at p, p + 160, ... (m of 8, zeros after them), and back */
static inline __m256i pt1_col(const uint8_t* p, uint32_t m)
{
    int t[8] = { 0 };
    for (uint32_t k = 0; k < m; k++) memcpy(&t[k], p + PT1_REC * k, 4);
    return _mm256_shuffle_epi8(_mm256_setr_epi32(t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7]), PT1_BE32X2);
}
static inline void pt1_uncol(uint8_t* p, uint32_t m, __m256i v)
{
    uint32_t t[8] __attribute__((aligned(32)));
    _mm256_store_si256((__m256i*)t, _mm256_shuffle_epi8(v, PT1_BE32X2));
    for (uint32_t k = 0; k < m; k++) memcpy(p + PT1_REC * k, &t[k], 4);
}

/* ---- 0x7F58: the turn by +0x7C, the size +0x70 times r99 ---- */
static int pt1_7f58(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 84) - pt1_w(ctx, 22), base = pt1_w(ctx, 20);
    if (SPU_X_IRQ(ctx) || n - 2u >= PT1_NMAX - 1u || (base & 15u) || base > SPU_LS_SIZE - n * PT1_REC ||
        pt1_w(ctx, 24) != 0x3F22F983u || pt1_w(ctx, 25) != 0x3FC90FD9u || pt1_w(ctx, 26) != 0x33A22168u || pt1_w(ctx, 27) != 0xBAB24992u ||
        pt1_w(ctx, 28) != 0x3D2AA035u || pt1_w(ctx, 29) != 0xB94C8C6Du || pt1_w(ctx, 30) != 0x3C088342u || pt1_w(ctx, 31) != 0xBEFFFFDFu ||
        pt1_w(ctx, 32) != 0xBE2AAAA1u || pt1_w(ctx, 36) != 0x3F000000u || pt1_w(ctx, 37) != 0x3F800000u || !pt1_splat(ctx, 21, 0x80000000u) ||
        !pt1_splat(ctx, 23, 0x00010203u) || !pt1_is(ctx, 33, 0u, 0u, ~0u, 0u) || !pt1_is(ctx, 34, 0u, ~0u, 0u, 0u) || !pt1_is(ctx, 35, ~0u, 0u, 0u, 0u))
        return 0;
    const __m256 sx = _mm256_set1_ps(ctx->gpr[99]._f32[0]), sy = _mm256_set1_ps(ctx->gpr[99]._f32[1]), sz = _mm256_set1_ps(ctx->gpr[99]._f32[2]);
    const __m256 sign = _mm256_set1_ps(-0.0f), z = _mm256_setzero_ps();
#define PT1_X8(u) _mm256_castsi256_ps(_mm256_set1_epi32((int)(u)))
    uint8_t* p = ctx->ls + base;
    uint32_t k = 0;
    while (k < n - 1u) {
        uint32_t m = n - 1u - k < 8u ? n - 1u - k : 8u;
        const __m256 th = _mm256_castsi256_ps(m == 8u ? pt1_col(p + 0x7C, 8) : pt1_col(p + 0x7C, m));
        const __m256 si = _mm256_castsi256_ps(m == 8u ? pt1_col(p + 0x70, 8) : pt1_col(p + 0x70, m));
        const __m256 ax = _mm256_mul_ps(si, sx), ay = _mm256_mul_ps(si, sy), az = _mm256_mul_ps(si, sz);
        /* an angle below 2^23 and a size below 2^120: nothing after this can leave the range (sine and cosine stay below 32) */
        const __m256i big = _mm256_or_si256(_mm256_cmpgt_epi32(PT1_ABS8(th), _mm256_set1_epi32(0x4AFFFFFF)),
            _mm256_cmpgt_epi32(_mm256_max_epi32(_mm256_max_epi32(PT1_ABS8(ax), PT1_ABS8(ay)), PT1_ABS8(az)), _mm256_set1_epi32(0x7B7FFFFF)));
        const uint32_t bad = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(big));
        /* quarter turns, and the rest of the angle */
        const __m256 a = _mm256_mul_ps(th, PT1_X8(0x3F22F983u));
        const __m256i q = _mm256_cvttps_epi32(_mm256_add_ps(a, _mm256_or_ps(_mm256_and_ps(a, sign), _mm256_set1_ps(0.5f))));
        const __m256 qf = _mm256_cvtepi32_ps(q);
        const __m256 x = _mm256_fnmadd_ps(qf, PT1_X8(0x33A22168u), _mm256_fnmadd_ps(qf, PT1_X8(0x3FC90FD9u), th));
        const __m256 x2 = _mm256_mul_ps(x, x), x3 = _mm256_mul_ps(x2, x);
        const __m256 co = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(x2, PT1_X8(0xBAB24992u), PT1_X8(0x3D2AA035u)), x2, PT1_X8(0xBEFFFFDFu)), x2, _mm256_set1_ps(1.0f));
        const __m256 sn = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(x2, PT1_X8(0xB94C8C6Du), PT1_X8(0x3C088342u)), x2, PT1_X8(0xBE2AAAA1u)), x3, x);
        const __m256 odd = _mm256_castsi256_ps(_mm256_slli_epi32(q, 31)), q1 = _mm256_castsi256_ps(_mm256_add_epi32(q, _mm256_set1_epi32(1)));
        const __m256 s = _mm256_xor_ps(_mm256_blendv_ps(sn, co, odd), _mm256_and_ps(_mm256_castsi256_ps(_mm256_slli_epi32(q, 30)), sign));
        const __m256 c = _mm256_xor_ps(_mm256_blendv_ps(co, sn, odd), _mm256_and_ps(_mm256_castsi256_ps(_mm256_slli_epi32(_mm256_castps_si256(q1), 30)), sign));
        const __m256 xs = _mm256_add_ps(_mm256_mul_ps(ax, s), z), ys = _mm256_add_ps(_mm256_mul_ps(ay, s), z);
        const __m256 xc = _mm256_add_ps(_mm256_mul_ps(ax, c), z), yc = _mm256_add_ps(_mm256_mul_ps(ay, c), z);
        if (bad) { const uint32_t good = (uint32_t)__builtin_ctz(bad); if (good < m) m = good; }
#define PT1_OUT(o, v) do { if (m == 8u) pt1_uncol(p + (o), 8, _mm256_castps_si256(v)); else pt1_uncol(p + (o), m, _mm256_castps_si256(v)); } while (0)
        PT1_OUT(0x28, _mm256_add_ps(az, z)); PT1_OUT(0x10, xs); PT1_OUT(0x14, yc); PT1_OUT(0x00, xc); PT1_OUT(0x04, _mm256_xor_ps(ys, sign));
#undef PT1_OUT
        k += m; p += PT1_REC * m;
        if (bad) break;   /* that one is the lifted code's; the hook is asked again after it */
    }
#undef PT1_X8
    if (!k) return 0;
    pt1_add(ctx, 22, k); pt1_add(ctx, 20, k * PT1_REC);
    return 1;
}

/* ---- 0x5920: n steps of the scatter. r41 the random numbers (4 lanes), k = r41 * 65536 once they come from here ---- */
typedef struct pt1_rand { __m128i r41, k; int own; } pt1_rand;
/* x mod 65537: low half - high half */
static inline __m128i pt1_mod(__m128i x)
{
    const __m128i d = _mm_sub_epi32(_mm_and_si128(x, _mm_set1_epi32(0xFFFF)), _mm_srli_epi32(x, 16));
    return _mm_add_epi32(d, _mm_and_si128(_mm_srai_epi32(d, 31), _mm_set1_epi32(65537)));
}
static inline __m128i pt1_first(__m128i r)   /* the integer the program makes of a number not from here */
{ return spu_xv(spu_cfltu(spu_fa(spu_xu(r), spu_splat_u32(0x37000000u)), 157)); }
static inline __m128i pt1_num(__m128i k) { return _mm_castps_si128(_mm_mul_ps(_mm_cvtepi32_ps(k), _mm_set1_ps(1.0f / 65536.0f))); }
static inline void pt1_scatter(uint8_t* ls, uint32_t pi, uint32_t pv, uint32_t to, uint32_t n, pt1_rand* g)
{
    pt1_rand r = *g;
    if (!n) return;
    if (!r.own) { r.k = pt1_first(r.r41); r.own = 1; }
    for (; n; n--, pi += 4u, pv += 16u) {
        const uint32_t d = to + (pt1_word(ls, pi) << 4);
        pt1_wr(ls, d, spu_xv(spu_fma(spu_xu(r.r41), spu_xu(pt1_rd(ls, pv)), spu_xu(pt1_rd(ls, d)))));
        r.k = pt1_mod(_mm_mullo_epi32(r.k, _mm_set1_epi32(75)));
        r.r41 = pt1_num(r.k);
    }
    *g = r;
}
static int pt1_5920(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 87) - pt1_w(ctx, 16);
    if (SPU_X_IRQ(ctx) || n - 2u >= 65535u || pt1_w(ctx, 12) != 65537u || !pt1_splat(ctx, 15, 75u) || !pt1_splat(ctx, 17, 0x37000000u) ||
        !pt1_is(ctx, 61, 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu) || !pt1_is(ctx, 62, 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu) ||
        !pt1_is(ctx, 63, 0x10111213u, 0x14151617u, 0x00010203u, 0x1C1D1E1Fu) || !pt1_is(ctx, 64, 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x00010203u))
        return 0;
    pt1_rand g = { pt1_g(ctx, 41), _mm_setzero_si128(), 0 };
    pt1_scatter(ctx->ls, pt1_w(ctx, 13), pt1_w(ctx, 14), pt1_w(ctx, 40), n - 1u, &g);
    pt1_s(ctx, 41, g.r41);
    pt1_add(ctx, 16, n - 1u); pt1_add(ctx, 13, (n - 1u) * 4u); pt1_add(ctx, 14, (n - 1u) * 16u);
    return 1;
}

/* ---- 0x5698: the 160 bytes at r81 to each particle, its scatter, its age (now - born) / life ---- */
static int pt1_5698(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 84) - pt1_w(ctx, 43), p1 = pt1_w(ctx, 1), from = pt1_w(ctx, 81), step = pt1_w(ctx, 45);
    const uint32_t m = pt1_w(ctx, 44) ? pt1_w(ctx, 87) : 0u;
    uint32_t to = pt1_w(ctx, 40), src = pt1_w(ctx, 42);
    if (SPU_X_IRQ(ctx) || n - 2u >= PT1_NMAX - 1u || m > 65536u || (pt1_w(ctx, 44) && !m) || ((p1 | from | to) & 15u) || pt1_w(ctx, 46) != 0x00010203u ||
        to > SPU_LS_SIZE - n * PT1_REC || from > SPU_LS_SIZE - PT1_REC || pt1_meet(from, PT1_REC, to, n * PT1_REC))
        return 0;
    uint8_t* const ls = ctx->ls;
    pt1_rand g = { pt1_g(ctx, 41), _mm_setzero_si128(), 0 };
    for (uint32_t k = 0; k < n - 1u; k++, to += PT1_REC, src += step) {
        memcpy(ls + to, ls + from, PT1_REC);
        if (m) pt1_scatter(ls, pt1_be(ls + ((p1 + 0x100u) & PT1_LSQ)), pt1_be(ls + ((p1 + 0x2D0u) & PT1_LSQ)), to, m, &g);
        const uint32_t life = pt1_be(ls + to + 0x84u), born = pt1_be(ls + ((src + pt1_be(ls + ((p1 + 0x140u) & PT1_LSQ))) & PT1_LSQ) + 12u);
        const u128 l = spu_splat_u32(life), i = spu_fi(l, spu_xu(pt1_frest(_mm_cvtsi32_si128((int)life))));
        const u128 d = spu_fs(spu_splat_u32(pt1_be(ls + ((p1 + 0xF0u) & PT1_LSQ))), spu_splat_u32(born)), a = spu_fm(d, i);
        pt1_wbe(ls + to + 0x80u, spu_fma(spu_fnms(a, l, d), i, a)._u32[0]);
    }
    pt1_s(ctx, 41, g.r41);
    pt1_add(ctx, 43, n - 1u); pt1_add(ctx, 40, (n - 1u) * PT1_REC); pt1_addn(ctx, 42, 45, n - 1u);
    return 1;
}

/* ---- 0xCB90: +0x30 = the position by the matrix at r16, +0x40 = the speed by its 3x3 ---- */
static int pt1_cb90(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 23) - pt1_w(ctx, 14), to = (pt1_w(ctx, 11) + 0x30u) & PT1_LSQ, mat = pt1_w(ctx, 16) & PT1_LSQ;
    const uint32_t step = pt1_w(ctx, 10), pos = pt1_w(ctx, 13) + pt1_w(ctx, 25), vel = pt1_w(ctx, 13) + pt1_w(ctx, 24);
    if (SPU_X_IRQ(ctx) || n - 2u >= PT1_NMAX - 1u || !pt1_splat(ctx, 12, 0x00010203u) || to > SPU_LS_SIZE - (n - 1u) * PT1_REC || mat > SPU_LS_SIZE - 0x40u ||
        pt1_meet(mat, 0x40u, to, (n - 1u) * PT1_REC))
        return 0;
    uint8_t* const ls = ctx->ls;
    __m128i c[4];
    for (uint32_t k = 0; k < 4; k++) c[k] = pt1_rd(ls, mat + 16u * k);
    const __m256 c0 = _mm256_broadcast_ps((const __m128*)&c[0]), c1 = _mm256_broadcast_ps((const __m128*)&c[1]), c2 = _mm256_broadcast_ps((const __m128*)&c[2]);
    const __m256 c3 = _mm256_insertf128_ps(_mm256_setzero_ps(), _mm_castsi128_ps(c[3]), 0);
    for (uint32_t k = 0; k < n - 1u; k++) {
        const uint32_t a = pos + k * step, b = vel + k * step, d = to + k * PT1_REC;
        if ((b & PT1_LSQ) != d) {   /* the speed is not the quadword just written */
            const __m256 v = _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(
                _mm_loadu_si128((const __m128i*)(ls + (a & PT1_LSQ)))), _mm_loadu_si128((const __m128i*)(ls + (b & PT1_LSQ))), 1), PT1_BE32X2));
            const __m256 x = _mm256_mul_ps(c0, _mm256_shuffle_ps(v, v, 0)), y = _mm256_fmadd_ps(c1, _mm256_shuffle_ps(v, v, 0x55), x);
            const __m256 z = _mm256_fmadd_ps(c2, _mm256_shuffle_ps(v, v, 0xAA), y), w = _mm256_add_ps(_mm256_add_ps(z, c3), _mm256_setzero_ps());
            __m256i acc = PT1_ABS8(x);
            PT1_K8(acc, y); PT1_K8(acc, z); PT1_K8(acc, w);
            if (__builtin_expect(!pt1_bad8(acc), 1)) {
                _mm256_storeu_si256((__m256i*)(ls + d), _mm256_shuffle_epi8(_mm256_castps_si256(w), PT1_BE32X2));
                continue;
            }
        }
        u128 v = spu_xu(pt1_rd(ls, a)), m[4];
        memcpy(m, c, sizeof m);
        pt1_wr(ls, d, spu_xv(spu_fa(spu_fma(m[2], spu_splat_u32(v._u32[2]), spu_fma(m[1], spu_splat_u32(v._u32[1]), spu_fm(m[0], spu_splat_u32(v._u32[0])))), m[3])));
        v = spu_xu(pt1_rd(ls, b));
        pt1_wr(ls, d + 16u, spu_xv(spu_fma(m[2], spu_splat_u32(v._u32[2]), spu_fma(m[1], spu_splat_u32(v._u32[1]), spu_fm(m[0], spu_splat_u32(v._u32[0]))))));
    }
    pt1_add(ctx, 14, n - 1u); pt1_add(ctx, 11, (n - 1u) * PT1_REC); pt1_addn(ctx, 13, 10, n - 1u);
    return 1;
}

/* ---- 0x54D8: the random numbers n - 1 steps on: k * 75^(n-1) ---- */
static int pt1_54d8(spu_context* ctx)
{
    const uint32_t n = pt1_w(ctx, 14) - pt1_w(ctx, 15);
    if (SPU_X_IRQ(ctx) || n - 2u >= 0x7FFFFFFFu || pt1_w(ctx, 12) != 65537u || !pt1_splat(ctx, 13, 75u) || !pt1_splat(ctx, 16, 0x37000000u) ||
        !pt1_is(ctx, 61, 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu) || !pt1_is(ctx, 62, 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu) ||
        !pt1_is(ctx, 63, 0x10111213u, 0x14151617u, 0x00010203u, 0x1C1D1E1Fu) || !pt1_is(ctx, 64, 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x00010203u))
        return 0;
    uint64_t f = 1, b = 75;
    for (uint32_t e = n - 2u; e; e >>= 1, b = b * b % 65537u) if (e & 1u) f = f * b % 65537u;
    uint32_t k[4];
    _mm_storeu_si128((__m128i*)k, pt1_mod(_mm_mullo_epi32(pt1_first(pt1_g(ctx, 3)), _mm_set1_epi32(75))));
    for (int j = 0; j < 4; j++) k[j] = (uint32_t)(k[j] * f % 65537u);
    pt1_s(ctx, 3, pt1_num(_mm_loadu_si128((const __m128i*)k)));
    pt1_add(ctx, 15, n - 1u);
    return 1;
}

/* four words at p, p + 160, ... (m of 4, zeros after them), and back */
static inline u128 pt1_col4(const uint8_t* p, uint32_t m) { u128 v = spu_zero(); for (uint32_t k = 0; k < m; k++) v._u32[k] = pt1_be(p + PT1_REC * k); return v; }
static inline void pt1_uncol4(uint8_t* p, uint32_t m, u128 v) { for (uint32_t k = 0; k < m; k++) pt1_wbe(p + PT1_REC * k, v._u32[k]); }
/* the passes but the last of a loop over the particles from r[at]: how many, 0 to decline */
static inline uint32_t pt1_passes(const spu_context* ctx, int i, int at)
{
    const uint32_t n = pt1_w(ctx, 84) - pt1_w(ctx, i), base = pt1_w(ctx, at);
    return SPU_X_IRQ(ctx) || n - 2u >= PT1_NMAX - 1u || (base & 15u) || base > SPU_LS_SIZE - n * PT1_REC ? 0u : n - 1u;
}

/* ---- 0x8188: +0x7C += (r19 + r16 t + r17 t^2) t * +0x74, t = +0x80 ---- */
static int pt1_8188(spu_context* ctx)
{
    const uint32_t n = pt1_passes(ctx, 13, 12);
    if (!n) return 0;
    const u128 c16 = spu_splat_u32(pt1_w(ctx, 16)), c17 = spu_splat_u32(pt1_w(ctx, 17)), c19 = spu_splat_u32(pt1_w(ctx, 19));
    uint8_t* p = ctx->ls + pt1_w(ctx, 12);
    for (uint32_t k = 0; k < n; k += 4, p += 4u * PT1_REC) {
        const uint32_t m = n - k < 4u ? n - k : 4u;
        const u128 t = pt1_col4(p + 0x80, m), b = pt1_col4(p + 0x74, m), a = pt1_col4(p + 0x7C, m);
        pt1_uncol4(p + 0x7C, m, spu_fma(spu_fma(t, spu_fm(c17, t), spu_fma(c16, t, c19)), spu_fm(t, b), a));
    }
    pt1_add(ctx, 13, n); pt1_add(ctx, 12, n * PT1_REC);
    return 1;
}

/* ---- 0x8320: +0x88 = the least of r12, r14 (r16 - d) and r17 (d - r15), d = -(+0x38) ---- */
static int pt1_8320(spu_context* ctx)
{
    const uint32_t n = pt1_passes(ctx, 11, 10);
    if (!n || pt1_w(ctx, 13) != 0x80000000u || pt1_w(ctx, 18) != 0x00010203u) return 0;
    const u128 c12 = spu_splat_u32(pt1_w(ctx, 12)), c14 = spu_splat_u32(pt1_w(ctx, 14)), c15 = spu_splat_u32(pt1_w(ctx, 15));
    const u128 c16 = spu_splat_u32(pt1_w(ctx, 16)), c17 = spu_splat_u32(pt1_w(ctx, 17)), sign = spu_splat_u32(0x80000000u);
    uint8_t* p = ctx->ls + pt1_w(ctx, 10);
    for (uint32_t k = 0; k < n; k += 4, p += 4u * PT1_REC) {
        const uint32_t m = n - k < 4u ? n - k : 4u;
        const u128 d = spu_xor(pt1_col4(p + 0x38, m), sign);
        const u128 a = spu_fm(c14, spu_fs(c16, d)), b = spu_fm(c17, spu_fs(d, c15)), l = spu_selb(a, c12, spu_fcgt(a, c12));
        pt1_uncol4(p + 0x88, m, spu_selb(l, b, spu_fcgt(l, b)));
    }
    pt1_add(ctx, 11, n); pt1_add(ctx, 10, n * PT1_REC);
    return 1;
}

/* ---- 0x6670: +0x50 (x y z) times the last word of r88 + 0x1C0 (a last word is never written here) ---- */
static int pt1_6670(spu_context* ctx)
{
    const uint32_t n = pt1_passes(ctx, 10, 9), at = pt1_w(ctx, 88) + 0x1C0u;
    if (!n || (int32_t)pt1_w(ctx, 84) <= (int32_t)pt1_w(ctx, 10)) return 0;   /* a signed end */
    uint8_t* const ls = ctx->ls;
    const u128 s = spu_splat_u32(pt1_be(ls + (at & PT1_LSQ) + 12u));
    uint32_t to = pt1_w(ctx, 9) + 0x50u;
    for (uint32_t k = 0; k < n; k++, to += PT1_REC) {
        const __m128i v = pt1_rd(ls, to);
        pt1_wr(ls, to, _mm_blend_epi16(spu_xv(spu_fm(spu_xu(v), s)), v, 0xC0));
    }
    pt1_add(ctx, 10, n); pt1_add(ctx, 9, n * PT1_REC);
    return 1;
}

/* ---- 0x4B78: half words, r7[k] = r10 - r9[r8 + k] ---- */
static int pt1_4b78(spu_context* ctx)
{
    const uint32_t i0 = pt1_w(ctx, 8), n = pt1_w(ctx, 11) - i0 - 1u, d = pt1_w(ctx, 7) & SPU_LS_MASK, s = (pt1_w(ctx, 9) + 2u * i0) & SPU_LS_MASK;
    if (SPU_X_IRQ(ctx) || n - 1u >= SPU_LS_SIZE / 2u || ((d | s) & 1u) || d > SPU_LS_SIZE - 2u * n || s > SPU_LS_SIZE - 2u * n) return 0;
    uint8_t *const ls = ctx->ls, *to = ls + d;
    const uint8_t* from = ls + s;
    const uint16_t c = (uint16_t)pt1_w(ctx, 10);
    uint32_t k = 0;
    if (d <= s || d - s >= 32u) {   /* no result is read again within a step of 16 */
        const __m256i sw = _mm256_broadcastsi128_si256(_mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14)), cv = _mm256_set1_epi16((short)c);
        for (; k + 16u <= n; k += 16u)
            _mm256_storeu_si256((__m256i*)(to + 2u * k), _mm256_shuffle_epi8(_mm256_sub_epi16(cv, _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(from + 2u * k)), sw)), sw));
    }
    for (; k < n; k++) {
        uint16_t v;
        memcpy(&v, from + 2u * k, 2);
        v = __builtin_bswap16((uint16_t)(c - __builtin_bswap16(v)));
        memcpy(to + 2u * k, &v, 2);
    }
    pt1_add(ctx, 8, n); pt1_add(ctx, 7, 2u * n);
    return 1;
}

/* ---- 0x4C10, 0x4C68: words, upwards one by one (a copy onto itself further on repeats) ---- */
static inline int pt1_words(spu_context* ctx, int i, int end, int src, int dst)
{
    const uint32_t n = pt1_w(ctx, end) - pt1_w(ctx, i) - 1u, s = pt1_w(ctx, src), d = pt1_w(ctx, dst);
    if (SPU_X_IRQ(ctx) || n - 1u >= SPU_LS_SIZE / 4u || ((d | s) & 3u) || d > SPU_LS_SIZE - 4u * n || s > SPU_LS_SIZE - 4u * n) return 0;
    uint8_t* const ls = ctx->ls;
    if (d <= s || d - s >= 4u * n) memmove(ls + d, ls + s, 4u * n);
    else for (uint32_t k = 0; k < n; k++) memcpy(ls + d + 4u * k, ls + s + 4u * k, 4);
    pt1_add(ctx, i, n); pt1_add(ctx, src, 4u * n); pt1_add(ctx, dst, 4u * n);
    return 1;
}
static int pt1_4c10(spu_context* ctx) { return pt1_words(ctx, 9, 10, 7, 6); }
static int pt1_4c68(spu_context* ctx) { return pt1_words(ctx, 7, 9, 6, 8); }
#endif
