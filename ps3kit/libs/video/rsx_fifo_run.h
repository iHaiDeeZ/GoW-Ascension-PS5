/*
 * ps3recomp - W2_FRUN: the walk's common packets in one loop. Part of rsx_live_draw.c (included after
 * rsx_live_draw_method_run); the walk itself is cellGcmSys.c gcm_rsx_process_fifo_unlocked, which calls
 * rsx_live_draw_fifo_run at the top of its loop.
 *
 * WHY. In God of War: Ascension's third area the walk reads some 7,700 constant, 2,000 NOP and 730 program packets a
 * frame, and between them the state packets of one to three words (their number was never logged; W2_PKSTATS=1 does).
 * Each paid for the same frame around the work: put, the budget, the IO table, the park, the step trace and the read
 * position loaded from memory and stored back, the header decoded against every kind of word, the packet's own tests
 * (special methods, W2_FIFO's classes, W2_RUN's), then one or two calls. Here those values stay in registers from one
 * packet to the next, one table lookup says what a method is, and the register file is written in place.
 *
 * WHAT IT TAKES, all on subchannel 0 with the packet in one mapped 1 MB IO page:
 *   - registers that are only stored (rsx_dsp_kind_p PLAIN), any count: seen + 1, the change counters, the value
 *     (as rsx_dispatch_method_w2_inl), and the texture-offset note of rsx_live_draw_method;
 *   - NOP packets of any length, the constant window from its slot word on, the program window from its first word:
 *     what rsx_dispatch_w2_nop_run / _const_run / _prog_run do;
 *   - BEGIN_END, the draw words, the clear, vertex constants, 0x17CC: the walk's own call, rsx_live_draw_method_run;
 *   - CLEAR_REPORT_VALUE (0x17C8): rsx_live_draw_method, as the walk;
 *   - with GCM_REPORT_FAST the ZPASS reports, done by cellGcmSys.c (gcm_walk_fast.h);
 *   - empty words (0).
 * Everything else ends the run before the packet, with nothing of it done, and the walk's own code takes it: jumps,
 * calls, flip words, other subchannels, 0x50, 0x64, 0x68, 0x6C, 0x1A8, the labels 0x1D6C / 0x1D70 / 0x1D74, a packet
 * that crosses a page, a method with count 0, a constant slot past the file, forms the W2_FIFO functions refuse.
 *
 * WHAT STAYS EXACTLY: the order of every call that anything outside the walk can see, one budget unit per packet, the
 * step trace, last_ring for headers below put, and g_gcm_walk_line (read position, last argument's EA, trace index),
 * written back before each of those calls and at the end of a run. The walk's gates (w2_fifo_gates, the W2_* cuts, the
 * dispatcher's tables) are read again after each such call.
 *
 * MEASURED on a PC only (the title's own code on a made-up stream of 30 packets, 112 words a draw; draws stubbed): 2,500
 * draws 1.77 ms -> 0.82 ms, with W2_FRUN=0 as before. The label releases taken here too: 0.03 ms, left out.
 *
 * W2_MERGE (v01.08; default on; the lab's "sw merge 0|1"): the light and shadow passes send their screen tiles as triangles in the FIFO itself,
 * each with a BEGIN_END of its own (chapter 22's opening: 400-520 draws of one triangle a frame), and between two of them only registers
 * written with the value they already have. Two groups of whole triangles (or quads) with no change in between are one group: the RSX draws
 * the same primitives in the same order. So at an END the packets behind it are looked at (fr_merge), up to the next group's first inline word,
 * and if nothing in them changes anything the walk goes on there: no END, no BEGIN. =0: a draw for each, as before.
 *
 * W2_FRUN=0: off. W2_FRUN=2: the check (rsx_live_draw_fifo_check below). W2_FRUN_STATS=1: the [frun] line every 5 s.
 */

/* ---- one table lookup per method ---- */
volatile int g_ld_ahead = -1;   /* LD_MESH_AHEAD (fr_ahead) */
enum { FRC_CALL = 0,   /* rsx_live_draw_method_run, if the walk would call it (fr_run_ok) */
       FRC_NOP, FRC_CONST, FRC_PROG, FRC_OCCLR, FRC_REPORT, FRC_MESH, FRC_WALK };
typedef struct {
    u8 run;                    /* registers in a row that are only stored, from this one on (at most 255) */
    u8 cls;                    /* where run does not cover the packet: FRC_* */
    u8 note;                   /* RSX_DSP_NOTE_*: what a changed value counts in */
    u8 pad_;
} fr_entry;
static struct __attribute__((aligned(64))) {   /* read for every packet, written by fr_build alone: lines of its own */
    fr_entry m[0x801];
    unsigned rev;              /* the dispatcher's rsx_dsp_table_rev the entries were made from (0: none yet) */
    int ready;                 /* the dispatcher takes NOP / constant / program packets whole */
} s_frt __attribute__((used));

/* why a run ended; [frun] names them */
enum { FRX_PUT, FRX_BUDGET, FRX_UNMAPPED, FRX_WORD, FRX_PAGE, FRX_COUNT0, FRX_METHOD, FRX_REPORT, FRX_FORM,
       FRX_CONST, FRX_GATE, FRX_CALL, FRX_N };
static const char* const s_frx_name[FRX_N] = { "put", "budget", "unmapped", "jump/flip/subchannel", "page end", "count 0",
    "method", "report", "form", "constant slot", "gate", "call" };
/* counters, the walking thread's own lines */
static struct __attribute__((aligned(64))) { long long runs, packets, calls, reports, off, why[FRX_N]; } s_frs __attribute__((used));
volatile int g_w2_frun = -1;         /* W2_FRUN, gcm_walk.h (-1: not read yet, w2_ab_init) */
static int s_frun_stats;             /* W2_FRUN_STATS=1 */
static int s_frun_every = 32;        /* W2_FRUN_EVERY=<n>: W2_FRUN=2 starts a check at one packet in n */
static struct __attribute__((aligned(64))) { long long checks, packets, bad, raced, cut; } s_frc __attribute__((used));

__attribute__((noinline)) static void fr_build(void)
{
    u8 kind[0x800], note[0x800];
    const unsigned rev = __atomic_load_n(&rsx_dsp_table_rev, __ATOMIC_ACQUIRE);
    s_frt.ready = rsx_dispatch_w2_export(kind, note, 0x800u);
    memset(&s_frt.m[0x800], 0, sizeof s_frt.m[0]);
    for (int i = 0x7FF; i >= 0; i--) {
        const u32 m = (u32)i << 2;
        u8 c = FRC_CALL;
        if (m == 0x50u || m == 0x64u || m == 0x68u || m == 0x6Cu || m == 0x1A8u ||
            m == 0x1D6Cu || m == 0x1D70u || m == 0x1D74u) c = FRC_WALK;
        else if (m == 0x1800u) c = FRC_REPORT;
        else if (m == 0x17C8u) c = FRC_OCCLR;
        else if (m == 0x0100u) c = FRC_NOP;
        else if (m == 0x1EFCu) c = FRC_CONST;
        else if (m == 0x0B80u) c = FRC_PROG;
        else if (kind[i] == 0 && m == 0x1714u) c = FRC_MESH;   /* the number of a kept mesh's instance (fr_ahead): only stored, in the switch */
        else if (kind[i] == 0 && m != 0x17CCu) {   /* 0x17CC: ld_oc_method's */
            const u8 n = s_frt.m[i + 1].run;
            s_frt.m[i] = (fr_entry){ n < 255 ? (u8)(n + 1) : 255, FRC_CALL, note[i], 0 };
            continue;
        }
        s_frt.m[i] = (fr_entry){ 0, c, note[i], 0 };
    }
    if (g_ld_ahead < 0) { const char* e = getenv("LD_MESH_AHEAD"); g_ld_ahead = !(e && *e == '0'); }
    s_frt.rev = rev;
}

/* The gates of the calls the loop stands in for: rsx_live_draw_method's plain path, w2_fifo_gates, the walk's own
 * (g_w2_fifo_act, g_w2_run_act, no W2_PKSTATS, no W2_FIFO_VERIFY), the tables current, and the switch. */
static inline int fr_gates(int mode)
{
    return __builtin_expect(g_w2_frun == mode && g_w2_lean_act && g_w2_fifo_act && g_w2_run_act && g.ready && s_frt.ready &&
                            s_frt.rev == rsx_dsp_table_rev && s_oc.on >= 0 && s_oc.trace_frame < 0 &&
                            !(s_w2_lm_trace | g_ld_movie_mode | g_ld_movie_composite_ui | g_ld_debug_layer_enabled |
                              g_w2_fifo_verify | g_w2_pkstats), 1);
}
/* Would the walk give this packet to rsx_live_draw_method_run? Not a packet W2_FIFO's functions are asked first (NOP,
 * constant and program window, four words or more), and not one that holds a method the walk acts on itself. */
static inline int fr_run_ok(u32 ni, u32 m, u32 count)
{
    if (count >= 4u && (m == 0x0100u || (m >= 0x1EFCu && m < 0x1F80u) || (m >= 0x0B80u && m < 0x0C00u))) return 0;
    static const u32 sp[7] = { 0x50u, 0x1A8u, 0x17C8u, 0x1800u, 0x1D6Cu, 0x1D70u, 0x1D74u };
    const u32 last = ni ? m : m + (count - 1u) * 4u;
    for (int k = 0; k < 7; k++) if (sp[k] >= m && sp[k] <= last) return 0;
    return !(m == 0x64u || m == 0x68u || m == 0x6Cu);
}

/* ---- the register file and what goes with it: the live one, or W2_FRUN=2's copy ---- */
typedef struct {
    rsx_dispatch* r;
    unsigned *pso, *pso_last, *stable, *vp_gen, *bind, *bind_last, *raster, *cgen;
    u32* texoff;                              /* g_ld_texoff_ea */
    volatile long long *pk, *words;           /* g_w2_fifo_pk, g_w2_fifo_words */
    gcm_walk_line* at;
    u32 *tr_off, *tr_w;
} fr_file;

/* The walk's word reads (vm_read32): one load. */
static inline __attribute__((always_inline)) u32 fr_be32(const u8* p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
/* dsp_pso_note for a register whose value changes. The counters are read and written in memory each time (volatile):
 * held in registers over a packet they cost the loop its other values. */
static inline __attribute__((always_inline)) void fr_note(const fr_file* f, u32 idx)
{
    const u32 n = s_frt.m[idx].note;
    if (!n) return;
    if (n & RSX_DSP_NOTE_PSO) {
        *(volatile unsigned*)f->pso += 1u; *(volatile unsigned*)f->pso_last = idx;
        *(volatile unsigned*)f->stable += (n >> 1) & 1u;
    }
    if (n & RSX_DSP_NOTE_BIND) { *(volatile unsigned*)f->bind += 1u; *(volatile unsigned*)f->bind_last = idx; }
    if (__builtin_expect(n & (RSX_DSP_NOTE_RASTER | RSX_DSP_NOTE_VPGEN), 0)) {
        *(volatile unsigned*)f->raster += (n >> 3) & 1u; *(volatile unsigned*)f->vp_gen += (n >> 4) & 1u;
    }
}
static inline __attribute__((always_inline)) __m128i fr_be4(const u8* p)
{
    return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p),
                            _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
}
static inline __attribute__((always_inline)) void fr_seen4(u32* s)
{
    _mm_storeu_si128((__m128i*)s, _mm_add_epi32(_mm_loadu_si128((const __m128i*)s), _mm_set1_epi32(1)));
}
/* one register, stored only (rsx_dispatch_method_w2_inl) */
static inline __attribute__((always_inline)) void fr_plain1(const fr_file* f, u32 i, const u8* p)
{
    const u32 arg = fr_be32(p);
    f->r->seen[i]++;
    if (f->r->regs[i] != arg) { f->r->regs[i] = arg; fr_note(f, i); }
}
/* count of them from mi on */
static inline __attribute__((always_inline)) void fr_plain(const fr_file* f, u32 mi, u32 count, const u8* p)
{
    u32* const regs = f->r->regs;
    u32 i = mi; const u32 end = mi + count;
    for (; i + 4u <= end; i += 4u, p += 16) {
        const __m128i v = fr_be4(p);
        u32 d = (u32)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(v, _mm_loadu_si128((const __m128i*)&regs[i])))) ^ 15u;
        fr_seen4(&f->r->seen[i]);
        if (d) {
            _mm_storeu_si128((__m128i*)&regs[i], v);
            do { fr_note(f, i + (u32)__builtin_ctz(d)); d &= d - 1u; } while (d);
        }
    }
    for (; i < end; i++, p += 4) fr_plain1(f, i, p);
}
/* a slot word and n vec4s (rsx_dispatch_w2_const_run; the slots are in the file) */
static inline __attribute__((always_inline)) void fr_const(const fr_file* f, u32 id, u32 n, const u8* p)
{
    u32 i = 0x1EFCu >> 2;
    u32* const regs = f->r->regs; u32* const seen = f->r->seen;
    __m128i ne = _mm_setzero_si128();
    seen[i]++; regs[i] = id; i++;
    for (u32 k = 0; k < n; k++, i += 4u, p += 16) {
        const __m128i v = fr_be4(p);
        __m128i* const c = (__m128i*)f->r->constants[id + k];
        ne = _mm_or_si128(ne, _mm_xor_si128(v, _mm_loadu_si128(c)));
        _mm_storeu_si128(c, v);
        _mm_storeu_si128((__m128i*)&regs[i], v);
        fr_seen4(&seen[i]);
    }
    if (!_mm_testz_si128(ne, ne)) ++*f->cgen;   /* LD_CB_GEN: once for the packet, as there */
}
/* n whole program instructions into the window from its first word (rsx_dispatch_w2_prog_run; the slots are in the file) */
static inline __attribute__((always_inline)) void fr_prog(const fr_file* f, u32 n, const u8* p)
{
    u32 i = 0x0B80u >> 2, words = 0;
    u32* const regs = f->r->regs; u32* const seen = f->r->seen;
    u32* const load = &regs[0x1E9Cu >> 2];
    u32* vp = &f->r->vp[*load * 4u];
    for (u32 k = 0; k < n; k++, i += 4u, vp += 4, p += 16) {
        const __m128i v = fr_be4(p);
        const u32 d = (u32)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(v, _mm_loadu_si128((const __m128i*)vp)))) ^ 15u;
        if (d) { words += (u32)__builtin_popcount(d); _mm_storeu_si128((__m128i*)vp, v); }
        _mm_storeu_si128((__m128i*)&regs[i], v);
        fr_seen4(&seen[i]);
    }
    *load += n;
    if (words && rsx_dsp_pso_epoch_on) {
        *f->pso += words; *f->vp_gen += words; *f->stable += words; *f->bind += words;
        *f->pso_last = 0x0B80u >> 2;
    }
}

/* W2_MERGE: the group at hand ends with the packet at off (BEGIN_END 0). Returns the offset of the next group's first INLINE_ARRAY packet when
 * the packets up to there change nothing, and how many they are (*n, this one included), or 0. lim: as in the loop below. */
volatile int g_w2_merge = -1;
static struct __attribute__((aligned(64))) { long long merged, looked, differ, form; } s_frm __attribute__((used));
#define FR_MERGE_LOOK 12u
static __attribute__((noinline)) u32 fr_merge(const rsx_dispatch* r, const u8* base, u32 off, u32 lim, u32 room, u32* n)
{
    if (g_w2_merge < 0) { const char* e = getenv("W2_MERGE"); g_w2_merge = !(e && *e == '0'); }
    if (!g_w2_merge || dc.n_arr || dc.n_idx || dc.n_packets || !r->in_begin_end || r->inline_len > RSX_DSP_INLINE_MAX_BYTES - 8192u) return 0;
    const u32 prim = r->current_primitive, per = prim == 5u ? 3u : prim == 8u ? 4u : 0u;   /* TRIANGLES, QUADS */
    if (!per) return 0;
    s_frm.looked++;
    u32 o = off + 8u, k = 1;
    for (; k < FR_MERGE_LOOK && k + 1u < room; k++) {
        if (o + 8u > lim) return 0;
        const u32 w = fr_be32(base + o), count = (w >> 18) & 0x7FFu, mi = (w >> 2) & 0x7FFu, ni = w & 0x40000000u;
        if ((w & 0xA003E003u) || !count) { s_frm.form++; return 0; }
        const u32 next = o + 4u + count * 4u;
        const u8* const p = base + o + 4u;
        if (next + 4u > lim) return 0;
        if (mi == 0x1808u >> 2) {
            if (count != 1u || fr_be32(p) != prim) { s_frm.form++; return 0; }
            const u32 d = fr_be32(base + next), dn = (d >> 18) & 0x7FFu;   /* the inline words behind it */
            if ((d & 0xE003FFFFu) != 0x40001818u || !dn || next + 4u + dn * 4u > lim) { s_frm.form++; return 0; }
            u32 at[RSX_DSP_NUM_VERTEX_ATTR];
            const u32 stride = rsx_vertex_inline_layout(r, at);
            if (!stride || r->inline_len % (stride * per)) { s_frm.form++; return 0; }   /* a group with a rest: the RSX drops it */
            *n = k + 1u;
            s_frm.merged++;
            return next;
        }
        if (((ni ? 1u : count) > s_frt.m[mi].run && !(mi == 0x1714u >> 2 && count == 1u)) || (mi < (0x1C00u >> 2) && mi + count > (0x1A00u >> 2))) { s_frm.form++; return 0; }   /* not only stored; the texture offsets' notes */
        for (u32 i = 0; i < count; i++) if (r->regs[mi + (ni ? 0u : i)] != fr_be32(p + i * 4u)) { s_frm.differ++; return 0; }
        o = next;
    }
    return 0;
}
static void fr_merge_report(void)   /* W2_MERGE_STATS=1: a line every 5 s */
{
    static int on = -1; static long long l[4];
    if (on < 0) { const char* e = getenv("W2_MERGE_STATS"); on = e && *e && *e != '0'; }
    if (on) fprintf(stderr, "[merge] per 5s (W2_MERGE=%d): inline groups looked behind %lld, joined with the next %lld; a register changes %lld, something else between %lld%c", g_w2_merge,
                    s_frm.looked - l[0], s_frm.merged - l[1], s_frm.differ - l[2], s_frm.form - l[3], 10);
    l[0] = s_frm.looked; l[1] = s_frm.merged; l[2] = s_frm.differ; l[3] = s_frm.form;
}
/* The loop. check: W2_FRUN=2's run on the copy: it ends before the first word that would call anything. Returns the
 * budget left (one unit a packet). f->at holds the walk's position on entry and on return.
 * In registers: off (the offset in the IO page of the packet at hand) and ti (the trace index, one a header). The
 * other two words of the line follow from them, so no packet writes them (FR_SYNC): the last argument's EA is the word
 * before off, last_ring the last header's offset (the trace has it) + 4 while the stretch lies below put. */
#define FR_SYNC() do { if (ti != ts) { ts = ti; mea = ea0 + off - 4u; if (below) last = tr_off[(ti - 1u) & 63u] + 4u; } } while (0)
/* the walk's line as the walk has it while it handles the packet at off: before every call */
#define FR_CALL(ea) do { FR_SYNC(); at->getoff = io0 + off; at->method_ea = (ea); at->tr_i = ti + 1u; \
                         if (below) last = io0 + off + 4u; at->last_ring = last; } while (0)
/* v01.09: a draw of a kept mesh needs its instance and its block's header, two lines that a job on another core has just written, and waited for
 * both (3 % of this thread in chapter 22's opening). The packet that names the instance comes well before the draw: the header is fetched there,
 * and the next draw's instance, found a little further on in the stream. LD_MESH_AHEAD=0 (the lab's "sw ahead 0|1"): off, with fr_walk's own
 * fetch of the stream's lines. */
static inline __attribute__((always_inline, target("avx2"))) void fr_ahead(const u8* p, const u8* vm)
{
    if (g_ld_ahead <= 0 || !g_ld_mesh_up) return;
    const u32 tag = fr_be32(p);
    if ((tag & 0xF0000000u) != LD_MESH_TAG) return;
    const ld_mesh_inst* const t = &g_ld_mesh_inst[(tag & 0x0FFFFFFFu) % LD_MESH_INSTS];
    const u32 at = t->off;
    if (at < LD_MESH_BYTES) { _mm_prefetch((const char*)(vm + LD_MESH_EA + at), _MM_HINT_T0); _mm_prefetch((const char*)(vm + LD_MESH_EA + at + 64u), _MM_HINT_T0); }
    if (((uintptr_t)p & 0xFFFFFu) > 0x100000u - 1088u) return;                 /* (not over the page's end) */
    const __m256i want = _mm256_set1_epi32((int)0x14170400);                   /* 0x00041714: one word for 0x1714 */
    for (const u8* q = p + 4; q < p + 1028; q += 32) {
        const u32 m = (u32)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(_mm256_loadu_si256((const __m256i*)q), want)));
        if (!m) continue;
        const u32 next = fr_be32(q + 4u * (u32)__builtin_ctz(m) + 4u);
        if ((next & 0xF0000000u) == LD_MESH_TAG) _mm_prefetch((const char*)&g_ld_mesh_inst[(next & 0x0FFFFFFFu) % LD_MESH_INSTS], _MM_HINT_T0);
        return;
    }
}
static inline __attribute__((always_inline)) int fr_walk(const fr_file* f, const gcm_frun_ctx* c, u32 put, int budget,
                                                         const int check, u32* why_out)
{
    extern uint8_t* vm_base;
    gcm_walk_line* const at = f->at;
    const u8* const vm = vm_base; const int ahead = g_ld_ahead > 0;
    u32* const tr_off = f->tr_off; u32* const tr_w = f->tr_w;
    u32 get = at->getoff, ti = at->tr_i, last = at->last_ring, mea = at->method_ea, why;
    const u32 te = ti + (u32)budget;   /* the trace index at which the budget is gone */
    for (;;) {                         /* a stretch: in one IO page, its headers all below put or all behind it */
        if (get == put) { why = FRX_PUT; break; }
        if (__builtin_expect(ti == te, 0)) { why = FRX_BUDGET; break; }
        const u32 pg = c->io_page[get >> 20];
        if (__builtin_expect(pg == 0xFFFFu || !pg, 0)) { why = FRX_UNMAPPED; break; }
        const u32 io0 = get & 0xFFF00000u, ea0 = pg << 20;
        const u8* const base = vm + ea0;
        const int below = get < put;
        const u32 lim = below && put - io0 < 0x100000u ? put - io0 : 0x100000u;
        u32 off = get - io0, ts = ti;   /* ts: the trace index mea and last belong to */
        do {
            const u32 w = fr_be32(base + off);
            if (__builtin_expect(w & 0xA003E003u, 0)) { why = FRX_WORD; goto out; }   /* jump, call, return, flip word, other subchannel */
            const u32 count = (w >> 18) & 0x7FFu, mi = (w >> 2) & 0x7FFu, ni = w & 0x40000000u;
            const u32 next = off + 4u + count * 4u;
            const u8* const p = base + off + 4u;
            if (ahead) _mm_prefetch((const char*)p + 640, _MM_HINT_T0);
            if (__builtin_expect(!count, 0)) {
                if (w) { why = FRX_COUNT0; goto out; }
                /* empty words (0: a packet of no arguments): the walk steps over each, one budget unit and one trace entry */
                FR_SYNC();
                do { tr_off[ti & 63u] = io0 + off; tr_w[ti & 63u] = 0u; ti++; off += 4u; }
                while (off < lim && ti != te && !fr_be32(base + off));
                if (below) last = io0 + off;
                ts = ti;   /* the last argument's EA stays */
                continue;
            }
            if (__builtin_expect(next > 0x100000u, 0)) { why = FRX_PAGE; goto out; }
            tr_off[ti & 63u] = io0 + off; tr_w[ti & 63u] = w;   /* the walk's step trace (written again by the walk if the packet is its own) */
            if (__builtin_expect(count <= s_frt.m[mi].run, 1)) {
                if (count == 1u) {
                    fr_plain1(f, mi, p);
                    if (mi - (0x1A00u >> 2) < 0x80u && !(mi & 7u)) f->texoff[(mi - (0x1A00u >> 2)) >> 3] = ea0 + off + 4u;   /* rsx_live_draw_method's texture-offset note */
                } else {
                    if (__builtin_expect(ni, 0)) goto call;
                    fr_plain(f, mi, count, p);
                    if (mi < (0x1C00u >> 2) && mi + count > (0x1A00u >> 2))
                        for (u32 i = (0u - mi) & 7u; i < count; i += 8u) {   /* one register in eight */
                            const u32 t = mi + i - (0x1A00u >> 2);
                            if (t < 0x80u) f->texoff[t >> 3] = ea0 + off + 4u + i * 4u;
                        }
                }
            } else switch (s_frt.m[mi].cls) {
            case FRC_NOP:   /* whatever its length: only the last word's value stays */
                if (!ni && count != 1u) { why = FRX_FORM; goto out; }
                f->r->seen[0x0100u >> 2] += count;
                f->r->regs[0x0100u >> 2] = fr_be32(base + next - 4u);
                f->pk[count >= 4u]++; f->words[count >= 4u] += count;
                break;
            case FRC_MESH:
                if (count != 1u) goto call;
                fr_plain1(f, mi, p);
                fr_ahead(p, vm);
                break;
            case FRC_CONST: {
                if (ni || (count & 3u) != 1u || count > 33u || count < 5u) goto call;
                const u32 id = fr_be32(p), n = count >> 2;
                if (id >= RSX_DSP_NUM_CONSTANTS || id + n > RSX_DSP_NUM_CONSTANTS) { why = FRX_CONST; goto out; }
                fr_const(f, id, n, p + 4);
                f->pk[2]++; f->words[2] += count;
                break; }
            case FRC_PROG:
                if (ni || (count & 3u) || count > 32u || f->r->regs[0x1E9Cu >> 2] > RSX_DSP_VP_INSTR - (count >> 2)) goto call;
                fr_prog(f, count >> 2, p);
                f->pk[3]++; f->words[3] += count;
                break;
            case FRC_CALL: call:
                if (count != 1u && !fr_run_ok(ni, mi << 2, count)) { why = FRX_FORM; goto out; }   /* one word: its class says so */
                if (check) { why = FRX_CALL; goto out; }
                if (mi == 0x1808u >> 2 && count == 1u && f->r->inline_len && !fr_be32(p)) {   /* W2_MERGE */
                    u32 n; const u32 to = fr_merge(f->r, base, off, lim, te - ti, &n);
                    if (to) {
                        for (u32 o = off, k = 0; k < n; k++, o += 4u + ((fr_be32(base + o) >> 18) & 0x7FFu) * 4u) { tr_off[(ti + k) & 63u] = io0 + o; tr_w[(ti + k) & 63u] = fr_be32(base + o); }
                        ti += n; off = to;
                        continue;
                    }
                }
                FR_CALL(mea);
                rsx_live_draw_method_run(mi << 2, ni ? 0u : 4u, ea0 + off + 4u, count);
                s_frs.calls++;
                goto called;
            case FRC_OCCLR:   /* CLEAR_REPORT_VALUE: the walk calls rsx_live_draw_method (its own part is GCM_ZPASS_INC's) */
                if (count != 1u || !c->oc_clear) { why = FRX_FORM; goto out; }
                if (check) { why = FRX_CALL; goto out; }
                FR_CALL(ea0 + off + 4u);
                rsx_live_draw_method(0x17C8u, fr_be32(p));
                s_frs.calls++;
                goto called;
            case FRC_REPORT:
                if (count != 1u) { why = FRX_FORM; goto out; }
                if (check) { why = FRX_CALL; goto out; }
                FR_CALL(mea);
                if (!c->report(fr_be32(p), ea0 + off + 4u)) { why = FRX_REPORT; goto out; }   /* nothing done: the walk's (last_ring already stands as it sets it) */
                s_frs.reports++;
                goto called;
            called:   /* the call may have changed anything: the walk reads its state and its gates again for the next packet */
                ts = ++ti; mea = at->method_ea;
                if (__builtin_expect(at->getoff != io0 + off || c->io_page[io0 >> 20] != pg || !fr_gates(1), 0)) {
                    get = at->getoff + 4u + count * 4u;
                    why = FRX_GATE; goto done;
                }
                off = next;
                continue;
            default:
                why = FRX_METHOD; goto out;
            }
            ti++;
            off = next;
        } while (off < lim && ti != te);
        FR_SYNC();
        get = io0 + off;
        continue;
    out:
        FR_SYNC();
        get = io0 + off;
        break;
    }
done:
    at->getoff = get; at->method_ea = mea; at->tr_i = ti; at->last_ring = last;
    *why_out = why;
    return (int)(te - ti);
}
#undef FR_SYNC
#undef FR_CALL

/* The walk's call: as many packets from g_gcm_walk_line.getoff on as the loop knows, at most budget. Returns the
 * budget left. Nothing done (the same budget back) while a gate is closed. */
int rsx_live_draw_fifo_run(const gcm_frun_ctx* c, u32 put, int budget)
{
    if (__builtin_expect(s_frt.rev != rsx_dsp_table_rev, 0)) fr_build();
    if (!fr_gates(1)) { s_frs.off++; return budget; }
    const fr_file f = { &g.rsx, &g_rsx_dsp_pso_epoch, &g_rsx_dsp_pso_last, &g_rsx_dsp_pso_stable, &g_rsx_dsp_vp_gen,
                        &g_rsx_dsp_bind_epoch, &g_rsx_dsp_bind_last, &g_rsx_dsp_raster_epoch, &g_rsx_dsp_const_gen,
                        g_ld_texoff_ea, g_w2_fifo_pk, g_w2_fifo_words, &g_gcm_walk_line, c->tr_off, c->tr_w };
    u32 why;
    const int left = fr_walk(&f, c, put, budget, 0, &why);
    s_frs.runs++; s_frs.packets += budget - left; s_frs.why[why]++;
    return left;
}

/* ---- W2_FRUN=2: the walk and the loop, compared ----
 * The walk goes packet by packet as with W2_FRUN=0 and is what counts. At one packet in W2_FRUN_EVERY the register
 * file, the counters and the walk's position are copied, the loop runs on the copy (up to the next word that calls
 * something, or that is the walk's own), and when the walk has done as many packets the two are compared: regs[] and
 * seen[] of subchannel 0, the program, the constants, the eight change counters, the texture-offset notes, W2_FIFO's
 * counts, the read position, the last argument's EA, last_ring, the trace and its index. Not compared here: the calls
 * themselves (the walk makes them, alone). A stretch whose FIFO words changed between the two reads is "raced". */
enum { FC_EP = 8 };
static struct {
    rsx_dispatch* r;
    unsigned ep[FC_EP];
    u32 texoff[16];
    volatile long long pk[4], words[4];
    gcm_walk_line at;
    u32 tr_off[64], tr_w[64];
    u32 from, start, to, why;     /* the trace index and the read position at its start, the read position at its end */
    u64 fifo;
    int open, since;
} s_fc;
static void fc_live_ep(unsigned* e)
{
    e[0] = g_rsx_dsp_pso_epoch; e[1] = g_rsx_dsp_pso_last; e[2] = g_rsx_dsp_pso_stable; e[3] = g_rsx_dsp_vp_gen;
    e[4] = g_rsx_dsp_bind_epoch; e[5] = g_rsx_dsp_bind_last; e[6] = g_rsx_dsp_raster_epoch; e[7] = g_rsx_dsp_const_gen;
}
static u64 fc_fifo_hash(const gcm_frun_ctx* c, u32 from, u32 to)
{
    extern uint8_t* vm_base;
    u64 h = 0xCBF29CE484222325ull;
    for (u32 io = from; io != to; io += 4u) {
        const u32 pg = c->io_page[io >> 20];
        u32 w = 0;
        if (pg != 0xFFFFu) memcpy(&w, vm_base + ((pg << 20) | (io & 0xFFFFFu)), 4);
        h = (h ^ w) * 0x100000001B3ull;
    }
    return h;
}
static const char* fc_diff(u32* at)
{
    const u32* const a[4] = { g.rsx.regs, g.rsx.seen, g.rsx.vp, g.rsx.constants[0] };
    const u32* const b[4] = { s_fc.r->regs, s_fc.r->seen, s_fc.r->vp, s_fc.r->constants[0] };
    static const u32 n[4] = { 0x800u, 0x800u, RSX_DSP_VP_WORDS, RSX_DSP_NUM_CONSTANTS * 4u };
    static const char* const nm[4] = { "regs", "seen", "vp", "constants" };
    for (int k = 0; k < 4; k++)
        if (memcmp(a[k], b[k], n[k] * 4u))
            for (u32 i = 0; i < n[k]; i++) if (a[k][i] != b[k][i]) { *at = i; return nm[k]; }
    unsigned e[FC_EP]; fc_live_ep(e);
    for (u32 i = 0; i < FC_EP; i++) if (e[i] != s_fc.ep[i]) { *at = i; return "counter"; }
    for (u32 i = 0; i < 16u; i++) if (g_ld_texoff_ea[i] != s_fc.texoff[i]) { *at = i; return "texture offset EA"; }
    for (u32 i = 0; i < 4u; i++)
        if (g_w2_fifo_pk[i] != s_fc.pk[i] || g_w2_fifo_words[i] != s_fc.words[i]) { *at = i; return "W2_FIFO count"; }
    const gcm_walk_line* const l = &g_gcm_walk_line;
    if (l->getoff != s_fc.at.getoff) { *at = s_fc.at.getoff; return "read position"; }
    if (l->method_ea != s_fc.at.method_ea) { *at = s_fc.at.method_ea; return "argument EA"; }
    if (l->last_ring != s_fc.at.last_ring) { *at = s_fc.at.last_ring; return "last_ring"; }
    return NULL;
}
static void fc_close(const gcm_frun_ctx* c)
{
    s_fc.open = 0;
    if (g_gcm_walk_line.tr_i != s_fc.at.tr_i || !fr_gates(2)) { s_frc.cut++; return; }
    s_frc.checks++; s_frc.packets += s_fc.at.tr_i - s_fc.from;
    u32 at = 0;
    const char* what = fc_diff(&at);
    for (u32 i = 0; !what && i < 64u; i++)   /* the entry after the last holds the header the loop stopped at */
        if (i != (s_fc.at.tr_i & 63u) && (c->tr_off[i] != s_fc.tr_off[i] || c->tr_w[i] != s_fc.tr_w[i])) { at = i; what = "trace"; }
    if (!what) return;
    if (fc_fifo_hash(c, s_fc.start, s_fc.to) != s_fc.fifo) { s_frc.raced++; return; }
    s_frc.bad++;
    if (s_frc.bad <= 12)
        fprintf(stderr, "[frun] MISMATCH %s[0x%X]: %u packets to get=0x%X (then: %s)%c", what, at,
                s_fc.at.tr_i - s_fc.from, s_fc.at.getoff, s_frx_name[s_fc.why], 10);
}
/* Called where rsx_live_draw_fifo_run would be: before the walk reads the header at g_gcm_walk_line.getoff. */
void rsx_live_draw_fifo_check(const gcm_frun_ctx* c, u32 put, int budget)
{
    extern uint8_t* vm_base;
    const gcm_walk_line* const l = &g_gcm_walk_line;
    if (s_fc.open) {
        if ((s32)(s_fc.at.tr_i - l->tr_i) > 0) return;   /* the walk is still inside the stretch */
        fc_close(c);
    }
    if (s_frt.rev != rsx_dsp_table_rev) fr_build();
    if (++s_fc.since < s_frun_every || !fr_gates(2)) return;
    {   /* the first packet must be one the loop does alone */
        const u32 pg = c->io_page[l->getoff >> 20];
        if (pg == 0xFFFFu || !pg) return;
        const u32 w = w2_be32(vm_base + ((pg << 20) | (l->getoff & 0xFFFFFu))), k = s_frt.m[(w >> 2) & 0x7FFu].cls;
        if ((w & 0xA003E003u) || (((w >> 18) & 0x7FFu) > s_frt.m[(w >> 2) & 0x7FFu].run && k != FRC_NOP && k != FRC_CONST && k != FRC_PROG)) return;
    }
    if (!s_fc.r && !(s_fc.r = (rsx_dispatch*)calloc(1, sizeof *s_fc.r))) return;
    memcpy(s_fc.r->regs, g.rsx.regs, 0x800u * 4u);
    memcpy(s_fc.r->seen, g.rsx.seen, 0x800u * 4u);
    memcpy(s_fc.r->vp, g.rsx.vp, sizeof g.rsx.vp);
    memcpy(s_fc.r->constants, g.rsx.constants, sizeof g.rsx.constants);
    fc_live_ep(s_fc.ep);
    memcpy(s_fc.texoff, g_ld_texoff_ea, sizeof s_fc.texoff);
    for (int k = 0; k < 4; k++) { s_fc.pk[k] = g_w2_fifo_pk[k]; s_fc.words[k] = g_w2_fifo_words[k]; }
    s_fc.at = *l; s_fc.from = l->tr_i;
    memcpy(s_fc.tr_off, c->tr_off, sizeof s_fc.tr_off); memcpy(s_fc.tr_w, c->tr_w, sizeof s_fc.tr_w);
    const fr_file f = { s_fc.r, &s_fc.ep[0], &s_fc.ep[1], &s_fc.ep[2], &s_fc.ep[3], &s_fc.ep[4], &s_fc.ep[5], &s_fc.ep[6],
                        &s_fc.ep[7], s_fc.texoff, s_fc.pk, s_fc.words, &s_fc.at, s_fc.tr_off, s_fc.tr_w };
    (void)fr_walk(&f, c, put, budget, 1, &s_fc.why);
    if (s_fc.at.tr_i == s_fc.from) return;
    s_fc.start = l->getoff; s_fc.to = s_fc.at.getoff;
    s_fc.fifo = fc_fifo_hash(c, s_fc.start, s_fc.to);
    s_fc.open = 1; s_fc.since = 0;
}
/* The walk's loop has ended (W2_FRUN=2, or a stretch still open). */
void rsx_live_draw_fifo_check_end(const gcm_frun_ctx* c)
{
    if (s_fc.open) fc_close(c);
}

/* The [frun] line, with the [w2fifo] line every 5 s: under W2_FRUN_STATS=1 or W2_FRUN=2, or once a check has failed. */
static void fr_stats_line(void)
{
    static long long o[7 + FRX_N];
    const long long v[7] = { s_frs.runs, s_frs.packets, s_frs.calls, s_frs.reports, s_frs.off, s_frc.checks, s_frc.packets };
    static long long ob, oc[2];
    if (s_frun_stats || s_frc.bad || g_w2_frun == 2) {
        char b[512]; int n = 0; b[0] = 0;
        for (int k = 0; k < FRX_N; k++)
            if (s_frs.why[k] != o[7 + k] && n < (int)sizeof b - 40)
                n += snprintf(b + n, sizeof b - (size_t)n, " %s %lld", s_frx_name[k], s_frs.why[k] - o[7 + k]);
        fprintf(stderr, "[frun] per 5s (W2_FRUN=%d): %lld runs, %lld packets, %lld calls, %lld reports; gate closed "
                        "at %lld entries; runs ended at:%s | check: %lld stretches, %lld packets, %lld mismatches (total %lld), "
                        "%lld raced, %lld cut%c",
                g_w2_frun, v[0] - o[0], v[1] - o[1], v[2] - o[2], v[3] - o[3], v[4] - o[4], n ? b : " -",
                v[5] - o[5], v[6] - o[6], s_frc.bad - ob, s_frc.bad, s_frc.raced - oc[0], s_frc.cut - oc[1], 10);
    }
    for (int k = 0; k < 7; k++) o[k] = v[k];
    for (int k = 0; k < FRX_N; k++) o[7 + k] = s_frs.why[k];
    ob = s_frc.bad; oc[0] = s_frc.raced; oc[1] = s_frc.cut;
}
static void fr_env(void)   /* w2_ab_init */
{
    const char* e = getenv("W2_FRUN");
    if (g_w2_frun < 0) g_w2_frun = e && *e >= '0' && *e <= '2' ? *e - '0' : 1;
    e = getenv("W2_FRUN_STATS"); s_frun_stats = e && *e == '1';
    e = getenv("W2_FRUN_EVERY"); if (e && atoi(e) > 0) s_frun_every = atoi(e);
    fprintf(stderr, "[w2] W2_FRUN %d (the walk's common packets in one loop; 0: one by one, 2: both, compared)%c",
            g_w2_frun, 10);
}
