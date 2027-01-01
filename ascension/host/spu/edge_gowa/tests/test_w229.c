/* The loops of ../w229_scan.h and ../ls_fill.h, the lifted code against the natives through their hooks, on made states.
 *   test_w229 <45E0|fill|store> <entry> <exit> <hook> <trials> <seed>
 * Compared where the loop is left: the whole local store, the exit and every register (45E0: those read after it, as listed). */
#include "rj_host.h"
static int id_of(const char* n) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], n)) return i; fprintf(stderr, "no hook %s\n", n); exit(2); }
/* until the exit; the passes the lifted code needed */
static long go(spu_context* c, uint32_t entry, uint32_t out)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    void (*f)(spu_context*) = rj_find(entry); long n = 0; if (!f) rj_die("no entry", c);
    for (;;) { f(c); f = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; if (((uint32_t)c->pc & SPU_LS_MASK) == out) return n; if (!f) rj_die("lost", c); if (((uint32_t)c->pc & SPU_LS_MASK) == entry) n++; if (n > 400000) return -1; }
}
static void splat(spu_context* c, int r, uint32_t v) { for (int j = 0; j < 4; j++) c->gpr[r]._u32[j] = v; }
static uint32_t rf(void) { const uint32_t k = rnd() % 12; return k == 0 ? 0u : k == 1 ? 0x80000000u : k == 2 ? 0x7F7FFFFFu : k == 3 ? 0x7FFFFFFFu : k == 4 ? rnd() & 0x807FFFFFu : (rnd() & 0x80000000u) * (k == 5) | (100u + rnd() % 60u) << 23 | (rnd() & 0x7FFFFFu); }
int main(int argc, char** argv)
{
    const char kind = argv[1][0]; const uint32_t in = strtoul(argv[2], 0, 16), out = strtoul(argv[3], 0, 16); id_of(argv[4]);
    const long trials = atol(argv[5]); s_rng = strtoull(argv[6], 0, 0) * 0x9E3779B97F4A7C15ull + 99; for (int i = 0; i < 9; i++) rnd();
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS); t_spu_direct.depth = ~0u;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); long bad = 0, took = 0, items = 0; double tl = 0, tn = 0;
    for (long i = 0; i < SPU_LS_SIZE; i += 4) { const uint32_t v = rnd(); memcpy(z->ls + i, &v, 4); }
    uint32_t live[4] = { ~0u, ~0u, ~0u, ~0u };
    if (kind == '4') { live[0] = 0x0027A4A3u | 1u << 18 | 1u << 20; live[1] = 0; live[2] = 0xFFFF0000u & ~(1u << 23 | 1u << 27 | 1u << 28 | 1u << 30); live[3] = ~7u; live[0] = 1u << 0 | 1u << 1 | 1u << 5 | 1u << 7 | 1u << 10 | 1u << 15 | 1u << 16 | 1u << 17 | 1u << 18 | 1u << 20 | 1u << 21; }
    for (long t = 0; t < trials; t++) {
        for (int r = 0; r < 128; r++) for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = rnd();
        for (int k = 0; k < 64; k++) { const uint32_t v = rnd(); memcpy(z->ls + (rnd() & 0x3FFF0u), &v, 4); }
        uint32_t n = 1 + rnd() % (rnd() % 8 ? 40 : 900);
        if (kind == '4') {
            const uint32_t i0 = rnd() % 5, st = 4u * (1 + rnd() % 8);
            splat(z, 15, i0); splat(z, 21, i0 + n); splat(z, 10, rnd() & 0x3FFFCu); splat(z, 22, st); splat(z, 7, rf()); splat(z, 17, rf());
            splat(z, 18, rnd() & 1); splat(z, 20, rnd() & 1); splat(z, 28, 0x07800000u); splat(z, 29, 0x3B800000u); splat(z, 27, 0xFFFF); splat(z, 26, 0x3FFF); splat(z, 25, 0x4000); splat(z, 24, 0x7FFF); splat(z, 19, 0x8000); splat(z, 23, 0x00010203u);
            for (uint32_t k = 0; k < n; k++) if (rnd() % 6 == 0) memset(z->ls + ((z->gpr[10]._u32[0] + k * st) & 0x3FFFCu), rnd() & 1 ? 0xFF : 0, 4);
            if (rnd() % 20 == 0) z->gpr[rnd() & 1 ? 7 : 17]._u32[1 + rnd() % 3] ^= 1u << (rnd() & 31);
            if (rnd() % 40 == 0) z->gpr[24 + rnd() % 6]._u32[0] ^= 1;
        } else if (kind == 'f') {
            const uint32_t lo = rnd() % 16 ? rnd() & 0x3FFFFu : rnd(); splat(z, 3, lo); splat(z, 4, lo + 16 * n - rnd() % 16); if (rnd() % 30 == 0) splat(z, 4, rnd());
            splat(z, 126, rnd() % 4 ? 0 : rnd() & 0x3FFF0u); if (rnd() & 1) splat(z, 5, 0);
            if (z->gpr[4]._u32[0] - lo > 0x100000u && z->gpr[4]._u32[0] > lo) splat(z, 4, lo + 32);
        } else { const uint32_t lo = rnd() & 0x3FFFFu; splat(z, 5, lo); splat(z, 7, lo + 128 * n); }
        rj_copy(a, z); rj_copy(b, z);
        g_edge_mode = 0; double t0 = now_ns(); const long pa = go(a, in, out); const double t1 = now_ns(); g_edge_mode = 1; const long pb = go(b, in, out); const double t2 = now_ns(); g_edge_mode = 0;
        tl += t1 - t0; tn += t2 - t1; items += n;
        long p = -1; int r = -1;
        if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) for (p = 0; a->ls[p] == b->ls[p]; p++) {}
        for (int k = 0; k < 128 && r < 0; k++) if (live[k >> 5] >> (k & 31) & 1) if (memcmp(&a->gpr[k], &b->gpr[k], kind == '4' && (k == 18 || k == 20) ? 4 : 16)) r = k;
        took += kind == '4' ? pb < pa || n == 1 : 1;
        if (p >= 0 || r >= 0) if (bad++ < 4) printf("trial %ld n %u: local store %lX, r%d: %08X lifted %08X native\n", t, n, p, r, r < 0 ? 0 : a->gpr[r]._u32[0], r < 0 ? 0 : b->gpr[r]._u32[0]);
    }
    printf("%s: %ld trials, %ld entries, taken %ld, different %ld; lifted %.2f, native %.2f ns an entry\n", argv[4], trials, items, took, bad, tl / items, tn / items);
    return bad != 0;
}
