/* LD_TEX_HELP: the vertex helper's queue (rsx_vtx_help.h) with textures' pieces, their checks, index jobs and labels mixed, by a draw
 * thread and a recorder that naps now and then. Checked: every byte copied, every check's answer (one in fifty is asked with a wrong
 * sum on purpose), no label before the jobs ahead of it and none out of order. Arguments: seed, seconds, naps 0|1, labels 0|1. */
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include <x86intrin.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef struct { u32 v; } rsx_vertex_ref;
typedef struct { struct { u32 count, stride; u8 attrs[16]; } layout; u32 skip; struct { u32 a; } attr[16]; } rsx_vertex_fetch_plan;
typedef unsigned long DWORD;
#define GetCurrentThreadId() ((DWORD)pthread_self())
static unsigned long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static struct { int mode; } s_lrs = { 1 };
static struct { int v; } s_lrs_csleep;
static void lrs_wake_consumer(void) {}
static void lrs_publish_pending(void) {}
static struct { int on; u32 v0, base; } s_vr;
static struct { u32 n_refs; rsx_vertex_ref* refs; rsx_vertex_fetch_plan fetch_plan; } dc;
static int g_ld_wb_sync_pending; static struct { int workers; } g_vx;
volatile int g_ld_idx_note_on;
int (*volatile g_zp_idle_work)(unsigned, int);
static int rsx_vertex_run_ok(void) { return 1; }
static int rsx_vertex_fetch_pos_nt(const void* p, u32 a, u32 b, u32 n, u8* d, u32 h) { (void)p;(void)a;(void)b;(void)n;(void)d;(void)h; return 1; }
static int rsx_vertex_fetch_run(const void* p, u32 a, u32 b, u32 n, u8* d) { (void)p;(void)a;(void)b;(void)n;(void)d; return 1; }
static int rsx_vertex_fetch_many(const void* p, const void* r, u32 n, u8* d) { (void)p;(void)r;(void)n;(void)d; return 1; }
static int ld_vcopy_nt(void) { return 1; }
__attribute__((target("avx2"))) static void ld_copy_nt(void* d, const void* s, size_t n) { memcpy(d, s, n); }
__attribute__((target("sse4.2"))) static u32 ld_dd_crc(const u8* p, u32 n) { u64 c = ~0u; u32 i = 0; for (; i + 8 <= n; i += 8) { u64 x; memcpy(&x, p + i, 8); c = _mm_crc32_u64(c, x); } for (; i < n; i++) c = _mm_crc32_u8((u32)c, p[i]); return (u32)c; }
#define LABELS 4096u
static struct { u32 want; u64 need; } s_lab[LABELS]; static u32 s_labval[LABELS]; static volatile long long s_early, s_order; static volatile u32 s_lastlab;
static int ld_vh_done_x(u64 k);
void vm_write32(uint32_t a, uint32_t v)
{   /* every job before the label is finished, and labels come in order */
    if (v != s_lastlab + 1u) s_order++;
    s_lastlab = v;
    const u64 need = s_lab[a].need;
    for (u64 k = need > 256 ? need - 256 : 0; k < need; k++) if (!ld_vh_done_x(k)) { s_early++; break; }
    __atomic_store_n(&s_labval[a], v, __ATOMIC_RELEASE);
}
void rsx_live_draw_vtx_join(void);
#include "rsx_vtx_help.h"
static int ld_vh_done_x(u64 k) { return ld_vh_done(k); }
void rsx_live_draw_vtx_join(void) { ld_vh_join(); }
static volatile int s_stop; static volatile int s_naps;
static void* rec(void* x) { (void)x; unsigned r = 1; while (!s_stop) { if (!ld_vh_poll()) _mm_pause(); r = r * 1103515245u + 12345u; if (s_naps && (r >> 16) % 9000 == 0) usleep(1000); } return 0; }
static u64 rs; static u32 rnd(u32 n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (u32)((rs >> 11) % n); }
#define RING (64u << 20)
#define GUEST (32u << 20)
typedef struct { u32 row, rows, pitch, start, off; } lev;
typedef struct { u64 serial; int torn; } ans;
int main(int ac, char** av)
{
    rs = 88172645463325252ull + (ac > 1 ? strtoull(av[1], 0, 10) * 7919u : 0); const double secs = ac > 2 ? atof(av[2]) : 10; s_naps = ac > 3 && atoi(av[3]);
    if (ac > 4) g_ld_vtx_labels = atoi(av[4]);
    u8* guest = aligned_alloc(4096, GUEST + 4096); u8* ring = aligned_alloc(4096, RING + 4096); u8* copy = malloc(GUEST);
    for (u32 i = 0; i < GUEST; i += 8) { u64 x = rs; rnd(2); memcpy(guest + i, &x, 8); }
    memcpy(copy, guest, GUEST);
    g_ld_vtx_help = 1; if (!ld_vh_on()) { puts("no start"); return 1; }
    pthread_t t; pthread_create(&t, 0, rec, 0);
    long long tex = 0, bad = 0, wrong = 0, bytes = 0, frames = 0, checks = 0, inl = 0, idx = 0, badi = 0, torn_seen = 0; u32 lab = 0, stuck = 0;
    ans pend[192]; u32 np = 0; const DWORD t0 = ms();
    while (ms() - t0 < secs * 1000) {
        static lev all[8192]; static struct { u32 dst, src, n; } ix[4096]; u32 na = 0, ni = 0, used = 0; const u32 nt = 1 + rnd(rnd(4) ? 20 : 200);
        for (u32 k = 0; k < nt; k++) {
            lev lv[12]; const u32 n = 1 + rnd(11); u32 row = 8u << rnd(11), rows = 1u << rnd(10); u32 span = 0;
            if (rnd(5) == 0) row += 8 * rnd(30);
            const u32 o = rnd(GUEST / 2 / 16) * 16; u64 tot = 0;
            for (u32 m = 0; m < n; m++) { lv[m].row = row; lv[m].rows = rows; lv[m].pitch = (row + 255) & ~255u; lv[m].off = o + span; span += row * rows; tot += 511 + (u64)lv[m].pitch * rows; row = row > 8 ? (row / 2 + 7) & ~7u : 8; rows = rows > 1 ? rows / 2 : 1; }
            if (o + span > GUEST || used + tot > RING || na + n > 8192) break;
            const u32 crc = ld_dd_crc(guest + o, span);
            for (u32 i = 0; i < np;) { const int a = ld_tc_answer(pend[i].serial); if (a < 0) { i++; continue; } if (pend[i].torn ? a != 0 : a != 1) wrong++; if (!a) torn_seen++; pend[i] = pend[--np]; }
            ld_tc_begin();
            for (u32 m = 0; m < n; m++) { lv[m].start = (used + 511) & ~511u; used = lv[m].start + lv[m].pitch * lv[m].rows; ld_tc_level(ring + lv[m].start, guest + lv[m].off, lv[m].row, lv[m].pitch, lv[m].rows); all[na++] = lv[m]; bytes += (u64)lv[m].row * lv[m].rows; }
            tex++; u64 serial; const int lie = rnd(50) == 0;   /* a check that must say "written meanwhile" */
            if (np < 192 && ld_tc_check(guest + o, span, lie ? crc ^ 1u : crc, &serial)) { pend[np].serial = serial; pend[np++].torn = lie; checks++; } else { ld_tc_wait(); inl++; for (u64 q = s_tc_first; q < s_vh_put.v; q++) if (!ld_vh_done(q)) bad++; }
            if (rnd(3) == 0 && ni < 4096 && used + 70000 < RING) { const u32 c = 1 + rnd(30000), so = rnd(GUEST / 2) & ~1u; used = (used + 63) & ~63u; ix[ni].dst = used; ix[ni].src = so; ix[ni].n = c; if (!ld_vh_index(ring + used, guest + so, c)) ld_vh_swap16(ring + used, guest + so, c); used += 2 * c; ni++; idx++; }
            if (rnd(4) == 0) { const u32 a = lab % LABELS; s_lab[a].need = s_vh_put.v; s_lab[a].want = lab + 1; if (!rsx_live_draw_label_later(a, lab + 1)) vm_write32(a, lab + 1); lab++; }
        }
        ld_vh_join();                      /* the frame's end: nothing may be missing */
        for (u32 i = 0; i < na; i++) for (u32 y = 0; y < all[i].rows; y++) if (memcmp(ring + all[i].start + (size_t)y * all[i].pitch, guest + all[i].off + (size_t)y * all[i].row, all[i].row)) { bad++; break; }
        for (u32 i = 0; i < ni; i++) for (u32 q = 0; q < ix[i].n; q++) { u16 a, b; memcpy(&a, ring + ix[i].dst + 2 * q, 2); memcpy(&b, guest + ix[i].src + 2 * q, 2); if (a != (u16)(b << 8 | b >> 8)) { badi++; break; } }
        for (u32 i = 0; i < na; i++) memset(ring + all[i].start, 0xEE, (size_t)all[i].pitch * all[i].rows);
        frames++;
        if (lab) { const DWORD w = ms(); while (__atomic_load_n(&s_labval[(lab - 1) % LABELS], __ATOMIC_ACQUIRE) != lab) if (ms() - w > 2000) { stuck++; break; } }
        if (stuck) break;
    }
    s_stop = 1; pthread_join(t, 0);
    if (memcmp(copy, guest, GUEST)) bad += 1000000;
    printf("seed %s naps %d labels %d: %lld frames %lld textures %.1f GB; pieces %lld by the queue, %lld own, checks %lld (+%lld inline), torn seen %lld, idx %lld, labels %u | BAD copies %lld, idx %lld, wrong answers %lld, labels early %lld, out of order %lld, stuck %u\n", ac > 1 ? av[1] : "0", s_naps, g_ld_vtx_labels, frames, tex, bytes / 1e9, s_tcs.pieces, s_tcs.own, checks, inl, torn_seen, idx, lab, bad, badi, wrong, s_early, s_order, stuck);
    return bad || badi || wrong || s_early || s_order || stuck;
}
