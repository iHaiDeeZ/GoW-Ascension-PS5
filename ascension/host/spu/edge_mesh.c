/* v01.09, GOWA_EDGE_MESH: EDGE's finished meshes, kept for the frames after.
 *
 * Most of what a frame's geometry jobs make is what they made the frame before: the walls, the floor and the buildings do not move, so the same
 * mesh with the same matrix gives the same vertexes, bit for bit. (Chapter 22's opening: 59% of the jobs' time.) What does change is which
 * triangles the job leaves out (those that face away or lie outside the picture: the camera moved), and its lights. The RSX, and our GPU, leave
 * out the same triangles by themselves, and the lights are the compute pass's (edge_gpu_light.c).
 *
 * So a mesh seen in two frames in a row is copied as its job sends it out: the packed vertexes and the index list before the culling, into a
 * window of memory of our own that the RSX sees too (ps3emu/ld_mesh.h). A job that finds its mesh there puts those addresses into its draw
 * commands and skips the unpacking, the transform, the culling, the packing, the ring's allocation and both transfers.
 *
 * The key: where the job's inputs are and how long they are (the list of its transfers), its matrix, flags and layout. What the inputs say is
 * compared too, with a hash of all their bytes, at every use. The window is a log: a block that lies less than EM_ZONE before the end being
 * written is not used any more, so nothing the renderer still reads is written over (at most EM_BUDGET bytes are written in 1/60 s).
 *
 * Not kept: skinned meshes, those the SPU lights, and jobs with an attribute 0x1F.
 *
 * GOWA_EDGE_MOVE (default on with it; 0: off): meshes that move. Rocks and bodies that rock on the back of a giant have another matrix in every
 * frame; the rest of their job is as constant as a wall's. When the job's key is new, it is looked for without its matrix: known from the frame
 * before, the mesh is copied with its positions as they are before the matrix. From then on the job only places those (em_place: 0xF538's very
 * operations, toward zero, so that a pass whose job did it all gives the same bits) and writes them straight into the renderer's memory
 * (ps3emu/ld_mesh.h, g_ld_mv); a lit one's normals and tangents get theirs in the GPU's pass, from the matrix made here. Because nothing says
 * that the matrix is all a job's vertexes depend on, such a copy is PROVEN first: the next job with it does all its work and what it sends out is
 * compared with what the copy would have given; one difference and the mesh is left alone. (A job that turns its normals itself is left alone at
 * once: while the mesh only slides they stay the same.)
 *
 * GOWA_EDGE_MESH=0: off. =2: a job whose mesh is here does all its work and what it sends out is compared ("[mesh] ... DIFFERENT").
 * (Live: the lab's "mesh 0|1|2".) GOWA_EDGE_MESH_STATS=1: a line every 5 s. */
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "edge_gowa/gpu_light_ref.h"
#include "edge_gowa/edge_mesh.h"
#include "ps3emu/ld_mesh.h"
#include "spu_lazy.h"

extern uint8_t* vm_base;
extern uint32_t gcm_map_extra(uint32_t ea, uint32_t size) __attribute__((weak));
extern int edge_mesh_commit(uint32_t ea, uint32_t size) __attribute__((weak));   /* vm.h's vm_commit (edge6.c) */

extern ld_mesh_inst g_ld_mesh_inst[LD_MESH_INSTS];   /* the renderer's (rsx_mesh.h) */
extern volatile int g_ld_mesh_up;                    /* the window is there: the renderer looks for meshes in its draws */

#define EM_SETS   8192u
#define EM_WAYS   4u
#define EM_ZONE   (64u << 20)
#define EM_BUDGET (6u << 20)
#define EM_IDX    16384u                         /* the most indexes, vertex bytes of a job */
#define EM_VTX    65536u
#define EM_MVBUD  (24u << 20)                    /* placed positions in 1/60 s */
#define EM_MV     4096u                          /* the most vertexes of a mesh that moves */
enum { EM_NONE, EM_SEEN, EM_LIVE, EM_NEVER, EM_PROOF };
typedef struct {
    uint64_t k0, k1, pos, ch[8];
    uint32_t state, last, since, uses;                 /* times: em_now() */
    uint32_t ni, n, vat, vbytes, lit, mat;
    uint8_t pos0[12];
    egl_nt nt;
} em_entry;
static em_entry* s_e;
static volatile uint8_t s_lock[EM_SETS];
static volatile int s_on = -1, s_stats, s_lazy;
volatile int g_edge_move;             /* GOWA_EDGE_MOVE; the lab's "sw move 0|1|2" (2, a test: every mesh is looked for without its matrix, so that a still scene shows them) */
volatile int g_edge_hole_fetch = 1;   /* GOWA_EDGE_HOLE (edge_rgn.h) */
static __attribute__((aligned(64))) volatile uint64_t s_head;        /* bytes ever written to the log */
static __attribute__((aligned(64))) volatile uint32_t s_inst;
static __attribute__((aligned(64))) volatile uint64_t s_spent;       /* the 1/60 s it is of (upper half), the bytes copied in it */
static __attribute__((aligned(64))) volatile uint64_t s_mvspent;     /* the same for placed positions */

enum { EMC_HIT, EMC_HITLIT, EMC_NEW, EMC_AGAIN, EMC_COPY, EMC_OTHER, EMC_CHANGED, EMC_OLD, EMC_BUDGET, EMC_NEVER, EMC_NOTLIT, EMC_FULL, EMC_BYTES, EMC_TRI, EMC_CHK, EMC_BAD, EMC_SKIN, EMC_LIST, EMC_LEFT, EMC_LATE, EMC_MOVED, EMC_MCOPY, EMC_PROVEN, EMC_NOTSO, EMC_MROOM, EMC_RANGE, EMC_N };
static const char* const k_emc[EMC_N] = { "hits", "of them lit", "new", "seen again too soon or late", "copied", "not for this", "inputs changed", "too old in the log",
                                          "over the copy budget", "known as not to be kept", "lit pass not ready", "no room in the table", "KB copied", "triangles a hit sent", "compared (mode 2)", "of them DIFFERENT", "(not for this: skinned", "no list)", "jobs whose streams were not fetched", "fetched after all",
                                          "hits placed by the job (those that move)", "copied without the matrix", "of them proven", "not by the matrix alone", "no room for the placed ones", "placed out of range" };
#define EM_SLOTS 32u                             /* one for each SPU thread that ran such a job since the start (threads that ended too: the title makes new ones) */
typedef struct {
    uint32_t mode;                               /* 0 nothing, 1 a hit, 2 to be copied, 3 compared with the kept one */
    uint32_t lit;                                /* copying: 0 no lighting stage came, 1 the pass took it (nt), 2 the SPU lit it */
    uint64_t k0, k1, ch[8];
    uint32_t mv, proof, npos, nv, f538;                /* mv: kept without its matrix (k0, k1 are that key); proof: 1 it is being proven, 2 it was not so, 3 its vertexes were */
    float d[4][4];                               /* its matrix, as 0xF538 has it */
    uint32_t begun, sure;                        /* this job came to its streams; its mesh is there and has not changed for long */
    uint32_t ni, off, need; uint64_t pos;
    edge_mesh_job job;
    egl_nt nt;
    long long cnt[EMC_N];
    uint8_t idx[2u * EM_IDX + 64u];
    __attribute__((aligned(64))) uint8_t mp[16u * EM_MV + 64u];     /* copying: the positions before the matrix; comparing: the placed ones */
} em_slot;
static __attribute__((aligned(64))) em_slot s_slot[EM_SLOTS];
static __attribute__((aligned(64))) spu_context* volatile s_ctx[EM_SLOTS];
static volatile long long s_noslot;

#ifdef EM_TEST
#define EM_WHY(...) do { if (getenv("EM_WHY")) { printf("[why] " __VA_ARGS__); printf("\n"); } } while (0)
#else
#define EM_WHY(...) ((void)0)
#endif
static inline uint32_t em_be(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
#ifdef EM_TEST
uint32_t g_em_now;
static inline uint32_t em_now(void) { return g_em_now; }
#else
static inline uint32_t em_now(void) { return (uint32_t)(__rdtsc() >> 14); }   /* about 1/100 ms on the PS5 */
#endif
#define EM_MS(x) ((uint32_t)(x) * 97u)

static em_slot* em_slot_of(const spu_context* ctx, int claim)
{
    for (uint32_t i = 0; i < EM_SLOTS; i++) {
        spu_context* z = __atomic_load_n(&s_ctx[i], __ATOMIC_RELAXED);
        if (z == ctx) return &s_slot[i];
        if (z) continue;                         /* (taken from the first on: behind an empty one there is none) */
        if (!claim) return 0;
        if (__atomic_compare_exchange_n(&s_ctx[i], &z, (spu_context*)ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return &s_slot[i];
    }
    if (claim) __atomic_fetch_add(&s_noslot, 1, __ATOMIC_RELAXED);
    return 0;
}

/* ---- the hash: AES rounds, 64 bytes at a time ---- */
#define EM_AES __attribute__((target("aes,sse4.1")))
typedef struct { __m128i a, b, c, d; } em_h;
EM_AES static inline em_h em_h0(void)
{ return (em_h){ _mm_set_epi64x(0x243F6A8885A308D3ll, 0x13198A2E03707344ll), _mm_set_epi64x(0x4093822299F31D0ll, 0x082EFA98EC4E6C89ll),
                 _mm_set_epi64x(0x452821E638D01377ll, 0x3E5466CF34E90C6Cll), _mm_set_epi64x(0x40AC29B7C97C50DDll, 0x3F84D5B5B5470917ll) }; }
EM_AES static inline void em_h64(em_h* h, const uint8_t* p)
{
    h->a = _mm_aesenc_si128(h->a, _mm_loadu_si128((const __m128i*)p)); h->b = _mm_aesenc_si128(h->b, _mm_loadu_si128((const __m128i*)(p + 16)));
    h->c = _mm_aesenc_si128(h->c, _mm_loadu_si128((const __m128i*)(p + 32))); h->d = _mm_aesenc_si128(h->d, _mm_loadu_si128((const __m128i*)(p + 48)));
}
EM_AES static void em_hash(em_h* h, const uint8_t* p, uint32_t n)
{
    for (; n >= 64u; n -= 64u, p += 64) em_h64(h, p);
    if (n) { uint8_t t[64] __attribute__((aligned(16))) = { 0 }; memcpy(t, p, n); em_h64(h, t); }
}
EM_AES static void em_end(em_h* h, uint64_t* k0, uint64_t* k1)
{
    const __m128i z = _mm_set_epi64x(0x13198A2E03707344ll, 0x243F6A8885A308D3ll);
    for (int i = 0; i < 2; i++) { h->a = _mm_aesenc_si128(h->a, h->b); h->c = _mm_aesenc_si128(h->c, h->d); h->b = _mm_aesenc_si128(h->b, z); h->d = _mm_aesenc_si128(h->d, z); }
    __m128i x = _mm_aesenc_si128(h->a, h->c);
    x = _mm_aesenc_si128(_mm_aesenc_si128(x, h->b), h->d); x = _mm_aesenc_si128(_mm_aesenc_si128(x, z), z);
    *k0 = (uint64_t)_mm_cvtsi128_si64(x); *k1 = (uint64_t)_mm_extract_epi64(x, 1);
}

/* ---- what the job was given: the list of its transfers, the last 176 bytes of the buffer set its matrix is in ---- */
static uint32_t em_list(const uint8_t* ls)
{
    const uint32_t m = em_be(ls + 0x106F8);
    return m >= 0x11000u && m < 0x1CF50u ? 0x1CF50u : m >= 0x1D000u && m < 0x28F50u ? 0x28F50u : 0u;
}
/* the bytes of the inputs themselves, in main memory, in EM_PARTS parts: every EM_PARTS-th line of 64 bytes of the two streams; the segment's header
 * and the layouts in each. A mesh used EM_SURE times without a change is asked for one part at a use, in turn (GOWA_EDGE_LAZY; else all): another mesh
 * at the same place, or one that moves, differs in nearly every line. */
#define EM_PARTS 8u
#define EM_SURE  16u
EM_AES static uint64_t em_content(const uint8_t* lst, uint32_t part)
{
    em_h h = em_h0(); uint64_t a, b;
    static const uint8_t k_s[2] = { 5, 11 }, k_h[3] = { 13, 14, 16 };
    for (int i = 0; i < 2; i++) {
        const uint32_t n = em_be(lst + 8u * k_s[i]) & 0x7FFFu, ea = em_be(lst + 8u * k_s[i] + 4u), end = ea + n;
        for (uint32_t l = (ea & ~63u) + (((part - (ea >> 6)) & (EM_PARTS - 1u)) << 6); l < end; l += 64u * EM_PARTS) {
            if (l >= ea && l + 64u <= end) em_h64(&h, vm_base + l);
            else { const uint32_t f = l < ea ? ea : l, t = l + 64u > end ? end : l + 64u; em_hash(&h, vm_base + f, t - f); }
        }
    }
    for (int i = 0; i < 3; i++) em_hash(&h, vm_base + em_be(lst + 8u * k_h[i] + 4u), em_be(lst + 8u * k_h[i]) & 0x7FFFu);
    em_end(&h, &a, &b);
    return a;
}

static void em_lock(uint32_t set) { while (__atomic_exchange_n(&s_lock[set], 1, __ATOMIC_ACQUIRE)) while (__atomic_load_n(&s_lock[set], __ATOMIC_RELAXED)) _mm_pause(); }
static void em_unlock(uint32_t set) { __atomic_store_n(&s_lock[set], 0, __ATOMIC_RELEASE); }

/* room in a log: one piece, not over its end; at most `most` bytes in 1/60 s */
static int em_take(volatile uint64_t* spent, uint32_t most, volatile uint64_t* head, uint32_t size, uint32_t need, uint64_t* pos)
{
    const uint32_t t = (uint32_t)(em_now() / EM_MS(17));
    uint64_t o = __atomic_load_n(spent, __ATOMIC_RELAXED), n;
    do { const uint32_t was = (uint32_t)(o >> 32) == t ? (uint32_t)o : 0u; if (was + need > most) return 0; n = (uint64_t)t << 32 | (was + need); }
    while (!__atomic_compare_exchange_n(spent, &o, n, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    for (int k = 0; k < 4; k++) {
        const uint64_t at = __atomic_fetch_add(head, need, __ATOMIC_RELAXED);
        if ((uint32_t)(at % size) + need <= size) { *pos = at; return 1; }
    }
    return 0;
}
static int em_room(uint32_t need, uint64_t* pos) { return em_take(&s_spent, EM_BUDGET, &s_head, LD_MESH_BYTES, need, pos); }

/* ---- 0xF538 (edge_otavix/fn_0000F538.h, edge_gowa/edge3_f538.h): out[i] = v[i] A[i] + v[i+1] B[i] + v[i+2] C[i] + v[i+3] D[i], a product, then three
 * fused steps, toward zero and with denormals as zero (the SPU threads' MXCSR) ---- */
static void em_diag(const float r[16], float d[4][4]) { for (int k = 0; k < 4; k++) for (int i = 0; i < 4; i++) d[k][i] = r[4 * i + ((i + k) & 3)]; }
/* n vertexes at src (3 floats each; w is 1) to dst (4 floats each, the last 1.0, as the renderer converts such an attribute). 0: a value out of the PC's
 * range (the SPU has no infinity: not seen, a position of 1e38). */
__attribute__((target("avx2,fma"))) static int em_place(const uint8_t* src, uint32_t n, const float d[4][4], uint8_t* dst)
{
    const __m256 A = _mm256_broadcast_ps((const __m128*)d[0]), B = _mm256_broadcast_ps((const __m128*)d[1]), C = _mm256_broadcast_ps((const __m128*)d[2]), D = _mm256_broadcast_ps((const __m128*)d[3]);
    const __m256 one = _mm256_set1_ps(1.0f); const __m256i mod = _mm256_set1_epi32(0x7FFFFFFF), ex = _mm256_set1_epi32(0x7F800000), z = _mm256_setzero_si256(); __m256i mx = z;
    for (uint32_t i = 0; i < n; i += 2, src += 24, dst += 32) {
        _mm_prefetch((const char*)src + 640, _MM_HINT_T0);
        const __m256 v = _mm256_blend_ps(_mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps((const float*)src)), _mm_loadu_ps((const float*)(src + 12)), 1), one, 0x88);
        __m256 m = _mm256_mul_ps(v, A); mx = _mm256_max_epu32(mx, _mm256_and_si256(_mm256_castps_si256(m), mod));
        m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(0, 3, 2, 1)), B, m); mx = _mm256_max_epu32(mx, _mm256_and_si256(_mm256_castps_si256(m), mod));
        m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(1, 0, 3, 2)), C, m); mx = _mm256_max_epu32(mx, _mm256_and_si256(_mm256_castps_si256(m), mod));
        m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(2, 1, 0, 3)), D, m); mx = _mm256_max_epu32(mx, _mm256_and_si256(_mm256_castps_si256(m), mod));
        const __m256i o = _mm256_castps_si256(m);
        m = _mm256_castsi256_ps(_mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_and_si256(o, ex), z), o));   /* exponent 0: +0 */
        _mm256_stream_ps((float*)dst, _mm256_blend_ps(m, one, 0x88));
    }
    _mm_sfence();
    const __m256i bad = _mm256_cmpgt_epi32(mx, _mm256_set1_epi32(0x7F7FFFFE));
    return _mm256_testz_si256(bad, bad);
}

static int em_setup(void)
{
    static volatile int once;
    if (__atomic_exchange_n(&once, 1, __ATOMIC_ACQ_REL)) return 0;
    const char* e = getenv("GOWA_EDGE_MESH_STATS"); s_stats = e && *e == '1';
    e = getenv("GOWA_EDGE_MESH");
    int on = e && (*e == '1' || *e == '2') ? *e - '0' : 0;
    if (on && !(g_ld_mesh_up && (s_e = (em_entry*)calloc(EM_SETS * EM_WAYS, sizeof(em_entry))))) { printf("[mesh] GOWA_EDGE_MESH: no window or no memory for the table: off\n"); on = 0; }
    e = getenv("GOWA_EDGE_HOLE"); if (e && *e == '0') g_edge_hole_fetch = 0;
    e = getenv("GOWA_EDGE_LAZY"); s_lazy = !on || (e && *e == '0') ? 0 : e && *e == '2' ? 2 : 1;
    if (s_lazy) { __atomic_store_n(&g_spu_lazy, s_lazy, __ATOMIC_RELEASE); printf("[mesh] GOWA_EDGE_LAZY=%d: the streams of kept and hidden meshes are fetched only when a job reads them\n", s_lazy); }
    e = getenv("GOWA_EDGE_MOVE"); g_edge_move = on && !(e && *e == '0');
    if (on) printf("[mesh] GOWA_EDGE_MOVE=%d: those that move %s\n", g_edge_move, g_edge_move ? "too, placed by the job" : "are made anew");
    if (on) printf("[mesh] GOWA_EDGE_MESH=%d: EDGE's finished meshes kept (%u MB at 0x%08X, IO 0x%08X; %u entries)\n", on, LD_MESH_BYTES >> 20, LD_MESH_EA, LD_MESH_IO, EM_SETS * EM_WAYS);
    fflush(stdout);
    __atomic_store_n(&s_on, on, __ATOMIC_RELEASE);
    return on;
}
void edge_mesh_gcm_init(void)
{
    const char* e = getenv("GOWA_EDGE_MESH");
    if (!(e && (*e == '1' || *e == '2')) || !gcm_map_extra || !edge_mesh_commit) return;
    if (gcm_map_extra(LD_MESH_EA, LD_MESH_BYTES) != LD_MESH_IO) { printf("[mesh] the IO window could not be mapped\n"); return; }
    if (edge_mesh_commit(LD_MESH_EA, LD_MESH_BYTES)) { printf("[mesh] no memory for the window (%u MB)\n", LD_MESH_BYTES >> 20); return; }
    __atomic_store_n(&g_ld_mesh_up, 1, __ATOMIC_RELEASE);
}

#ifdef EM_TEST
void edge_mesh_off(int off) { if (s_on < 0) em_setup(); s_on = !off; }
#endif
void edge_mesh_start(spu_context* ctx) { em_slot* s = em_slot_of(ctx, 1); if (s) s->mode = s->begun = s->sure = s->mv = s->proof = 0; }
/* The job is over (GOWA_EDGE_LAZY): streams it did not read are left out the next time. in: length and address of the two, as its list had them. */
void edge_mesh_done(spu_context* ctx, const uint32_t in[4])
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (!s || s_on <= 0 || !s_lazy || (s->begun && !s->sure)) return;
    spu_lazy_mark(in[1], in[0] & 0x7FFFu); spu_lazy_mark(in[3], in[2] & 0x7FFFu);
}
void edge_mesh_lazy(const spu_context* ctx, int late) { em_slot* const s = em_slot_of(ctx, 0); if (s) s->cnt[late ? EMC_LATE : EMC_LEFT]++; }
const edge_mesh_job* edge_mesh_hit(const spu_context* ctx) { em_slot* s = em_slot_of(ctx, 0); return s && s->mode == 1u ? &s->job : 0; }

/* The key s->k0, s->k1 in the table. 1: its mesh is there (s->job), 2: to be copied, 3: there, to be proven, 0: neither, -1: not known, put in. */
EM_AES static int em_look(em_slot* s, const uint8_t* lst, int mv)
{
    const uint32_t set = (uint32_t)s->k0 & (EM_SETS - 1u), now = em_now(); em_entry* const E = s_e + set * EM_WAYS; int r = 0;
    em_lock(set);
    em_entry* e = 0; for (uint32_t i = 0; i < EM_WAYS; i++) if (E[i].state && E[i].k0 == s->k0 && E[i].k1 == s->k1) { e = &E[i]; break; }
    if (!e) {   /* the oldest that is not in use */
        uint32_t best = 0;
        for (uint32_t i = 0; i < EM_WAYS; i++) {
            const uint32_t a = E[i].state ? now - E[i].last : ~0u, live = E[i].state == EM_LIVE, v = a <= EM_MS(live ? 100 : 40) ? 0u : live ? a : a | 0x80000000u;
            if (v > best) { best = v; e = &E[i]; }
        }
        if (e) { memset(e, 0, sizeof *e); e->k0 = s->k0; e->k1 = s->k1; e->state = EM_SEEN; e->last = e->since = now; s->cnt[EMC_NEW] += !mv; } else s->cnt[EMC_FULL]++;
        em_unlock(set);
        return -1;
    }
    const uint32_t age = now - e->last; e->last = now;
    if (e->state == EM_LIVE || e->state == EM_PROOF) {
        if (__atomic_load_n(&s_head, __ATOMIC_RELAXED) - e->pos > LD_MESH_BYTES - EM_ZONE) { s->cnt[EMC_OLD]++; e->state = EM_SEEN; e->uses = 0; r = 2; }   /* copied again */
        else if (e->lit && !edge_gpu_light_nt_ready()) s->cnt[EMC_NOTLIT]++;
        else {
            r = 1; e->uses++;
            if (s_lazy && e->uses > EM_SURE) { const uint32_t p = e->uses % EM_PARTS; r = em_content(lst, p) == e->ch[p]; s->sure = (uint32_t)r; }
            else for (uint32_t p = 0; p < EM_PARTS && r; p++) if (em_content(lst, p) != e->ch[p]) r = 0;
            if (!r) { s->cnt[EMC_CHANGED]++; e->state = EM_SEEN; e->since = now; e->uses = 0; }
            else {
                edge_mesh_job* const j = &s->job;
                j->off = (uint32_t)(e->pos % LD_MESH_BYTES); j->pos = e->pos; j->ni = e->ni; j->n = e->n; j->vat = e->vat; j->vbytes = e->vbytes; j->lit = e->lit; j->rec16 = j->gen = 0;
                j->mat = e->mat; j->mpos = 0;
                memcpy(j->pos0, e->pos0, 12); if (e->lit) { s->nt = e->nt; j->nt = &s->nt; }
                s->lit = 0;
                if (e->state == EM_PROOF) { r = 3; s->sure = 0; }
            }
        }
    } else if (e->state == EM_NEVER) { if (now - e->since > EM_MS(mv ? 20000 : 3000)) { e->state = EM_SEEN; e->since = now; e->uses = 0; } else s->cnt[EMC_NEVER] += !mv; }
    else if (mv) { if (age < EM_MS(300) && (!e->uses || now - e->since > EM_MS(10))) { e->uses = 1; e->since = now; r = 2; } }   /* (its other places in the same frame do not copy it once more) */
    else if (age > EM_MS(4) && age < EM_MS(300)) r = 2;
    else s->cnt[EMC_AGAIN]++;
    em_unlock(set);
    return r;
}
EM_AES const edge_mesh_job* edge_mesh_begin(spu_context* ctx, uint32_t c, uint32_t mat, uint32_t flags, uint32_t r96)
{
    int on = __atomic_load_n(&s_on, __ATOMIC_ACQUIRE);
    if (on < 0) on = em_setup();
    if (!on) return 0;
    em_slot* const s = em_slot_of(ctx, 1);
    if (!s) return 0;
    s->mode = s->mv = s->proof = 0; s->begun = 1;
    const uint8_t* const ls = ctx->ls;
    const uint32_t li = em_list(ls), at = em_be(ls + c + 0x74), n = (uint32_t)ls[c + 8] << 8 | ls[c + 9], ni = (uint32_t)ls[c + 10] << 8 | ls[c + 11];
    if (!li || (ls[c + 6] & 15u) || !n || !ni || ni > EM_IDX || at < 0x4000u || at > 0x3FF00u) { s->cnt[EMC_OTHER]++; s->cnt[EMC_SKIN] += (ls[c + 6] & 15u) != 0; s->cnt[EMC_LIST] += !li; return 0; }
    for (uint32_t k = 0, m = ls[(at & ~15u) + 2u]; k < m; k++) if (ls[(at + 11u + 8u * k) & SPU_LS_MASK] == 0x1Fu) { s->cnt[EMC_OTHER]++; return 0; }
    /* the key */
    static const uint8_t k_in[11] = { 1, 2, 3, 5, 6, 7, 10, 11, 13, 14, 16 };
    const uint8_t* const lst = ls + li;
    uint8_t w[192] __attribute__((aligned(16))) = { 0 };
    for (int i = 0; i < 11; i++) if (em_be(lst + 8 * k_in[i]) & 0x7FFFu) memcpy(w + 8 * i, lst + 8 * k_in[i], 8);   /* (a piece of no bytes: its address is any) */
    memcpy(w + 88, ls + c, 4); memcpy(w + 92, ls + c + 8, 4); memcpy(w + 96, ls + 0x10610 + 4 * 19, 4); memcpy(w + 100, &flags, 4); memcpy(w + 104, &r96, 4); w[108] = ls[0x10650 + 0x49];
    memcpy(w + 128, ls + mat, 64);
    em_h h = em_h0(); em_hash(&h, w, 128); em_h m = h; em_h64(&h, w + 128); em_end(&h, &s->k0, &s->k1);
    s->nv = n; s->npos = s->f538 = 0;
    int r = g_edge_move == 2 ? -1 : em_look(s, lst, 0);
    if (r < 0 && g_edge_move && n <= EM_MV && g_ld_mv.base) {   /* another matrix than any before: without it */
        em_end(&m, &s->k0, &s->k1);
        s->mv = 1;
        float x[16]; for (int i = 0; i < 16; i++) { const uint32_t v = em_be(w + 128 + 4 * i); memcpy(&x[i], &v, 4); }
        em_diag(x, s->d);
        r = em_look(s, lst, 1);
        if (r == 1 && !em_take(&s_mvspent, EM_MVBUD, &g_ld_mv.head, LD_MV_BYTES, (16u * s->job.n + 127u) & ~127u, &s->job.mpos)) { s->cnt[EMC_MROOM]++; r = 0; }
    }
    if (r <= 0) { s->sure = 0; return 0; }
    if (r == 3 || (r == 1 && on == 2)) { s->mode = 3; s->proof = r == 3; s->cnt[EMC_CHK] += r != 3; return 0; }
    if (r == 1) { s->mode = 1; s->cnt[EMC_HIT]++; s->cnt[EMC_HITLIT] += s->job.lit; s->cnt[EMC_MOVED] += s->mv; s->cnt[EMC_TRI] += s->job.ni / 3u; return &s->job; }
    s->mode = 2; s->lit = 0; s->ni = 0; s->need = 0;
    return 0;
}
/* The normals' matrix of a mesh that moves, lit: made as the job makes it (edge_rgn.h edge_mesh_nt). */
int edge_mesh_nt_want(const spu_context* ctx) { const em_slot* const s = em_slot_of(ctx, 0); return s && s->mv && (s->mode == 1u || s->mode == 3u) && s->job.lit; }
void edge_mesh_nt_set(spu_context* ctx, const float rows[16], int norm)
{
    em_slot* const s = em_slot_of(ctx, 0); if (!s) return;
    memset(&s->nt, 0, sizeof s->nt); em_diag(rows, s->nt.d); s->nt.norm = norm ? EGL_NT_NORM_N | EGL_NT_NORM_T : 0u;
    s->job.nt = &s->nt;
    uint32_t o[8] __attribute__((aligned(32)));                                              /* its first vertex, for the light record */
    em_place(vm_base + LD_MESH_EA + s->job.off + s->job.mat, 1u, s->d, (uint8_t*)o);
    for (int k = 0; k < 3; k++) { const uint32_t v = __builtin_bswap32(o[k]); memcpy(s->job.pos0 + 4 * k, &v, 4); }
}
/* The job's positions go through the matrix now: those of a mesh to be copied without it are taken. */
void edge_mesh_f538(spu_context* ctx, uint32_t n, uint32_t in, uint32_t mat)
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (!s || !s->mv || s->mode < 2u || s->proof > 1u) return;
    if (s->f538++) return;                                                        /* (normals: edge_mesh_end) */
    if (s->mode != 2u || !n || n > s->nv) return;                                 /* (s->nv is the count to the next eight) */
    const uint8_t* const p = ctx->ls + (in & 0x3FFF0u); const uint8_t* const m = ctx->ls + (mat & 0x3FFF0u);
    float x[16], d[4][4]; for (int i = 0; i < 16; i++) { const uint32_t v = em_be(m + 4 * i); memcpy(&x[i], &v, 4); }
    em_diag(x, d);
    if (memcmp(d, s->d, sizeof d) || (in & 0x3FFF0u) + 16u * n > SPU_LS_SIZE) return;   /* (another's) */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v[4]; memcpy(v, p + 16u * i, 16);
        if (v[3] != 0x0000803Fu) { EM_WHY("w of %u: %08X", i, v[3]); return; }                                                    /* (w is not 1) */
        for (int k = 0; k < 3; k++) { const uint32_t h = __builtin_bswap32(v[k]); memcpy(s->mp + 12u * i + 4 * k, &h, 4); }
    }
    memset(s->mp + 12u * n, 0, 64);
    s->npos = n;
}
void edge_mesh_light(spu_context* ctx, uint32_t rec16, uint32_t gen) { em_slot* s = em_slot_of(ctx, 0); if (s) { s->job.rec16 = rec16; s->job.gen = gen; } }

static void em_bad(em_slot* s, const char* what, uint32_t at, uint32_t a, uint32_t b)
{
    static volatile int shown;
    if (s->proof) { EM_WHY("%s at %u: %X, kept %X (%u bytes, lit %u)", what, at, a, b, s->job.vbytes, s->job.lit); s->proof = 2; return; }      /* the matrix is not all: left alone */
    s->cnt[EMC_BAD]++; s->mode = 0;
    if (__atomic_fetch_add(&shown, 1, __ATOMIC_RELAXED) < 24) fprintf(stderr, "[mesh] a kept mesh is DIFFERENT from the job's: %s, at %u: %X, kept %X (%u indexes, %u bytes of vertexes, lit %u)\n", what, at, a, b, s->job.ni, s->job.vbytes, s->job.lit);
}
/* ---- the copy ---- */
void edge_mesh_idx(spu_context* ctx, uint32_t c)
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (!s || (s->mode != 2u && s->mode != 3u)) return;
    const uint8_t* const ls = ctx->ls;
    const uint32_t lsa = em_be(ls + c + 0x50) & SPU_LS_MASK, ni = (uint32_t)ls[c + 0x190] << 8 | ls[c + 0x191], want = (uint32_t)ls[c + 10] << 8 | ls[c + 11], li = em_list(ls);
    if (s->mode == 3u) {
        const uint8_t* const k = vm_base + LD_MESH_EA + s->job.off + 128u;
        if (ni != s->job.ni) em_bad(s, "number of indexes", 0, ni, s->job.ni);
        else if (memcmp(k, ls + lsa, 2u * ni)) { uint32_t i = 0; while (k[i] == ls[lsa + i]) i++; em_bad(s, "index byte", i, ls[lsa + i], k[i]); }
        return;
    }
    if (ni != want || !li || lsa + 2u * ni > SPU_LS_SIZE) { s->mode = 0; s->cnt[EMC_OTHER]++; return; }
    memcpy(s->idx, ls + lsa, 2u * ni); s->ni = ni;
    for (uint32_t p = 0; p < EM_PARTS; p++) s->ch[p] = em_content(ls + li, p);
}
void edge_mesh_lit(spu_context* ctx, const void* nt)
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (s && s->mode == 3u) {
        if (nt && !s->job.lit) em_bad(s, "lit", 0, 1, 0);
        if (nt && memcmp(&s->nt, nt, sizeof s->nt)) em_bad(s, "the transform", 0, 0, 0);
        s->lit = nt ? 1u : 2u;
    }
    if (!s || s->mode != 2u) return;
    s->lit = nt ? 1u : 2u;
    if (nt) memcpy(&s->nt, nt, sizeof s->nt);
}
void edge_mesh_vtx(spu_context* ctx, uint32_t lsa, uint32_t bytes)
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (s && s->mode == 3u) {   /* (the last 15 bytes may be past the vertexes; in a lit mesh the pass writes ids 28-30, the job leaves anything there, in vertex 0 its mark) */
        const uint8_t* const k = vm_base + LD_MESH_EA + s->job.off + s->job.vat; const uint8_t* const v = ctx->ls + (lsa & SPU_LS_MASK);
        if (bytes != s->job.vbytes) { em_bad(s, "bytes of vertexes", 0, bytes, s->job.vbytes); return; }
        if (s->job.lit && s->lit == 2u) { s->cnt[EMC_NOTLIT]++; return; }   /* (the pass did not take it this time) */
        if (s->mv) {
            if (s->job.lit && s->lit != 1u) return;
            const uint32_t stride = bytes / ((s->nv + 7u) & ~7u); uint8_t* const o = s->mp;
            em_place(vm_base + LD_MESH_EA + s->job.off + s->job.mat, s->job.n, s->d, o);
            for (uint32_t i = 0; i < s->job.n && s->proof != 2u && s->mode; i++) {
                const uint8_t* const a = v + stride * i; const uint8_t* const b = k + stride * i;
                for (uint32_t q = 0; q < 12u; q++) if (a[q] != o[16u * i + (q ^ 3u)]) { em_bad(s, "placed position's byte", i << 8 | q, a[q], o[16u * i + (q ^ 3u)]); break; }
                for (uint32_t q = 12; q < stride; q++) if (a[q] != b[q] && !(s->job.lit && q >= 36u)) { em_bad(s, "vertex byte of one that moves", i << 8 | q, a[q], b[q]); break; }
            }
            if (s->proof == 1u) s->proof = 3;
            return;
        }
        const uint32_t whole = (uint32_t)((uint64_t)bytes * s->job.n / ((s->job.n + 7u) & ~7u));   /* (the vertexes past the last index's are the padding to eight) */
        for (uint32_t i = 0; i + 15u < bytes && i < whole; i++) if (v[i] != k[i] && !(s->job.lit && i % 54u >= 36u)) { em_bad(s, "vertex byte", i, v[i], k[i]); break; }
        return;
    }
    if (!s || s->mode != 2u || !s->ni || s->lit == 2u) return;
    lsa &= SPU_LS_MASK;
    if (!bytes || bytes > EM_VTX || lsa + bytes > SPU_LS_SIZE) return;
    const uint32_t vat = (128u + 2u * s->ni + 127u) & ~127u, mat = s->mv ? (vat + bytes + 63u) & ~63u : 0u;
    const uint32_t need = ((mat ? mat + 12u * s->npos + 16u : vat + bytes) + 127u) & ~127u; uint64_t pos;
    if (mat && (!s->npos || bytes % ((s->nv + 7u) & ~7u) || bytes / ((s->nv + 7u) & ~7u) < 12u)) { EM_WHY("positions: npos %u, nv %u, bytes %u", s->npos, s->nv, bytes); s->proof = 2; return; }   /* (its positions went another way) */
    if (!em_room(need, &pos)) { s->cnt[EMC_BUDGET]++; return; }
    if (mat) for (uint32_t i = 0; i < s->ni; i++) if (((uint32_t)s->idx[2u * i] << 8 | s->idx[2u * i + 1u]) >= s->npos) { EM_WHY("index %u of %u", i, s->npos); s->proof = 2; return; }
    uint8_t* const b = vm_base + LD_MESH_EA + (uint32_t)(pos % LD_MESH_BYTES); ld_mesh_hdr* const h = (ld_mesh_hdr*)b;
    __atomic_store_n(&h->magic, 0u, __ATOMIC_RELAXED); __atomic_thread_fence(__ATOMIC_RELEASE);
    uint32_t lo = 0xFFFFu, hi = 0;
    for (uint32_t i = 0; i < s->ni; i++) { const uint32_t v = (uint32_t)s->idx[2u * i] << 8 | s->idx[2u * i + 1u]; if (v < lo) lo = v; if (v > hi) hi = v; }
    memset(b + 4, 0, 124); memcpy(b + 128, s->idx, 2u * s->ni); memcpy(b + vat, ctx->ls + lsa, bytes); if (mat) memcpy(b + mat, s->mp, 12u * s->npos + 16u);
    h->bytes = need; h->ni = s->ni; h->n = hi + 1u; h->vat = vat; h->vbytes = bytes; h->lo = lo; h->hi = hi; h->pos = pos; h->lit = s->lit; h->mat = mat; s->job.mat = mat;
    __atomic_store_n(&h->magic, LD_MESH_MAGIC, __ATOMIC_RELEASE);
    s->off = vat; s->need = need; s->pos = pos; s->job.n = hi + 1u; s->job.vbytes = bytes; memcpy(s->job.pos0, ctx->ls + lsa, 12);
}
uint32_t edge_mesh_end(spu_context* ctx)
{
    em_slot* const s = em_slot_of(ctx, 0);
    if (!s || !s->mode) return 0;
    const uint32_t mode = s->mode; s->mode = 0;
    if (mode == 1u) {
        const uint32_t k = __atomic_fetch_add(&s_inst, 1u, __ATOMIC_RELAXED), tag = LD_MESH_TAG | (k & 0x0FFFFFFFu); ld_mesh_inst* const t = &g_ld_mesh_inst[k % LD_MESH_INSTS];
        __atomic_store_n(&t->tag, 0u, __ATOMIC_RELAXED); __atomic_thread_fence(__ATOMIC_RELEASE);
        t->off = s->job.off; t->pos = s->job.pos; t->rec16 = s->job.rec16; t->gen = s->job.gen; t->mpos = s->job.mpos;
        if (s->job.mpos && !em_place(vm_base + LD_MESH_EA + s->job.off + s->job.mat, s->job.n, s->d, g_ld_mv.base + s->job.mpos % LD_MV_BYTES)) s->cnt[EMC_RANGE]++;
        __atomic_store_n(&t->tag, tag, __ATOMIC_RELEASE);
        return tag;
    }
    /* Normals that went through 0xF538 as well turn with the matrix too: only the GPU's pass (it takes a job with the normal and the tangent there
     * and nothing more) makes them again. A proof alone would miss that on a mesh that only slides. */
    if (s->mv && s->f538 > 1u && s->lit != 1u && (mode == 2u ? s->need != 0 : s->proof == 3u)) { EM_WHY("0xF538 %u times, not lit there", s->f538); s->proof = 2; }
    if (mode == 3u && s->proof < 2u) return 0;
    if (mode == 2u && !s->need && s->lit != 2u && s->proof != 2u) return 0;      /* culled whole, or no room: another time */
    const uint32_t set = (uint32_t)s->k0 & (EM_SETS - 1u); em_entry* const E = s_e + set * EM_WAYS;
    em_lock(set);
    for (uint32_t i = 0; i < EM_WAYS; i++) {
        em_entry* const e = &E[i];
        if (e->k0 != s->k0 || e->k1 != s->k1) continue;
        if (mode == 3u) {   /* what the proof said */
            if (e->state != EM_PROOF || e->pos != s->job.pos) break;
            if (s->proof == 3u) { e->state = EM_LIVE; s->cnt[EMC_PROVEN]++; } else { e->state = EM_NEVER; e->since = em_now(); s->cnt[EMC_NOTSO]++; }
            break;
        }
        if (e->state != EM_SEEN) continue;
        if (s->lit == 2u || s->proof == 2u) { e->state = EM_NEVER; e->since = em_now(); s->cnt[EMC_NOTSO] += s->proof == 2u; break; }
        e->pos = s->pos; e->ni = s->ni; e->n = s->job.n; e->vat = s->off; e->vbytes = s->job.vbytes; e->lit = s->lit; memcpy(e->ch, s->ch, sizeof e->ch); memcpy(e->pos0, s->job.pos0, 12);
        if (s->lit) e->nt = s->nt;
        e->mat = s->job.mat; e->state = s->mv ? EM_PROOF : EM_LIVE; e->uses = 0; s->cnt[s->mv ? EMC_MCOPY : EMC_COPY]++; s->cnt[EMC_BYTES] += s->need >> 10;
        break;
    }
    em_unlock(set);
    return 0;
}

/* ---- the lab's "mesh": mesh | mesh 0 | mesh 1 ---- */
void edge_mesh_lab(const char* arg, char* out, size_t size)
{
    while (arg && *arg == ' ') arg++;
    if (arg && *arg >= '0' && *arg <= '2' && s_e) __atomic_store_n(&s_on, *arg - '0', __ATOMIC_RELEASE);
    size_t o = (size_t)snprintf(out, size, "mesh %d, window %s, %llu MB written\n", (int)s_on, g_ld_mesh_up ? "there" : "not there", (unsigned long long)(s_head >> 20));
    for (int k = 0; k < EMC_N && o < size; k++) { long long v = 0; for (uint32_t i = 0; i < EM_SLOTS; i++) v += s_slot[i].cnt[k]; o += (size_t)snprintf(out + o, size - o, "  %s %lld\n", k_emc[k], v); }
}
void edge_mesh_report(double secs)   /* the renderer's 5 s lines */
{
    static long long was[EMC_N]; long long v[EMC_N];
    if (!s_stats || s_on < 0 || !s_e) return;
    unsigned ns = 0; while (ns < EM_SLOTS && s_ctx[ns]) ns++;
    for (int k = 0; k < EMC_N; k++) { long long x = 0; for (uint32_t i = 0; i < EM_SLOTS; i++) x += s_slot[i].cnt[k]; v[k] = x - was[k]; was[k] = x; }
    fprintf(stderr, "[mesh] per %.0f s: %lld hits (%lld lit, %lld triangles), %lld copied (%lld KB); new %lld, too soon or late %lld, not for this %lld (skinned %lld, no list %lld), never %lld, changed %lld, old %lld, budget %lld, not ready %lld, full %lld; streams not fetched %lld, late %lld; compared %lld, DIFFERENT %lld; moving: %lld hits, %lld copied, %lld proven, %lld not so, no room %lld, out of range %lld; log %llu MB; %u SPU threads seen, jobs without a slot in all %lld\n",
            secs, v[EMC_HIT], v[EMC_HITLIT], v[EMC_TRI], v[EMC_COPY], v[EMC_BYTES], v[EMC_NEW], v[EMC_AGAIN], v[EMC_OTHER], v[EMC_SKIN], v[EMC_LIST], v[EMC_NEVER], v[EMC_CHANGED], v[EMC_OLD], v[EMC_BUDGET], v[EMC_NOTLIT], v[EMC_FULL], v[EMC_LEFT], v[EMC_LATE], v[EMC_CHK], v[EMC_BAD], v[EMC_MOVED], v[EMC_MCOPY], v[EMC_PROVEN], v[EMC_NOTSO], v[EMC_MROOM], v[EMC_RANGE], (unsigned long long)(s_head >> 20), ns, s_noslot);
}
