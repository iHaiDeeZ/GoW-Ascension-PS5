/* LD_VTX_HELP (v01.05): the draws' vertices converted by the recorder thread. Included once into rsx_live_draw.c, before
 * rsx_vtx_late.h.
 *
 * Where the draw thread sets the frame (chapter 18: ~2,270 draws, never idle) about a quarter of its time went into turning
 * the vertices the SPUs just wrote into the vertex ring's: work that mostly waits for memory another core holds. The
 * recorder ("rsx record", LD_SPLIT) runs on the other half of the same core and has most of its time to spare: it can do that
 * waiting. A draw that rsx_vtx_late.h holds back until its place in the ring is known, and whose references are one run
 * (LD_VTX_RUN), is handed over instead of converted: positions only (LD_VTX_POS) or a whole plan, copied into the job.
 * The draw thread goes on recording it.
 *
 * What a job reads is the guest's memory, as before, so it must be done before anything tells the guest that the RSX has
 * passed the draw, and before the GPU gets the list: the places LD_VTX_ASYNC marked (rsx_live_draw_vtx_join: semaphores,
 * references, reports but the ZPASS ones, flips, user commands, 2D writes and the end of a pass; and every ld_flush). There
 * ld_vh_join does what the recorder has not begun and waits for the one it is in. EDGE releases a label after every one of its
 * draws; those go through the same queue, behind the draw's conversion (rsx_live_draw_label_later): the SPUs see the
 * buffer free a microsecond later, nobody waits. (LD_VTX_ASYNC, the older try, copied the guest's bytes first instead,
 * which is the slow half of the work, and was no faster.)
 * The recorder never has to be there: busy, asleep or taken off its processor, the draw thread does the work itself.
 * (A thread of its own for it, on that processor, with the recorder moved beside the SPU workers: chapter 18 -0.9 ms a frame, but
 * +0.2 ms wherever the SPUs set the frame.)
 *
 * LD_VTX_LIST (v01.08; default 0: right, but chapter 22's opening gains nothing by it, 21.9 ms a frame either way; the lab's "sw vlist 0|1"): the draws whose vertices are not one run too: a mesh of which EDGE left
 * so few triangles that its indices no longer cover their range. Their list of references (8 bytes a vertex) is copied with the job, at
 * most LD_VH_LIST of them. (Chapter 22's opening: 264 such draws a frame, 27,000 vertices, over 3 ms of the draw thread.) =0: the draw
 * thread converts them. =2: the draw thread waits for each of them and compares it with its own conversion ("[vtx-list] MISMATCH").
 *
 * LD_VTX_LABELS (v01.08; default on; the lab's "sw vlabel 0|1"): nobody waits for a label's turn. Whoever took one out of the queue used to spin
 * until the other thread had finished the conversion before it, and with the recorder behind (chapter 22's opening) that was the draw
 * thread, after every draw: 16% of its time. Now the label is written by the thread that finishes the last job before it. =0: as before.
 *
 * LD_VTX_HELP=0: off, the draw thread converts (the lab's "sw vhelp 0|1" changes it at any time). [vtx-help] every 5 s with
 * LD_VTX_HELP_STATS=1. */
extern volatile int g_ld_idx_note_on;   /* rsx_live_draw.c, LD_IDX_NOTE */
volatile int g_ld_vtx_help = -1;   /* -1 not read yet, 0 off, 1 on */
volatile int g_ld_vtx_list = -1;   /* LD_VTX_LIST: likewise, 2 on and compared */
volatile int g_ld_vtx_labels = 1;  /* LD_VTX_LABELS */
#define LD_VH_LIST 2048u           /* references a job may bring along */
static int ld_vcopy_nt(void);
__attribute__((target("avx2"))) static void ld_copy_nt(void* dst, const void* src, size_t n);
#define LD_VH_JOBS 256u            /* power of two */
volatile int g_ld_vtx_behind = 64; /* LD_VTX_BEHIND: so many not begun: the draw thread does one itself (16 before v01.08: 0.4 ms a frame more in chapter 22's opening; the lab's "sw vbehind <n>", at most 200) */
#define LD_VH_BEHIND ((u32)g_ld_vtx_behind)
#define LD_VH_CHUNK 12288u         /* converted and copied this much at a time: both stay in the first-level cache */
typedef struct __attribute__((aligned(64))) {
    u32 kind;                      /* 1 positions only, 2 the plan's every slot but plan.skip, 3 a label, 4 as 2 from a list (s_vh_refs), 5 indices,
                                    * 6 rows of a texture (LD_TEX_HELP: n rows of stride bytes, base apart at dst), 7 its bytes checked */
    u32 v0, base, n, stride, ahead, csr;
    u32 addr, val;                 /* kind 3: a label's address and value */
    u64 done;                      /* (__atomic) the number after the last job of this place that is finished */
    u8* dst;
    const u8* src;                 /* kind 5: n big-endian 16-bit indices */
    rsx_vertex_fetch_plan plan;
} ld_vh_job;
static ld_vh_job* s_vh_job;
static rsx_vertex_ref* s_vh_refs;  /* LD_VH_LIST for each place of the queue (NULL: no lists) */
static struct __attribute__((aligned(64))) { u64 v; char pad[56]; } s_vh_put, s_vh_claim;   /* jobs handed over; begun (__atomic) */
static struct __attribute__((aligned(64))) {
    u64 joined;                    /* every job below it is done (the draw thread's own) */
    int state;                     /* 0 not started, 1 runs, -1 cannot */
    DWORD owner;
    u8* end;                       /* where the last job's bytes end */
    u8* iend;                      /* the same in the index ring */
    long long idx;                 /* index jobs */
    long long pos, whole, verts, full, stolen, joins, waits, labels, wakes; unsigned long long wait_tsc;
    u32 puts;
    long long lists, lverts, llong, lchk, lbad;   /* LD_VTX_LIST; too long; compared, different (=2) */
} s_vh;

static u64 s_vh_last_put __attribute__((aligned(64)));   /* (__atomic) rdtsc of a hand-over not long ago (every 4th) */
static inline int ld_vh_done(u64 k) { return __atomic_load_n(&s_vh_job[k & (LD_VH_JOBS - 1u)].done, __ATOMIC_ACQUIRE) > k; }
extern void vm_write32(uint32_t a, uint32_t v);
/* The labels whose turn has come (every job before them finished) are written, in order, by whoever finishes a job or takes a label
 * out of the queue. One at a time is at it: the other goes on, and the one at it looks once more after it has let go. */
static void ld_vh_release(void)
{
    static struct __attribute__((aligned(64))) { u64 below; u32 busy; char pad[52]; } R;   /* below: all under it are finished (whoever is at it) */
    for (;;) {
        if (__atomic_exchange_n(&R.busy, 1u, __ATOMIC_SEQ_CST)) return;
        const u64 c = __atomic_load_n(&s_vh_claim.v, __ATOMIC_ACQUIRE);   /* (a label nobody took out yet keeps its place) */
        u64 p = R.below;
        for (; p < c; p++) {
            if (ld_vh_done(p)) continue;
            ld_vh_job* j = &s_vh_job[p & (LD_VH_JOBS - 1u)];
            const u32 kind = __atomic_load_n(&j->kind, __ATOMIC_ACQUIRE), addr = __atomic_load_n(&j->addr, __ATOMIC_ACQUIRE), val = __atomic_load_n(&j->val, __ATOMIC_ACQUIRE);
            if (ld_vh_done(p)) continue;   /* (finished meanwhile: what was read may be of the next job of this place) */
            if (kind != 3u) break;
            vm_write32(addr, val);
            __atomic_store_n(&j->done, p + 1u, __ATOMIC_RELEASE);
        }
        R.below = p;
        __atomic_store_n(&R.busy, 0u, __ATOMIC_SEQ_CST);
        if (p >= __atomic_load_n(&s_vh_claim.v, __ATOMIC_SEQ_CST)) return;
        if (!ld_vh_done(p) && s_vh_job[p & (LD_VH_JOBS - 1u)].kind != 3u) return;   /* whoever is in it comes here after it */
    }
}
/* LD_TEX_HELP (v01.10; default on, =0 off; the lab's "sw texhelp 0|1"): a new texture's bytes go to the upload ring by the same queue.
 * A new area's first frame brings 40-60 MB of textures: ~5 ms of copying and ~4 ms of reading them once more
 * (LD_TEX_DEDUP_POST: were they written meanwhile?) on the draw thread, while the recorder has nothing to do yet. Only textures copied as
 * they lie in guest memory (the compressed ones: nearly all the bytes). In pieces of LD_TC_PIECE; with LD_VTX_BEHIND of them not begun
 * the draw thread copies the next one itself. Done before the guest can see the RSX pass the draw and before the GPU gets the list, as
 * the vertices (ld_vh_join). The check's answer is collected at the next new texture (ld_tc_settle): until then the texture is not
 * offered to others with the same bytes. */
volatile int g_ld_tex_help = -1;
#define LD_TC_PIECE 65536u
#define LD_TC_ANSWERS 256u         /* power of two */
static struct __attribute__((aligned(64))) { u64 serial; u32 same; } s_tc_ans[LD_TC_ANSWERS];   /* (serial __atomic, last) */
static struct { long long pieces, own, checks; } s_tcs;
/* n bytes to write-combined memory, 64-byte aligned dst: read ahead by 512 bytes (the quickest of 512-4096 on the PS5, v01.07) */
__attribute__((target("avx2"))) static void ld_tc_block(u8* d, const u8* s, size_t n)
{
    size_t i = 0;
    for (; i + 64u <= n; i += 64u) {
        _mm_prefetch((const char*)(s + i + 512), _MM_HINT_T0);
        const __m256i a = _mm256_loadu_si256((const __m256i*)(s + i)), b = _mm256_loadu_si256((const __m256i*)(s + i + 32));
        _mm256_stream_si256((__m256i*)(d + i), a);
        _mm256_stream_si256((__m256i*)(d + i + 32), b);
    }
    if (i < n) memcpy(d + i, s + i, n - i);
}
static void ld_tc_rows(u8* d, const u8* s, u32 row, u32 pitch, u32 rows)
{
    if (row == pitch) ld_tc_block(d, s, (size_t)row * rows);
    else for (u32 y = 0; y < rows; y++) ld_tc_block(d + (size_t)y * pitch, s + (size_t)y * row, row);
    _mm_sfence();
}
/* n big-endian 16-bit indices to dst (write-combined memory: in order, whole vectors) */
__attribute__((target("avx2"))) static void ld_vh_swap16(u8* dst, const u8* src, u32 n)
{
    const __m256i sw = _mm256_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14, 1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    u32 i = 0;
    for (; i + 16u <= n; i += 16u) _mm256_storeu_si256((__m256i*)(dst + 2u * (size_t)i), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(src + 2u * (size_t)i)), sw));
    for (; i < n; i++) ((u16*)dst)[i] = (u16)((src[2u * (size_t)i] << 8) | src[2u * (size_t)i + 1u]);
}
static void ld_vh_run(u64 k, u32 kind, u8* chunk)
{
    ld_vh_job* j = &s_vh_job[k & (LD_VH_JOBS - 1u)];   /* (a label's: another thread may have written it by now and its place may hold the next job) */
    if (kind == 3u) {   /* the guest may use the buffers of the draws before it again: after their conversion */
        ld_vh_release();
        if (!g_ld_vtx_labels) while (!ld_vh_done(k)) { _mm_pause(); ld_vh_release(); }
        return;
    }
    if (kind == 5u) {
        ld_vh_swap16(j->dst, j->src, j->n);
        _mm_sfence();
        __atomic_store_n(&j->done, k + 1u, __ATOMIC_SEQ_CST);
        ld_vh_release();
        return;
    }
    if (kind == 6u || kind == 7u) {   /* LD_TEX_HELP */
        if (kind == 6u) ld_tc_rows(j->dst, j->src, j->stride, j->base, j->n);
        else {
            for (u64 p = k - j->ahead; p < k; p++) while (!ld_vh_done(p)) _mm_pause();   /* its own pieces, begun before this one */
            const u32 a = j->addr & (LD_TC_ANSWERS - 1u);
            s_tc_ans[a].same = ld_dd_crc(j->src, j->n) == j->val;
            __atomic_store_n(&s_tc_ans[a].serial, (u64)j->v0 << 32 | j->addr, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&j->done, k + 1u, __ATOMIC_SEQ_CST);
        ld_vh_release();
        return;
    }
    if (_mm_getcsr() != j->csr) _mm_setcsr(j->csr);   /* the same rounding as the thread that would have done it */
    if (j->kind == 1u && rsx_vertex_fetch_pos_nt(&j->plan, j->v0, j->base, j->n, j->dst, j->ahead)) ;
    else {
        const u32 per = LD_VH_CHUNK / j->stride;   /* (at least 48: sixteen slots) */
        for (u32 c = 0; c < j->n; c += per) {
            const u32 n = j->n - c < per ? j->n - c : per;
            if (j->kind == 4u) rsx_vertex_fetch_many(&j->plan, s_vh_refs + (size_t)(k & (LD_VH_JOBS - 1u)) * LD_VH_LIST + c, n, chunk);
            else rsx_vertex_fetch_run(&j->plan, j->v0 + c, j->base, n, chunk);   /* (cannot fail: ld_vh_take) */
            ld_copy_nt(j->dst + (size_t)c * j->stride, chunk, (size_t)n * j->stride);
        }
        _mm_sfence();
    }
    __atomic_store_n(&j->done, k + 1u, __ATOMIC_SEQ_CST);
    ld_vh_release();
}
/* The oldest job nobody has begun. 0: none. */
static int ld_vh_claim_run(u8* chunk)
{
    u64 c = __atomic_load_n(&s_vh_claim.v, __ATOMIC_ACQUIRE);
    u32 kind;
    do {
        if (c >= __atomic_load_n(&s_vh_put.v, __ATOMIC_ACQUIRE)) return 0;
        kind = __atomic_load_n(&s_vh_job[c & (LD_VH_JOBS - 1u)].kind, __ATOMIC_ACQUIRE);   /* before it is taken: its place is not given out again until then */
    } while (!__atomic_compare_exchange_n(&s_vh_claim.v, &c, c + 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
    ld_vh_run(c, kind, chunk);
    return 1;
}
/* LD_VTX_IDLE (v01.08; default 0: chapter 22's opening gains nothing, 23.4 ms a frame without, 23.5-23.7 with 1 and 2): SPU workers without a job take conversions too (zp_pool.inc asks before a worker sleeps), and while one of them is
 * looking, the recorder leaves the queue to it unless it gets LD_VH_LEAVE long. The recorder shares its core with the draw thread, and
 * more than half of what it did in chapter 22's opening was this; SPUs 4 and 5, which may not run EDGE, have a third of their time to
 * spare there. =1: SPUs 4 and 5; =2: all; =0: off, as before (the lab's "sw vidle 0|1|2"). */
volatile int g_ld_vtx_idle = -1;
volatile int g_ld_vtx_leave = 24;   /* LD_VTX_LEAVE; the lab's "sw vleave <n>" */
#define LD_VH_LEAVE ((u32)g_ld_vtx_leave)
static struct __attribute__((aligned(64))) { u32 looking; char pad[60]; } s_vh_idle;   /* (__atomic) workers at the queue */
static struct __attribute__((aligned(64))) { long long jobs; unsigned long long t; char pad[48]; } s_vh_iw[8];   /* each worker's own */
static int ld_vh_idle_work(unsigned me, int enter)
{
    if (enter < 0) { __atomic_sub_fetch(&s_vh_idle.looking, 1u, __ATOMIC_RELAXED); return 0; }
    if (g_ld_vtx_idle <= 0 || g_ld_vtx_help <= 0 || s_vh.state <= 0 || me >= 8u || (g_ld_vtx_idle == 1 && me < 4u)) return -1;
    if (__atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= __atomic_load_n(&s_vh_put.v, __ATOMIC_ACQUIRE)) {
        /* nothing in the queue: for 60 us more there may be; then the worker sleeps as ever */
        if (__rdtsc() - s_vh_iw[me].t > 96000ull) { if (!enter) return -1; if (__rdtsc() - __atomic_load_n(&s_vh_last_put, __ATOMIC_RELAXED) > 96000ull) return -1; }
        if (enter) { s_vh_iw[me].t = __rdtsc(); __atomic_add_fetch(&s_vh_idle.looking, 1u, __ATOMIC_RELAXED); }
        return 0;
    }
    if (enter) { __atomic_add_fetch(&s_vh_idle.looking, 1u, __ATOMIC_RELAXED); s_vh_iw[me].t = __rdtsc(); return 1; }
    static __attribute__((aligned(64))) u8 chunk[8][LD_VH_CHUNK + 64];
    const u32 csr = _mm_getcsr();   /* (the SPU's rounding stays) */
    const int r = ld_vh_claim_run(chunk[me]);
    if (_mm_getcsr() != csr) _mm_setcsr(csr);
    if (r) { s_vh_iw[me].jobs++; s_vh_iw[me].t = __rdtsc(); }
    return r;
}
extern int (*volatile g_zp_idle_work)(unsigned me, int enter);   /* zp_pool.inc */
/* The recorder's side (rsx_ld_split.h lrs_main): after every record it replays, and while it has none. */
static int ld_vh_poll(void)
{
    static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
    const u64 c0 = __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED), p0 = __atomic_load_n(&s_vh_put.v, __ATOMIC_ACQUIRE);
    if (c0 >= p0 || (p0 - c0 < LD_VH_LEAVE && __atomic_load_n(&s_vh_idle.looking, __ATOMIC_RELAXED))) return 0;
    const u32 csr = _mm_getcsr();   /* (this thread builds pipelines too: its own rounding stays) */
    const int r = ld_vh_claim_run(chunk);
    if (_mm_getcsr() != csr) _mm_setcsr(csr);
    return r;
}
static int ld_vh_awake(unsigned long long last)   /* ~0.3 ms without a draw: between frames, it may sleep */
{
    return g_ld_vtx_help > 0 && s_vh.state > 0 && __rdtsc() - last < 480000ull;
}
static __attribute__((noinline, cold)) int ld_vh_start(void)
{
    if (g_ld_vtx_help < 0) { const char* e = getenv("LD_VTX_HELP"); g_ld_vtx_help = !(e && *e == '0'); }
    if (!g_ld_vtx_help) return 0;
    s_vh.state = -1;
    if (s_lrs.mode != 1 || !rsx_vertex_run_ok() || !ld_vcopy_nt()) return 0;   /* no recorder thread (LD_SPLIT=0), an old CPU */
    u8* mem = (u8*)calloc(1, LD_VH_JOBS * sizeof(ld_vh_job) + 64);
    if (!mem) return 0;
    s_vh_job = (ld_vh_job*)(((uintptr_t)mem + 63u) & ~(uintptr_t)63u);
    { const char* e = getenv("LD_VTX_LABELS"); if (e && *e == '0') g_ld_vtx_labels = 0; }
    if (g_ld_vtx_list < 0) { const char* e = getenv("LD_VTX_LIST"); g_ld_vtx_list = !e || !*e ? 0 : *e == '0' ? 0 : *e == '2' ? 2 : 1; }
    s_vh_refs = (rsx_vertex_ref*)malloc((size_t)LD_VH_JOBS * LD_VH_LIST * sizeof(rsx_vertex_ref));   /* 2 MB, touched as far as lists are long */
    s_vh.owner = GetCurrentThreadId();
    { const char* e = getenv("LD_VTX_BEHIND"); if (e && atoi(e) > 0) g_ld_vtx_behind = atoi(e) < 200 ? atoi(e) : 200; e = getenv("LD_VTX_LEAVE"); if (e && *e) g_ld_vtx_leave = atoi(e); }
    if (g_ld_vtx_idle < 0) { const char* e = getenv("LD_VTX_IDLE"); g_ld_vtx_idle = e && *e ? atoi(e) : 0; }
    s_vh.state = 1;
    g_zp_idle_work = ld_vh_idle_work;
    fprintf(stderr, "[vtx-help] LD_VTX_HELP: the recorder thread converts the vertices%c", 10);
    return 1;
}
/* May the draw's conversion go to the helper? (Asked at the fetch, for draws that would not wait otherwise.) */
static inline int ld_vh_on(void)
{
    if (__builtin_expect(g_ld_vtx_help <= 0, 0)) return g_ld_vtx_help < 0 && ld_vh_start();
    return s_vh.state > 0 || (!s_vh.state && ld_vh_start());
}
/* The draw at hand has a list of references a job can bring along. (Its plan is of the same references: every element is inside.) */
static inline int ld_vh_list_ok(void)
{
    if (g_ld_vtx_list <= 0 || !s_vh_refs || s_vr.on || !dc.n_refs) return 0;
    if (dc.n_refs > LD_VH_LIST) { s_vh.llong++; return 0; }
    return 1;
}
static __attribute__((noinline)) void ld_vh_wait(u64 put)
{
    static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
    if (GetCurrentThreadId() != s_vh.owner) {   /* a flush from another thread (a debug path): the owner's books are left alone */
        for (u64 k = put > LD_VH_JOBS ? put - LD_VH_JOBS : 0; k < put; k++) while (!ld_vh_done(k)) _mm_pause();
        return;
    }
    const u32 csr = _mm_getcsr();
    unsigned long long t0 = 0;
    for (;;) {
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (s_vh.joined >= put) break;
        if (!t0) { t0 = __rdtsc(); s_vh.waits++; }
        if (ld_vh_claim_run(chunk)) { s_vh.stolen++; continue; }
        _mm_pause();
    }
    if (_mm_getcsr() != csr) _mm_setcsr(csr);
    if (t0) s_vh.wait_tsc += __rdtsc() - t0;
}
/* Every conversion handed over is in the ring. */
static void ld_vh_join(void)
{
    const u64 put = s_vh_put.v;   /* (written by this thread) */
    if (s_vh.joined == put) return;
    s_vh.joins++;
    ld_vh_wait(put);
}
/* Before a draw's vertices go to the ring at dst, by whomever: a draw that was dropped after it was handed over (no pipeline
 * yet) left its place to the next one, and the helper may still be writing there. */
static inline void ld_vh_ring(const u8* dst)
{
    if (s_vh.joined != s_vh_put.v && dst < s_vh.end) ld_vh_join();
}
/* The draw's vertices, one run (s_vr) or a list (kind 2, LD_VTX_LIST), to the ring at dst by the helper. 0: not taken. */
static int ld_vh_take(u32 kind, u32 stride, u8* dst, u32 ahead)
{
    if (g_ld_vtx_help <= 0 || s_vh.state <= 0 || ((uintptr_t)dst & 15u) || !stride || stride > 256u) return 0;
    if (!s_vr.on) { if (kind != 2u || !ld_vh_list_ok()) return 0; kind = 4u; }
    const u64 put = s_vh_put.v;
    if (put - s_vh.joined >= LD_VH_JOBS) {   /* the queue is full of jobs not looked at: look */
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (put - s_vh.joined >= LD_VH_JOBS) { s_vh.full++; return 0; }
    }
    if (put - __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= LD_VH_BEHIND) {   /* the recorder is in something long (a submission): one is done here */
        static __attribute__((aligned(64))) u8 chunk[LD_VH_CHUNK + 64];
        if (ld_vh_claim_run(chunk)) s_vh.stolen++;
        if (g_ld_vtx_labels && put - __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= LD_VH_BEHIND && ld_vh_claim_run(chunk)) s_vh.stolen++;   /* (that was a label) */
    }
    ld_vh_job* j = &s_vh_job[put & (LD_VH_JOBS - 1u)];
    j->kind = kind; j->v0 = s_vr.v0; j->base = s_vr.base; j->n = dc.n_refs; j->stride = stride; j->ahead = ahead;
    j->csr = _mm_getcsr(); j->dst = dst;
    if (kind == 1u) {   /* the parts rsx_vertex_fetch_pos_nt reads */
        const u32 a = dc.fetch_plan.layout.attrs[0];
        j->plan.layout.count = 1; j->plan.layout.stride = 16u; j->plan.layout.attrs[0] = (u8)a; j->plan.skip = 0;
        j->plan.attr[a] = dc.fetch_plan.attr[a];
        s_vh.pos++;
    } else {
        j->plan = dc.fetch_plan;
        if (kind == 4u) {
            memcpy(s_vh_refs + (size_t)(put & (LD_VH_JOBS - 1u)) * LD_VH_LIST, dc.refs, (size_t)dc.n_refs * sizeof(rsx_vertex_ref));
            s_vh.lists++; s_vh.lverts += dc.n_refs;
        } else s_vh.whole++;
    }
    if (!(++s_vh.puts & 3u)) __atomic_store_n(&s_vh_last_put, __rdtsc(), __ATOMIC_RELAXED);
    s_vh.verts += dc.n_refs;
    s_vh.end = dst + (size_t)dc.n_refs * stride;
    __atomic_store_n(&s_vh_put.v, put + 1u, __ATOMIC_RELEASE);
    if (__builtin_expect(__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_RELAXED) != 0, 0)) { s_vh.wakes++; lrs_wake_consumer(); }   /* (missed: it looks again within 1 ms) */
    return 1;
}
/* Before a draw's indices go to the index ring at dst: as ld_vh_ring. */
static inline void ld_vh_iring(const u8* dst)
{
    if (s_vh.joined != s_vh_put.v && dst < s_vh.iend) ld_vh_join();
}
/* v01.08: a draw's indices (n of them, 16 bits, big-endian at src) to the index ring by the helper (LD_IDX_NOTE: the draw thread knows their
 * range without looking at them). 0: not taken. */
static int ld_vh_index(u8* dst, const u8* src, u32 n)
{
    if (!ld_vh_on() || !n || ((uintptr_t)dst & 1u)) return 0;
    const u64 put = s_vh_put.v;
    if (put - s_vh.joined >= LD_VH_JOBS) {
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (put - s_vh.joined >= LD_VH_JOBS) { s_vh.full++; return 0; }
    }
    if (put - __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= LD_VH_BEHIND) return 0;   /* (the draw thread copies them itself: that is as quick) */
    ld_vh_job* j = &s_vh_job[put & (LD_VH_JOBS - 1u)];
    j->kind = 5u; j->n = n; j->dst = dst; j->src = src;
    s_vh.idx++;
    s_vh.iend = dst + 2u * (size_t)n;
    __atomic_store_n(&s_vh_put.v, put + 1u, __ATOMIC_RELEASE);
    if (__builtin_expect(__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_RELAXED) != 0, 0)) { s_vh.wakes++; lrs_wake_consumer(); }
    return 1;
}
/* LD_TEX_HELP: a place in the queue for a texture's job, or NULL (the draw thread does it itself). */
static ld_vh_job* ld_tc_place(void)
{
    if (!ld_vh_on() || GetCurrentThreadId() != s_vh.owner) return NULL;
    const u64 put = s_vh_put.v;
    if (put - s_vh.joined >= LD_VH_JOBS) {
        while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
        if (put - s_vh.joined >= LD_VH_JOBS) { s_vh.full++; return NULL; }
    }
    if (put - __atomic_load_n(&s_vh_claim.v, __ATOMIC_RELAXED) >= LD_VH_BEHIND) return NULL;
    return &s_vh_job[put & (LD_VH_JOBS - 1u)];
}
static void ld_tc_go(void)
{
    __atomic_store_n(&s_vh_last_put, __rdtsc(), __ATOMIC_RELAXED);
    __atomic_store_n(&s_vh_put.v, s_vh_put.v + 1u, __ATOMIC_RELEASE);
    if (__builtin_expect(__atomic_load_n(&s_lrs_csleep.v, __ATOMIC_RELAXED) != 0, 0)) { s_vh.wakes++; lrs_wake_consumer(); }
}
static int ld_tc_on(void)
{
    if (g_ld_tex_help < 0) { const char* e = getenv("LD_TEX_HELP"); g_ld_tex_help = !(e && *e == '0'); }
    return g_ld_tex_help > 0;
}
static u64 s_tc_first;             /* the queue's number at the texture's first piece */
static void ld_tc_begin(void) { s_tc_first = s_vh_put.v; }
/* A level's rows (row bytes each, at src one behind the other, in guest memory) to the ring at dst, pitch apart. */
static void ld_tc_level(u8* dst, const u8* src, u32 row, u32 pitch, u32 rows)
{
    if ((u64)row * rows < 4096u) { ld_tc_rows(dst, src, row, pitch, rows); return; }   /* the small levels: not worth a place */
    while (rows) {
        u32 n = LD_TC_PIECE / row;
        if (!n) n = 1;
        if (n > rows) n = rows;
        ld_vh_job* j = ld_tc_place();
        if (j) {
            j->kind = 6u; j->dst = dst; j->src = src; j->n = n; j->stride = row; j->base = pitch;
            s_tcs.pieces++;
            ld_tc_go();
        } else { s_tcs.own++; ld_tc_rows(dst, src, row, pitch, n); }
        dst += (size_t)n * pitch; src += (size_t)n * row; rows -= n;
    }
}
/* The bytes a texture was just copied from (span of them at src, crc before the copy) looked at once more, behind its pieces.
 * 0: not taken. The answer comes under *serial. */
static int ld_tc_check(const u8* src, u32 span, u32 crc, u64* serial)
{
    static u64 next = 1;
    const u64 mine = s_vh_put.v - s_tc_first;
    if (!ld_tc_on() || mine >= LD_VH_JOBS) return 0;
    ld_vh_job* j = ld_tc_place();
    if (!j) return 0;
    *serial = next++;
    j->kind = 7u; j->src = src; j->n = span; j->val = crc; j->addr = (u32)*serial; j->v0 = (u32)(*serial >> 32); j->ahead = (u32)mine;
    s_tcs.checks++;
    ld_tc_go();
    return 1;
}
/* The texture's pieces are all copied (before the draw thread checks it itself). */
static void ld_tc_wait(void) { if (s_vh_put.v != s_tc_first) ld_vh_join(); }
/* 1: the same bytes, 0: written meanwhile, -1: not looked at yet. */
static int ld_tc_answer(u64 serial)
{
    const u32 a = (u32)serial & (LD_TC_ANSWERS - 1u);
    return __atomic_load_n(&s_tc_ans[a].serial, __ATOMIC_ACQUIRE) == serial ? (int)s_tc_ans[a].same : -1;
}
/* The FIFO walker's label writes (0x1D74, cellGcmSetWriteTextureLabel: EDGE's, after every one of its draws: the SPUs may
 * use the draw's vertex buffer again). With conversions still to do, the label waits its turn behind them, written by
 * whoever gets there; waiting for them here would be waiting after every draw. Anything else the guest can see joins, so
 * nothing overtakes a label. 0: written by the caller (everything before it is done then). */
int rsx_live_draw_label_later(uint32_t addr, uint32_t val)
{
    const u64 put = s_vh_put.v;
    if (s_vh.joined != put && GetCurrentThreadId() == s_vh.owner) while (s_vh.joined < put && ld_vh_done(s_vh.joined)) s_vh.joined++;
    /* nothing pending, or more than conversions is (LD_WB_SYNC's write-back, LD_VTX_ASYNC), or no room: as at any label */
    if (s_vh.joined == put || g_ld_wb_sync_pending || g_vx.workers > 0 || put - s_vh.joined >= LD_VH_JOBS || GetCurrentThreadId() != s_vh.owner) {
        rsx_live_draw_vtx_join();
        return 0;
    }
    lrs_publish_pending();   /* (as rsx_live_draw_vtx_join) */
    ld_vh_job* j = &s_vh_job[put & (LD_VH_JOBS - 1u)];
    j->kind = 3u; j->addr = addr; j->val = val;
    s_vh.labels++;
    __atomic_store_n(&s_vh_put.v, put + 1u, __ATOMIC_RELEASE);
    return 1;   /* (the recorder is awake: a conversion went before it) */
}
extern void edge_mesh_report(double secs) __attribute__((weak));   /* GOWA_EDGE_MESH (ascension host/spu/edge_mesh.c) */
static void ld_vh_report(void)
{
    if (edge_mesh_report) edge_mesh_report(5.0);
    static int st = -1;
    if (st < 0) { const char* e = getenv("LD_VTX_HELP_STATS"); st = e && *e && *e != '0'; }
    static long long lb;
    if (g_ld_vtx_list == 2 || s_vh.lbad != lb)
        fprintf(stderr, "[vtx-list] compared %lld lists in all, different %lld%c", s_vh.lchk, s_vh.lbad, 10);
    lb = s_vh.lbad;
    if (!st) return;
    { static long long li[8]; char t[160]; int n = 0; for (int k = 0; k < 6; k++) { n += snprintf(t + n, sizeof t - n, " %lld", s_vh_iw[k].jobs - li[k]); li[k] = s_vh_iw[k].jobs; }
      fprintf(stderr, "[vtx-idle] per 5s (LD_VTX_IDLE=%d): conversions by idle SPU workers 0-5:%s%c", g_ld_vtx_idle, t, 10); }
    { static long long li, h0, m0, b0; extern long long g_ld_idx_hit, g_ld_idx_miss, g_ld_idx_bad;
      fprintf(stderr, "[idx-note] per 5s (LD_IDX_NOTE=%d): ranges known %lld draws, looked for %lld, different %lld; indices copied by the helper %lld%c", g_ld_idx_note_on,
              g_ld_idx_hit - h0, g_ld_idx_miss - m0, g_ld_idx_bad - b0, s_vh.idx - li, 10); li = s_vh.idx; h0 = g_ld_idx_hit; m0 = g_ld_idx_miss; b0 = g_ld_idx_bad; }
    static long long l[8], ll[3]; static unsigned long long lt;
    fprintf(stderr, "[vtx-list] per 5s (LD_VTX_LIST=%d): %lld lists, %lld vertices, too long %lld%c", g_ld_vtx_list, s_vh.lists - ll[0], s_vh.lverts - ll[1], s_vh.llong - ll[2], 10);
    ll[0] = s_vh.lists; ll[1] = s_vh.lverts; ll[2] = s_vh.llong;
    { static long long tp, to, tk;
      if (s_tcs.pieces != tp || s_tcs.own != to) fprintf(stderr, "[tex-help] per 5s: %lld pieces of new textures by the helper, %lld by the draw thread, %lld checks%c", s_tcs.pieces - tp, s_tcs.own - to, s_tcs.checks - tk, 10);
      tp = s_tcs.pieces; to = s_tcs.own; tk = s_tcs.checks; }
    fprintf(stderr, "[vtx-help] per 5s (LD_VTX_HELP=%d): positions %lld, whole %lld draws, %lld vertices; queue full %lld; joins with work left %lld, waited in "
                    "%lld, %lld kcycles; done by the draw thread %lld; labels %lld; woken %lld in all%c", g_ld_vtx_help, s_vh.pos - l[0], s_vh.whole - l[1], s_vh.verts - l[2],
            s_vh.full - l[3], s_vh.joins - l[4], s_vh.waits - l[5], (long long)((s_vh.wait_tsc - lt) / 1000u), s_vh.stolen - l[6], s_vh.labels - l[7], s_vh.wakes, 10);
    l[7] = s_vh.labels;
    l[0] = s_vh.pos; l[1] = s_vh.whole; l[2] = s_vh.verts; l[3] = s_vh.full; l[4] = s_vh.joins; l[5] = s_vh.waits; l[6] = s_vh.stolen; lt = s_vh.wait_tsc;
}
