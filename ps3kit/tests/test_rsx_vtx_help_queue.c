/* The vertex helper's queue (rsx_vtx_help.h) with stand-ins: two threads convert, the draw thread hands over jobs and labels.
 * A conversion reads a "guest buffer"; the label after it lets a third thread (the SPU) overwrite it. Checked: every byte
 * converted is of its own draw, labels are written once, in order, never before the conversions ahead of them. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <immintrin.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef unsigned long DWORD;
#define GetCurrentThreadId() ((DWORD)pthread_self())
typedef struct { u32 v; } rsx_vertex_ref;
typedef struct { struct { u32 count, stride; u8 attrs[16]; } layout; u32 skip; int attr[16]; } rsx_vertex_fetch_plan;
static struct { rsx_vertex_fetch_plan fetch_plan; rsx_vertex_ref* refs; u32 n_refs; } dc;
static struct { int on; u32 v0, base; } s_vr;
static struct { int mode; } s_lrs = { 1 }; static struct { u32 v; } s_lrs_csleep; static struct { int workers; } g_vx; static int g_ld_wb_sync_pending;
static void lrs_wake_consumer(void) {} static void lrs_publish_pending(void) {} static int rsx_vertex_run_ok(void) { return 1; }
#define SLOTS 64u
static volatile u32 gbuf[SLOTS][256]; static volatile u32 label_v; static u64 fail, conv, labels;
static int rsx_vertex_fetch_pos_nt(const rsx_vertex_fetch_plan* p, u32 v0, u32 base, u32 n, u8* dst, u32 ahead) { return 0; }
static void rsx_vertex_fetch_run(const rsx_vertex_fetch_plan* p, u32 v0, u32 base, u32 n, u8* chunk)
{ for (u32 i = 0; i < n; i++) { u32 x = gbuf[base % SLOTS][(v0 + i) & 255u]; if (x != base) __atomic_add_fetch(&fail, 1, 5); for (int k = 0; k < 4; k++) ((u32*)chunk)[4 * i + k] = x; } __atomic_add_fetch(&conv, 1, 5); }
static void rsx_vertex_fetch_many(const rsx_vertex_fetch_plan* p, const rsx_vertex_ref* r, u32 n, u8* chunk) {}
void rsx_live_draw_vtx_join(void);
static u32 last_label; volatile int g_ld_idx_note_on; long long g_ld_idx_hit, g_ld_idx_miss, g_ld_idx_bad; static u16 gidx[SLOTS][256]; static u64 ijobs, ibad; int (*volatile g_zp_idle_work)(unsigned, int);
static u32 ld_dd_crc(const u8* p, u32 n) { return 0; }   /* (textures: test_rsx_tex_help_queue.c) */
#include "rsx_vtx_help.h"
static int ld_vcopy_nt(void) { return 1; }
static void ld_copy_nt(void* d, const void* s, size_t n) { memcpy(d, s, n); }
void rsx_live_draw_vtx_join(void) { ld_vh_join(); }
void vm_write32(uint32_t a, uint32_t v) { if (v <= last_label) { __atomic_add_fetch(&fail, 1000000, 5); } last_label = v; labels++; __atomic_store_n(&label_v, v, __ATOMIC_RELEASE); }
static volatile int quit;
static void* rec(void* x) { u32 r = 1; while (!quit) { if (!ld_vh_poll()) _mm_pause(); r = r * 1103515245u + 12345u; if ((r >> 20) % 97 == 0) for (volatile int i = 0; i < (int)(r >> 16 & 4095); i++); if ((r >> 8) % 60013 == 0) sched_yield(); } return 0; }
static volatile int idle_on; static u64 idle_jobs;
static void* idler(void* x) { const unsigned me = (unsigned)(uintptr_t)x; u32 r = me * 77 + 1; while (!quit) { r = r * 1103515245u + 12345u;
    if (!idle_on || !g_zp_idle_work || g_zp_idle_work(me, 1) < 0) { sched_yield(); continue; }
    int k = 1 + (r >> 16) % 400; while (k-- && !quit) { int q = g_zp_idle_work(me, 0); if (q < 0) break; if (q > 0) __atomic_add_fetch(&idle_jobs, 1, 5); else _mm_pause(); }
    g_zp_idle_work(me, -1); if ((r >> 7) % 11 == 0) for (volatile int i = 0; i < (int)(r >> 16 & 8191); i++); } return 0; }
int main(int c, char** v)
{
    const u32 N = c > 1 ? atoi(v[1]) : 3000000; g_ld_vtx_labels = c > 2 ? atoi(v[2]) : 1; g_ld_vtx_help = 1; g_ld_vtx_list = 0; const int flip = c > 3;
    static u8 ring[1 << 20] __attribute__((aligned(64))); if (!ld_vh_on()) return 2; if (c > 2 && *v[2] == '0') g_ld_vtx_labels = 0;
    if (getenv("VB")) { g_ld_vtx_behind = atoi(getenv("VB")); g_ld_vtx_leave = g_ld_vtx_behind / 2; } pthread_t t, w1, w2; pthread_create(&t, 0, rec, 0); idle_on = 1; g_ld_vtx_idle = 1; pthread_create(&w1, 0, idler, (void*)4); pthread_create(&w2, 0, idler, (void*)5); u32 r = 7; size_t at = 0; u64 later = 0, bad = 0; unsigned long long t0 = __rdtsc(), spun = 0;
    dc.fetch_plan.layout.stride = 16;
    for (u32 i = 1; i <= N; i++) {
        if (i > SLOTS) { unsigned long long a = __rdtsc(); while (__atomic_load_n(&label_v, __ATOMIC_ACQUIRE) < i - SLOTS) { if (s_vh.joined < s_vh_put.v && __rdtsc() - a > 40000) ld_vh_join(); _mm_pause(); if (__rdtsc() - a > 20000000000ull) { printf("STUCK at %u: label %u claim %llu put %llu\n", i, label_v, (unsigned long long)s_vh_claim.v, (unsigned long long)s_vh_put.v); return 1; } } spun += __rdtsc() - a; }
        for (int k = 0; k < 256; k++) { gbuf[i % SLOTS][k] = i; gidx[i % SLOTS][k] = __builtin_bswap16((u16)(i * 7 + k)); }
        r = r * 1103515245u + 12345u; if (flip && (r >> 12) % 501 == 0) g_ld_vtx_labels ^= 1;
        static u8 iring[1 << 18] __attribute__((aligned(64))); static size_t iat; static struct { u8* d; u32 n, i; } chk[512]; static u32 nc;
        const u32 in = 3 + ((r >> 11) % 80) * 3; if (iat + 1024 > sizeof iring || nc == 512) { ld_vh_join(); for (u32 q = 0; q < nc; q++) for (u32 k = 0; k < chk[q].n; k++) if (((u16*)chk[q].d)[k] != (u16)(chk[q].i * 7 + k)) { ibad++; break; } nc = 0; iat = 0; }
        ld_vh_iring(iring + iat); if (ld_vh_index(iring + iat, (const u8*)gidx[i % SLOTS], in)) { ijobs++; chk[nc].d = iring + iat; chk[nc].n = in; chk[nc++].i = i; } iat += (in * 2 + 3) & ~3u;
        dc.n_refs = 1 + (r >> 16) % 250; s_vr.on = 1; s_vr.v0 = 0; s_vr.base = i; if (at + 4096 > sizeof ring) { ld_vh_join(); at = 0; }
        if (!ld_vh_take(2u, 16u, ring + at, 0)) { bad++; ld_vh_join(); }
        at += (dc.n_refs * 16u + 63u) & ~63u;
        if (rsx_live_draw_label_later(4, i)) later++; else vm_write32(4, i);
        if ((r >> 9) % 701 == 0) { ld_vh_join(); if (label_v != i) { __atomic_add_fetch(&fail, 1, 5); } }
    }
    ld_vh_join(); quit = 1; pthread_join(t, 0); pthread_join(w1, 0); pthread_join(w2, 0); printf("index jobs %llu, wrong %llu; idle workers did %llu, still looking %u; ", (unsigned long long)ijobs, (unsigned long long)ibad, (unsigned long long)idle_jobs, s_vh_idle.looking);
    printf("labels=%d%s: %u draws, %llu conversions, %llu labels (%llu queued), by the draw thread %lld, queue full %llu, wrong %llu, %.0f cycles a draw\n", g_ld_vtx_labels, flip ? " switching" : "", N, (unsigned long long)conv, (unsigned long long)labels, (unsigned long long)later, s_vh.stolen, (unsigned long long)bad, (unsigned long long)fail, (double)(__rdtsc() - t0) / N);
    return ibad || s_vh_idle.looking || fail || labels != N || conv + bad != N;
}
