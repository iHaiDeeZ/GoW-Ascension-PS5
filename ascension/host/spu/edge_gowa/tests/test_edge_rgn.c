/* test_edge_rgn: the EDGE job's region (edge_gowa/edge_rgn.h, made by tools/spu_region.py) against the lifted module 218
 * on the states the game recorded, through the SPU runtime itself (edge_rt_host.h).
 *   test_edge_rgn <EBOOT.ELF> <capture folder> <mode> [...]
 *   states                          the recorded jobs, whole; every function of the region a recorded state fits, or one made from it
 *   fuzz [seed] [rounds] [entry]    the same with bits of the job's data, its registers and what it fetches changed
 *   irq [seed] [rounds]             the states as they are, the job's interrupt raised at one to three of its commands
 *   one <state> <rng>               one round of fuzz again, with what was changed
 *   time                            lifted against region, the best of many runs of each state
 *   turn [entry] [rounds]           the same with the states in turn, medians: the caches as between different jobs
 *   prof <file> <seconds> [entry]   the states of an entry over and over, with samples of where the time goes
 *   copy [rounds]                   the runtime's copy of a GET with its look for vertex programs (SPU_FRAG_HALF), old against new
 * Compared: the local store, the registers the calling convention keeps and 3, the channels' state, every command in its order with
 * what it wrote to main memory. Env: COV=<file> the blocks that ran, PLAIN=1 the other natives off, LIFTED=1 (prof) the region off,
 * WHERE=1 the places of the module a run wrote over. The stage driver (edge_gpu_light.c) is not in it: its two calls are stubs. */
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "spu_context.h"
#include "spu_iojrn.h"
#include "occl_rdiag.h"
#include "../../runtime/spu/spu_helpers.h"
#include "edge_hook.h"
/* the region again, in this file, with its blocks and its assumptions watched */
static uint8_t s_cov[0x10000]; static uint32_t s_bad_store;
static uint32_t s_block;
#define RGN_COV(pc) (s_cov[(pc) >> 2] = 1, s_block = (pc))
#define RGN_CHECK 1
#define RGN_TEST 1
void rgn_elsewhere_failed(uint32_t pc) { s_bad_store = pc; }
/* the region's own reads and writes of its stack: a read of a place nothing has been put in (by the region, a GET or a
 * function it calls). Some are the job's way (a quadword read to put single bytes in): those the recorded states make,
 * which are gone through first, are not counted */
static uint8_t s_def[0x1000]; static const uint8_t* s_frames; static long s_undef; static int s_learn; static uint32_t s_known[256]; static int s_nknown;
static void undef_at(uint32_t o)
{
    const uint32_t v = s_block << 12 | o; for (int i = 0; i < s_nknown; i++) if (s_known[i] == v) return;
    if (!s_learn) s_undef++; else if (s_nknown < 256) s_known[s_nknown++] = v;
}
static inline void rd_note(const uint8_t* p, uint32_t n) { const uintptr_t o = (uintptr_t)(p - s_frames); if (o < 0x1000u) for (uint32_t k = 0; k < n && o + k < 0x1000u; k++) if (!s_def[o + k]) { undef_at((uint32_t)o); break; } }
static inline void wr_note(const uint8_t* p, uint32_t n) { const uintptr_t o = (uintptr_t)(p - s_frames); if (o < 0x1000u) for (uint32_t k = 0; k < n && o + k < 0x1000u; k++) s_def[o + k] = 1; }
#define RGN_RD(p, n) rd_note(p, n)
#define RGN_WR(p, n) wr_note(p, n)
extern void spu_halt(spu_context*);
#define F(x) extern void jobmod_7868e9b847d1_e6D98_spu_func_0000##x(spu_context*);
F(51B0) F(E550) F(A880) F(73E0) F(F538) F(BBC8) F(D618) F(DCB0) F(CC98) F(9A60)
#include "spu_region.h"
/* what a function left to the lifted code writes into the frames of its callers (from the job's stack pointer up) */
static uint8_t s_was[0x1000];
static void ext_begin(spu_context* ctx) { if (s_frames) memcpy(s_was, s_frames, sizeof s_was); (void)ctx; }
static void ext_end(spu_context* ctx, uint32_t sp)
{ if (s_frames) for (uint32_t o = (uint32_t)(ctx->ls + (sp & SPU_LS_MASK) - s_frames); o < 0x1000u; o++) if (s_frames[o] != s_was[o]) s_def[o] = 1; }
#define rgn_direct(ctx, fn, ret) do { const uint32_t sp_ = ctx->gpr[1]._u32[0]; ext_begin(ctx); rgn_direct(ctx, fn, ret); ext_end(ctx, sp_); } while (0)
#define rgn_icall(ctx, pc, ret) do { const uint32_t sp_ = ctx->gpr[1]._u32[0]; ext_begin(ctx); rgn_icall(ctx, pc, ret); ext_end(ctx, sp_); } while (0)
#include "edge_gowa/edge_rgn.h"
#include "edge_rt_host.h"

static uint32_t s_entry, s_ret; static double s_dt; static int (*s_fn)(spu_context*); static int s_did;
static void entry(spu_context* ctx)
{
    const int32_t si = (int32_t)ctx->image_id; ctx->host_depth++; ctx->pc = s_entry; g_spu_trampoline_fn = spu_indirect_branch;
    const double t0 = rt_ns(); SPU_CALL_END(ctx, s_ret, si); s_dt = rt_ns() - t0;
}
static void entry_native(spu_context* ctx)
{ ctx->host_depth++; const double t0 = rt_ns(); s_did = s_fn(ctx); s_dt = rt_ns() - t0; ctx->host_depth--; ctx->pc = s_ret; g_spu_trampoline_fn = 0; }
/* only up to the function's last transfer */
static void entry_first(spu_context* ctx) { jobmod_7868e9b847d1_e6D98_spu_func_000051B0(ctx); g_spu_trampoline_fn = 0; }
static uint32_t s_uv, s_uc, s_ub, s_dec; static spu_context* s_cur; static int s_late, s_segv;
static int s_us = 20000; static void arm(int us);
static int s_acks[2];
#ifdef EDGE_GPU   /* the stage driver's hooks really skip (gpu_shim.c) */
extern void gpu_begin(int on), gpu_save(int k), gpu_report(void); extern int gpu_differ(void), gpu_at, gpu_what, gpu_lit; extern unsigned long long gpu_seed; static int s_gpu = 1;
#define GPU_BEGIN() gpu_begin(s_gpu)
#define GPU_SAVE(k) gpu_save(k)
#define GPU_DIFFER() (gpu_differ() ? 512 : 0)
#else
#define GPU_BEGIN() ((void)0)
#define GPU_SAVE(k) ((void)0)
#define GPU_DIFFER() 0
#endif
static void begin(void) { GPU_BEGIN(); rt_stop = 0; rt_raise = rt_irq ? rt_when[0] : 0; rt_raised = 0; rt_acks = 0; rt_dec = s_dec; rt_n = 0; rt_rings(s_uv, s_uc, s_ub); s_late = s_segv = 0; }
/* a run that never ends (odd data), or that leaves the tables: stopped, and not compared */
static void on_alarm(int n)
{
    if (!s_cur) { if (n == SIGALRM) return; signal(n, SIG_DFL); return; }
    /* the first alarm only asks: the run ends at its next command (nothing of the C library is cut short) */
    if (n == SIGALRM) { s_late = 1; if (!rt_stop) { rt_stop = 1; arm(20000); return; } } else s_segv = 1;
    spu_context* c = s_cur; s_cur = 0; c->status = SPU_STATUS_STOPPED_BY_HALT; spu_halt(c);
}
static void arm(int us) { struct itimerval t = { { 0, 0 }, { 0, us } }; setitimer(ITIMER_REAL, &t, 0); }
static int run(spu_context* c, uint32_t pc, uint32_t ret, int watched)
{
    s_entry = pc; s_ret = ret; begin(); if (watched) { s_cur = c; arm(s_us); }
    const int h = spu_run_with_halt(entry, c); if (watched) { s_cur = 0; arm(0); } return h;
}
static int run_native(spu_context* c, int (*fn)(spu_context*), uint32_t ret, int watched)
{
    s_fn = fn; s_ret = ret; begin(); if (watched) { s_cur = c; arm(s_us); }
    const int h = spu_run_with_halt(entry_native, c); if (watched) { s_cur = 0; arm(0); } return h;
}
static void region(int on) { char o[4096]; edge_native_lab(on ? "enable JOB" : "disable JOB", o, sizeof o); }

/* ---- a: lifted, b: region, sp the stack pointer of the caller: what differs that is not dead. 0 = the same */
static rt_op s_la[8192], s_lb[8192]; static int s_na, s_nb; static uint32_t s_low = SPU_LS_SIZE;
static int s_odd, s_pm; static uint32_t s_link;   /* the link's place, which only the root writes */
static int differ(const spu_context* a, const spu_context* b, uint32_t sp, int ha, int hb, uint32_t rmask, int verbose)
{
    int bad = 0;
    if (ha != hb || (!ha && a->pc != b->pc) || a->status != b->status)   /* (at an assertion the lifted code has the pc of its last transfer) */ { bad |= 1; if (verbose) printf("    halt %d/%d pc %05X/%05X status %X/%X\n", ha, hb, a->pc, b->pc, a->status, b->status); }
    if (s_na != rt_n) { bad |= 2; if (verbose) printf("    ops %d/%d\n", s_na, rt_n); }
    for (int k = 0; k < s_na && k < rt_n && k < 8192; k++) if (memcmp(&s_la[k], &rt_log[k], sizeof s_la[k])) { bad |= 4;
        if (verbose) printf("    op %d: %X %X %X %X %X %016llx / %X %X %X %X %X %016llx\n", k, s_la[k].kind, s_la[k].a, s_la[k].b, s_la[k].c, s_la[k].d, (unsigned long long)s_la[k].sum, rt_log[k].kind, rt_log[k].a, rt_log[k].b, rt_log[k].c, rt_log[k].d, (unsigned long long)rt_log[k].sum); break; }
    if (a->int_enable != b->int_enable) { bad |= 8; if (verbose) printf("    int_enable %d/%d\n", a->int_enable, b->int_enable); }
    if (!ha) for (int r = 0; r < 128; r++) if ((r < 2 || (r < 32 && (rmask >> r & 1)) || r >= 80) && memcmp(&a->gpr[r], &b->gpr[r], 16)) { bad |= 16; if (verbose) printf("    r%d %08X %08X / %08X %08X\n", r, a->gpr[r]._u32[0], a->gpr[r]._u32[1], b->gpr[r]._u32[0], b->gpr[r]._u32[1]); }
    int n = 0;
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 256) { if (!memcmp(a->ls + x, b->ls + x, 256)) continue;
        for (uint32_t y = x; y < x + 256; y += 16) if (memcmp(a->ls + y, b->ls + y, 16)) {
            if (y == s_link || (((s_pm && s_odd) || rt_irq) && (y < 0x4000u || y >= 0x3F900u))) continue;   /* (the job manager's own data and frames) */
            if (y < sp && y >= sp - 0x1000u) { if (y < s_low) s_low = y; continue; }
            bad |= 32; if (verbose && n++ < 6) printf("    LS %05X: %08X %08X %08X %08X / %08X %08X %08X %08X\n", y, rt_be32(a->ls + y), rt_be32(a->ls + y + 4), rt_be32(a->ls + y + 8), rt_be32(a->ls + y + 12), rt_be32(b->ls + y), rt_be32(b->ls + y + 4), rt_be32(b->ls + y + 8), rt_be32(b->ls + y + 12)); } }
    return bad;
}
static spu_context *A, *B, *C, *S;
static void got(uint32_t lsa, uint32_t n) { for (uint32_t k = 0; k < n; k += 16) wr_note(B->ls + ((lsa + k) & SPU_LS_MASK), 16); }
/* one function of the region against its lifted code from the state s: 0 the same, 1 not, 2 not to be compared, 3 declined */
static int s_idx;
/* why a round was not compared: it did not end; odd data sent it to code that is not lifted; it wrote over its constants
 * or the frame of its caller; its saved registers came back changed; an argument points into its own frames; what it does
 * depends on what lies in its dead stack */
static long s_undefs, s_why[6]; static const char* const s_whys[6] = { "no end", "not lifted", "over its constants", "saved registers", "own frames", "dead stack" };
static int f_table(spu_context* c) { ergn_tests[s_idx].fn(c); return 1; }
static int f_whole(spu_context* c) { return ergn_run(c); }
static int compare(const spu_context* s, uint32_t e, int verbose)
{
    uint32_t ret = s->gpr[0]._u32[0] & SPU_LS_MASK, sp = s->gpr[1]._u32[0], rm = 0; int whole = e == 0x44E0;
    if (whole) rm = 1u << 3;
    else { for (s_idx = 0; ergn_tests[s_idx].entry != e; s_idx++) if (s_idx + 1 == (int)(sizeof ergn_tests / sizeof ergn_tests[0])) return 2; }
    if (!whole && s_odd) for (int r = 3; r < 20; r++) if (s->gpr[r]._u32[0] - (sp - 0x1000u) < 0x1000u) { s_why[4]++; return 2; }   /* a pointer into its own frames */
    rt_on = rt_quiet = 1; s_bad_store = 0; s_link = whole ? 0 : sp + 16;
    rt_pm = rt_interp = 0; rt_back(0); rt_keep = 1; rt_copy(A, s); const int ha = run(A, e, ret, 1); GPU_SAVE(0); s_acks[0] = rt_acks; s_na = rt_n; memcpy(s_la, rt_log, sizeof(rt_op) * (size_t)(s_na < 8192 ? s_na : 8192)); const int la = s_late | s_segv << 1; rt_keep = 0; rt_back(1); s_pm = rt_pm;
    rt_keep = s_odd; rt_copy(B, s); memset(s_def, 0, sizeof s_def); s_frames = B->ls + sp - 0x1000u; s_undef = 0; rt_got = got; const int hb = run_native(B, whole ? f_whole : f_table, ret, 1); GPU_SAVE(1); rt_got = 0; s_frames = 0; s_acks[1] = rt_acks; const long undef = s_undef; s_undefs += undef != 0; const int lb = s_late | s_segv << 1;
    rt_on = rt_quiet = 0; if (s_odd) { rt_keep = 0; s_nb = rt_n; memcpy(s_lb, rt_log, sizeof(rt_op) * (size_t)(rt_n < 8192 ? rt_n : 8192)); }
    if (((la ^ lb) & 1) && s_us == 20000) { s_us = 400000; const int again = compare(s, e, verbose); s_us = 20000; return again; }   /* one of them was late: another process had the processor? */
#define NOT(n) { s_why[n]++; return 2; }
    if ((la && lb) || (ha && hb && s_na > 600)) NOT(0)
    if (rt_interp) NOT(1)
    if (whole && !hb && !s_did) return 3;
    if (getenv("WHERE")) for (uint32_t x = 0x4000; x < 0x10400; x += 4) if (memcmp(A->ls + x, s->ls + x, 4)) printf("wrote %05X\n", x);
    /* odd data that has the job write over its constants, or its stack with saved registers in it */
    if ((s_odd && memcmp(A->ls + 0x4000, s->ls + 0x4000, 0xC400)) || memcmp(A->ls + 0xF790, s->ls + 0xF790, 0x270) || memcmp(A->ls + sp, s->ls + sp, 16)) NOT(2)
    if (!ha && (A->gpr[1]._u32[0] != sp || memcmp(&A->gpr[80], &s->gpr[80], 47 * 16))) NOT(3)
    int d = differ(A, B, sp, ha, hb, rm, 0) | (la != lb) << 8 | GPU_DIFFER();
    if (!d && !ha && !whole) {   /* what the region gives back */
        for (int k = 0; k < 4; k++) { const uint32_t r = ergn_tests[s_idx].out[k].r, m = ergn_tests[s_idx].out[k].bytes; if (!r) break;
            for (int q = 0; q < 16; q++) if ((m >> q & 1) && ((const uint8_t*)&A->gpr[r])[q ^ 3] != ((const uint8_t*)&B->gpr[r])[q ^ 3]) { if (!(d & 64) && verbose) printf("    out r%d %08X %08X %08X %08X / %08X %08X %08X %08X\n", r, A->gpr[r]._u32[0], A->gpr[r]._u32[1], A->gpr[r]._u32[2], A->gpr[r]._u32[3], B->gpr[r]._u32[0], B->gpr[r]._u32[1], B->gpr[r]._u32[2], B->gpr[r]._u32[3]); d |= 64; } } }
    /* both wrote over the interrupt's vector, through a missing stream's pointer: each goes astray where it takes the interrupt */
    if (d && rt_irq && memcmp(A->ls, s->ls, 4) && !memcmp(A->ls, B->ls, 4)) NOT(2)
    if (d && s_odd) {   /* the region once more, with other things in the dead stack and in the registers it only saves: does it matter? */
        rt_keep = 0; rt_back(1); rt_copy(C, s); uint32_t h = 0x12345u;
        for (uint32_t x = sp - 0x1000u; x < sp; x += 4) { h = h * 0x9E3779B1u + 77u; const uint32_t v = h ^ h >> 13; memcpy(C->ls + x, &v, 4); }
        for (int r = 80; r < 126; r++) for (int q = 0; q < 4; q++) { h = h * 0x9E3779B1u + 77u; C->gpr[r]._u32[q] = h ^ h >> 13; }
        rt_on = rt_quiet = 1; const int hc = run_native(C, whole ? f_whole : f_table, ret, 1); rt_on = rt_quiet = 0; const int nb = s_nb;
        for (int r = 80; r < 126; r++) C->gpr[r] = B->gpr[r];
        int e2 = hc != hb || rt_n != nb; for (int k = 0; !e2 && k < nb && k < 8192; k++) e2 |= memcmp(&s_lb[k], &rt_log[k], sizeof s_lb[k]) != 0;
        for (uint32_t x = 0; !e2 && x < SPU_LS_SIZE; x += 16) if (x < sp - 0x1000u || x >= sp) e2 |= memcmp(B->ls + x, C->ls + x, 16) != 0;
        if (e2 || undef) NOT(5)
    }
    if (d && verbose) { printf("  %05X: %X (late %d/%d) store check %05X\n", e, d, la, lb, s_bad_store); differ(A, B, sp, ha, hb, rm, 1); }
    return d ? 1 : 0;
}
/* ---- the states: what is there at the entries of the region's functions ---- */
typedef struct { uint32_t e; const char* what; spu_context* s; } st;
static st s_st[4096]; static int s_nst;
static spu_context* keep(const spu_context* c) { spu_context* n = rt_new(); rt_copy(n, c); return n; }
static void add(uint32_t e, const char* w, const spu_context* c) { if (s_nst < 4096) s_st[s_nst++] = (st){ e, w, keep(c) }; }
#ifndef EDGE_GPU
int edge_gpu_nt_9080(spu_context* c) { (void)c; return 0; }
int edge_gpu_nt_51d0(spu_context* c) { (void)c; return 0; }
#endif
static void states(const char* dir)
{
    char p[512]; rt_cap c; region(0);
#define CAP(id) snprintf(p, sizeof p, "%s/cap_%d.bin", dir, id); c = rt_open(p)
    CAP(128); for (long i = 0; i < c.n; i++) {   /* the job: up to its main function, then all of it */
        rt_load(S, c.st + i * RT_REC); s_ret = 0; begin(); spu_run_with_halt(entry_first, S); if (S->pc != 0x44E0) { printf("not at the main function: %05X\n", S->pc); continue; } add(0x44E0, "job", S); }
    CAP(125); for (long i = 0; i < c.n; i++) { rt_load(S, c.st + i * RT_REC); add(0x88B0, "88B0", S); }
    CAP(129); for (long i = 0; i < c.n; i++) { rt_load(S, c.st + i * RT_REC); add(0x51D0, "51D0", S); }
    CAP(118); for (long i = 0; i < c.n; i++) { rt_load(S, c.st + i * RT_REC); add(0x9080, "9080", S); }
    /* jobs caught inside 0x51D0 (at its calls of 0xE550, 0x73E0 and others): its arguments from the registers it keeps
     * them in, its caller's registers from its frame; then on to the output stage */
    static const int in51[] = { 119, 133, 137, 138, 139, 122 };
    static const char* const nm[] = { "51D0/E550", "51D0/73E0", "51D0/5850", "51D0/582C", "51D0/59E8", "51D0/53A8" };
    for (int k = 0; k < 6; k++) { CAP(in51[k]); for (long i = 0; i < c.n; i++) {
        rt_load(S, c.st + i * RT_REC); u128* g = S->gpr; if (g[1]._u32[0] != 0x3F4D0u || (in51[k] == 133 && i == 9)) continue;   /* (133 #9: its buffers are used up) */
        const uint32_t job = g[92]._u32[0], vtx = rt_be32(S->ls + 0x106C0), n = in51[k] == 133 ? g[11]._u32[0] : g[89]._u32[0]; const int skin = in51[k] == 119;
        const u128 b7 = g[90], b8 = g[91], b18 = g[96], none = spu_il(0);
        for (int r = 80; r <= 100; r++) g[r] = spu_ls_read128(S, 0x3F780 - 16 * (r - 79));
        g[126] = spu_ls_read128(S, 0x3F780 - 0x160); g[1] = spu_ls_read128(S, 0x3F4D0); g[0] = spu_link(0x4B14);
        g[3] = spu_ila(0x107A0); g[4] = spu_ai(spu_ila(vtx), 16); g[5] = spu_ila(n); g[6] = spu_ai(spu_ila(vtx), 32);
        g[7] = skin ? b7 : none; g[8] = skin ? b8 : none; g[9] = spu_ila(0x10480); g[10] = spu_ila(0x104C0); g[11] = spu_ila(job); g[13] = spu_ila(vtx);
        g[14] = spu_ila(0x3F7A0); g[15] = spu_ila(0x10650); g[18] = skin ? b18 : none;
        add(0x51D0, nm[k], S); } }
    /* and their output stages: 0x51D0 by the lifted code, then the registers as the main function sets them for 0x9080 */
    for (int k = 0, n = s_nst; k < n; k++) if (s_st[k].e == 0x51D0) {
        rt_copy(S, s_st[k].s); const int h = run(S, 0x51D0, 0x4B14, 1); if (h || s_late || s_segv) { printf("%s: halt %d late %d pc %05X\n", s_st[k].what, h, s_late, S->pc); continue; }
        u128* g = S->gpr; g[0] = spu_link(0x4B44); g[3] = spu_ila(0x107A0); g[4] = spu_ila(0x10650); g[5] = spu_il(0); g[6] = spu_ai(g[1], 32); g[7] = spu_ila(0x10500);
        g[8] = spu_ila(rt_be32(S->ls + 0x106BC)); S->host_depth = 0; add(0x9080, s_st[k].what, S); }
#undef CAP
    region(1);
}
/* ---- the changes ---- */
static void change(spu_context* c, uint32_t e, int n)
{
    static const uint32_t odd[] = { 0, 1, 2, 3, 4, 7, 8, 15, 16, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0xFFFFFFFF, 0x80000000, 0x10000, 0x800 };
    while (n--) {
        const uint32_t k = rt_rnd() % 12, r = rt_rnd(); uint32_t a;
        switch (k) {
        case 0: a = 0x107A0u + (r >> 8) % 0x1F0u; break;            /* the stream's record */
        case 1: a = 0x10400u + (r >> 8) % 0x400u; break;            /* the job's own data */
        case 2: a = 0x10B00u + (r >> 8) % 0x100u; break;
        case 3: a = (c->gpr[3 + (r >> 8) % 16u]._u32[0] + (r >> 16) % 0x200u) & SPU_LS_MASK; break;   /* what the arguments point to */
        case 4: a = 0x11000u + (r >> 8) % 0x1300u; break;           /* what came with the job */
        case 5: { if (e == 0x9080u && (r >> 8) % 17u == 5u) continue; u128* g = &c->gpr[3 + (r >> 8) % 17u]; if (r & 64) g->_u32[0] ^= 1u << (r >> 24 & 31); else g->_u32[0] = odd[(r >> 24) % 20u]; if (e == 0x44E0) { g->_u32[0] = c->gpr[3]._u32[0]; } continue; }
        case 6: a = (rt_be32(c->ls + 0x107A0 + ((r >> 8) % 0x7Cu) * 4) + (r >> 20) % 64u) & SPU_LS_MASK; break;   /* what the record points to */
        /* a word of the job's description: none, or no longer on a multiple of sixteen, or a little more */
        case 8: case 9: { a = 0x10640u + (r >> 8) % 0x58u * 4; if (a == 0x106BCu) continue; uint32_t v = rt_be32(c->ls + a); v = k == 8 && (r & 3) ? 0 : v + 1 + (r >> 20) % 31u; for (int i = 0; i < 4; i++) c->ls[a + i] = (uint8_t)(v >> (24 - 8 * i)); continue; }
        /* the finished stream's place in main memory, off the 128-byte lines */
        case 10: { if (e != 0x9080u) continue; if (r & 128) { const uint32_t v = 0x12966300u + (r >> 8) % 0x10000u | 2u; for (int i = 0; i < 4; i++) c->ls[0x10650 + i] = (uint8_t)(v >> (24 - 8 * i)); continue; }
            a = c->gpr[6]._u32[0] + 8; const uint32_t v = rt_be32(c->ls + a) + (r >> 8) % 64u * (r & 64 ? 2 : 16); for (int i = 0; i < 4; i++) c->ls[a + i] = (uint8_t)(v >> (24 - 8 * i)); continue; }
        case 11: { if (r & 32) { c->int_enable = 0; continue; } if (e != 0x44E0) continue; a = (rt_be32(c->ls + 0x10B00) + 0xA0u + (r >> 8) % 8u * 4) & SPU_LS_MASK; const uint32_t v = r & 64 ? 0 : r >> 28; for (int i = 0; i < 4; i++) c->ls[a + i] = (uint8_t)(v >> (24 - 8 * i)); continue; }
        default: a = (rt_be32(c->ls + 0x10400 + ((r >> 8) % 0x1C0u) * 4) + (r >> 20) % 256u) & SPU_LS_MASK; break;
        }
        if (a >= c->gpr[1]._u32[0] - 0x1000u && k != 3) continue;
        if (a < 0x10400u || (a >= 0x10B00u && a < 0x10B20u) || (a & ~3u) == 0x106BCu) continue;   /* the code, its constants, where other code is */
        const uint32_t q = rt_rnd();
        switch (q & 7) {
        case 0: case 1: case 2: c->ls[a] ^= (uint8_t)(1u << (q >> 8 & 7)); break;
        case 3: c->ls[a] = (uint8_t)(q >> 8); break;
        case 4: c->ls[a] = 0; break;
        case 5: { const uint32_t v = odd[(q >> 8) % 20u]; a &= ~3u; for (int i = 0; i < 4; i++) c->ls[a + i] = (uint8_t)(v >> (24 - 8 * i)); break; }
        case 6: { const uint32_t v = odd[(q >> 8) % 20u]; a &= ~1u; c->ls[a] = (uint8_t)(v >> 8); c->ls[a + 1] = (uint8_t)v; break; }
        default: { const uint32_t b = 0x10400u + (q >> 8) % 0x600u; memcpy(c->ls + (a & ~3u), c->ls + (b & ~3u), 4); break; }
        }
    }
}
/* round: state i with changes from the random numbers' place */
static void vary(spu_context* t, int i)
{
    rt_copy(t, s_st[i].s); change(t, s_st[i].e, 1 + (int)(rt_rnd() % 4u));
    /* the pointer of the job's unpack plugin copied over the one that 0xD124 goes to (none in any recorded state): it would
     * get two of the registers it reads, the others whatever the code before left in them */
    if (rt_be32(t->ls + 0x10828) && rt_be32(t->ls + 0x10828) == rt_be32(t->ls + 0x1082C)) memset(t->ls + 0x10828, 0, 4);
    s_uv = (rt_rnd() & 3) ? 0 : (rt_rnd() % 0x2C0000u) & ~127u; s_uc = (rt_rnd() & 3) ? 0 : (rt_rnd() % 0x60000u) & ~(rt_rnd() & 1 ? 127u : 15u); s_ub = (rt_rnd() & 7) ? 0 : (rt_rnd() % 0x2000u) & ~15u; s_dec = rt_rnd(); rt_seed = rt_rnd();
#ifdef EDGE_GPU
    gpu_at = rt_rnd() % 3u ? 0 : 1 + (int)(rt_rnd() % 8u); gpu_what = 1 << rt_rnd() % 6u | (rt_rnd() & 1 ? 1 << rt_rnd() % 6u : 0); gpu_lit = rt_rnd() % 8u != 0; gpu_seed = rt_rnd();
#endif
}
/* where the time goes: the program counter every millisecond of processor time, to a file for llvm-symbolizer */
static uint32_t* s_pcs; static long s_npc; static volatile int s_in;
#include <ucontext.h>
static void on_prof(int n, siginfo_t* i, void* u) { (void)n; (void)i; extern char __executable_start; if (s_in && s_npc < 400000) s_pcs[s_npc++] = (uint32_t)((uintptr_t)((ucontext_t*)u)->uc_mcontext.gregs[REG_RIP] - (uintptr_t)&__executable_start); }
static void prof(int on)
{
    if (!s_pcs) { s_pcs = (uint32_t*)malloc(4 * 400000); struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_prof; sa.sa_flags = SA_SIGINFO | SA_RESTART; sigaction(SIGPROF, &sa, 0); }
    struct itimerval t = { { 0, on ? 1000 : 0 }, { 0, on ? 1000 : 0 } }; setitimer(ITIMER_PROF, &t, 0);
}
/* ---- the runtime's copy of a GET with its look for the vertex plugins' first words (spu_channels.c, SPU_FRAG_HALF):
 * the new loop against the old one: the bytes, those around them, the marks; then the time of both */
extern void spu_dma_copy_scan8(spu_context* spu, uint8_t* d, const uint8_t* s, uint32_t n); extern int g_spu_frag_half;
static int copy_test(long rounds)
{
    static const uint32_t frag[] = {
        0x6AC8B0u, 0x6AF1B0u, 0x6D66B0u, 0x713330u, 0x716730u, 0x718E00u, 0x719900u, 0x71A240u, 0x71AB60u, 0x71B320u, 0x71BA70u, 0x71C310u,
        0x71CB70u, 0x71D990u, 0x71E7D0u, 0x71EEA0u, 0x71F540u, 0x71FA90u, 0x7200A0u, 0x720C40u, 0x721090u, 0x721540u, 0x721A80u, 0x721F00u,
        0x7223E0u, 0x7228C0u, 0x722DA0u, 0x723300u, 0x723750u, 0x723C00u, 0x723FC0u, 0x724CB0u, 0x725150u, 0x725490u, 0x7257C0u, 0x725B30u,
        0x725EA0u, 0x7261F0u, 0x726540u, 0x726810u, 0x7273A0u, 0x727700u, 0x727940u, 0x727B80u, 0x727DC0u, 0x727FF0u, 0x7282A0u, 0x728550u,
        0x7287F0u, 0x728A90u, 0x7295E0u, 0x7298F0u, 0x729A40u, 0x729B80u, 0x729CC0u, 0x729E00u, 0x729F40u, };
    static uint8_t src[0x4400], out[2][0x4400]; long bad = 0, marked = 0; const uint32_t nf = sizeof frag / sizeof frag[0];
    for (long r = 0; r < rounds; r++) {
        const uint32_t n = (rt_rnd() & 1) ? 0x200u + rt_rnd() % 0x3E01u : (0x200u + rt_rnd() % 0x3E01u) & ~(rt_rnd() & 1 ? 127u : 15u), so = rt_rnd() & 1 ? 0 : rt_rnd() % 64u, dof = 0x80u + (rt_rnd() & 1 ? 0 : 16u * (rt_rnd() % 8u));
        const uint32_t kind = rt_rnd() % 4u; if (r % 16 == 0) for (uint32_t k = 0; k + 4 <= sizeof src; k += 4) { uint32_t v = kind == 0 ? 0 : kind == 1 ? rt_rnd() : kind == 2 ? __builtin_bswap32(rt_rnd() & 0x3FFu) : 0; if (kind == 3) { const float f = (float)(rt_rnd() % 4000u) / 100.0f; memcpy(&v, &f, 4); v = __builtin_bswap32(v); } memcpy(src + k, &v, 4); }
        const uint32_t m = (rt_rnd() & 3) ? rt_rnd() % 6u : rt_rnd() % 300u;   /* first words, whole or only half of them right, at quadwords and elsewhere */
        for (uint32_t k = 0; k < m; k++) { const uint32_t at = so + ((rt_rnd() % (n - 4u)) & ~(rt_rnd() % 8u ? 15u : 3u)); memcpy(src + at, vm_base + frag[rt_rnd() % nf], 4); if ((rt_rnd() & 3) == 0) src[at + (rt_rnd() & 3)] ^= (uint8_t)(1u << (rt_rnd() & 7)); }
        uint64_t mk[2][2]; memset(out, 0xA5, sizeof out);
        for (int h = 0; h < 2; h++) { g_spu_frag_half = h; A->frag_mask[0] = A->frag_mask[1] = ~0ull; A->frag_mask_ls = 0; spu_dma_copy_scan8(A, out[h] + dof, src + so, n); mk[h][0] = A->frag_mask[0]; mk[h][1] = A->frag_mask[1]; bad += A->frag_mask_ls != out[h] + dof || A->frag_mask_size != n; }
        marked += (mk[0][0] | mk[0][1]) != 0; bad += memcmp(mk[0], mk[1], sizeof mk[0]) != 0 || memcmp(out[0], out[1], sizeof out[0]) != 0 || memcmp(out[1] + dof, src + so, n) != 0;
    }
    printf("%ld copies, %ld with marks: %ld different\n", rounds, marked, bad); g_spu_frag_half = 1;
    static const uint32_t span[] = { 0x4000, 0x40000, 0x400000, 0x10000000 };
    for (uint32_t x = 0; x < 0x10000000u; x += 4) { const uint32_t v = x * 0x9E3779B1u; memcpy(vm_base + 0x40000000u + x, &v, 4); }
    for (uint32_t n = 0x400; n <= 0x4000; n *= 4) for (int k = 0; k < 4; k++) { double t[2] = { 1e30, 1e30 };
        for (int r = 0; r < 40; r++) { uint32_t at = 0x1234567u * (uint32_t)(r + 1); g_spu_frag_half = r & 1; const double t0 = rt_ns();
            for (int i = 0; i < 500; i++) { at = at * 1664525u + 1013904223u; spu_dma_copy_scan8(A, A->ls + 0x11000 + (i & 1) * 0x4000, vm_base + 0x40000000u + (at % (span[k] - n + 128u) & ~127u), n); }
            const double e = (rt_ns() - t0) / 500; if (e < t[r & 1]) t[r & 1] = e; }
        printf("%5u bytes from %6u KB: %7.1f ns, now %7.1f ns\n", n, span[k] >> 10, t[0], t[1]); }
    return bad != 0;
}
static int covered(void) { int n = 0; for (int i = 0; i < 0x10000; i++) n += s_cov[i]; return n; }
/* ---- idx: the index decompression alone (edge_idx.h) against the lifted 0xDCB0: the jobs' own streams, those with parts of them
 * changed, and made ones (sizes and bits at random, a mask that fits). The whole local store has to be the same. */
static spu_context* s_ixs[256]; static int s_nix;
static void ix_seen(const spu_context* c)
{
    const uint32_t a = c->gpr[4]._u32[0]; for (int i = 0; i < s_nix; i++) if (s_ixs[i]->gpr[4]._u32[0] == a && !memcmp(s_ixs[i]->ls + a, c->ls + a, 512)) return;
    if (s_nix < 256) s_ixs[s_nix++] = keep(c);
}
static int f_dcb0(spu_context* c) { rgn_direct(c, (jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0), 0xE528); return 1; }
static int s_ixr; static int f_idx(spu_context* c) { s_ixr = edge_idx_run(c->ls, c->gpr[3]._u32[0] & SPU_LS_MASK, c->gpr[4]._u32[0]); return 1; }
static void ix_put(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static int idx_test(uint32_t seed, long rounds)
{
    edge_idx_seen = ix_seen; region(1); for (int i = 0, n = s_nst; i < n; i++) if (s_st[i].e == 0x51D0 || s_st[i].e == 0x44E0) { rt_copy(S, s_st[i].s); if (s_st[i].e == 0x44E0) run_native(S, f_whole, 0, 0); else { for (s_idx = 0; ergn_tests[s_idx].entry != 0x51D0; s_idx++) ; run_native(S, f_table, S->gpr[0]._u32[0] & SPU_LS_MASK, 0); } }
    edge_idx_seen = 0; if (!s_nix) { printf("no streams seen\n"); return 1; }
    printf("%d streams seen\n", s_nix); long same = 0, diff = 0, dec = 0; double ta = 0, tb = 0; int shown = 0;
    rt_rng = 0x9E3779B97F4A7C15ull * (uint64_t)seed;
    for (long r = -(long)s_nix; r < rounds; r++) {
        const int i = r < 0 ? (int)(r + s_nix) : (int)(rt_rnd() % (uint32_t)s_nix); const uint32_t a = s_ixs[i]->gpr[4]._u32[0], h = (s_ixs[i]->gpr[3]._u32[0] + 0x190u) & 0x3FFF0u; rt_copy(S, s_ixs[i]); uint8_t* p = S->ls + a;
        const uint32_t kind = r < 0 ? 9u : rt_rnd() % 4u;
        if (kind == 0) for (uint32_t k = 0, n = 1 + rt_rnd() % 6; k < n; k++) p[8 + rt_rnd() % 1200u] = (uint8_t)rt_rnd();   /* the stream's own bits */
        else if (kind == 1) { const uint32_t t = 1 + rt_rnd() % 700u; ix_put(S->ls + h, 3 * t); if (rt_rnd() & 1) ix_put(p + 2, rt_rnd()); }
        else if (kind != 9) {   /* a made one */
            const uint32_t big = rt_rnd() % 5u ? 200u : 1024u, t = 1 + rt_rnd() % big, m = 1 + rt_rnd() % ((3 * t + 7) / 8 + 1), n = rt_rnd() % 16u ? 1 + rt_rnd() % (8 * m) : 0, w = rt_rnd() % 17u;
            ix_put(S->ls + h, rt_rnd() % 32u ? 3 * t : rt_rnd()); for (uint32_t k = 0; k < 6144u; k++) p[k] = (uint8_t)rt_rnd();
            ix_put(p, n); ix_put(p + 2, rt_rnd() & 1 ? rt_rnd() % 300u : rt_rnd()); ix_put(p + 4, m); p[6] = (uint8_t)w; if (rt_rnd() % 3u == 0) for (uint32_t k = 0; k < m; k++) if (rt_rnd() % 3u) p[8 + k] = rt_rnd() & 1 ? 0 : 0xFF;
        }
        double x = 1e30, y = 1e30; const int reps = r < 0 ? 60 : 1; int ha = 0, late = 0;
        for (int q = 0; q < reps; q++) { rt_copy(A, S); ha = run_native(A, f_dcb0, 0xE528, 1); late |= s_late | s_segv; if (s_dt < x) x = s_dt; rt_copy(B, S); run_native(B, f_idx, 0xE528, 1); late |= (s_late | s_segv) << 1; if (s_dt < y) y = s_dt; }
        if (!s_ixr) { dec++; if (r < 0) printf("  stream %d declined: tri %u n %u bias %u m %u w %u at %05X\n", i, ix_be16(S->ls + h) / 3, ix_be16(p), ix_be16(p + 2), ix_be16(p + 4), p[6], a); if (memcmp(B->ls, S->ls, SPU_LS_SIZE)) { printf("  declined after a change\n"); diff++; } continue; }
        if (r < 0) { ta += x; tb += y; if (i < 12) printf("  stream %d: tri %u n %u bias %u m %u w %u: lifted %.0f ns, native %.0f ns\n", i, ix_be16(S->ls + h) / 3, ix_be16(p), ix_be16(p + 2), ix_be16(p + 4), p[6], x, y); }
        if (late & 1) continue;
        if (ha == 0 && !late && !memcmp(A->ls, B->ls, SPU_LS_SIZE)) same++;
        else { diff++; if (shown++ < 8) { printf("  round %ld kind %u stream %d DIFFERENT (halt %d late %d): tri %u n %u bias %u m %u w %u\n", r, kind, i, ha, late, ix_be16(S->ls + h) / 3, ix_be16(p), ix_be16(p + 2), ix_be16(p + 4), p[6]);
            if (getenv("IXDUMP")) for (int y = 0; y < 3; y++) { const uint8_t* b = (y == 0 ? S : y == 1 ? A : B)->ls + a; printf("    %s", y == 0 ? "in " : y == 1 ? "old" : "new"); for (int g = 0; g < 96; g++) printf("%s%02X", g % 16 ? "" : " ", b[g]); printf("\n"); }
            int c = 0; for (uint32_t z = 0; z < SPU_LS_SIZE && c < 3; z += 16) if (memcmp(A->ls + z, B->ls + z, 16)) { c++; printf("    +%d: %08X %08X %08X %08X / %08X %08X %08X %08X\n", (int)z - (int)a, rt_be32(A->ls + z), rt_be32(A->ls + z + 4), rt_be32(A->ls + z + 8), rt_be32(A->ls + z + 12), rt_be32(B->ls + z), rt_be32(B->ls + z + 4), rt_be32(B->ls + z + 8), rt_be32(B->ls + z + 12)); } } }
    }
    printf("index streams: %ld the same, %ld different, %ld left to the lifted code; the jobs' own: lifted %.2f us, native %.2f us\n", same, diff, dec, ta / 1e3, tb / 1e3); return diff != 0;
}
#include "test_mesh.h"
int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    setvbuf(stdout, 0, _IOLBF, 0);
    rt_memory(argv[1]); rt_images(); A = rt_new(); B = rt_new(); C = rt_new(); S = rt_new(); s_dec = 0x7FFFFFFFu;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_alarm; sa.sa_flags = SA_NODEFER; sigaction(SIGALRM, &sa, 0); sigaction(SIGSEGV, &sa, 0); sigaction(SIGFPE, &sa, 0); sigaction(SIGBUS, &sa, 0);
#ifdef EDGE_GPU
    s_gpu = 0; states(argv[2]); s_gpu = 1;
#else
    states(argv[2]);
#endif
    if (getenv("PLAIN")) { char o[4096]; edge_native_lab("disable all", o, sizeof o); }   /* without the natives in the lifted code */
    const char* mode = argv[3]; int fails = 0;
    if (!strcmp(mode, "copy")) fails = copy_test(argc > 4 ? atol(argv[4]) : 100000);
    else if (!strcmp(mode, "move")) { s_mvtest = 1; fails = mesh_test(argc > 4 ? (uint32_t)atoi(argv[4]) : 1, argc > 5 ? atol(argv[5]) : 3000); }
    else if (!strcmp(mode, "mesh")) fails = mesh_test(argc > 4 ? (uint32_t)atoi(argv[4]) : 1, argc > 5 ? atol(argv[5]) : 3000);
    else if (!strcmp(mode, "idx")) fails = idx_test(argc > 4 ? (uint32_t)atoi(argv[4]) : 1, argc > 5 ? atol(argv[5]) : 20000);
    else if (!strcmp(mode, "states")) {
        int res[4] = { 0 };
        for (int i = 0; i < s_nst; i++) {
#ifdef EDGE_GPU
            gpu_lit = 1; gpu_seed = (unsigned)i;
#endif
            const int r = compare(s_st[i].s, s_st[i].e, 1); res[r]++; if (r) printf("state %d (%s, %05X): %s\n", i, s_st[i].what, s_st[i].e, r == 1 ? "DIFFERENT" : r == 2 ? "not compared" : "declined"); }
        printf("%d states: %d the same, %d different, %d not compared, %d declined; %d blocks of the region ran; lowest dead stack line %05X\n", s_nst, res[0], res[1], res[2], res[3], covered(), s_low);
        for (int k = 0; k < 6; k++) if (s_why[k]) printf("  not compared: %s %ld\n", s_whys[k], s_why[k]);
        fails = res[1] + res[2] + res[3];
    } else if (!strcmp(mode, "time")) {
        double sum[2] = { 0, 0 };
        for (int i = 0; i < s_nst; i++) { const uint32_t e = s_st[i].e, ret = s_st[i].s->gpr[0]._u32[0] & SPU_LS_MASK; double t[2] = { 1e30, 1e30 };
            if (e != 0x44E0) for (s_idx = 0; ergn_tests[s_idx].entry != e; s_idx++) ;
            for (int k = 0; k < 2; k++) { region(k); for (int r = 0; r < 200; r++) { rt_copy(A, s_st[i].s); if (k && e != 0x44E0) run_native(A, f_table, ret, 0); else run(A, e, ret, 0); if (s_dt < t[k]) t[k] = s_dt; } }
            printf("%4d %-10s %05X: lifted %7.2f us, region %7.2f us\n", i, s_st[i].what, e, t[0] / 1e3, t[1] / 1e3); sum[0] += t[0]; sum[1] += t[1]; }
        printf("all: lifted %.1f us, region %.1f us\n", sum[0] / 1e3, sum[1] / 1e3);
    } else if (!strcmp(mode, "turn")) {   /* turn [entry] [rounds]: as time, but the states in turn, the median of all rounds: the caches as between different jobs */
        const uint32_t only = argc > 4 ? (uint32_t)strtoul(argv[4], 0, 16) : 0x44E0; const int R = argc > 5 ? atoi(argv[5]) : 400; double sum[2] = { 0, 0 }, best[2] = { 0, 0 };
        float* v = (float*)malloc(sizeof(float) * (size_t)R * 2 * (size_t)s_nst);
        if (only != 0x44E0) for (s_idx = 0; ergn_tests[s_idx].entry != only; s_idx++) ;
        for (int r = 0; r < R; r++) for (int k = 0; k < 2; k++) { region(k ^ (r & 1)); for (int i = 0; i < s_nst; i++) { if (s_st[i].e != only) continue;
            const int w = k ^ (r & 1); const uint32_t ret = s_st[i].s->gpr[0]._u32[0] & SPU_LS_MASK; rt_copy(A, s_st[i].s);
            if (w && only != 0x44E0) run_native(A, f_table, ret, 0); else run(A, only, ret, 0); v[((size_t)i * 2 + (size_t)w) * (size_t)R + (size_t)r] = (float)s_dt; } }
        for (int i = 0; i < s_nst; i++) { if (s_st[i].e != only) continue; float m[2];
            for (int w = 0; w < 2; w++) { float* q = v + ((size_t)i * 2 + (size_t)w) * (size_t)R; for (int a = 1; a < R; a++) { const float x = q[a]; int b = a; for (; b > 0 && q[b - 1] > x; b--) q[b] = q[b - 1]; q[b] = x; } m[w] = q[R / 2]; sum[w] += m[w]; best[w] += q[R / 20]; }
            printf("%4d %-10s %05X: lifted %7.2f us, region %7.2f us\n", i, s_st[i].what, only, m[0] / 1e3, m[1] / 1e3); }
        printf("all, medians: lifted %.1f us, region %.1f us; 5th percentiles: %.1f, %.1f\n", sum[0] / 1e3, sum[1] / 1e3, best[0] / 1e3, best[1] / 1e3);
    } else if (!strcmp(mode, "prof")) {   /* prof <file> <seconds> [entry]: the states of an entry with the region on, over and over */
        const uint32_t only = argc > 6 ? (uint32_t)strtoul(argv[6], 0, 16) : 0x44E0; const double end = rt_ns() + 1e9 * (argc > 5 ? atof(argv[5]) : 10); double in = 0; long runs = 0; region(!(getenv("LIFTED") && atoi(getenv("LIFTED")))); prof(1);
        while (rt_ns() < end) for (int i = 0; i < s_nst; i++) { if (s_st[i].e != only) continue; const uint32_t ret = s_st[i].s->gpr[0]._u32[0] & SPU_LS_MASK;
            rt_copy(A, s_st[i].s); s_in = 1; run(A, only, ret, 0); s_in = 0; in += s_dt; runs++; }
        prof(0); FILE* f = fopen(argv[4], "w"); for (long k = 0; k < s_npc; k++) fprintf(f, "0x%x\n", s_pcs[k]); fclose(f); printf("%ld runs, %.2f us each, %ld samples\n", runs, in / 1e3 / (double)runs, s_npc);
    } else if (!strcmp(mode, "irq")) {   /* irq [seed] [rounds]: the states as they are, the job's interrupt raised at one to three of its commands */
        rt_rng = 0x9E3779B97F4A7C15ull * (uint64_t)(argc > 4 ? atoi(argv[4]) : 1); const long rounds = argc > 5 ? atol(argv[5]) : 5000; long res[4] = { 0 }, acks[2] = { 0, 0 };
        spu_context* t = rt_new(); rt_irq = 1; int shown = 0;
        for (long r = 0; r < rounds; r++) {
            const int i = (int)(rt_rnd() % (uint32_t)s_nst); rt_copy(t, s_st[i].s); t->event_mask = 2;
            for (int k = 0; k < 3; k++) rt_when[k] = k && (rt_rnd() & 1) ? 0 : 1 + (int)(rt_rnd() % 8u);
#ifdef EDGE_GPU
            gpu_lit = rt_rnd() % 4u != 0; gpu_seed = rt_rnd();
#endif
            const int v = compare(t, s_st[i].e, shown < 6); res[v]++; acks[0] += s_acks[0]; acks[1] += s_acks[1];
            if (v == 1 && shown++ < 6) printf("round %ld state %d (%s, %05X) at %d %d %d\n", r, i, s_st[i].what, s_st[i].e, rt_when[0], rt_when[1], rt_when[2]);
        }
        printf("%ld rounds with interrupts: %ld the same, %ld different, %ld not compared, %ld declined; interrupts taken: %ld lifted, %ld region\n", rounds, res[0], res[1], res[2], res[3], acks[0], acks[1]);
        fails = res[1] != 0;
    } else if (!strcmp(mode, "fuzz")) {
        rt_rng = 0x9E3779B97F4A7C15ull * (uint64_t)(argc > 4 ? atoi(argv[4]) : 1); const long rounds = argc > 5 ? atol(argv[5]) : 20000; long res[4] = { 0 };
        s_learn = 1; for (int i = 0; i < s_nst; i++) compare(s_st[i].s, s_st[i].e, 0); s_learn = 0; memset(s_cov, 0, sizeof s_cov);
        const uint32_t only = argc > 6 ? (uint32_t)strtoul(argv[6], 0, 16) : 0; const int first = s_nst;
        rt_fill = s_odd = rt_noirq = 1; spu_context* t = rt_new(); int shown = 0;
        for (long r = 0; r < rounds; r++) {
            const int i = (int)(rt_rnd() % (uint32_t)s_nst); const uint32_t e = s_st[i].e; if (only && e != only) { r--; continue; }
            const uint64_t was = rt_rng; vary(t, i);
            const int c0 = covered(); const int v = compare(t, e, shown < 12); res[v]++;
            if (v == 1) { if (shown++ < 12) printf("round %ld state %d (%s, %05X) rng %016llx\n", r, i, s_st[i].what, e, (unsigned long long)was); }
            if (v == 0 && covered() > c0 && s_nst < first + 1500) add(e, "new", t);
            if (r % 4000 == 3999) { madvise(vm_base, 1ull << 32, MADV_DONTNEED); rt_memory_elf(argv[1]); }
        }
        printf("%ld rounds: %ld the same, %ld different, %ld not compared, %ld declined; %d blocks of the region ran, %d states kept\n", rounds, res[0], res[1], res[2], res[3], covered(), s_nst - first);
        printf("%ld rounds read an empty place of the stack\nnot compared:", s_undefs); for (int k = 0; k < 6; k++) printf(" %s %ld%s", s_whys[k], s_why[k], k < 5 ? "," : "\n");
        fails = res[1] != 0;
    }
    else if (!strcmp(mode, "one") && argc > 5) {   /* one <state> <rng>: a round again; what was changed */
        const int i = atoi(argv[4]); rt_rng = strtoull(argv[5], 0, 16); s_learn = 1; for (int k = 0; k < s_nst; k++) compare(s_st[k].s, s_st[k].e, 0); s_learn = 0; printf("%d known reads\n", s_nknown);
        rt_fill = s_odd = rt_noirq = 1; spu_context* t = rt_new(); vary(t, i);
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) if (memcmp(t->ls + x, s_st[i].s->ls + x, 4)) printf("LS %05X: %08X -> %08X\n", x, rt_be32(s_st[i].s->ls + x), rt_be32(t->ls + x));
        for (int r = 0; r < 128; r++) if (memcmp(&t->gpr[r], &s_st[i].s->gpr[r], 16)) printf("r%d: %08X -> %08X\n", r, s_st[i].s->gpr[r]._u32[0], t->gpr[r]._u32[0]);
        printf("ring %X %X\n", s_uv, s_uc); printf("%d\n", compare(t, s_st[i].e, 1));
        for (int k = 0; k < s_na && k < 60; k++) printf("  %4X lsa %05X ea %08X n %X tag %u\n", s_la[k].kind, s_la[k].a, s_la[k].b, s_la[k].c, s_la[k].d);
    }
#ifdef EDGE_GPU
    gpu_report();
#endif
    const char* cp = getenv("COV"); FILE* f = cp ? fopen(cp, "wb") : 0; if (f) { fwrite(s_cov, 1, sizeof s_cov, f); fclose(f); }
    return fails != 0;
}
