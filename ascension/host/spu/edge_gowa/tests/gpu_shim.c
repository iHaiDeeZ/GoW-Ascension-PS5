/* The stage driver's GPU side (host/spu/edge_gpu_light.c) in test_edge_rgn (GPU=1): the file itself, its hooks called
 * through counters, the renderer's flags given by the test (and changed at a hook call of the test's choice, so that
 * the late paths run too), its records and its notes set back before each run so that two runs of a job give the same. */
#define edge_gpu_light_73e0 real_light_73e0
#define edge_gpu_bin_a928 real_bin_a928
#define edge_gpu_nt_f538 real_nt_f538
#define edge_gpu_nt_bbc8 real_nt_bbc8
#define edge_gpu_nt_9080 real_nt_9080
#define edge_gpu_nt_51d0 real_nt_51d0
#include "edge_gpu_light.c"
#undef edge_gpu_light_73e0
#undef edge_gpu_bin_a928
#undef edge_gpu_nt_f538
#undef edge_gpu_nt_bbc8
#undef edge_gpu_nt_9080
#undef edge_gpu_nt_51d0
volatile int g_ld_eg_want, g_ld_eg_ready = 1, g_ld_eg_diag, g_ld_eg_bin_want, g_ld_eg_bin_ready = 1, g_ld_eg_nt_want, g_ld_eg_nt_ready = 1;
int (*volatile g_ld_eg_lookup)(const unsigned char* v0, void* out, unsigned cap);
int (*volatile g_ld_eg_lookup_at)(uint32_t rec16, uint32_t gen, void* out, unsigned cap);
void rsx_eg_report(char* out, size_t size) { if (size) *out = 0; }
int gpu_at, gpu_what; long gpu_calls[6], gpu_ret[6]; static int s_n;
/* what the flags are from the gpu_at'th hook call on: bit 0 the renderer's first pass gone, 1 the second, 2 the third; 3 mode 0, 4 bin off, 5 nt off */
static void step(void)
{
    if (++s_n != gpu_at) return;
    if (gpu_what & 1) g_ld_eg_ready = 0; if (gpu_what & 2) g_ld_eg_bin_ready = 0; if (gpu_what & 4) g_ld_eg_nt_ready = 0;
    if (gpu_what & 8) s_mode = 0; if (gpu_what & 16) s_bin_on = 0; if (gpu_what & 32) s_nt_on = 0;
}
#define W(i, name, real) int name(spu_context* c) { step(); const int r = real(c); gpu_calls[i]++; gpu_ret[i] += r != 0; return r; }
/* The recorded jobs are not of the layout the pass takes (they have two streams, 1 and 2). Where the stage driver has
 * decoded the streams and calls 0xF538 on the positions (0x584C), lifted or region, the job becomes a rigid lit one:
 * streams 1 3 4, a normal and a tangent of random directions, a random matrix, a light set. */
/* the light set lit_job made last (the mesh test: a job whose mesh is kept never comes to 0xF538) */
static uint8_t s_lset[32], s_lval[0x400]; static int s_lls;
void gpu_lights(uint8_t* ls) { if (s_lls) { memcpy(ls + 0x11000, s_lset, 32); memcpy(ls + 0x38000, s_lval, sizeof s_lval); } }
int gpu_last(uint8_t* out, uint32_t cap, uint64_t* at)   /* the record of the run, if it made one */
{
    *at = 0; if (s_ring_head <= 64) return 0;
    const egl_hdr* h = (const egl_hdr*)(s_ring + 64); if (h->bytes + 16u > cap) return 0;
    memcpy(out, h->pos0, 12); memcpy(out + 12, &h->nverts, 4); memcpy(out + 16, s_ring + 64 + EGL_HDR, h->bytes); return (int)h->bytes + 16;
}
int gpu_lit; unsigned long long gpu_seed; static unsigned long long s_x; static long s_made;
static uint32_t rn(void) { s_x += 0x9E3779B97F4A7C15ull; unsigned long long z = s_x; z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull; z = (z ^ z >> 27) * 0x94D049BB133111EBull; return (uint32_t)(z >> 32); }
static float rf(float a, float b) { return a + (b - a) * (float)(rn() & 0xFFFFFF) / 16777216.0f; }
static void put(uint8_t* ls, uint32_t a, float f) { egl_put_be32(ls + (a & (SPU_LS_SIZE - 4u)), egl_u(f)); }
int gpu_keep_mat;   /* the job's own matrix (the mesh test's "move": it is read before 0xF538) */
static void lit_job(spu_context* c)
{
    uint8_t* ls = c->ls; const uint32_t n = c->gpr[3]._u32[0], span = 16u * ((n + 7u) & ~7u), a0 = c->gpr[4]._u32[0];
    if (!n || n > 512u || (a0 & 15u) || a0 < 0x20000u || a0 + 8u * span > 0x37000u) return;
    s_made++; s_lls = 1;
    static const uint8_t ids[8] = { 1, 3, 4, 0, 0, 0, 0, 0 }; memcpy(ls + EGL_C + 0x160, ids, 8); ls[EGL_C] = (uint8_t)((ls[EGL_C] & 0xF0u) | 7u);
    for (uint32_t k = 0; k < 8; k++) egl_put_be32(ls + EGL_C + 0x10 + 4 * k, a0 + k * span);
    egl_put_be32(ls + EGL_C + 0x5C, a0); egl_put_be32(ls + EGL_C + 0x60, 0); egl_put_be32(ls + EGL_C + 0x64, a0 + span); egl_put_be32(ls + EGL_C + 0x68, a0 + 2 * span);
    for (uint32_t v = 0; v < 2 * (span / 16u); v++) for (uint32_t k = 0; k < 4; k++) put(ls, a0 + span + 16 * v + 4 * k, k < 3 ? rf(-1, 1) : rn() & 1 ? 1.0f : -1.0f);
    /* the object's matrix (0x10480, the stage driver's r9): rows of length 1, or not (then 0xBBC8 is called) */
    const float sc = rn() & 1 ? 1.0f : rf(0.3f, 3.0f), a = rf(0, 6.28f), cs = __builtin_cosf(a), sn = __builtin_sinf(a); const float m[3][3] = { { cs, -sn, 0 }, { sn, cs, 0 }, { 0, 0, 1 } };
    if (!gpu_keep_mat) for (uint32_t i = 0; i < 3; i++) for (uint32_t k = 0; k < 3; k++) put(ls, 0x10480 + 16 * i + 4 * k, m[i][k] * sc);
    /* the light set (0x11000, the stage driver's r11): 0 to 3 of each kind, past the arrays */
    const uint32_t s = 0x11000u, at = 0x38000u, nl[3] = { rn() % 3u, rn() % 4u, rn() % 3u }, nn = nl[0] + nl[1] + nl[2];
    if (rn() % 8u) { for (uint32_t k = 0; k < 3; k++) { egl_put_be32(ls + s + 4 * k, at + 16 * 16 * k - s); egl_put_be32(ls + s + 0x10 + 4 * k, nl[k]); } for (uint32_t i = 0; i < 3 * 16 * 4; i++) put(ls, at + 4 * i, rf(-2, 2)); (void)nn; }
    /* one that is not to be taken, now and then */
    switch (rn() % 16u) { case 0: egl_put_be32(ls + EGL_C + 0x60, a0 + 3 * span); break; case 1: ls[EGL_C + 0x162] = 5; break; case 2: egl_put_be32(ls + EGL_C + 0x68, a0 + 3 * span); break; case 3: egl_put_be32(ls + EGL_C + 0x68, 0); break; }
    memcpy(s_lset, ls + 0x11000, 32); memcpy(s_lval, ls + 0x38000, sizeof s_lval);
}
#define edge_gpu_nt_f538 pre_nt_f538
W(0, edge_gpu_light_73e0, real_light_73e0) W(1, edge_gpu_bin_a928, real_bin_a928) W(2, edge_gpu_nt_f538, real_nt_f538) W(3, edge_gpu_nt_bbc8, real_nt_bbc8) W(4, edge_gpu_nt_9080, real_nt_9080) W(5, edge_gpu_nt_51d0, real_nt_51d0)
#undef edge_gpu_nt_f538
int edge_gpu_nt_f538(spu_context* c) { if (gpu_lit && (c->gpr[0]._u32[0] & SPU_LS_MASK) == 0x5850u) lit_job(c); return pre_nt_f538(c); }
static uint8_t s_keep[2][1 << 20]; static uint64_t s_len[2];
void gpu_begin(int on)
{
    if (!s_ring) { setenv("GOWA_EDGE_GPU", "2", 0); setenv("GOWA_EDGE_GPU_BIN", "1", 0); setenv("GOWA_EDGE_GPU_NT", "1", 0); egl_mode(); if (!s_ring) abort(); }
    s_mode = on ? 2 : 0; s_bin_on = on; s_nt_on = on; g_ld_eg_ready = g_ld_eg_bin_ready = g_ld_eg_nt_ready = 1; s_n = 0; s_ring_head = 64; s_x = gpu_seed;
    for (int i = 0; i < EGB_SLOTS; i++) { s_egb[i].live = 0; s_egt[i].live = 0; s_egt[i].norm = 0; s_egt[i].ck_live = 0; s_egk[i].live = 0; }
}
void gpu_save(int k) { const uint64_t n = s_ring_head < sizeof s_keep[0] ? s_ring_head : sizeof s_keep[0]; s_len[k] = s_ring_head; memcpy(s_keep[k], s_ring, n); }
int gpu_differ(void) { return s_len[0] != s_len[1] || memcmp(s_keep[0], s_keep[1], s_len[0] < sizeof s_keep[0] ? s_len[0] : sizeof s_keep[0]); }
void gpu_report(void)
{
    static const char* const nm[6] = { "73E0", "A928", "F538", "BBC8", "9080", "51D0" };
    printf("  %ld runs made rigid lit ones\n", s_made);
    for (int i = 0; i < 6; i++) printf("  hook %s: %ld calls, %ld skipped\n", nm[i], gpu_calls[i], gpu_ret[i]);
    for (int i = 0; i < EGN_N; i++) if (EGL_SUM(n, i)) printf("  %s %lld\n", k_egn_name[i], EGL_SUM(n, i));
    for (int i = 0; i < EGB_N; i++) if (EGL_SUM(nb, i)) printf("  %s %lld\n", k_egb_name[i], EGL_SUM(nb, i));
    for (int i = 0; i < EGT_N; i++) if (EGL_SUM(nt, i)) printf("  %s %lld\n", k_egt_name[i], EGL_SUM(nt, i));
    for (int i = 0; i < EGK_N; i++) if (EGL_SUM(nk, i)) printf("  %s %lld\n", k_egk_name[i], EGL_SUM(nk, i));
}
