/* v01.01: the EDGE geometry job (jobmod_7868e9b847d1, image 218) from its main function to its return. The largest job
 * of a frame, and only SPUs 0-3 may run it.
 *
 * The job manager loads the module to 0x4000 and enters it at 0xAD98; 0x5110 and 0x51B0 set it up and end in a branch to
 * 0x44E0. From there one job is one mesh segment: its descriptor and tables (0x51D0), the fetches of its streams with
 * their tag waits, the space in the frame's output buffer (0x9080, 0x88B0, 0x4030), the vertex programs the job brings
 * with it (called through a register), the vertex and index loops, and the commands and reports it writes back. The
 * loops had natives already, inside lifted functions (hooks of kind "antes"). What was left was spread thin: about 50
 * lifted functions with their channel writes, calls and interrupt switches, and the runtime between them.
 *
 * The native: edge_rgn_gen.h is 0x44E0 with what it calls (48 functions, 5,700 instructions) made again by
 * tools/spu_region.py from the same instructions: words in plain variables, plain loads and stores, C calls, no steps
 * of the runtime between, all channel commands as they were and in the same order. Left lifted and called, because their
 * loops' natives work on the context's registers: 0x73E0, 0xF538, 0xA880, 0xBBC8, 0xE550, 0xD618, 0xDCB0, 0xCC98, 0x9A60
 * (--direct: by their C names, so their hooks run), and what the job calls through a register (--icall): the vertex
 * programs and the job manager's callbacks. The stage driver's hooks read registers of their callers (0xF538: 0, 3 to 6,
 * 81, 84, 86, 89; 0xA880: 86, 87, 92; 0x73E0: 3 to 14): those are given to them and put back at the end. Its two hooks at
 * the entries of 0x51D0 and 0x9080 (edge_gpu_nt_51d0, edge_gpu_nt_9080) are called at the entries of the region's own.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * The code after the return (the job manager's, 0xAE44) reads registers 1, 126 and 80 to 82 and a channel. Register 3 is
 * written whole. pc at an assertion (stop) is another one; the assertion still stops the job.
 *
 * It declines (and the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants
 * that are built in is not as in the game, the runtime's journal is on, or in the check build's comparison mode
 * (GOWA_EDGE=2: the transfers would be done twice; the hooks inside the lifted functions still compare).
 *
 * A pending SPU interrupt is taken in the lifted functions the region calls, or at the first transfer after it.
 *
 * Off: GOWA_EDGE_OFF=JOB, or live with the lab's "edge disable JOB". Test: tests/run_edge_rgn.sh (its REGEN=1 makes
 * edge_rgn_gen.h again, with the command line in tools/make_regions.py). */
#ifndef GOWA_EDGE_RGN_H
#define GOWA_EDGE_RGN_H
#include "spu_region.h"
/* the stage driver (edge_gpu_light.c), GOWA_EDGE_NT */
int edge_gpu_nt_51d0(spu_context* ctx);
int edge_gpu_nt_9080(spu_context* ctx);
/* the lab's joblog: when a job came to these places of the region (kind 9 of ps3_trace.h) */
#ifndef RGN_TEST
extern volatile int g_ps3_jl_on __attribute__((weak));
static struct { const spu_context* ctx; uint32_t n, w[192]; } s_jm[8];   /* by context: the SPUs' numbers are not each their own */
static uint32_t edge_rgn_slot(const spu_context* ctx)
{
    for (uint32_t i = 0; i < 8u; i++) if (__atomic_load_n(&s_jm[i].ctx, __ATOMIC_RELAXED) == ctx) return i;
    for (uint32_t i = 0; i < 8u; i++) { const spu_context* z = 0; if (__atomic_compare_exchange_n(&s_jm[i].ctx, &z, ctx, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return i; }
    return 8u;
}
static __attribute__((noinline, cold)) void edge_rgn_mark(const spu_context* ctx, uint32_t pc)
{ const uint32_t i = edge_rgn_slot(ctx); if (i < 8u && s_jm[i].n < 96u) { uint32_t* w = &s_jm[i].w[2u * s_jm[i].n++]; w[0] = pc; w[1] = (uint32_t)__rdtsc(); } }
#define EDGE_MARK_PC(p) ((p) == 0x4568 || (p) == 0x45AC || (p) == 0x4690 || (p) == 0x471C || (p) == 0x4838 || (p) == 0x8DA0 || (p) == 0x4928 || (p) == 0x496C || (p) == 0x4A30 || (p) == 0x4A5C \
    || (p) == 0x4AA0 || (p) == 0x4F14 || (p) == 0x4F90 || (p) == 0x5328 || (p) == 0x533C || (p) == 0x5390 || (p) == 0x53B8 || (p) == 0xE4D0 || (p) == 0xE538 || (p) == 0x67C0 \
    || (p) == 0x6858 || (p) == 0x6948 || (p) == 0x6A54 || (p) == 0x6A8C || (p) == 0x53E4 || (p) == 0x5418 || (p) == 0x54A0 || (p) == 0x5500 || (p) == 0x5538 || (p) == 0x5570 \
    || (p) == 0x55C0 || (p) == 0x4B18 || (p) == 0x9128 || (p) == 0x91F8 || (p) == 0x9228 || (p) == 0xBB38 || (p) == 0xC628 || (p) == 0xC340 || (p) == 0xD158 || (p) == 0xC490 \
    || (p) == 0xC9A8 || (p) == 0x5D68 || (p) == 0x84C0 || (p) == 0x9318 || (p) == 0x9360 || (p) == 0xB3D0 || (p) == 0xB2D0 || (p) == 0xB1A8 || (p) == 0x9458 || (p) == 0x9560 \
    || (p) == 0x95B8 || (p) == 0x9678 || (p) == 0x9698 || (p) == 0x971C || (p) == 0x9758 || (p) == 0x9768 || (p) == 0x97CC || (p) == 0x9190 || (p) == 0x462C)
#undef RGN_COV
#define RGN_COV(pc) do { if (EDGE_MARK_PC(pc) && __builtin_expect(&g_ps3_jl_on && g_ps3_jl_on, 0)) edge_rgn_mark(ctx, pc); } while (0)
#endif
/* the index decompression: edge_idx.h, else the lifted function */
#include "edge_idx.h"
#ifdef EDGE_IDX
#ifdef RGN_TEST
static void (*edge_idx_seen)(const spu_context*);   /* the tests: what comes here */
#endif
static __attribute__((noinline)) void edge_idx_dcb0(spu_context* ctx)
{
#ifdef RGN_TEST
    if (edge_idx_seen) edge_idx_seen(ctx);
#endif
    if (edge_idx_on() && edge_idx_run(ctx->ls, ctx->gpr[3]._u32[0] & SPU_LS_MASK, ctx->gpr[4]._u32[0])) { ctx->pc = ctx->gpr[0]._u32[0]; return; }
    jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0(ctx);
}
#define jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0 edge_idx_dcb0
#endif
/* v01.08, LD_IDX_NOTE (rsx_live_draw.c): the culled index list is about to go out (0xC340's transfer): the renderer is told its range here,
 * where the list is at hand. One line in edge_rgn_gen.h, before that transfer (tools/spu_region.py --insert puts it there). */
#ifndef RGN_TEST
#include "ps3emu/ld_idx_note.h"
extern ld_idx_note g_ld_idx_note[LD_IDX_NOTES] __attribute__((weak));
extern volatile int g_ld_idx_note_on __attribute__((weak));
__attribute__((target("avx2"))) static __attribute__((noinline)) void edge_idx_out(const uint8_t* ls, uint32_t lsa, uint32_t ea, uint32_t n)
{
    if (!&g_ld_idx_note_on || g_ld_idx_note_on <= 0 || !n || n > 16384u) return;
    lsa &= 0x3FFFFu;
    if (lsa + 2u * n > 0x40000u) return;
    const uint8_t* const p = ls + lsa;
    const __m256i sw = _mm256_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14, 1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    uint32_t i = 0, mn = 0xFFFFu, mx = 0;
    if (n >= 16u) {
        __m256i a = _mm256_set1_epi16(-1), b = _mm256_setzero_si256();
        for (; i + 16u <= n; i += 16u) {
            const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 2u * i)), sw);
            a = _mm256_min_epu16(a, v); b = _mm256_max_epu16(b, v);
        }
        const __m128i a2 = _mm_min_epu16(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
        const __m128i b2 = _mm_max_epu16(_mm256_castsi256_si128(b), _mm256_extracti128_si256(b, 1));
        mn = (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(a2), 0);
        mx = 0xFFFFu - (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(_mm_xor_si128(b2, _mm_set1_epi16(-1))), 0);
    }
    for (; i < n; i++) { const uint32_t e = ((uint32_t)p[2u * i] << 8) | p[2u * i + 1u]; if (e < mn) mn = e; if (e > mx) mx = e; }
    ld_idx_note* const t = &g_ld_idx_note[LD_IDX_NOTE_AT(ea)];
    __atomic_store_n(&t->ea, 0u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    t->n = n; t->range = mx << 16 | mn; t->when = (uint32_t)(__rdtsc() >> 10);
    __atomic_store_n(&t->ea, ea, __ATOMIC_RELEASE);
}
#define EDGE_IDX_OUT(l, lsa, ea, n) edge_idx_out(l, lsa, ea, n)
#else
#define EDGE_IDX_OUT(l, lsa, ea, n) ((void)0)
#endif
/* v01.09, GOWA_EDGE_MESH (host/spu/edge_mesh.c): a job whose mesh is kept. Lines in edge_rgn_gen.h that tools/make_regions.py puts there:
 * before the stage driver's first call (0xDBF8: what follows would unpack the streams) EDGE_MESH_STAGE does what is left of the stage and the
 * driver returns; at the output stage EDGE_MESH_OUT gives the addresses in the window instead of the ring's, and the calls for the size, the
 * allocation, the index list, the packing and the vertexes are left out. EDGE_MESH_IDX and EDGE_MESH_VTX: a job to be copied. The hole's last
 * function (0xCC98) is called through edge_mesh_cc98, which puts the instance's number into the draw. */
#include "edge_mesh.h"
#include "spu_lazy.h"
/* v01.09, GOWA_EDGE_LAZY (spu_lazy.h): the job's list of inputs, the last 176 bytes of the buffer set its matrixes are in; 0: neither */
static inline uint32_t edge_lazy_list(const uint8_t* ls)
{
    uint32_t m; memcpy(&m, ls + 0x106F8, 4); m = __builtin_bswap32(m);
    return m >= 0x11000u && m < 0x1CF50u ? 0x1CF50u : m >= 0x1D000u && m < 0x28F50u ? 0x28F50u : 0u;
}
/* the job reads its streams (or somebody else does the job): those left out, now. A list in neither set: both sets' (the next job's: early, no harm) */
extern volatile int g_edge_hole_fetch;   /* edge_mesh.c */
static __attribute__((noinline)) void edge_lazy_fetch(spu_context* ctx, uint32_t list)
{
    int late = 0;
    for (uint32_t set = 0; set < 2u; set++) if ((!list || (list == 0x28F50u) == (int)set) && spu_lazy_any(ctx, set)) { spu_lazy_fetch(ctx, set); late = 1; }
    if (late) edge_mesh_lazy(ctx, 1);
}
#define EDGE_LAZY_FETCH(ctx, list) do { if (__builtin_expect(g_spu_lazy != 0, 0)) edge_lazy_fetch(ctx, list); } while (0)
static int edge_mesh_stage(spu_context* ctx, uint8_t* ls, __m128i r1, __m128i r81, __m128i r82, uint32_t r83, uint32_t r85, __m128i r86, __m128i r92, uint32_t r96, __m128i r97,
                           uint32_t r98, __m128i r99, __m128i r100);
static inline void edge_mesh_put(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline uint32_t edge_mesh_get(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static int edge_mesh_out(spu_context* ctx, uint8_t* ls, __m128i r1)
{
    const edge_mesh_job* const j = edge_mesh_hit(ctx);
    if (!j) return 0;
    const uint32_t sp = (uint32_t)_mm_cvtsi128_si32(r1) & 0x3FFF0u, ib = j->off + 128u, vb = j->off + j->vat, end = vb + ((j->vbytes + 15u) & ~15u);
    uint8_t* const a = ls + sp + 0x60u; uint8_t* const v = ls + sp + 0x20u; uint8_t* const k = ls + sp + 112u;
    edge_mesh_put(a, 0x80000000u + ib); edge_mesh_put(a + 4, 0x10000000u + ib); edge_mesh_put(a + 8, 1u);    /* where the index list went: address, offset, main memory */
    edge_mesh_put(v, 0x80000000u + vb); edge_mesh_put(v + 4, 0x10000000u + vb); edge_mesh_put(v + 8, 1u);    /* the vertexes */
    edge_mesh_put(k, 0x80000000u + end); edge_mesh_put(k + 4, 0x10000000u + end); edge_mesh_put(k + 8, 1u); edge_mesh_put(k + 12, 0x80000000u + end);
    memset(k + 16, 0, 16);                                                                                   /* no ring: no label when the RSX is past it */
    return 1;
}
#ifdef RGN_TEST
extern void edge_mesh_hole(const spu_context* ctx);   /* the test looks at the draw commands */
#endif
#if defined(EDGE_MARK_PC)
#define CC_MARK(p) do { if (__builtin_expect(&g_ps3_jl_on && g_ps3_jl_on, 0)) edge_rgn_mark(ctx, p); } while (0)
#else
#define CC_MARK(p) ((void)0)
#endif
static void edge_mesh_cc98(spu_context* ctx)
{
    CC_MARK(0xF001);
    const uint32_t tag = edge_mesh_end(ctx);
    if (tag) {
        uint8_t* const ls = ctx->ls; const uint32_t b = ctx->gpr[4]._u32[0] & 0x3FFFCu, to = edge_mesh_get(ls + b + 8) & 0x3FFFCu;
        for (uint32_t p = edge_mesh_get(ls + b) & 0x3FFFCu; p + 8u < to; p += 4)
            if (edge_mesh_get(ls + p) == 0x41714u && edge_mesh_get(ls + p + 8) == 0x8181Cu) { edge_mesh_put(ls + p + 4, tag); p += 8; }
    }
#ifdef RGN_TEST
    edge_mesh_hole(ctx);
#endif
    CC_MARK(0xF002);
    jobmod_7868e9b847d1_e6D98_spu_func_0000CC98(ctx);
    CC_MARK(0xF003);
}
/* 0xF538, the transform of a stream: before it runs, the positions of a mesh to be kept without its matrix are taken (GOWA_EDGE_MOVE) */
static void edge_mesh_xf(spu_context* ctx)
{
    edge_mesh_f538(ctx, ctx->gpr[3]._u32[0], ctx->gpr[4]._u32[0], ctx->gpr[6]._u32[0]);
    jobmod_7868e9b847d1_e6D98_spu_func_0000F538(ctx);
}
/* 0x5850-0x59F0: the matrix of the normals and tangents: each row of the job's by the square of its length, without the translation, the last (0 0 0 +-1);
 * and whether they are made of length 1 again after it (a row's length is not 1, by a hundredth in all) */
static __attribute__((noinline)) void edge_mesh_nt(spu_context* ctx, const uint8_t* ls, uint32_t mat, uint32_t fl)
{
    const u128 one = spu_xu(_mm_set1_epi32(0x3F800000)), wm = spu_xu(_mm_setr_epi32(0, 0, 0, -1)), zero = spu_xu(_mm_setzero_si128()), sgn = spu_xu(_mm_set1_epi32((int)0x80000000u)); u128 dv[3]; float r[16];
#define EM_SUM(q) spu_xu(_mm_shuffle_epi32(spu_xv(spu_fa(spu_fa(q, spu_xu(_mm_shuffle_epi32(spu_xv(q), 0x55))), spu_xu(_mm_shuffle_epi32(spu_xv(q), 0xAA)))), 0))
    for (uint32_t k = 0; k < 3u; k++) {
        const u128 m = rgn_lq(ctx, ls, mat + 16u * k), q = spu_fm(m, m), l = EM_SUM(q);
        const u128 e = spu_fi(l, spu_frest(l)), i = spu_fma(spu_fnms(e, l, one), e, e), s = spu_selb(spu_fma(i, m, zero), zero, wm), t = spu_fm(s, s), u = EM_SUM(t);
        dv[k] = spu_andc(spu_fs(u, one), sgn); memcpy(r + 4u * k, s._u32, 16);
    }
#undef EM_SUM
    r[12] = r[13] = r[14] = 0.0f; r[15] = (fl & 0x80000u) ? -1.0f : 1.0f;
    const u128 far = spu_fcgt(spu_fa(spu_fa(dv[0], dv[1]), dv[2]), spu_xu(_mm_set1_epi32(0x3C23D70A)));
    edge_mesh_nt_set(ctx, r, far._u32[0] != 0u);
}
#define jobmod_7868e9b847d1_e6D98_spu_func_0000F538 edge_mesh_xf
#define jobmod_7868e9b847d1_e6D98_spu_func_0000CC98 edge_mesh_cc98
#define EDGE_MESH_STAGE(...) edge_mesh_stage(__VA_ARGS__)
#define EDGE_MESH_OUT(c, l, r) edge_mesh_out(c, l, r)
#define EDGE_MESH_HIT(c) (edge_mesh_hit(c) != 0)
#define EDGE_MESH_IDX(c, r) edge_mesh_idx(c, spu_xw(r))
#define EDGE_MESH_VTX(c, a, n) edge_mesh_vtx(c, a, n)
#include "edge_twin.h"   /* EDGE_TWIN: one line in edge_rgn_gen.h, at 0x4A7C */
#include "edge_rgn_gen.h"
#undef jobmod_7868e9b847d1_e6D98_spu_func_0000CC98
#undef jobmod_7868e9b847d1_e6D98_spu_func_0000F538
/* 0x51D0 from 0x5348 on without its loops: what the job manager, the occlusion record and the light set get is what they always got. */
static __attribute__((noinline)) int edge_mesh_stage(spu_context* ctx, uint8_t* ls, __m128i r1, __m128i r81, __m128i r82, uint32_t r83, uint32_t r85, __m128i r86, __m128i r92,
                                                     uint32_t r96, __m128i r97, uint32_t r98, __m128i r99, __m128i r100)
{
    const uint32_t c = spu_xw(r81), fl = spu_xw(r86);
    const edge_mesh_job* const j = edge_mesh_begin(ctx, c, spu_xw(r82) & 0x3FFF0u, fl, r96);
    if (__builtin_expect(edge_mesh_nt_want(ctx), 0)) edge_mesh_nt(ctx, ls, spu_xw(r82) & 0x3FFF0u, fl);
    if (!j) { EDGE_LAZY_FETCH(ctx, edge_lazy_list(ls)); return 0; }
    __m128i t3, t5, t6, t7, t10 = _mm_setzero_si128(); uint32_t t9 = 0;
    ergn_041A0(ctx, ls, spu_xw(r1), r83, rgn_l32(ls + ((c + 0x150u) & 0x3FFF0u) + 4), (spu_xw(r1) + 0xDFu) & 0xFFFFFF80u, &t3, &t5, &t6, &t7); ls = ctx->ls;   /* 0x5348 */
    if ((uint8_t)spu_xw(t3)) { t7 = spu_xv(rgn_lq(ctx, ls, 0x10B00u)); rgn_sq(ctx, ls, spu_xw(t7) + 0xA0u, spu_xu(_mm_setzero_si128())); }
    rgn_sq(ctx, ls, 0x10B10u, spu_xu(_mm_set1_epi32(1)));
    ctx->int_enable = 0;                                                                     /* 0x5390: the job manager goes on with the next job's transfers */
    spu_xst(ctx, 1, r1); spu_xst(ctx, 3, t3); spu_xst(ctx, 4, t5); spu_xst(ctx, 5, t6); spu_xst(ctx, 6, t7);
    rgn_icall(ctx, rgn_l32a(ls, rgn_l32(ls + 0x10B00u) + 0x44u), 0x53A8); ls = ctx->ls;
    ctx->int_enable = 1;
    ls[((c + 0x190u) & 0x3FFF0u) + 0] = (uint8_t)(j->ni >> 8); ls[((c + 0x190u) & 0x3FFF0u) + 1] = (uint8_t)j->ni;     /* 0xE4D0's count */
    ergn_067C0(ctx, ls, c, r85, r83, &t9, &t10); ls = ctx->ls;
    if ((uint8_t)t9) { ergn_061B0(ctx, ls, spu_xw(r1), c, r85, r83, &t10); ls = ctx->ls; }
    ergn_05E30(ctx, ls, rgn_shl(0x1u, rgn_l8(ls + ((c + 0x150u) & 0x3FFF0u) + 3))); ls = ctx->ls;               /* 0x53E4 */
    ergn_0B600(ctx, ls, c, rgn_l32a(ls, r85 + 0x2Cu), &t7); ls = ctx->ls;
    if (!j->lit) return 1;
    if (!(fl & 0x400u) && spu_xw(r97) != 0u) {                                               /* 0x5658: the lights that reach the mesh */
        spu_xst(ctx, 1, r1); spu_xst(ctx, 3, r92); spu_xst(ctx, 4, _mm_and_si128(r99, _mm_set1_epi32(0xFFFF))); spu_xst(ctx, 5, r97); spu_xst(ctx, 6, _mm_and_si128(r100, _mm_set1_epi32(255)));
        spu_xst(ctx, 7, _mm_and_si128(_mm_srli_epi32(r86, 18), _mm_set1_epi32(1)));
        rgn_direct(ctx, jobmod_7868e9b847d1_e6D98_spu_func_00009A60, 0x5680); ls = ctx->ls;
        r92 = spu_xld(ctx, 3);
    }
    uint32_t rec = 0, gen = 0; const uint32_t k = 0x3B808080u; float f; memcpy(&f, &k, 4);
    if (edge_gpu_light_rec(ctx, spu_xw(r92), fl, (float)(int)(r98 & 0xFFu) * f, j->nt, j->pos0, j->n, &rec, &gen)) edge_mesh_light(ctx, rec, gen);
    return 1;
}
#undef jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0
#if EDGE_NATIVE_CHECK
#define EDGE_RGN_COMPARING() (g_edge_mode == 2)
#else
#define EDGE_RGN_COMPARING() 0
#endif
/* the lab's joblog (ps3_trace.h): what a job was given and how long it took. Its inputs' list is the last 176 bytes of its
 * buffer set (0x11000 to 0x1CFFF or 0x1D000 to 0x28FFF, the one its matrixes are in). */
extern volatile int g_ps3_jl_on __attribute__((weak));
extern void ps3_jl_put(int kind, const uint32_t* w, uint32_t n) __attribute__((weak));
extern uint8_t* vm_base;
static __attribute__((noinline, cold)) int edge_rgn_logged(spu_context* ctx)
{
    uint32_t w[160]; uint32_t n = 0; const uint8_t* const ls = ctx->ls;
#define JL_BE(p) __builtin_bswap32(*(const uint32_t*)(p))
    const uint32_t mx = JL_BE(ls + 0x106F8) & SPU_LS_MASK, my = JL_BE(ls + 0x106FC) & SPU_LS_MASK, vb = JL_BE(ls + 0x106F4) & SPU_LS_MASK;
    const uint32_t list = mx >= 0x1D000u ? 0x28F50u : 0x1CF50u, hole = JL_BE(ls + 0x10654);
    w[n++] = ctx->spu_id; w[n++] = 0; w[n++] = 0; w[n++] = 0;   /* 1 its cycles, 2 its draw's index address, 3 the record's count */
    for (uint32_t i = 14; i < 40; i++) w[n++] = JL_BE(ls + 0x10610 + 4 * i);
    for (uint32_t i = 0; i < 44; i++) w[n++] = JL_BE(ls + list + 4 * i);
    for (uint32_t i = 0; i < 16; i++) w[n++] = mx ? JL_BE(ls + mx + 4 * i) : 0;
    for (uint32_t i = 0; i < 16; i++) w[n++] = my ? JL_BE(ls + my + 4 * i) : 0;
    for (uint32_t i = 0; i < 40; i++) w[n++] = vb ? JL_BE(ls + (vb & 0x3FFF0u) + 4 * i) : 0;
    w[n++] = mx; w[n++] = my; w[n++] = vb;
#ifndef RGN_TEST
    const uint32_t me = edge_rgn_slot(ctx); if (me < 8u) s_jm[me].n = 0; edge_rgn_mark(ctx, 0x44E0);
#endif
    const unsigned long long t0 = __rdtsc();
    const int r = ergn_run(ctx);
    w[1] = (uint32_t)(__rdtsc() - t0);
    if (hole && vm_base) for (uint32_t i = 0; i < 116; i++) if (JL_BE(vm_base + hole + 4 * i) == 0x0008181Cu) { w[2] = JL_BE(vm_base + hole + 4 * i + 4); break; }
    w[3] = w[4 + 22 - 14] ? JL_BE(ctx->ls + 0x10718) : 0xFFFFFFFFu;
    ps3_jl_put(1, w, n);
#ifndef RGN_TEST
    edge_rgn_mark(ctx, 0xFFFF);
    if (me < 8u) {
    uint32_t m[6 + 192]; m[0] = ctx->spu_id; m[1] = w[1]; m[2] = w[4 + 19 - 14]; m[3] = w[4 + 34 - 14]; m[4] = w[3]; m[5] = w[4 + 22 - 14]; const uint32_t k = s_jm[me].n; memcpy(m + 6, s_jm[me].w, 8u * k); ps3_jl_put(9, m, 6u + 2u * k); __atomic_store_n(&s_jm[me].ctx, 0, __ATOMIC_RELEASE); }
#endif
    return r;
}
static int edge_rgn_44e0(spu_context* ctx)
{
    edge_mesh_start(ctx);
    /* v01.09, GOWA_EDGE_HOLE: the hole the job fills at its end (word 17 of its descriptor), written last by the PPU thread and often being read by the
     * draw thread: its first four lines are asked for here, for writing, and are there when the PUT comes. */
    if (g_edge_hole_fetch) {
        const uint32_t hole = rgn_l32(ctx->ls + 0x10654);
        if (hole >= 0x10000u && !(hole & 63u)) for (uint32_t i = 0; i < 256u; i += 64u) __asm__ volatile("prefetchw %0" : : "m"(vm_base[hole + i]));
    }
    const uint32_t list = edge_lazy_list(ctx->ls);
    if (EDGE_RGN_COMPARING() || !list) EDGE_LAZY_FETCH(ctx, list);
    spu_lazy_note* const nt = &ctx->lazy[list == 0x28F50u ? 2 : 0]; const uint32_t q0 = nt[0].seq, q1 = nt[1].seq; uint32_t in[4] = { 0, 0, 0, 0 };
    if (list) for (uint32_t i = 0; i < 4u; i++) in[i] = rgn_l32(ctx->ls + list + (i < 2u ? 40u : 80u) + 4u * i);   /* elements 5 and 11: length, address */
    const int r = __builtin_expect(&g_ps3_jl_on && g_ps3_jl_on, 0) && ps3_jl_put ? edge_rgn_logged(ctx) : EDGE_RGN_COMPARING() ? 0 : ergn_run(ctx);
    if (__builtin_expect(g_spu_lazy != 0, 0)) {
        if (!r) edge_lazy_fetch(ctx, list);      /* the lifted code does it */
        else if (list) {
            uint32_t left = 0;
            if (nt[0].seq == q0) { left |= nt[0].size; nt[0].size = 0; }
            if (nt[1].seq == q1) { left |= nt[1].size; nt[1].size = 0; }
            if (left) edge_mesh_lazy(ctx, 0);
            edge_mesh_done(ctx, in);
        }
    }
    return r;
}
#endif
