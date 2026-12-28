/*
 * ps3recomp - the walk's side of W2_FRUN (rsx_fifo_run.h) and GCM_REPORT_FAST. Part of cellGcmSys.c, included before
 * gcm_rsx_process_fifo_unlocked.
 */

/* rsx_live_draw.c's */
int rsx_live_draw_occl_get(u32 off, u32 rea, u32* val);
extern volatile int g_occl_apply, g_ld_zocc_on;
void spurs_external_event(void);

/* ---- GCM_REPORT_FAST: the ZPASS reports (GET_REPORT, 0x1800, type 1) ----
 * ~800 a frame in God of War: Ascension. The walk's per-word path does, for one that goes to main memory: the live engine
 * first (OCCL: the query segment ends before its report is answered), the join test, the timestamp (strictly rising), the
 * count, the report log and its diagnostics, OCCL's answer, four vm_write32, the SPURS wake. This is the same list
 * without the diagnostics, and the 16 bytes go out in one store unless something watches the line. It takes a report
 * only when each thing left out would have done nothing; any other goes to the walk with nothing done:
 *   type not 1, offset not on 16 bytes (GCM_REPORT_VALIDATE's), not main memory, offset not mapped;
 *   GCM_ROUND_RING's reports (RsxSync's: the hold, the join, the park log);
 *   the first GCM_REPORTLOG reports (6), which print; GCM_REPORTFF, GCM_ZPASS_INC, GCM_REPORT_VALIDATE=0,
 *   GCM_REPORT_HOLD_ALL, OCCL_RDIAG.
 * Taken inside W2_FRUN=1's loop only. Measured on a PC: a report ~115 ns by the walk, ~50 ns here, 0.03-0.05 ms a
 * frame.
 * GCM_REPORT_FAST=0: the walk alone. =2: the walk does every report and this one's plan and bytes are compared with what
 * the walk wrote ([greport] line every 5 s; GCM_REPORT_FAST_STATS=1 prints it under =1 too). */
static rsx_state* s_fr_state;   /* the walk's */
volatile int g_gcm_report_fast = -1;
static long s_rep_log_n, s_rep_log_max = -1;   /* GCM_REPORTLOG: reports the walk has done, how many of them it prints */
static int s_rep_plain = -1;                   /* none of the environment's report settings above */
static u32 s_rep_ring_lo, s_rep_ring_hi;
static int s_rep_stats;
static struct __attribute__((aligned(64))) { long long fast, walk, coh, kept, checks, bad, raced; unsigned long long t; } s_rep __attribute__((used));   /* the walking thread's own line */
static void gcm_report_fast_init(void)
{
    const char* e = getenv("GCM_REPORT_FAST");
    if (g_gcm_report_fast < 0) g_gcm_report_fast = e && *e >= '0' && *e <= '2' ? *e - '0' : 1;
    e = getenv("GCM_REPORT_FAST_STATS"); s_rep_stats = e && *e == '1';
    const char* const v = getenv("GCM_REPORT_VALIDATE");
    const char* const z = getenv("GCM_ZPASS_INC");
    const char* const r = getenv("GCM_ROUND_RING");
    unsigned long long lo = 0, n = 0;
    if (r) { char* end = NULL; lo = strtoull(r, &end, 16); if (end && *end == ',') n = strtoull(end + 1, NULL, 0); }
    s_rep_ring_lo = (u32)lo; s_rep_ring_hi = (u32)(lo + n * 16ull);
    s_rep_plain = !(v && v[0] == '0') && !(z && atol(z)) && !getenv("GCM_REPORTFF") && !getenv("GCM_REPORT_HOLD_ALL");
}
/* The report's guest address when it is one of those, 0 otherwise. Changes nothing. */
static inline u32 gcm_report_plan(u32 v)
{
    if ((v >> 24) != 1u || (v & 15u) || s_rep_plain <= 0 || s_rd_on != 0 || s_rep_log_max < 0 || s_rep_log_n < s_rep_log_max) return 0;
    if (s_report_dma != 0xFEED0001u && s_report_dma != 0xBAD68000u) return 0;
    const u32 rea = gcm_io2ea(v & 0xFFFFFFu);
    return rea >= s_rep_ring_lo && rea < s_rep_ring_hi ? 0u : rea;
}
/* CellGcmReportData, big-endian: u64 timer, u32 value, u32 padding. wv 0: the value word stays as it is. */
static inline void gcm_report_image(u32 img[4], u64 ts, int wv, u32 val, u32 before)
{
    img[0] = __builtin_bswap32((u32)(ts >> 32)); img[1] = __builtin_bswap32((u32)ts);
    img[2] = wv ? __builtin_bswap32(val) : before; img[3] = 0u;
}
static int gcm_fr_report(u32 v, u32 dea)
{
    const u32 rea = g_gcm_report_fast == 1 ? gcm_report_plan(v) : 0u;
    if (!rea) { s_rep.walk++; return 0; }
    g_gcm_method_ea = dea;
    gcm_twin_method(0x1800u, v);   /* EDGE_TWIN */
    rsx_live_draw_method(0x1800u, v);
    if (gcm_report_needs_vtx_join(v)) rsx_live_draw_vtx_join();
#ifndef NDEBUG
    rsx_process_method(s_fr_state, 0x1800u, v);   /* it knows no 0x1800: a debug build says so */
#endif
    u32 val = g_ld_zocc_on ? 0u : 0xFFFFu;   /* GCM_ZPASS_OCC_AB */
    const u64 ts = gcm_report_timestamp();
    g_gcm_report_count_line.v++;
    int wv = 1;
    if (g_occl_apply) {
        u32 ov = val;
        const int r = rsx_live_draw_occl_get(v & 0xFFFFFFu, rea, &ov);
        if (r == 0) wv = 0; else if (r > 0) val = ov;
    }
    if (__builtin_expect(spu_coh_is_reserved(rea) || g_resv_store_active > 0 || (rea + 16u > g_ww_lo && rea < g_ww_hi), 0)) {
        /* an SPU holds the line, or a watch wants to see the store */
        vm_write32(rea, (u32)(ts >> 32));
        vm_write32(rea + 4u, (u32)ts);
        if (wv) vm_write32(rea + 8u, val);
        vm_write32(rea + 12u, 0u);
        s_rep.coh++;
    } else {
        u32 img[4];
        gcm_report_image(img, ts, wv, val, 0u);
        u8* const p = vm_ptr8(rea);
        if (wv) memcpy(p, img, 16);
        else { memcpy(p, img, 8); memcpy(p + 12, &img[3], 4); s_rep.kept++; }   /* the value word is not written at all */
    }
    gcm_twin_report(1u, rea);   /* EDGE_TWIN */
    spurs_external_event();
    s_rep.fast++;
    return 1;
}
/* GCM_REPORT_FAST=2: the walk has written a main-memory report (its code's own values given). */
static void gcm_report_check(u32 v, u32 rea, u64 ts, int wv, u32 val)
{
    const u32 pl = gcm_report_plan(v);
    if (!pl) { s_rep.walk++; return; }
    u32 img[4], now[4];
    memcpy(now, vm_ptr8(rea), 16);
    gcm_report_image(img, ts, wv, val, now[2]);
    s_rep.checks++;
    if (pl == rea && ts == s_report_last_ts && img[0] == now[0] && img[1] == now[1] && img[3] == now[3]) {
        s_rep.raced += img[2] != now[2];   /* the value word alone: an answer or the game's reset (an SPU PUT) came since */
        return;
    }
    s_rep.bad++;
    if (s_rep.bad <= 12)
        fprintf(stderr, "[greport] MISMATCH report 0x%08X: ea 0x%08X / 0x%08X, words %08X %08X %08X %08X / %08X %08X %08X %08X%c",
                v, rea, pl, now[0], now[1], now[2], now[3], img[0], img[1], img[2], img[3], 10);
}
/* Once a pass, under GCM_REPORT_FAST=2 or _STATS=1, or once a check has failed. */
static void gcm_report_line(void)
{
    const unsigned long long t = ps3_qpc_us();
    if (t - s_rep.t < 5000000ull) return;
    static long long o[7];
    const long long n[7] = { s_rep.fast, s_rep.walk, s_rep.coh, s_rep.kept, s_rep.checks, s_rep.bad, s_rep.raced };
    if (s_rep.t)
        fprintf(stderr, "[greport] per 5s (GCM_REPORT_FAST=%d): %lld reports short, %lld by the walk; %lld with the line watched, "
                        "%lld value words kept | check: %lld reports, %lld mismatches (total %lld), %lld value words changed since%c",
                g_gcm_report_fast, n[0] - o[0], n[1] - o[1], n[2] - o[2], n[3] - o[3], n[4] - o[4], n[5] - o[5], n[5], n[6] - o[6], 10);
    memcpy(o, n, sizeof o);
    s_rep.t = t;
}

/* ---- what the loop needs, and whether this run may use it at all ----
 * Not with a diagnostic that sees every packet or word (GCM_METHOD_HASH, GCM_FIFO_BATCH_VERIFY, TCONST_FIFO), not with
 * GCM_FIFO_BATCH=0 (the walk word by word), not with GCM_FLIP_NEEDS_FIFO (the vblank thread reads the position), not for
 * a title that sets the position itself (sys_rsx_context_attribute). lean: s_walk_lean and s_walk_stateless. */
static gcm_frun_ctx s_frun_ctx;
static int gcm_frun_setup(int lean, rsx_state* state)
{
    static int env = -1;
    if (env < 0) {
        const char* t = getenv("TCONST_FIFO"); const char* n = getenv("GCM_FLIP_NEEDS_FIFO"); const char* z = getenv("GCM_ZPASS_INC");
        env = !(t && atoi(t)) && !(n && atoi(n));
        gcm_report_fast_init();
        s_fr_state = state;
        s_frun_ctx.io_page = s_ea_address_table; s_frun_ctx.tr_off = s_tr_off; s_frun_ctx.tr_w = s_tr_w;
        s_frun_ctx.oc_clear = !(z && atol(z));
        s_frun_ctx.report = gcm_fr_report;
    }
    return env && lean && s_mhash_on <= 0 && !s_gcm_syscall_mode && gcm_fifo_batch_on() && !s_fifo_batch_verify;
}
typedef char gcm_frun_trace_is_64[GCM_TRACE_N == 64 ? 1 : -1];   /* rsx_fifo_run.h's & 63 */
