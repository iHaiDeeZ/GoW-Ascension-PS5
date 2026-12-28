/* EDGE's vertex lighting on the GPU (v00.29), the SPU side: module 218's lighting stage 0x73E0 (~9% of all CPU samples
 * at the test save in v00.28, with its loops native) left to the renderer's compute pass, as rigaz29's port does it
 * (ref/rigaz29_Ascension-R native/spu_edge_gpulight.c, MIT), on our renderer's terms. Design and test results:
 * the comments below.
 *
 * GOWA_EDGE_GPU (env.txt; the lab's "egpu 0|1|2" switches it live):
 *   0  off, the default: the hook returns at once and the lifted stage runs as before.
 *   1  check: the stage runs on the SPU as before (called from its own entry hook) and then the C reference of the GPU
 *      pass (edge_gowa/gpu_light_ref.h) lights the same vertexes from what the GPU will have (the position, the
 *      binormal the stage reads, the record); "[egpu] check" lines and the lab say how far apart they are (ids 28-30
 *      in F16 units, id 27 in absolute and relative error). Slow: a diagnostic.
 *   2  on: a job the pass can take skips the stage. Its record (the light set, as the GPU reads it) goes into a ring
 *      here; id 27's slot of every vertex gets the binormal the stage would have read (the eighth array: an F32x3,
 *      exact to the GPU) and vertex 0's ids 28-30 the mark of the record (egl_mark_make); the output piece puts both
 *      out with the vertexes. The renderer finds the mark when it draws them (ps3kit/libs/video/rsx_edge_light.h),
 *      looks the record up through edge_gpu_light_lookup and lights the draw's converted vertexes on the GPU (ids
 *      27-30 written over). Only while the renderer says its pass is ready (g_ld_eg_ready); otherwise, and for any job
 *      it cannot take, the stage runs.
 *
 * A job the pass takes (rigaz29's conditions for the plain lit layout): the context at 0x107A0, ids 1 3 4 27-30 at
 * c + 0x160 with the stage's arguments naming their arrays (r9 id 1, r4-r7 ids 27-30, r10 the eighth), r8 = 0 (no
 * attribute 20), flags (r13) without 0x800 (the path at 0x77CC) or 0x10000 (0x7040's), at most 64 lights and 50 of
 * them directional or spot (32 in all before v00.31; past 50 of those two kinds the stage's records overlap). What a
 * skipped stage leaves that goes out besides ids 27-30: the index list padded to a multiple of 8 with its first index
 * (done here, as the stage's start does it).
 *
 * A stale mark (a later job whose vertex 0 slots kept it) is refused by the lookup: the record keeps the first 12
 * bytes the job's vertex 0 goes out with (its position), and the renderer's vertex 0 must have them; and the lookup
 * takes nothing while the mode is not 2 (marks left in the local stores when it was switched off live).
 * v00.30 at the test save: ~0.75% of the marked draws refused, by the counts all stale marks in jobs the SPU lit
 * itself (not taken): the stage writes ids 28-30 only at the vertexes its index list uses, so an unused vertex 0
 * kept the mark of the skipped job before it in these arrays (whole: the position test refused it; half: with no
 * point lights 0x6AC8 zeroes id 30). Those draws were right. Since v00.31 mode 2 zeroes such a mark's first two
 * halves (vertex 0's id 28 x and y) in a job it does not take, before its stage runs (egl_clear_stale): a marked draw
 * is a skipped job's, and a refusal is a fault.
 *
 * GOWA_EDGE_GPU_DIAG=n (env.txt; 1 = 20) or the lab's "egpu diag [n]" (off by default): "[egpu-diag]" lines in the
 * log for the first n refused draws (why, the mark's halves, the record's header, vertex 0; the renderer adds the
 * draw and id 27 at its first four vertexes), for jobs mode 2 does not take (the 1st, 2nd, 4th, 8th... of each
 * reason, and 4 more with a stale mark at an unused vertex 0: the registers, the light set's counts), and for a few
 * lit-layout draws with a binormal in id 27 at their first four vertexes but no mark (a skipped job drawn without its
 * mark: never expected).
 *
 * v00.36, GOWA_EDGE_GPU_BIN=1 (env.txt; the lab's "egpu bin 0|1" switches it live; off by default): the binormal stage
 * too. 0xA880's loop (A950: S = id3.w normalize(id3 x id4) into the eighth array, ~0.5% of all CPU samples at the
 * user's save in v00.34) feeds nothing but the lighting stage, so for a job the pass will light it is skipped (the
 * hook A880/GPU at loc_0000A928, edge_gpu_bin_a928) and the GPU makes S: the job's id 27 carries the tangent (id 4,
 * exact) instead of S, the record gets EGL_FLAG_BIN, and the renderer's second shader (rsx_edge_light_bin_hlsl.h)
 * builds S from the normal it read (slot 4, the output piece's I16N) and that tangent before lighting. The skip is
 * decided before the lighting stage's own test, from what 0xA880 can see: mode 2, the renderer's two passes ready,
 * the context, the attribute list still 1 3 4 (so the four ids the stage driver adds next keep slot 7, the eighth
 * array, out of the output), no attribute 20, the flags and the light set the stage's test takes. A job skipped there
 * and not taken at 0x73E0 after all (any reason, or the mode switched meanwhile) gets S made on the SPU at 0x73E0's
 * hook before its stage runs (egb_late: 0xA880 itself, called from the hook), so the SPU's results never change; a job
 * that never reaches 0x73E0 never reads S (the eighth array is no output's: slot 7 stays unregistered). Tests:
 * edge_gowa/tests/run_gpu_bin.sh (the SPU side, the reference against the lifted stages), run_gpu_light_d3d12.ps1 (the
 * shader against the reference).
 *
 * edge-gpu3, GOWA_EDGE_GPU_NT=1 (env.txt; the lab's "egpu nt 0|1" switches it live; off by default; needs bin on): the
 * normal/tangent transform too. For a rigid lit job the stage driver transforms the normal and the tangent in place by
 * its normal matrix (0xF538 called at 0x5A14 and 0x5A4C, the matrix at r6 = its r1 + 0x20) and, when the matrix's rows
 * are not of unit length, normalizes both (0xBBC8 at 0x5A64 and 0x5A74). Nothing on the SPU reads either array
 * afterwards but 0xA880 (skipped for the GPU with bin on) and the output piece (which packs them into slots 4 and 5),
 * so for a job the pass will light from the tangent, those calls are skipped (the hooks F538/NT and BBC8/NT at the two
 * functions' entries, which look at the return address): the output piece packs the untransformed normal, id 27 gets
 * the untransformed tangent, and the record carries EGL_FLAG_NT and the egl_nt block (0xF538's rotated diagonals as its
 * prologue makes them from that matrix, and which 0xBBC8 calls the driver made). The renderer's third shader
 * (rsx_edge_light_nt_hlsl.h) transforms and normalizes them, makes S, lights, and writes slots 4 and 5 as the output
 * piece and its own conversion would have from the transformed vectors. A job whose calls were skipped and that the
 * pass does not take after all gets them run on the SPU, the lifted 0xF538 and 0xBBC8 with the registers each call
 * had, before anything reads the arrays: at 0xA880's loop hook when it does not skip (the loop reads them), at 0x73E0's
 * hook before the binormal's own late run, and at the output stage's entry (9080/NT) for a job that reaches neither;
 * the SPU's results are then bit for bit what they were. The stage driver's entry (51D0/NT) drops a note no output
 * stage consumed (never expected). Tests: edge_gowa/tests/run_gpu_nt.sh (the lifted functions, every hook), the D3D12
 * test's "nt" mode (the shader against gpu_light_ref.h's egl_nt_vertex). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_gowa/gpu_light.h"
#include "edge_gowa/gpu_bin.h"
#include "edge_gowa/gpu_nt.h"
#include "edge_gowa/gpu_light_ref.h"
#include "edge_gowa/edge_mesh.h"

/* the renderer's side (ps3kit/libs/video/rsx_edge_light.h; stubs in its build without D3D12) */
extern volatile int g_ld_eg_want;
extern volatile int g_ld_eg_ready;
extern int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);
extern int (*volatile g_ld_eg_lookup_at)(uint32_t rec16, uint32_t gen, void* out, unsigned cap);   /* v01.09 */
extern volatile int g_ld_eg_diag;   /* the diagnostic's refused-draw lines left (the renderer counts them down) */
extern volatile int g_ld_eg_bin_want;   /* v00.36: GOWA_EDGE_GPU_BIN asked (the renderer makes its second shader) */
extern volatile int g_ld_eg_bin_ready;  /* ...and it is there */
extern volatile int g_ld_eg_nt_want;    /* edge-gpu3: GOWA_EDGE_GPU_NT asked (the renderer makes its third shader) */
extern volatile int g_ld_eg_nt_ready;   /* ...and it is there */
void rsx_eg_report(char* out, size_t size);

/* the stage itself: the check mode runs it from its own entry hook */
extern void jobmod_7868e9b847d1_e6D98_spu_func_000073E0(spu_context* ctx);
/* v00.36: the binormal stage, run from 0x73E0's hook for a job whose loop was skipped and is not lit on the GPU after
 * all (as the lift computes it, otavix's native at its loop included: the module's float mode, SPU_XFLOAT_APPROX) */
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000A880(spu_context* ctx);
/* edge-gpu3: the transform and the normalization, run late for a job whose calls were skipped and that is not lit on
 * the GPU after all */
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000F538(spu_context* ctx);
extern void jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8(spu_context* ctx);

#define EGL_C 0x107A0u                        /* the job's context (c) */
#define EGL_RING_BYTES (32u << 20)            /* the records: ~55,000 of ~600 bytes, ~30 frames' worth */
#define EGL_HDR 64u

typedef struct {
    volatile uint32_t gen;      /* 0 while it is written; else bit 31 and the 24-bit generation */
    uint32_t bytes;             /* the GPU part (egl_rec's first EGL_REC_BYTES(n)) */
    uint8_t pos0[12];           /* vertex 0's first 12 bytes as they go out (id 1, big-endian) */
    uint32_t nverts;            /* the vertexes the output piece puts out (the count rounded up to 8) */
    uint8_t pad_[EGL_HDR - 24];
} egl_hdr;

static const uint8_t k_ids[8] = { 1, 3, 4, 27, 28, 29, 30, 0 };

static volatile int s_mode = -1;                 /* -1 not read yet */
static volatile int s_init;                      /* 0 not yet, 1 being read, 2 read */
static uint8_t* s_ring;
static __attribute__((aligned(64))) volatile uint64_t s_ring_head;   /* bytes ever allocated */

enum { EGN_TAKEN, EGN_NOTREADY, EGN_CTX, EGN_LAYOUT, EGN_FLAGS, EGN_ARGS, EGN_COUNT, EGN_LIGHTS, EGN_SET, EGN_RING,
       EGN_LOOKUP, EGN_LOOKUP_BAD, EGN_N };
static const char* const k_egn_name[EGN_N] = { "skipped", "renderer not ready", "context", "layout", "flags",
                                              "arguments", "count", "lights", "light set", "ring", "lookups",
                                              "refused" };
/* v00.98: this file's counters (EGN_, EGB_, EGT_, EGK_) in a row per SPU on cache lines of its own, summed where they
 * are read: one row for all had every geometry job of every SPU thread write the same lines, several times a job. */
#define EGL_ROWS 8u
static struct { volatile long long n[EGN_N], nb[8], nt[8], nk[4]; } __attribute__((aligned(64))) s_cnt[EGL_ROWS];
#define EGL_ROW s_cnt[ctx->spu_id & (EGL_ROWS - 1u)]
#define EGL_SUM(m, i) ({ long long t_ = 0; for (unsigned r_ = 0; r_ < EGL_ROWS; r_++) t_ += __atomic_load_n(&s_cnt[r_].m[i], __ATOMIC_RELAXED); t_; })
#define EGL_COUNT(i) __atomic_add_fetch(&EGL_ROW.n[i], 1, __ATOMIC_RELAXED)
#define EGL_COUNT_LD(i) __atomic_add_fetch(&s_cnt[EGL_ROWS - 1u].n[i], 1, __ATOMIC_RELAXED)   /* the draw thread's */

/* v00.31: stale marks zeroed in jobs mode 2 did not take ([0] at a vertex 0 the stage lights, [1] at an unused one:
 * the draws v00.30 refused); the most lights a job had that was not taken for them; the diagnostic's state */
static __attribute__((aligned(64))) volatile long long s_stale[2];
static volatile uint32_t s_max_lights, s_max_n01;
static volatile int s_diag_decl;                 /* lines left for jobs not taken */
static volatile int s_diag_stale;                /* of those, lines left outside the sampling for a stale mark */
static volatile long long s_dseen[EGN_N];        /* jobs not taken since the diagnostic was armed, by reason */
static void egl_diag_arm(int n)
{
    for (int i = 0; i < EGN_N; i++) __atomic_store_n(&s_dseen[i], 0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_diag_decl, n, __ATOMIC_RELAXED);
    __atomic_store_n(&s_diag_stale, n < 4 ? n : 4, __ATOMIC_RELAXED);
    g_ld_eg_diag = n;
}

/* the check (mode 1) */
static __attribute__((aligned(64))) struct {
    volatile long long jobs, verts, units[5];   /* ids 28-30 values: 0, 1, 2-3, 4-15, 16+ F16 units apart */
    volatile long long rel27[4];                /* id 27: relative error < 1e-6, < 1e-4, < 1e-2, more */
    volatile uint32_t max_units, max27_bits, maxh_bits[3];   /* largest: F16 units; |d| of id 27; |d| ids 28-30 */
} s_ck;

static inline uint32_t egl_be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline void egl_put_be32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline uint32_t egl_lsw(const uint8_t* ls, uint32_t a) { return egl_be32(ls + (a & (SPU_LS_SIZE - 4u))); }
static inline float egl_lsf(const uint8_t* ls, uint32_t a) { return egl_f(egl_lsw(ls, a)); }
static inline void egl_atomic_max(volatile uint32_t* p, uint32_t v)
{
    uint32_t o = __atomic_load_n(p, __ATOMIC_RELAXED);
    while (v > o && !__atomic_compare_exchange_n(p, &o, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) { }
}

/* ---- v00.36: the binormal stage on the GPU (GOWA_EDGE_GPU_BIN) ---- */
static volatile int s_bin_on;                    /* the switch */
static volatile int s_bin_used;                  /* ever on: 0x73E0's hook looks for skipped loops (else one load) */
enum { EGB_SKIP, EGB_TAKEN, EGB_LATE, EGB_STALE, EGB_NOTREADY, EGB_JOB, EGB_KEEP, EGB_N };
static const char* const k_egb_name[EGB_N] = { "0xA880 loops skipped", "jobs lit with the tangent", "S made on the SPU "
                                              "after all (skipped, then not taken)", "notes not this job's", "not "
                                              "skipped: renderer or mode", "not skipped: the job", "taken with the SPU's "
                                              "S (not skipped, or the arrays moved)" };
_Static_assert(EGB_N <= 8, "s_cnt.nb");
#define EGB_COUNT(i) __atomic_add_fetch(&EGL_ROW.nb[i], 1, __ATOMIC_RELAXED)
/* a skipped loop, per SPU context (a slot claimed once and kept: contexts live as long as their threads) */
typedef struct {
    spu_context* volatile ctx;
    volatile uint32_t live;
    uint32_t a3, a4, a8, n;                      /* the normal, tangent and eighth arrays, the count (0xA880's r4) */
    uint32_t ib, nidx;                           /* the job's index list and count (c + 0x50, + 0x190): its stamp */
    uint32_t pad_[7];
} egb_slot;
#define EGB_SLOTS 64
static __attribute__((aligned(64))) egb_slot s_egb[EGB_SLOTS];

static egb_slot* egb_find(spu_context* ctx, int claim)
{
    for (int i = 0; i < EGB_SLOTS; i++) {
        spu_context* c = __atomic_load_n(&s_egb[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_egb[i];
        if (!c) {
            if (!claim) return NULL;   /* (slots are claimed in order: none further on is this context's) */
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_egb[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_egb[i];
        }
    }
    return NULL;
}

/* 0x73E0's hook, a job its pass does not light: S made now if 0xA880 skipped its loop for this job (its arrays, its
 * count and its index list as noted) -- by 0xA880 itself, called as the stage driver calls it (r3 the context, r4 the
 * count): the lift's arithmetic and its natives, so the eighth array ends as it would have; the arrays and the count it
 * reads are those of its first call (nothing between it and 0x73E0 writes them), and the local store it writes besides
 * S is its frame below r1, where the stage's own frame goes next (the tests compare the whole store). Its loop's hook
 * lets it run (live 2); every register but those 0xA880 keeps itself goes back as it was, and the pc. */
#define EGB_LINK 0x54F8u   /* where the stage driver's call of 0xA880 returns (the drain's check of the return) */
static void egb_late(spu_context* ctx)
{
    egb_slot* s = egb_find(ctx, 0);
    if (!s || __atomic_load_n(&s->live, __ATOMIC_RELAXED) != 1) return;
    const uint8_t* ls = ctx->ls;
    const uint32_t nidx = ((uint32_t)ls[EGL_C + 0x190] << 8) | ls[EGL_C + 0x191];
    if (ctx->gpr[10]._u32[0] != s->a8 || ctx->gpr[11]._u32[0] != s->n || egl_lsw(ls, EGL_C + 0x50) != s->ib ||
        nidx != s->nidx) {
        __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
        EGB_COUNT(EGB_STALE);   /* (a job that skipped and never reached 0x73E0, then one that did not skip) */
        return;
    }
    u128 sv[80];
    memcpy(sv, ctx->gpr, sizeof sv);
    const uint32_t pc = ctx->pc;
    __atomic_store_n(&s->live, 2, __ATOMIC_RELAXED);
    for (int i = 0; i < 4; i++) {
        ctx->gpr[0]._u32[i] = EGB_LINK;
        ctx->gpr[3]._u32[i] = EGL_C;
        ctx->gpr[4]._u32[i] = s->n;
    }
    {
        const int32_t si = (int32_t)ctx->image_id;
        ctx->host_depth++;
        jobmod_7868e9b847d1_e6D98_spu_func_0000A880(ctx);
        SPU_CALL_END(ctx, EGB_LINK, si);
    }
    memcpy(ctx->gpr, sv, sizeof sv);   /* (r80-r127 and r1 0xA880 gives back itself) */
    ctx->pc = pc;
    __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
    EGB_COUNT(EGB_LATE);
}
/* ...a job it lights from the tangent: the note is done with */
static inline void egb_drop(spu_context* ctx)
{
    egb_slot* s = egb_find(ctx, 0);
    if (s) __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
}

static void egb_set(int on)
{
    if (on) {
        __atomic_store_n(&s_bin_used, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ld_eg_bin_want, 1, __ATOMIC_RELEASE);   /* the renderer makes its second shader */
    }
    __atomic_store_n(&s_bin_on, on ? 1 : 0, __ATOMIC_RELEASE);
}

/* the check (mode 1) with GOWA_EDGE_GPU_BIN on: the reference with S as the binormal pass makes it */
static __attribute__((aligned(64))) struct {
    volatile long long jobs, units[5];
    volatile uint32_t max_units;
} s_ckb;

/* ---- edge-gpu3: the normal/tangent transform on the GPU (GOWA_EDGE_GPU_NT) ---- */
static volatile int s_nt_on;                     /* the switch */
static volatile int s_nt_used;                   /* ever on: the hooks look for notes (else one load) */
enum { EGT_SKIP, EGT_TAKEN, EGT_LATE, EGT_NOTREADY, EGT_JOB, EGT_ODD, EGT_N };
static const char* const k_egt_name[EGT_N] = { "transform pairs skipped", "jobs lit with the transform on the GPU",
                                              "skipped calls run on the SPU after all (not taken)", "not skipped: "
                                              "renderer or mode", "not skipped: the job", "notes dropped (no output "
                                              "stage) or calls out of order" };
_Static_assert(EGT_N <= 8, "s_cnt.nt");
#define EGT_COUNT(i) __atomic_add_fetch(&EGL_ROW.nt[i], 1, __ATOMIC_RELAXED)
#define EGT_LINK_N 0x5A18u   /* 0xF538 on the normal returns there; on the tangent, 0x5A50 */
#define EGT_LINK_T 0x5A50u
#define EGT_LINK_BN 0x5A68u  /* 0xBBC8 on the normal; on the tangent, 0x5A78 */
#define EGT_LINK_BT 0x5A78u
/* a job's skipped calls, per SPU context (a slot claimed once and kept, as the binormal's) */
typedef struct {
    spu_context* volatile ctx;
    volatile uint32_t live;   /* 0 none; 1 the normal's 0xF538 skipped; 2 the tangent's too; 3 running them late */
    uint32_t a3, a4, n, mat, norm;               /* the arrays, the count, the matrix's place, EGL_NT_NORM_* skipped */
    uint32_t pad_[8];
    u128 fa[2][6];                               /* r0 r1 r3 r4 r5 r6 of the two 0xF538 calls */
    u128 ba[2][4];                               /* r0 r1 r3 r4 of the 0xBBC8 calls skipped */
    uint8_t m[64];                               /* the matrix (the local store at mat when the calls came) */
    egl_nt nt;                                   /* the record's block */
    /* the check (GOWA_EDGE_GPU=1 with nt on): the untransformed arrays copied at the normal's call (nothing skipped) */
    uint8_t* ck;                                 /* 2 x 64 KB, made at the first check */
    volatile uint32_t ck_live;
    uint32_t ck_a3, ck_a4, ck_n;
    egl_nt ck_nt;
} egt_slot;
static __attribute__((aligned(64))) egt_slot s_egt[EGB_SLOTS];

static egt_slot* egt_find(spu_context* ctx, int claim)
{
    for (int i = 0; i < EGB_SLOTS; i++) {
        spu_context* c = __atomic_load_n(&s_egt[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_egt[i];
        if (!c) {
            if (!claim) return NULL;
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_egt[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_egt[i];
        }
    }
    return NULL;
}

/* 0xF538's rotated diagonals A B C D (r35 r36 r33 r34 at its loop) from the matrix at mat, its prologue's steps with the
 * runtime's own primitives (the shuffle patterns at 0xFE70, 0xFF80 and 0xFF60 are the module's constants) */
static void egt_diagonals(const spu_context* ctx, uint32_t mat, egl_nt* t)
{
    const u128 r22 = spu_ls_read128(ctx, mat), r25 = spu_ls_read128(ctx, mat + 0x10);
    const u128 r24 = spu_ls_read128(ctx, mat + 0x20), r26 = spu_ls_read128(ctx, mat + 0x30);
    const u128 r18 = spu_ls_read128(ctx, 0xFE70), r16 = spu_ls_read128(ctx, 0xFF80), r23 = spu_ls_read128(ctx, 0xFF60);
    const u128 r9 = spu_fsmbi(0xFF0), r13 = spu_fsmbi(0xFF);
    const u128 r21 = spu_rotqbyi(r25, 4), r6 = spu_rotqbyi(r26, 12), r3 = spu_rotqbyi(r24, 8);
    const u128 r20 = spu_rotqbyi(r18, 8), r15 = spu_rotqbyi(r16, 8), r14 = spu_rotqbyi(r23, 8);
    const u128 r8 = spu_selb(r6, r21, r9), r4 = spu_selb(r21, r6, r9);
    const u128 r19 = spu_selb(r3, r22, r9), r17 = spu_selb(r22, r3, r9);
    const u128 r10 = spu_shufb(r19, r8, r20), r2 = spu_shufb(r19, r8, r15);
    const u128 r12 = spu_shufb(r17, r4, r18), r5 = spu_shufb(r17, r4, r16);
    const u128 dg[4] = { spu_shufb(r12, r10, r14), spu_selb(r10, r12, r13), spu_selb(r2, r5, r13), spu_selb(r5, r2, r13) };
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < 4; i++) t->d[k][i] = egl_f(dg[k]._u32[i]);
}

/* The skipped calls, run now as the driver made them (each with the registers it had; the matrix put back at its place
 * for the two transforms if the local store there changed since, and the bytes there restored after them; both
 * functions are leaves without a stack frame, so they write nothing else). Every register and the pc go back as they
 * were; the arrays end as the driver's calls would have left them. */
static void egt_call(spu_context* ctx, void (*fn)(spu_context*), const u128* a, int nf)
{
    static const int k_reg[6] = { 0, 1, 3, 4, 5, 6 };
    for (int i = 0; i < nf; i++) ctx->gpr[k_reg[i]] = a[i];
    const uint32_t link = a[0]._u32[0];
    const int32_t si = (int32_t)ctx->image_id;
    ctx->host_depth++;
    fn(ctx);
    SPU_CALL_END(ctx, link, si);
}
static void egt_run(spu_context* ctx, egt_slot* s)
{
    const uint32_t live = __atomic_load_n(&s->live, __ATOMIC_RELAXED);
    if (live != 1 && live != 2) return;
    uint8_t* ls = ctx->ls;
    u128 sv[80];
    memcpy(sv, ctx->gpr, sizeof sv);
    const uint32_t pc = ctx->pc;
    __atomic_store_n(&s->live, 3, __ATOMIC_RELAXED);   /* (the hooks let these calls run) */
    uint8_t keep[64];
    const int put = memcmp(ls + s->mat, s->m, 64) != 0;
    if (put) { memcpy(keep, ls + s->mat, 64); memcpy(ls + s->mat, s->m, 64); }
    egt_call(ctx, jobmod_7868e9b847d1_e6D98_spu_func_0000F538, s->fa[0], 6);
    if (live == 2) egt_call(ctx, jobmod_7868e9b847d1_e6D98_spu_func_0000F538, s->fa[1], 6);
    if (put) memcpy(ls + s->mat, keep, 64);
    if (s->norm & EGL_NT_NORM_N) egt_call(ctx, jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8, s->ba[0], 4);
    if (s->norm & EGL_NT_NORM_T) egt_call(ctx, jobmod_7868e9b847d1_e6D98_spu_func_0000BBC8, s->ba[1], 4);
    memcpy(ctx->gpr, sv, sizeof sv);   /* (r80-r127 the two functions do not touch) */
    ctx->pc = pc;
    s->norm = 0;
    __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
    EGT_COUNT(EGT_LATE);
}
/* a context's skipped calls run now, if it has any (the late paths) */
static inline void egt_late(spu_context* ctx)
{
    if (__builtin_expect(!__atomic_load_n(&s_nt_used, __ATOMIC_RELAXED), 1)) return;
    egt_slot* s = egt_find(ctx, 0);
    if (s) egt_run(ctx, s);
}

/* the check's figures: ids 28-30 (F16 units) from the transform pass's reference against the SPU; slots 4 and 5 against
 * the output piece's packing of the SPU's transformed vectors (s16 units; field units) */
static __attribute__((aligned(64))) struct {
    volatile long long jobs, units[5], n4[3], n5[3];
    volatile uint32_t max_units, max4, max5;
} s_ckt;
#define EGT_CK_BYTES (16u * 4096u)
/* GOWA_EDGE_GPU=1: the normal's call from 0x5A14 of a job the transform pass would take: its arrays and the transform
 * noted, the call made as always */
static int egt_job_ok(const spu_context* ctx, uint32_t* a3o, uint32_t* a4o);
static void egt_check_note(spu_context* ctx, egt_slot* s)
{
    uint32_t a3, a4;
    __atomic_store_n(&s->ck_live, 0, __ATOMIC_RELAXED);
    if (!egt_job_ok(ctx, &a3, &a4)) return;
    if (!s->ck && !(s->ck = (uint8_t*)malloc(2u * EGT_CK_BYTES))) return;
    const uint32_t n = ctx->gpr[3]._u32[0], span = 16u * ((n + 7u) & ~7u);
    memcpy(s->ck, ctx->ls + a3, span);
    memcpy(s->ck + EGT_CK_BYTES, ctx->ls + a4, span);
    egt_diagonals(ctx, ctx->gpr[6]._u32[0], &s->ck_nt);
    s->ck_nt.norm = (ctx->gpr[84]._u32[0] & 0xFFu) ? EGL_NT_NORM_N | EGL_NT_NORM_T : 0u;   /* (0xBBC8's calls: r84) */
    s->ck_a3 = a3; s->ck_a4 = a4; s->ck_n = n;
    __atomic_store_n(&s->ck_live, 1, __ATOMIC_RELAXED);
}

static void egt_set(int on)
{
    if (on) {
        __atomic_store_n(&s_nt_used, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&g_ld_eg_nt_want, 1, __ATOMIC_RELEASE);   /* the renderer makes its third shader */
    }
    __atomic_store_n(&s_nt_on, on ? 1 : 0, __ATOMIC_RELEASE);
}

/* ---- edge-gpu3: the packer's F16 trim (GOWA_EDGE_GPU_TRIM, edge_gowa/gpu_trim.h) ---- */
static volatile int s_trim_on;
enum { EGK_TRIM, EGK_NONE, EGK_N };
static const char* const k_egk_name[EGK_N] = { "packer calls trimmed", "taken jobs' notes not used (another call first)" };
_Static_assert(EGK_N <= 4, "s_cnt.nk");
/* the job 0x73E0's hook last took, per SPU context: its ids 28-30 arrays and vertex 0's mark words there */
typedef struct {
    spu_context* volatile ctx;
    volatile uint32_t live;
    uint32_t a[3], mk[9];
    uint32_t pad_[2];
} egk_slot;
static __attribute__((aligned(64))) egk_slot s_egk[EGB_SLOTS];
static egk_slot* egk_find(spu_context* ctx, int claim)
{
    for (int i = 0; i < EGB_SLOTS; i++) {
        spu_context* c = __atomic_load_n(&s_egk[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_egk[i];
        if (!c) {
            if (!claim) return NULL;
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_egk[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_egk[i];
        }
    }
    return NULL;
}
int edge_gpu_trim_pl74(spu_context* ctx, uint32_t a28, uint32_t a29, uint32_t a30)
{
    if (__builtin_expect(!__atomic_load_n(&s_trim_on, __ATOMIC_RELAXED), 1)) return 0;
    egk_slot* s = egk_find(ctx, 0);
    if (!s || !__atomic_load_n(&s->live, __ATOMIC_RELAXED)) return 0;
    __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);   /* (once) */
    if (a28 != s->a[0] || a29 != s->a[1] || a30 != s->a[2]) { __atomic_add_fetch(&EGL_ROW.nk[EGK_NONE], 1, __ATOMIC_RELAXED); return 0; }
    for (int k = 0; k < 9; k++)
        if (egl_lsw(ctx->ls, s->a[k / 3] + 4u * (uint32_t)(k % 3)) != s->mk[k]) {
            __atomic_add_fetch(&EGL_ROW.nk[EGK_NONE], 1, __ATOMIC_RELAXED);
            return 0;
        }
    __atomic_add_fetch(&EGL_ROW.nk[EGK_TRIM], 1, __ATOMIC_RELAXED);
    return 1;
}

/* ---- the switch ---- */
static int egl_ring_ready(void)
{
    if (!s_ring) {
        uint8_t* r = (uint8_t*)malloc(EGL_RING_BYTES + 64u);
        if (!r) return 0;
        r = (uint8_t*)(((uintptr_t)r + 63u) & ~(uintptr_t)63u);
        memset(r, 0, EGL_RING_BYTES);
        s_ring = r;
    }
    __atomic_store_n(&g_ld_eg_want, 1, __ATOMIC_RELEASE);   /* the renderer makes its pass at its next present */
    return 1;
}
static int edge_gpu_light_lookup(const unsigned char* v0, void* out, unsigned cap);
static int edge_gpu_light_lookup_at(uint32_t rec16, uint32_t gen, void* out, unsigned cap);
static void egl_set_mode(int m)
{
    if (m < 0 || m > 2) m = 0;
    if (m && !egl_ring_ready()) {
        printf("[egpu] GOWA_EDGE_GPU=%d: no memory for the record ring (%u MB): off\n", m, EGL_RING_BYTES >> 20);
        m = 0;
    }
    if (m) { g_ld_eg_lookup = edge_gpu_light_lookup; g_ld_eg_lookup_at = edge_gpu_light_lookup_at; }
    __atomic_store_n(&s_mode, m, __ATOMIC_RELEASE);
}
static int egl_init(void)
{
    int z = 0;
    if (!__atomic_compare_exchange_n(&s_init, &z, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return 0;   /* another thread is reading the settings: the lifted stage this once */
    const char* e = getenv("GOWA_EDGE_GPU");
    const int m = e && *e ? atoi(e) : 0;
    const char* dg = getenv("GOWA_EDGE_GPU_DIAG");
    if (dg && *dg && atoi(dg) > 0) {
        const int n = atoi(dg) == 1 ? 20 : atoi(dg);
        egl_diag_arm(n);
        printf("[egpu] GOWA_EDGE_GPU_DIAG=%s: [egpu-diag] lines for the first %d refused draws and jobs not taken\n", dg, n);
    }
    egl_set_mode(m);
    if (m)
        printf("[egpu] EDGE's vertex lighting on the GPU: GOWA_EDGE_GPU=%d (%s)\n", s_mode,
               s_mode == 2 ? "the SPU skips the stage for the renderer's compute pass" :
               s_mode == 1 ? "check: the SPU lights, the GPU pass's C reference compares" : "off");
    const char* eb = getenv("GOWA_EDGE_GPU_BIN");
    if (eb && *eb == '1') {
        egb_set(1);
        printf("[egpu] GOWA_EDGE_GPU_BIN=1: the binormal stage (0xA880's loop) on the GPU too, for the jobs GOWA_EDGE_GPU=2 "
               "lights%s\n", s_mode == 1 ? " (mode 1: the check also compares the binormal pass's reference)" : "");
    }
    const char* et = getenv("GOWA_EDGE_GPU_TRIM");   /* edge-gpu3 */
    if (et && *et == '1') {
        __atomic_store_n(&s_trim_on, 1, __ATOMIC_RELEASE);
        printf("[egpu] GOWA_EDGE_GPU_TRIM=1: the 54-byte packer skips ids 28-30 past vertex 1 for the jobs GOWA_EDGE_GPU=2 "
               "lights\n");
    }
    const char* en = getenv("GOWA_EDGE_GPU_NT");   /* edge-gpu3 */
    if (en && *en == '1') {
        egt_set(1);
        printf("[egpu] GOWA_EDGE_GPU_NT=1: the rigid jobs' normal/tangent transform (0xF538, 0xBBC8) on the GPU too, for the "
               "jobs lit there from the tangent (needs GOWA_EDGE_GPU_BIN=1)\n");
    }
    fflush(stdout);
    __atomic_store_n(&s_init, 2, __ATOMIC_RELEASE);
    return __atomic_load_n(&s_mode, __ATOMIC_ACQUIRE);
}
static inline int egl_mode(void)
{
    const int m = __atomic_load_n(&s_mode, __ATOMIC_ACQUIRE);
    return __builtin_expect(m >= 0, 1) ? m : egl_init();
}

/* ---- the job ---- */
typedef struct {
    uint32_t a1, a3, a4, a27, a28, a29, a30, a8;   /* the arrays (local-store addresses, 16 bytes a vertex) */
    uint32_t nv;                                /* the vertex count rounded up to 8: what the output piece puts out */
    uint32_t set, o0, o1, o2, n0, n1, n2, flags;
    float inten[4];
} egl_job;

/* 0: the pass can take this job (j filled); else why not (an EGN_ index) */
static int egl_take(const spu_context* ctx, egl_job* j)
{
    const uint8_t* ls = ctx->ls;
    const uint32_t c = ctx->gpr[3]._u32[0];
    if (c != EGL_C) return EGN_CTX;
    if (ctx->gpr[8]._u32[0] != 0 || memcmp(ls + c + 0x160, k_ids, 8)) return EGN_LAYOUT;
    j->flags = ctx->gpr[13]._u32[0];
    if (j->flags & 0x10800u) return EGN_FLAGS;
    j->a1 = egl_lsw(ls, c + 0x10); j->a3 = egl_lsw(ls, c + 0x14); j->a4 = egl_lsw(ls, c + 0x18);
    j->a27 = egl_lsw(ls, c + 0x1C); j->a28 = egl_lsw(ls, c + 0x20); j->a29 = egl_lsw(ls, c + 0x24);
    j->a30 = egl_lsw(ls, c + 0x28); j->a8 = egl_lsw(ls, c + 0x2C);
    if (ctx->gpr[9]._u32[0] != j->a1 || ctx->gpr[4]._u32[0] != j->a27 || ctx->gpr[5]._u32[0] != j->a28 ||
        ctx->gpr[6]._u32[0] != j->a29 || ctx->gpr[7]._u32[0] != j->a30 || ctx->gpr[10]._u32[0] != j->a8 || !j->a28)
        return EGN_ARGS;
    const uint32_t n = ctx->gpr[11]._u32[0];
    j->nv = (n + 7u) & ~7u;
    if (!n || n > 4096u) return EGN_COUNT;
    const uint32_t arr[8] = { j->a1, j->a3, j->a4, j->a27, j->a28, j->a29, j->a30, j->a8 };
    for (int k = 0; k < 8; k++)
        if ((arr[k] & 15u) || (uint64_t)arr[k] + 16ull * j->nv > SPU_LS_SIZE) return EGN_ARGS;
    const uint32_t s = ctx->gpr[12]._u32[0];
    if ((s & 15u) || (uint64_t)s + 0x20u > SPU_LS_SIZE) return EGN_SET;
    j->set = s;
    j->o0 = egl_lsw(ls, s); j->o1 = egl_lsw(ls, s + 4); j->o2 = egl_lsw(ls, s + 8);
    j->n0 = egl_lsw(ls, s + 0x10); j->n1 = egl_lsw(ls, s + 0x14); j->n2 = egl_lsw(ls, s + 0x18);
    const uint64_t nl = (uint64_t)j->n0 + j->n1 + j->n2, n01 = (uint64_t)j->n0 + j->n1;
    if (nl > EGL_MAX_LIGHTS || n01 > EGL_MAX_N01) {
        egl_atomic_max(&s_max_lights, nl > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)nl);
        egl_atomic_max(&s_max_n01, n01 > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)n01);
        return EGN_LIGHTS;
    }
    const uint32_t off[3] = { j->o0, j->o1, j->o2 };
    for (int k = 0; k < 3; k++)
        if ((uint64_t)s + off[k] + 16ull * nl > SPU_LS_SIZE) return EGN_SET;
    for (int k = 0; k < 4; k++) j->inten[k] = egl_f(ctx->gpr[14]._u32[k]);
    return 0;
}

/* The record the GPU reads. Runs on the SPU thread (round to zero, FTZ, DAZ): the colour times the intensity comes
 * out as the stage's fm makes it (0 times anything is +0). */
static void egl_fill_rec(const uint8_t* ls, const egl_job* j, egl_rec* r, int bin)
{
    r->n0 = j->n0; r->n1 = j->n1; r->n2 = j->n2;
    r->flags = (j->flags & 0x00FFFFFFu) | (bin ? EGL_FLAG_BIN : 0u);   /* (the stage driver's flags are 24 bits) */
    const uint32_t n = j->n0 + j->n1 + j->n2;
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 4; k++) {
            const float c = egl_lsf(ls, j->set + j->o1 + 16u * i + 4u * k), in = j->inten[k];
            r->light[i][0][k] = egl_lsf(ls, j->set + j->o0 + 16u * i + 4u * k);
            r->light[i][1][k] = (c == 0.0f || in == 0.0f) ? 0.0f : c * in;
            r->light[i][2][k] = egl_lsf(ls, j->set + j->o2 + 16u * i + 4u * k);
        }
}

/* What the stage's start stores besides its own scratch: the index list (u16, at c + 0x50's first word, its count at
 * c + 0x190) padded to a multiple of 8 with the list's first index, in the quadword of the last one (the stage's
 * quadword loads: the first index is the first halfword of the list's quadword). */
static void egl_pad_indexes(uint8_t* ls)
{
    const uint32_t ib = egl_lsw(ls, EGL_C + 0x50);
    const uint32_t cnt = ((uint32_t)ls[EGL_C + 0x190] << 8) | ls[EGL_C + 0x191];
    const uint32_t rem = cnt & 7u;
    if (!cnt || !rem) return;
    const uint32_t q = (ib + 2u * cnt - 2u) & (SPU_LS_SIZE - 16u), q0 = ib & (SPU_LS_SIZE - 16u);
    const uint8_t i0 = ls[q0], i1 = ls[q0 + 1];
    for (uint32_t k = rem; k < 8; k++) { ls[q + 2 * k] = i0; ls[q + 2 * k + 1] = i1; }
}

/* ---- mode 2: the record, the mark, the stage skipped ---- */

/* A job mode 2 does not take (its stage runs): a mark an earlier skipped job left in vertex 0's ids 28-30 goes, its
 * first two halves (vertex 0's id 28 x and y) to zero, so the renderer does not find it with this job's vertexes (the
 * stage lights only the vertexes its index list uses: an unused vertex 0 kept it, and v00.30 refused those draws). The
 * stage writes over the two when it lights vertex 0 (it does not read them first). Only for the plain lit layout, its
 * id 28 array in r5 as the context names it. 0: no mark there; 1: one, at a vertex 0 the stage lights; 2: one at an
 * unused vertex 0. */
static int egl_clear_stale(spu_context* ctx)
{
    uint8_t* ls = ctx->ls;
    const uint32_t c = ctx->gpr[3]._u32[0], a28 = ctx->gpr[5]._u32[0];
    if (c != EGL_C || ctx->gpr[8]._u32[0] != 0 || memcmp(ls + c + 0x160, k_ids, 8) || a28 != egl_lsw(ls, c + 0x20) ||
        (a28 & 15u) || a28 > SPU_LS_SIZE - 16u)
        return 0;
    if (egl_half(egl_lsw(ls, a28)) != EGL_MARK_A || egl_half(egl_lsw(ls, a28 + 4)) != EGL_MARK_B) return 0;
    memset(ls + a28, 0, 8);
    const uint32_t ib = egl_lsw(ls, EGL_C + 0x50) & (SPU_LS_SIZE - 2u);
    const uint32_t cnt = ((uint32_t)ls[EGL_C + 0x190] << 8) | ls[EGL_C + 0x191];
    int used = 0;
    for (uint32_t i = 0; i < cnt && ib + 2u * i + 1u < SPU_LS_SIZE; i++)
        if (!(ls[ib + 2 * i] | ls[ib + 2 * i + 1])) { used = 1; break; }
    __atomic_add_fetch(&s_stale[used ? 0 : 1], 1, __ATOMIC_RELAXED);
    return used ? 1 : 2;
}
/* GOWA_EDGE_GPU_DIAG: a job mode 2 does not take (the 1st, 2nd, 4th, 8th... of each reason since the diagnostic was
 * armed, and 4 more with a stale mark at an unused vertex 0), with what egl_take compared */
static void egl_diag_decline(const spu_context* ctx, int why, int stale)
{
    if (__atomic_load_n(&s_diag_decl, __ATOMIC_RELAXED) <= 0) return;
    const long long k = __atomic_add_fetch(&s_dseen[why], 1, __ATOMIC_RELAXED);
    if ((k & (k - 1)) && (stale != 2 || __atomic_sub_fetch(&s_diag_stale, 1, __ATOMIC_RELAXED) < 0)) return;
    if (__atomic_sub_fetch(&s_diag_decl, 1, __ATOMIC_RELAXED) < 0) return;
    const uint8_t* ls = ctx->ls;
    uint32_t c = ctx->gpr[3]._u32[0] & (SPU_LS_SIZE - 16u);
    if (c > SPU_LS_SIZE - 0x170u) c = 0;
    const uint32_t s = ctx->gpr[12]._u32[0];   /* (egl_lsw keeps its reads in the local store) */
    printf("[egpu-diag] not taken (%s, #%lld since armed): c 0x%05X r4-r7 0x%05X 0x%05X 0x%05X 0x%05X r8 0x%X r9 0x%05X "
           "r10 0x%05X vertexes %u flags 0x%X; ids at c+0x160 %02X %02X %02X %02X %02X %02X %02X %02X; light set "
           "0x%05X: n0 %u n1 %u n2 %u (offsets 0x%X 0x%X 0x%X); %s\n", k_egn_name[why], k, ctx->gpr[3]._u32[0],
           ctx->gpr[4]._u32[0], ctx->gpr[5]._u32[0], ctx->gpr[6]._u32[0], ctx->gpr[7]._u32[0], ctx->gpr[8]._u32[0],
           ctx->gpr[9]._u32[0], ctx->gpr[10]._u32[0], ctx->gpr[11]._u32[0], ctx->gpr[13]._u32[0], ls[c + 0x160],
           ls[c + 0x161], ls[c + 0x162], ls[c + 0x163], ls[c + 0x164], ls[c + 0x165], ls[c + 0x166], ls[c + 0x167], s,
           egl_lsw(ls, s + 0x10), egl_lsw(ls, s + 0x14), egl_lsw(ls, s + 0x18), egl_lsw(ls, s), egl_lsw(ls, s + 4),
           egl_lsw(ls, s + 8),
           stale == 2 ? "vertex 0, not in the index list, held a stale mark: zeroed (v00.30 refused such draws)" :
           stale == 1 ? "vertex 0, which the stage lights, held a stale mark: zeroed" : "no mark at vertex 0");
    fflush(stdout);
}

/* EDGE_HLE_CHECK (host/spu/edge_hle.c) runs a sampled job twice on its SPU thread: the lifted run (the game's) and
 * then the merged job on a copy, whose output must match it byte for byte. The record and its mark are the one thing
 * here that is not a function of the local store: the second run would take another piece of the ring and put out
 * another mark (v00.38: every checked job taken here "differed" from byte 0x28 of its output). So the lifted run's
 * ring pieces are noted, in order, and the merged run takes the same ones and writes no record (the lifted run's
 * stands). Nothing changes outside a check. */
extern int edge_hle_check_run(void) __attribute__((weak));   /* 0 none, 1 the lifted run, 2 the merged run */
#define EGL_CK_MAX 16
static SPU_THREAD_LOCAL struct { uint64_t at[EGL_CK_MAX]; int n, i; } t_egl_ck;
void edge_gpu_light_check_begin(void) { t_egl_ck.n = t_egl_ck.i = 0; }   /* edge_hle.c: a check starts */

static int egl_skip(spu_context* ctx)
{
    const int bin_used = __atomic_load_n(&s_bin_used, __ATOMIC_RELAXED);
    if (!__atomic_load_n(&g_ld_eg_ready, __ATOMIC_ACQUIRE) || !s_ring) {
        EGL_COUNT(EGN_NOTREADY);
        egt_late(ctx);   /* (edge-gpu3: the transform first, if it was skipped: 0xA880 reads its results) */
        if (bin_used) egb_late(ctx);   /* (v00.36: S for the stage, if 0xA880 skipped its loop) */
        egl_clear_stale(ctx);   /* (no line: every job before the renderer's first frame) */
        return 0;
    }
    egl_job j;
    const int why = egl_take(ctx, &j);
    if (why) {
        EGL_COUNT(why);
        egt_late(ctx);
        if (bin_used) egb_late(ctx);
        const int stale = egl_clear_stale(ctx);
        egl_diag_decline(ctx, why, stale);
        return 0;
    }
    /* v00.36: lit from the tangent (GOWA_EDGE_GPU_BIN, the renderer's second shader there, and the tangent and normal
     * 0xA880 reads are the arrays the record's job puts out), else from S as before (made now if the loop was skipped) */
    const int bin = bin_used && __atomic_load_n(&s_bin_on, __ATOMIC_RELAXED) &&
                    __atomic_load_n(&g_ld_eg_bin_ready, __ATOMIC_ACQUIRE) &&
                    egl_lsw(ctx->ls, EGL_C + 0x64) == j.a3 && egl_lsw(ctx->ls, EGL_C + 0x68) == j.a4;
    /* edge-gpu3: lit with the transform too if the driver's calls on these arrays were skipped (both 0xF538 calls,
     * the count this stage's), the renderer's third shader there; else they run now (before the tangent goes to id
     * 27 or 0xA880 makes S late) */
    egt_slot* nts = NULL;
    if (__builtin_expect(__atomic_load_n(&s_nt_used, __ATOMIC_RELAXED), 0) && (nts = egt_find(ctx, 0)) != NULL) {
        if (!(bin && __atomic_load_n(&nts->live, __ATOMIC_RELAXED) == 2 && nts->a3 == j.a3 && nts->a4 == j.a4 &&
              nts->n == ctx->gpr[11]._u32[0] && __atomic_load_n(&g_ld_eg_nt_ready, __ATOMIC_ACQUIRE))) {
            egt_run(ctx, nts);
            nts = NULL;
        }
    }
    uint8_t* ls = ctx->ls;
    const uint32_t bytes = EGL_REC_BYTES(j.n0 + j.n1 + j.n2) + (nts ? EGL_NT_BYTES : 0u);
    const uint32_t need = (EGL_HDR + bytes + 63u) & ~63u;
    uint64_t at = 0;
    uint32_t off = 0;
    int got = 0;
    const int ck = edge_hle_check_run ? edge_hle_check_run() : 0;
    if (ck == 2) {   /* EDGE_HLE_CHECK's merged run: the lifted run's piece, its record left as it is */
        if (t_egl_ck.i < t_egl_ck.n) {
            at = t_egl_ck.at[t_egl_ck.i++];
            off = (uint32_t)(at & (EGL_RING_BYTES - 1u));
            got = 1;
        }
    } else {
        for (int tries = 0; tries < 4 && !got; tries++) {
            at = __atomic_fetch_add(&s_ring_head, need, __ATOMIC_RELAXED);
            off = (uint32_t)(at & (EGL_RING_BYTES - 1u));
            got = off + need <= EGL_RING_BYTES;   /* else it would run past the end: that piece is left unused */
        }
        if (ck == 1 && got && t_egl_ck.n < EGL_CK_MAX) t_egl_ck.at[t_egl_ck.n++] = at;
    }
    if (!got) {
        EGL_COUNT(EGN_RING);
        if (nts) egt_run(ctx, nts);
        if (bin_used) egb_late(ctx);
        const int stale = egl_clear_stale(ctx);
        egl_diag_decline(ctx, EGN_RING, stale);
        return 0;
    }
    const uint32_t gen = (uint32_t)(at >> 6) & 0xFFFFFFu;
    if (ck != 2) {
        egl_hdr* h = (egl_hdr*)(s_ring + off);
        __atomic_store_n(&h->gen, 0u, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);   /* (a reader that copies meanwhile sees the change at its second look) */
        egl_fill_rec(ls, &j, (egl_rec*)(s_ring + off + EGL_HDR), bin);
        if (nts) {   /* edge-gpu3: the flag and the transform's block after the lights */
            egl_rec* r = (egl_rec*)(s_ring + off + EGL_HDR);
            r->flags |= EGL_FLAG_NT;
            nts->nt.norm = nts->norm;
            memcpy(s_ring + off + EGL_HDR + EGL_REC_BYTES(j.n0 + j.n1 + j.n2), &nts->nt, EGL_NT_BYTES);
        }
        memcpy(h->pos0, ls + j.a1, 12);
        h->bytes = bytes;
        h->nverts = j.nv;
        __atomic_store_n(&h->gen, 0x80000000u | gen, __ATOMIC_RELEASE);
    }
    if (bin) {
        /* v00.36: id 27 <- the tangent (id 4), every vertex the output piece puts out; the GPU makes S from it */
        memmove(ls + j.a27, ls + j.a4, 16u * j.nv);
        egb_drop(ctx);
        EGB_COUNT(EGB_TAKEN);
        if (nts) {   /* edge-gpu3: done with (the tangent in id 27 and both arrays as the output piece packs them are
                      * untransformed: the third shader transforms them) */
            edge_mesh_lit(ctx, &nts->nt);   /* v01.09 */
            nts->norm = 0;
            __atomic_store_n(&nts->live, 0, __ATOMIC_RELAXED);
            EGT_COUNT(EGT_TAKEN);
        }
    } else {
        if (bin_used) {
            egb_late(ctx);   /* (bin switched off meanwhile, or the arrays moved: S as before) */
            EGB_COUNT(EGB_KEEP);
        }
        /* id 27 <- the binormal the stage would have read, every vertex the output piece puts out */
        memmove(ls + j.a27, ls + j.a8, 16u * j.nv);
    }
    /* the mark, as vertex 0's ids 28-30 */
    uint32_t mk[9];
    egl_mark_make(off >> 4, gen, mk);
    const uint32_t ma[3] = { j.a28, j.a29, j.a30 };
    for (int k = 0; k < 9; k++) egl_put_be32(ls + ma[k / 3] + 4u * (uint32_t)(k % 3), egl_u(egl_mark_float(mk[k])));
    if (__builtin_expect(__atomic_load_n(&s_trim_on, __ATOMIC_RELAXED), 0)) {   /* edge-gpu3: for the packer's trim */
        egk_slot* ks = egk_find(ctx, 1);
        if (ks) {
            for (int k = 0; k < 3; k++) ks->a[k] = ma[k];
            for (int k = 0; k < 9; k++) ks->mk[k] = egl_u(egl_mark_float(mk[k]));
            __atomic_store_n(&ks->live, 1, __ATOMIC_RELAXED);
        }
    }
    egl_pad_indexes(ls);
    EGL_COUNT(EGN_TAKEN);
    return 1;
}

/* The renderer's lookup (g_ld_eg_lookup, on its thread): v0 the job's vertex 0 as it went out (54 bytes, big-endian).
 * The record's GPU part into out (at most cap bytes): its size, or 0 for none (no mark, a stale or overwritten one). */
/* GOWA_EDGE_GPU_DIAG: why the lookup refused, with what it compared (the renderer's line for the draw follows) */
static void egl_diag_refused(const char* why, const unsigned char* v0, uint32_t rec16, uint32_t gen)
{
    char hex[54 * 2 + 1];
    for (int i = 0; i < 54; i++) snprintf(hex + 2 * i, 3, "%02X", v0[i]);
    uint32_t h[9];
    for (int k = 0; k < 9; k++) h[k] = ((uint32_t)v0[36 + 2 * k] << 8) | v0[37 + 2 * k];
    float s[3];
    for (int k = 0; k < 3; k++) s[k] = egl_f(egl_be32(v0 + 24 + 4 * k));
    const uint64_t head = __atomic_load_n(&s_ring_head, __ATOMIC_RELAXED);
    printf("[egpu-diag] refused: %s; the mark's halves %04X %04X %04X %04X %04X %04X %04X %04X %04X", why, h[0], h[1],
           h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
    if (rec16 != ~0u)
        printf(" (record at 0x%07X, generation 0x%06X: written %llu KB ago, the ring is %u MB)", rec16 << 4, gen,
               (unsigned long long)((((head >> 6) - gen) & 0xFFFFFFu) << 6) >> 10, EGL_RING_BYTES >> 20);
    printf("; id 27 of vertex 0 %g %g %g (|v|^2 %g: 1 for a skipped job's binormal)", s[0], s[1], s[2],
           s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (rec16 < (EGL_RING_BYTES >> 4)) {
        const egl_hdr* r = (const egl_hdr*)(s_ring + (rec16 << 4));
        printf("; the record's header: generation 0x%08X, %u bytes, %u vertexes, position %02X%02X%02X%02X %02X%02X%02X%02X "
               "%02X%02X%02X%02X", r->gen, r->bytes, r->nverts, r->pos0[0], r->pos0[1], r->pos0[2], r->pos0[3],
               r->pos0[4], r->pos0[5], r->pos0[6], r->pos0[7], r->pos0[8], r->pos0[9], r->pos0[10], r->pos0[11]);
    }
    printf("; vertex 0: %s\n", hex);
    fflush(stdout);
}
static int edge_gpu_light_lookup(const unsigned char* v0, void* out, unsigned cap)
{
    uint32_t rec16 = 0, gen = 0;
    const char* why = "no whole mark (its first two halves only)";
    if (!v0 || !s_ring) return 0;
    if (__atomic_load_n(&s_mode, __ATOMIC_RELAXED) != 2) {
        why = "GOWA_EDGE_GPU is not 2 (a mark left from before it was switched)";
        goto bad_mark;
    }
    if (!egl_mark_read(v0, &rec16, &gen)) goto bad_mark;
    EGL_COUNT_LD(EGN_LOOKUP);
    {
        const uint32_t off = rec16 << 4;
        why = "the record's place is out of the ring";
        if (rec16 >= (EGL_RING_BYTES >> 4) || off + EGL_HDR > EGL_RING_BYTES) goto bad;
        const egl_hdr* h = (const egl_hdr*)(s_ring + off);
        const uint32_t g0 = __atomic_load_n(&h->gen, __ATOMIC_ACQUIRE);
        why = "another generation there (the record written over, or being written)";
        if (g0 != (0x80000000u | gen)) goto bad;
        const uint32_t bytes = h->bytes;
        why = "the record's size";
        if (bytes < 16u || bytes > cap || off + EGL_HDR + bytes > EGL_RING_BYTES) goto bad;
        why = "vertex 0's position is not the record's (a mark another job left)";
        if (memcmp(h->pos0, v0, 12)) goto bad;
        memcpy(out, s_ring + off + EGL_HDR, bytes);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        why = "written over during the copy";
        if (__atomic_load_n(&h->gen, __ATOMIC_RELAXED) != g0) goto bad;
        return (int)bytes;
    }
bad:
    EGL_COUNT_LD(EGN_LOOKUP_BAD);
    if (g_ld_eg_diag > 0) egl_diag_refused(why, v0, rec16, gen);
    return 0;
bad_mark:
    if (g_ld_eg_diag > 0) egl_diag_refused(why, v0, ~0u, 0);
    return 0;
}

/* ---- mode 1: the stage on the SPU, then the reference beside it ---- */
static spu_context* volatile s_guard[32];   /* contexts inside the check's own call of the stage */
static int egl_guarded(const spu_context* ctx)
{
    for (int i = 0; i < 32; i++)
        if (__atomic_load_n(&s_guard[i], __ATOMIC_ACQUIRE) == ctx) return 1;
    return 0;
}
static int egl_guard(spu_context* ctx)
{
    for (int i = 0; i < 32; i++) {
        spu_context* z = NULL;
        if (__atomic_compare_exchange_n(&s_guard[i], &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return i;
    }
    return -1;
}
static void egl_report_check(void);
static int egl_check(spu_context* ctx)
{
    if (egl_guarded(ctx)) return 0;   /* the check's own call: the stage runs */
    egl_job j;
    if (egl_take(ctx, &j)) return 0;
    const int slot = egl_guard(ctx);
    if (slot < 0) return 0;
    egl_rec r;
    egl_fill_rec(ctx->ls, &j, &r, 0);
    /* edge-gpu3: the transform pass's reference too, from the arrays copied at the normal's call */
    egt_slot* ckt = __atomic_load_n(&s_nt_on, __ATOMIC_RELAXED) ? egt_find(ctx, 0) : NULL;
    if (ckt && !(__atomic_load_n(&ckt->ck_live, __ATOMIC_RELAXED) && ckt->ck_a3 == j.a3 && ckt->ck_a4 == j.a4 &&
                 ckt->ck_n == ctx->gpr[11]._u32[0] && ckt->ck_n <= 4096u))
        ckt = NULL;
    long long tunits[5] = { 0, 0, 0, 0, 0 }, t4[3] = { 0, 0, 0 }, t5[3] = { 0, 0, 0 };
    uint32_t tmaxu = 0, tmax4 = 0, tmax5 = 0;
    /* the stage, as a lifted call of it */
    const uint32_t link = ctx->gpr[0]._u32[0];
    {
        const int32_t si = (int32_t)ctx->image_id;
        ctx->host_depth++;
        jobmod_7868e9b847d1_e6D98_spu_func_000073E0(ctx);
        SPU_CALL_END(ctx, link, si);
    }
    __atomic_store_n(&s_guard[slot], NULL, __ATOMIC_RELEASE);
    /* the vertexes the (culled) index list uses, which the stage lit */
    const uint8_t* ls = ctx->ls;
    const uint32_t ib = egl_lsw(ls, EGL_C + 0x50) & (SPU_LS_SIZE - 2u);
    const uint32_t cnt = ((uint32_t)ls[EGL_C + 0x190] << 8) | ls[EGL_C + 0x191];
    uint64_t seen[4096 / 64];
    memset(seen, 0, sizeof seen);
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr & ~0xE040u);   /* round to nearest, no FTZ / DAZ: the GPU's arithmetic */
    long long units[5] = { 0, 0, 0, 0, 0 }, rel[4] = { 0, 0, 0, 0 }, verts = 0;
    uint32_t maxu = 0, max27 = 0, maxh[3] = { 0, 0, 0 };
    const int ckb = __atomic_load_n(&s_bin_on, __ATOMIC_RELAXED);   /* v00.36: the binormal pass's reference too */
    long long bunits[5] = { 0, 0, 0, 0, 0 };
    uint32_t bmaxu = 0;
    for (uint32_t i = 0; i < cnt && ib + 2u * i + 1u < SPU_LS_SIZE; i++) {
        const uint32_t v = ((uint32_t)ls[ib + 2 * i] << 8) | ls[ib + 2 * i + 1];
        if (v >= j.nv || (seen[v >> 6] >> (v & 63) & 1u)) continue;
        seen[v >> 6] |= 1ull << (v & 63);
        verts++;
        const float V[3] = { egl_lsf(ls, j.a1 + 16 * v), egl_lsf(ls, j.a1 + 16 * v + 4), egl_lsf(ls, j.a1 + 16 * v + 8) };
        const float S[3] = { egl_lsf(ls, j.a8 + 16 * v), egl_lsf(ls, j.a8 + 16 * v + 4), egl_lsf(ls, j.a8 + 16 * v + 8) };
        float o27[3], o28[3], o29[3], o30[3];
        egl_light_vertex(&r, V, S, o27, o28, o29, o30);
        const float* const ref[3] = { o28, o29, o30 };
        const uint32_t arr[3] = { j.a28, j.a29, j.a30 };
        for (int a = 0; a < 3; a++)
            for (int k = 0; k < 3; k++) {
                const float s = egl_f16q(egl_lsf(ls, arr[a] + 16 * v + 4 * k));
                const uint32_t u = egl_units(ref[a][k], s);
                units[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
                if (u > maxu) maxu = u;
                const uint32_t d = egl_u(fabsf(ref[a][k] - s));
                if (d > maxh[a] && d < 0x7F800000u) maxh[a] = d;
            }
        for (int k = 0; k < 3; k++) {
            const float s = egl_lsf(ls, j.a27 + 16 * v + 4 * k), d = fabsf(o27[k] - s);
            const float m = fabsf(s) > 1.0f ? fabsf(s) : 1.0f, e = d / m;
            rel[e < 1e-6f ? 0 : e < 1e-4f ? 1 : e < 1e-2f ? 2 : 3]++;
            if (egl_u(d) > max27 && egl_u(d) < 0x7F800000u) max27 = egl_u(d);
        }
        if (ckt) {   /* edge-gpu3: the transform pass: the untransformed normal through the I16N, the tangent */
            float Nw[4], T[3], St[3], o4[4], o5[3], t27[3], t28[3], t29[3], t30[3];
            for (int k = 0; k < 4; k++) Nw[k] = egl_i16n_read(egl_i16n(egl_f(egl_be32(ckt->ck + 16 * v + 4 * k))));
            for (int k = 0; k < 3; k++) T[k] = egl_f(egl_be32(ckt->ck + EGT_CK_BYTES + 16 * v + 4 * k));
            egl_nt_vertex(&ckt->ck_nt, Nw, T, St, o4, o5);
            egl_light_vertex(&r, V, St, t27, t28, t29, t30);
            const float* const tref[3] = { t28, t29, t30 };
            for (int a = 0; a < 3; a++)
                for (int k = 0; k < 3; k++) {
                    const uint32_t u = egl_units(tref[a][k], egl_f16q(egl_lsf(ls, arr[a] + 16 * v + 4 * k)));
                    tunits[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
                    if (u > tmaxu) tmaxu = u;
                }
            for (int k = 0; k < 4; k++) {
                const int32_t a = egl_i16n(egl_lsf(ls, j.a3 + 16 * v + 4 * k)), b = (int32_t)lrintf(o4[k] * 32767.0f);
                const uint32_t d = (uint32_t)(a > b ? a - b : b - a);
                t4[d == 0 ? 0 : d == 1 ? 1 : 2]++;
                if (d > tmax4) tmax4 = d;
            }
            for (int k = 0; k < 3; k++) {
                const float sc = k == 2 ? 511.0f : 1023.0f;
                const int32_t a = (int32_t)lrintf(egl_nt_cmp_spu(egl_lsf(ls, j.a4 + 16 * v + 4 * k), k) * sc);
                const int32_t b = (int32_t)lrintf(o5[k] * sc);
                const uint32_t d = (uint32_t)(a > b ? a - b : b - a);
                t5[d == 0 ? 0 : d == 1 ? 1 : 2]++;
                if (d > tmax5) tmax5 = d;
            }
        }
        if (ckb) {   /* S as the binormal pass makes it: the normal through the output piece's I16N, the tangent */
            float N[4], T[3], Sb[3], b27[3], b28[3], b29[3], b30[3];
            for (int k = 0; k < 4; k++) N[k] = egl_bin_mid(egl_i16n_read(egl_i16n(egl_lsf(ls, j.a3 + 16 * v + 4 * k))));
            for (int k = 0; k < 3; k++) T[k] = egl_lsf(ls, j.a4 + 16 * v + 4 * k);
            egl_bin_s(N, T, Sb);
            egl_light_vertex(&r, V, Sb, b27, b28, b29, b30);
            const float* const bref[3] = { b28, b29, b30 };
            for (int a = 0; a < 3; a++)
                for (int k = 0; k < 3; k++) {
                    const uint32_t u = egl_units(bref[a][k], egl_f16q(egl_lsf(ls, arr[a] + 16 * v + 4 * k)));
                    bunits[u == 0 ? 0 : u == 1 ? 1 : u < 4 ? 2 : u < 16 ? 3 : 4]++;
                    if (u > bmaxu) bmaxu = u;
                }
        }
    }
    _mm_setcsr(csr);
    if (ckt) {
        __atomic_store_n(&ckt->ck_live, 0, __ATOMIC_RELAXED);
        for (int k = 0; k < 5; k++) if (tunits[k]) __atomic_add_fetch(&s_ckt.units[k], tunits[k], __ATOMIC_RELAXED);
        for (int k = 0; k < 3; k++) {
            if (t4[k]) __atomic_add_fetch(&s_ckt.n4[k], t4[k], __ATOMIC_RELAXED);
            if (t5[k]) __atomic_add_fetch(&s_ckt.n5[k], t5[k], __ATOMIC_RELAXED);
        }
        egl_atomic_max(&s_ckt.max_units, tmaxu);
        egl_atomic_max(&s_ckt.max4, tmax4);
        egl_atomic_max(&s_ckt.max5, tmax5);
        __atomic_add_fetch(&s_ckt.jobs, 1, __ATOMIC_RELAXED);
    }
    if (ckb) {
        for (int k = 0; k < 5; k++) if (bunits[k]) __atomic_add_fetch(&s_ckb.units[k], bunits[k], __ATOMIC_RELAXED);
        egl_atomic_max(&s_ckb.max_units, bmaxu);
        __atomic_add_fetch(&s_ckb.jobs, 1, __ATOMIC_RELAXED);
    }
    for (int k = 0; k < 5; k++) if (units[k]) __atomic_add_fetch(&s_ck.units[k], units[k], __ATOMIC_RELAXED);
    for (int k = 0; k < 4; k++) if (rel[k]) __atomic_add_fetch(&s_ck.rel27[k], rel[k], __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_ck.verts, verts, __ATOMIC_RELAXED);
    egl_atomic_max(&s_ck.max_units, maxu);
    egl_atomic_max(&s_ck.max27_bits, max27);
    for (int a = 0; a < 3; a++) egl_atomic_max(&s_ck.maxh_bits[a], maxh[a]);
    const long long nj = __atomic_add_fetch(&s_ck.jobs, 1, __ATOMIC_RELAXED);
    if ((nj & 8191) == 0) egl_report_check();
    return 1;
}

static int egl_check_text(char* out, size_t size)
{
    const double n = (double)(s_ck.units[0] + s_ck.units[1] + s_ck.units[2] + s_ck.units[3] + s_ck.units[4]);
    const double m = (double)(s_ck.rel27[0] + s_ck.rel27[1] + s_ck.rel27[2] + s_ck.rel27[3]);
    if (!s_ck.jobs || n <= 0.0 || m <= 0.0) return snprintf(out, size, "[egpu] check: no job compared yet\n");
    const double nt = (double)(s_ckt.units[0] + s_ckt.units[1] + s_ckt.units[2] + s_ckt.units[3] + s_ckt.units[4]);
    if (nt > 0.0) {   /* edge-gpu3 */
        const double a = (double)(s_ckt.n4[0] + s_ckt.n4[1] + s_ckt.n4[2]), c = (double)(s_ckt.n5[0] + s_ckt.n5[1] + s_ckt.n5[2]);
        const int w = snprintf(out, size,
            "[egpu] check, the transform pass's reference (the untransformed normal's I16N and tangent, transformed and "
            "normalized, S, the lighting) against the SPU: %lld jobs; ids 28-30 as F16: %.2f%% the same, %.2f%% 1 unit, "
            "%.2f%% 2-3, %.3f%% 4-15, %.3f%% 16+ (at most %u units); slot 4 (I16N) %.2f%% the same, %.2f%% 1 unit, %.3f%% "
            "more (at most %u); slot 5 (X11Y11Z10) %.3f%% the same, %.3f%% 1 unit, %.4f%% more (at most %u)\n", s_ckt.jobs,
            100.0 * s_ckt.units[0] / nt, 100.0 * s_ckt.units[1] / nt, 100.0 * s_ckt.units[2] / nt,
            100.0 * s_ckt.units[3] / nt, 100.0 * s_ckt.units[4] / nt, s_ckt.max_units, 100.0 * s_ckt.n4[0] / (a ? a : 1),
            100.0 * s_ckt.n4[1] / (a ? a : 1), 100.0 * s_ckt.n4[2] / (a ? a : 1), s_ckt.max4, 100.0 * s_ckt.n5[0] / (c ? c : 1),
            100.0 * s_ckt.n5[1] / (c ? c : 1), 100.0 * s_ckt.n5[2] / (c ? c : 1), s_ckt.max5);
        if (w > 0 && (size_t)w < size) { out += w; size -= (size_t)w; }
    }
    const double nb = (double)(s_ckb.units[0] + s_ckb.units[1] + s_ckb.units[2] + s_ckb.units[3] + s_ckb.units[4]);
    if (nb > 0.0) {   /* v00.36 */
        const int w = snprintf(out, size,
            "[egpu] check, the binormal pass's reference (S from the normal's I16N and the tangent) against the SPU: "
            "%lld jobs; ids 28-30 as F16: %.2f%% the same, %.2f%% 1 unit, %.2f%% 2-3, %.3f%% 4-15, %.3f%% 16+ (at most %u "
            "units)\n", s_ckb.jobs, 100.0 * s_ckb.units[0] / nb, 100.0 * s_ckb.units[1] / nb, 100.0 * s_ckb.units[2] / nb,
            100.0 * s_ckb.units[3] / nb, 100.0 * s_ckb.units[4] / nb, s_ckb.max_units);
        if (w > 0 && (size_t)w < size) { out += w; size -= (size_t)w; }
    }
    return snprintf(out, size,
        "[egpu] check, the GPU pass's C reference against the SPU: %lld jobs, %lld vertexes; ids 28-30 as F16: %.2f%% "
        "the same, %.2f%% 1 unit, %.2f%% 2-3, %.3f%% 4-15, %.3f%% 16+ (at most %u units); largest |d| %.4g %.4g %.4g; "
        "id 27 relative error: %.2f%% < 1e-6, %.2f%% < 1e-4, %.3f%% < 1e-2, %.3f%% more (largest |d| %.4g)\n",
        s_ck.jobs, s_ck.verts, 100.0 * s_ck.units[0] / n, 100.0 * s_ck.units[1] / n, 100.0 * s_ck.units[2] / n,
        100.0 * s_ck.units[3] / n, 100.0 * s_ck.units[4] / n, s_ck.max_units, egl_f(s_ck.maxh_bits[0]),
        egl_f(s_ck.maxh_bits[1]), egl_f(s_ck.maxh_bits[2]), 100.0 * s_ck.rel27[0] / m, 100.0 * s_ck.rel27[1] / m,
        100.0 * s_ck.rel27[2] / m, 100.0 * s_ck.rel27[3] / m, egl_f(s_ck.max27_bits));
}
static void egl_report_check(void)
{
    char b[2560];
    egl_check_text(b, sizeof b);
    fputs(b, stdout);
    fflush(stdout);
}

/* ---- the hook (tools/edge_hooks.py: 0x73E0's entry, kind "entrada") ---- */
int edge_gpu_light_73e0(spu_context* ctx)
{
    const int mode = egl_mode();
    edge_mesh_lit(ctx, NULL);   /* v01.09: a mesh to be kept is one the pass takes with its transform (egl_skip says so below), or one that never comes here */
    if (__builtin_expect(__atomic_load_n(&s_trim_on, __ATOMIC_RELAXED), 0)) {   /* edge-gpu3: a note lives one job */
        egk_slot* ks = egk_find(ctx, 0);
        if (ks) __atomic_store_n(&ks->live, 0, __ATOMIC_RELAXED);
    }
    if (__builtin_expect(mode == 0, 1)) {
        egt_late(ctx);   /* (edge-gpu3; switched live) */
        if (__builtin_expect(__atomic_load_n(&s_bin_used, __ATOMIC_RELAXED), 0)) egb_late(ctx);   /* (switched live) */
        return 0;
    }
    if (mode == 2) return egl_skip(ctx);
    egt_late(ctx);
    if (__atomic_load_n(&s_bin_used, __ATOMIC_RELAXED)) egb_late(ctx);
    return egl_check(ctx);
}

/* ---- v00.36: the hook at 0xA880's loop (tools/edge_hooks.py: "A880/GPU", kind "multi" after loc_0000A928) ----
 * There (0xA880 after its accessors): r80 the context, r83 the count (its r4), r82 the normal's array (c + 0x64), r81
 * the tangent's (c + 0x68), r53 the eighth array; the stage driver's r86 (the flags), r87 (attribute 20's array) and
 * r92 (the light set) are still its own, the registers 0x73E0 gets as r13, r8 and r12. 1: skip the loop. */
static int egb_set_ok(const uint8_t* ls, uint32_t s)
{
    if ((s & 15u) || (uint64_t)s + 0x20u > SPU_LS_SIZE) return 0;
    const uint64_t n0 = egl_lsw(ls, s + 0x10), n1 = egl_lsw(ls, s + 0x14), n2 = egl_lsw(ls, s + 0x18);
    const uint64_t nl = n0 + n1 + n2;
    if (nl > EGL_MAX_LIGHTS || n0 + n1 > EGL_MAX_N01) return 0;
    for (int k = 0; k < 3; k++)
        if ((uint64_t)s + egl_lsw(ls, s + 4u * (uint32_t)k) + 16ull * nl > SPU_LS_SIZE) return 0;
    return 1;
}
static int egb_a928(spu_context* ctx);
int edge_gpu_bin_a928(spu_context* ctx)
{
    const int k = egb_a928(ctx);
    if (!k) egt_late(ctx);   /* edge-gpu3: the loop runs and reads the normal and the tangent: transformed first */
    return k;
}
static int egb_a928(spu_context* ctx)
{
    if (__builtin_expect(!__atomic_load_n(&s_bin_on, __ATOMIC_RELAXED), 1)) return 0;
    egb_slot* s = egb_find(ctx, 1);
    if (!s || __atomic_load_n(&s->live, __ATOMIC_RELAXED) == 2) return 0;   /* (egb_late's own call: the loop runs) */
    if (egl_mode() != 2 || !__atomic_load_n(&g_ld_eg_ready, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&g_ld_eg_bin_ready, __ATOMIC_ACQUIRE) || !s_ring) {
        __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
        EGB_COUNT(EGB_NOTREADY);
        return 0;
    }
    static const uint8_t k_ids3[8] = { 1, 3, 4, 0, 0, 0, 0, 0 };
    const uint8_t* ls = ctx->ls;
    const uint32_t c = ctx->gpr[80]._u32[0], n = ctx->gpr[83]._u32[0];
    const uint32_t a3 = ctx->gpr[82]._u32[0], a4 = ctx->gpr[81]._u32[0], a8 = ctx->gpr[53]._u32[0];
    const uint64_t span = 16ull * ((n + 7u) & ~7u);
    if (c != EGL_C || !n || n > 4096u || (ls[c] & 15u) != 7u || memcmp(ls + c + 0x160, k_ids3, 8) ||
        a8 != egl_lsw(ls, c + 0x2C) || a3 != egl_lsw(ls, c + 0x64) || a4 != egl_lsw(ls, c + 0x68) ||
        ((a3 | a4 | a8) & 15u) || !a3 || !a4 || !a8 || a8 == a3 || a8 == a4 || a3 + span > SPU_LS_SIZE ||
        a4 + span > SPU_LS_SIZE || a8 + span > SPU_LS_SIZE || ctx->gpr[87]._u32[0] != 0 ||
        (ctx->gpr[86]._u32[0] & 0x10800u) || !egb_set_ok(ls, ctx->gpr[92]._u32[0])) {
        __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);   /* (an earlier job's note is no longer of use) */
        EGB_COUNT(EGB_JOB);
        return 0;
    }
    s->a3 = a3; s->a4 = a4; s->a8 = a8; s->n = n;
    s->ib = egl_lsw(ls, EGL_C + 0x50);
    s->nidx = ((uint32_t)ls[EGL_C + 0x190] << 8) | ls[EGL_C + 0x191];
    __atomic_store_n(&s->live, 1, __ATOMIC_RELAXED);
    EGB_COUNT(EGB_SKIP);
    return 1;
}

/* ---- edge-gpu3: the hooks at 0xF538's and 0xBBC8's entries (tools/edge_hooks.py: "F538/NT", "BBC8/NT", kind
 * "entrada", ahead of the natives' hooks there), at the output stage's (9080/NT) and the stage driver's (51D0/NT) ----
 * At 0xF538's entry from 0x5A14 (r0 0x5A18; the driver's normal, in place, by its normal matrix at r6): a job the pass
 * will light from the tangent (what 0xA880's skip and 0x73E0's take will test that can be seen here: mode 2, the
 * renderer's three passes ready, the context, its lit layout with the attribute list still 1 3 4, no stream at c + 0x60
 * (0x5A80's third transform), the driver's flags (r86), the normal and tangent at c + 0x64 / 0x68 being ids 3 and 4's
 * arrays, the count) skips it; then the tangent's call (r0 0x5A50) and the two normalizations (r0 0x5A68, 0x5A78) on
 * the same arrays. 1: skipped (SPU_RET). */
static int egt_job_ok(const spu_context* ctx, uint32_t* a3o, uint32_t* a4o)
{
    static const uint8_t k_ids3[8] = { 1, 3, 4, 0, 0, 0, 0, 0 };
    const uint8_t* ls = ctx->ls;
    const uint32_t c = ctx->gpr[81]._u32[0], n = ctx->gpr[3]._u32[0], mat = ctx->gpr[6]._u32[0];
    if (c != EGL_C || !n || n > 4096u || (ls[c] & 15u) != 7u || memcmp(ls + c + 0x160, k_ids3, 8) ||
        egl_lsw(ls, c + 0x60) != 0 || (ctx->gpr[86]._u32[0] & 0x10800u) || ctx->gpr[89]._u32[0] != n)
        return 0;
    const uint32_t a3 = egl_lsw(ls, c + 0x64), a4 = egl_lsw(ls, c + 0x68);
    const uint64_t span = 16ull * ((n + 7u) & ~7u);
    if (ctx->gpr[4]._u32[0] != a3 || ctx->gpr[5]._u32[0] != a3 || a3 != egl_lsw(ls, c + 0x14) ||
        a4 != egl_lsw(ls, c + 0x18) || !a3 || !a4 || ((a3 | a4 | mat) & 15u) || a3 + span > SPU_LS_SIZE ||
        a4 + span > SPU_LS_SIZE || (uint64_t)mat + 64u > SPU_LS_SIZE ||
        (a3 < a4 ? a3 + span > a4 : a4 + span > a3) ||
        (mat < a3 ? mat + 64u > a3 : a3 + span > mat) || (mat < a4 ? mat + 64u > a4 : a4 + span > mat))
        return 0;
    *a3o = a3; *a4o = a4;
    return 1;
}
int edge_gpu_nt_f538(spu_context* ctx)
{
    if (__builtin_expect(!__atomic_load_n(&s_nt_used, __ATOMIC_RELAXED), 1)) return 0;
    const uint32_t link = ctx->gpr[0]._u32[0] & SPU_LS_MASK;
    if (link != EGT_LINK_N && link != EGT_LINK_T) return 0;
    egt_slot* s = egt_find(ctx, link == EGT_LINK_N);
    if (!s) return 0;
    const uint32_t live = __atomic_load_n(&s->live, __ATOMIC_RELAXED);
    if (live == 3) return 0;   /* (egt_run's own call) */
    if (link == EGT_LINK_T) {
        if (live != 1) return 0;
        if (ctx->gpr[3]._u32[0] != s->n || ctx->gpr[4]._u32[0] != s->a4 || ctx->gpr[5]._u32[0] != s->a4 ||
            ctx->gpr[6]._u32[0] != s->mat || memcmp(ctx->ls + s->mat, s->m, 64)) {
            EGT_COUNT(EGT_ODD);   /* (not the tangent's call expected: the normal's transform now, this one runs) */
            egt_run(ctx, s);
            return 0;
        }
        const int k_reg[6] = { 0, 1, 3, 4, 5, 6 };
        for (int i = 0; i < 6; i++) s->fa[1][i] = ctx->gpr[k_reg[i]];
        __atomic_store_n(&s->live, 2, __ATOMIC_RELAXED);
        return 1;
    }
    if (live) { EGT_COUNT(EGT_ODD); egt_run(ctx, s); }   /* (a second transform in one job: the first one's calls now) */
    if (!__atomic_load_n(&s_nt_on, __ATOMIC_RELAXED)) return 0;
    const int md = egl_mode();
    if (md == 1) { egt_check_note(ctx, s); return 0; }   /* the check: nothing skipped */
    if (md != 2 || !s_ring || !__atomic_load_n(&s_bin_on, __ATOMIC_RELAXED) ||
        !__atomic_load_n(&g_ld_eg_ready, __ATOMIC_ACQUIRE) || !__atomic_load_n(&g_ld_eg_bin_ready, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&g_ld_eg_nt_ready, __ATOMIC_ACQUIRE)) {
        EGT_COUNT(EGT_NOTREADY);
        return 0;
    }
    uint32_t a3, a4;
    if (!egt_job_ok(ctx, &a3, &a4)) { EGT_COUNT(EGT_JOB); return 0; }
    s->a3 = a3; s->a4 = a4; s->n = ctx->gpr[3]._u32[0]; s->mat = ctx->gpr[6]._u32[0]; s->norm = 0;
    const int k_reg[6] = { 0, 1, 3, 4, 5, 6 };
    for (int i = 0; i < 6; i++) s->fa[0][i] = ctx->gpr[k_reg[i]];
    memcpy(s->m, ctx->ls + s->mat, 64);
    egt_diagonals(ctx, s->mat, &s->nt);
    __atomic_store_n(&s->live, 1, __ATOMIC_RELAXED);
    EGT_COUNT(EGT_SKIP);
    return 1;
}
int edge_gpu_nt_bbc8(spu_context* ctx)
{
    if (__builtin_expect(!__atomic_load_n(&s_nt_used, __ATOMIC_RELAXED), 1)) return 0;
    const uint32_t link = ctx->gpr[0]._u32[0] & SPU_LS_MASK;
    if (link != EGT_LINK_BN && link != EGT_LINK_BT) return 0;
    egt_slot* s = egt_find(ctx, 0);
    if (!s || __atomic_load_n(&s->live, __ATOMIC_RELAXED) != 2) return 0;
    const int t = link == EGT_LINK_BT;
    if (ctx->gpr[3]._u32[0] != (t ? s->a4 : s->a3) || ctx->gpr[4]._u32[0] != s->n ||
        (s->norm & (t ? EGL_NT_NORM_T : EGL_NT_NORM_N)) || (!t && (s->norm & EGL_NT_NORM_T))) {
        EGT_COUNT(EGT_ODD);   /* (not the call expected: the skipped ones now, this one runs) */
        egt_run(ctx, s);
        return 0;
    }
    const int k_reg[4] = { 0, 1, 3, 4 };
    for (int i = 0; i < 4; i++) s->ba[t][i] = ctx->gpr[k_reg[i]];
    s->norm |= t ? EGL_NT_NORM_T : EGL_NT_NORM_N;
    return 1;
}
/* the output stage's entry: a job whose calls were skipped and that no later hook took or ran (never at 0xA880 or
 * 0x73E0: culled whole, say) gets them now, before the output piece packs the arrays. 0: the stage runs. */
int edge_gpu_nt_9080(spu_context* ctx)
{
    egt_late(ctx);
    return 0;
}
/* the stage driver's entry: a note still live is a job's that never reached its output stage (its arrays never went
 * out): dropped, so a new job never runs another's calls (never expected: 0x9080 follows 0x51D0 in every job). 0. */
int edge_gpu_nt_51d0(spu_context* ctx)
{
    if (__builtin_expect(!__atomic_load_n(&s_nt_used, __ATOMIC_RELAXED), 1)) return 0;
    egt_slot* s = egt_find(ctx, 0);
    if (s && __atomic_load_n(&s->live, __ATOMIC_RELAXED)) {
        s->norm = 0;
        __atomic_store_n(&s->live, 0, __ATOMIC_RELAXED);
        EGT_COUNT(EGT_ODD);
    }
    return 0;
}

/* ---- v01.09, GOWA_EDGE_MESH (edge_mesh.c): the record of a job whose mesh is kept ----
 * What the kept vertexes need: they are a job's that this pass took with the transform (EGL_FLAG_BIN and _NT). */
int edge_gpu_light_nt_ready(void)
{
    return egl_mode() == 2 && s_ring && __atomic_load_n(&s_bin_on, __ATOMIC_RELAXED) && __atomic_load_n(&s_nt_on, __ATOMIC_RELAXED) && __atomic_load_n(&g_ld_eg_ready, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&g_ld_eg_bin_ready, __ATOMIC_ACQUIRE) && __atomic_load_n(&g_ld_eg_nt_ready, __ATOMIC_ACQUIRE);
}
/* The record egl_skip would have written for it; a light set it would have refused (never seen): no lights. On the SPU thread (egl_fill_rec). 0: no room */
int edge_gpu_light_rec(spu_context* ctx, uint32_t set, uint32_t flags, float inten, const void* nt, const uint8_t* pos0, uint32_t n, uint32_t* rec16, uint32_t* gen)
{
    const uint8_t* const ls = ctx->ls;
    egl_job j;
    memset(&j, 0, sizeof j);
    j.flags = flags; j.set = set;
    for (int k = 0; k < 4; k++) j.inten[k] = inten;
    if (egb_set_ok(ls, set)) {
        j.o0 = egl_lsw(ls, set); j.o1 = egl_lsw(ls, set + 4); j.o2 = egl_lsw(ls, set + 8);
        j.n0 = egl_lsw(ls, set + 0x10); j.n1 = egl_lsw(ls, set + 0x14); j.n2 = egl_lsw(ls, set + 0x18);
    } else EGL_COUNT(EGN_LIGHTS);
    const uint32_t lb = EGL_REC_BYTES(j.n0 + j.n1 + j.n2), bytes = lb + EGL_NT_BYTES, need = (EGL_HDR + bytes + 63u) & ~63u;
    for (int tries = 0; tries < 4; tries++) {
        const uint64_t at = __atomic_fetch_add(&s_ring_head, need, __ATOMIC_RELAXED);
        const uint32_t off = (uint32_t)(at & (EGL_RING_BYTES - 1u)), g = (uint32_t)(at >> 6) & 0xFFFFFFu;
        if (off + need > EGL_RING_BYTES) continue;
        egl_hdr* const h = (egl_hdr*)(s_ring + off); egl_rec* const r = (egl_rec*)(s_ring + off + EGL_HDR);
        __atomic_store_n(&h->gen, 0u, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        egl_fill_rec(ls, &j, r, 1);
        r->flags |= EGL_FLAG_NT;
        memcpy(s_ring + off + EGL_HDR + lb, nt, EGL_NT_BYTES);
        memcpy(h->pos0, pos0, 12);
        h->bytes = bytes;
        h->nverts = (n + 7u) & ~7u;
        __atomic_store_n(&h->gen, 0x80000000u | g, __ATOMIC_RELEASE);
        EGL_COUNT(EGN_TAKEN);
        *rec16 = off >> 4; *gen = 0x80000000u | g;
        return 1;
    }
    EGL_COUNT(EGN_RING);
    return 0;
}
/* The renderer's lookup for such a draw: its instance (ps3emu/ld_mesh.h) says which record, not a mark in the vertexes. */
static int edge_gpu_light_lookup_at(uint32_t rec16, uint32_t gen, void* out, unsigned cap)
{
    const uint32_t off = rec16 << 4;
    if (!s_ring || rec16 >= (EGL_RING_BYTES >> 4) || off + EGL_HDR > EGL_RING_BYTES) return 0;
    EGL_COUNT_LD(EGN_LOOKUP);
    const egl_hdr* const h = (const egl_hdr*)(s_ring + off);
    const uint32_t bytes = h->bytes;
    if (__atomic_load_n(&h->gen, __ATOMIC_ACQUIRE) != gen || bytes < 16u || bytes > cap || off + EGL_HDR + bytes > EGL_RING_BYTES) { EGL_COUNT_LD(EGN_LOOKUP_BAD); return 0; }
    memcpy(out, s_ring + off + EGL_HDR, bytes);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&h->gen, __ATOMIC_RELAXED) != gen) { EGL_COUNT_LD(EGN_LOOKUP_BAD); return 0; }
    return (int)bytes;
}

/* ---- the lab's "egpu" ----
 *   egpu              the counts (the SPU side's and the renderer's)
 *   egpu 0 | 1 | 2    the mode, live
 *   egpu reset        the counts and the check's figures to zero
 *   egpu diag [n]     [egpu-diag] lines for the next n (20; 0 off) refused draws and jobs not taken
 *   egpu bin 0 | 1    v00.36: GOWA_EDGE_GPU_BIN live (the binormal stage on the GPU too)
 *   egpu nt 0 | 1     edge-gpu3: GOWA_EDGE_GPU_NT live (the normal/tangent transform on the GPU too)
 *   egpu trim 0 | 1   edge-gpu3: GOWA_EDGE_GPU_TRIM live (the packer's F16 trim for the jobs taken) */
void edge_gpu_light_lab(const char* arg, char* out, size_t size)
{
    size_t o = 0;
#define EGL_OUT(...) do { if (o < size) { const int w_ = snprintf(out + o, size - o, __VA_ARGS__); if (w_ > 0) o += (size_t)w_; } } while (0)
    out[0] = 0;
    if (!arg) arg = "";
    (void)egl_mode();
    if (arg[0] >= '0' && arg[0] <= '2' && (arg[1] == 0 || arg[1] == ' ' || arg[1] == '\n')) {
        egl_set_mode(arg[0] - '0');
        printf("[egpu] lab: GOWA_EDGE_GPU=%d\n", s_mode);
        fflush(stdout);
    } else if (!strncmp(arg, "bin", 3)) {   /* v00.36: egpu bin 0|1 */
        if (arg[3] == ' ' && (arg[4] == '0' || arg[4] == '1')) {
            egb_set(arg[4] - '0');
            printf("[egpu] lab: GOWA_EDGE_GPU_BIN=%d\n", s_bin_on);
            fflush(stdout);
        }
    } else if (!strncmp(arg, "trim", 4)) {   /* edge-gpu3: egpu trim 0|1 */
        if (arg[4] == ' ' && (arg[5] == '0' || arg[5] == '1')) {
            __atomic_store_n(&s_trim_on, arg[5] - '0', __ATOMIC_RELEASE);
            printf("[egpu] lab: GOWA_EDGE_GPU_TRIM=%d\n", s_trim_on);
            fflush(stdout);
        }
    } else if (!strncmp(arg, "nt", 2)) {   /* edge-gpu3: egpu nt 0|1 */
        if (arg[2] == ' ' && (arg[3] == '0' || arg[3] == '1')) {
            egt_set(arg[3] - '0');
            printf("[egpu] lab: GOWA_EDGE_GPU_NT=%d\n", s_nt_on);
            fflush(stdout);
        }
    } else if (!strncmp(arg, "reset", 5)) {
        for (unsigned r = 0; r < EGL_ROWS; r++) memset((void*)&s_cnt[r], 0, sizeof s_cnt[r]);
        memset((void*)&s_ck, 0, sizeof s_ck);
        memset((void*)&s_ckb, 0, sizeof s_ckb);
        memset((void*)&s_ckt, 0, sizeof s_ckt);
        s_stale[0] = s_stale[1] = 0;
        s_max_lights = s_max_n01 = 0;
    } else if (!strncmp(arg, "diag", 4)) {
        int n = 20;
        if (arg[4] == ' ') n = atoi(arg + 5);
        if (n < 0) n = 0;
        egl_diag_arm(n);
        printf("[egpu] lab: [egpu-diag] lines for the next %d refused draws and jobs not taken\n", n);
        fflush(stdout);
    }
    EGL_OUT("egpu: GOWA_EDGE_GPU=%d (0 off, 1 check, 2 on); renderer %s; record ring %u MB, %llu MB written\n",
            s_mode, g_ld_eg_ready ? "ready" : g_ld_eg_want ? "asked, not ready" : "not asked", EGL_RING_BYTES >> 20,
            (unsigned long long)(s_ring_head >> 20));
    EGL_OUT("  SPU: %lld stages skipped; run on the SPU instead:", EGL_SUM(n, EGN_TAKEN));
    for (int i = EGN_NOTREADY; i <= EGN_RING; i++) EGL_OUT(" %s %lld,", k_egn_name[i], EGL_SUM(n, i));
    EGL_OUT(" lookups %lld (%lld refused)\n", EGL_SUM(n, EGN_LOOKUP), EGL_SUM(n, EGN_LOOKUP_BAD));
    EGL_OUT("  stale marks zeroed in jobs not taken: %lld (%lld at an unused vertex 0: the draws v00.30 refused); most "
            "lights in a job not taken for them: %u, directional and spot %u (the pass takes %u, %u of those); "
            "diagnostic: %d lines left for jobs not taken\n", s_stale[0] + s_stale[1], s_stale[1], s_max_lights,
            s_max_n01, EGL_MAX_LIGHTS, EGL_MAX_N01, s_diag_decl);
    if (s_bin_used || s_bin_on) {   /* v00.36 */
        EGL_OUT("  binormal on the GPU: GOWA_EDGE_GPU_BIN=%d (egpu bin 0|1), the renderer's shader %s;", s_bin_on,
                g_ld_eg_bin_ready ? "ready" : g_ld_eg_bin_want ? "asked, not ready" : "not asked");
        for (int i = 0; i < EGB_N; i++) EGL_OUT(" %s %lld%s", k_egb_name[i], EGL_SUM(nb, i), i + 1 < EGB_N ? "," : "\n");
    }
    if (s_trim_on || EGL_SUM(nk, EGK_TRIM) || EGL_SUM(nk, EGK_NONE))   /* edge-gpu3 */
        EGL_OUT("  packer's F16 trim: GOWA_EDGE_GPU_TRIM=%d (egpu trim 0|1); %s %lld, %s %lld\n", s_trim_on, k_egk_name[0],
                EGL_SUM(nk, EGK_TRIM), k_egk_name[1], EGL_SUM(nk, EGK_NONE));
    if (s_nt_used || s_nt_on) {   /* edge-gpu3 */
        EGL_OUT("  normal/tangent transform on the GPU: GOWA_EDGE_GPU_NT=%d (egpu nt 0|1), the renderer's shader %s;",
                s_nt_on, g_ld_eg_nt_ready ? "ready" : g_ld_eg_nt_want ? "asked, not ready" : "not asked");
        for (int i = 0; i < EGT_N; i++) EGL_OUT(" %s %lld%s", k_egt_name[i], EGL_SUM(nt, i), i + 1 < EGT_N ? "," : "\n");
    }
    if (o < size) { egl_check_text(out + o, size - o); o += strlen(out + o); }
    if (o < size) { rsx_eg_report(out + o, size - o); o += strlen(out + o); }
#undef EGL_OUT
}
