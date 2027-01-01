/* The loops of ../pt1_particles.h, the lifted code against the natives through their hooks, on made states.
 *   test_pt1 <70EC|D230|...|all> <trials> <seed> [plain]
 * Compared where the loop is left: the exit, the whole local store and every register but those listed at s_dead.
 * "plain": only ordinary numbers and batches, for the times. */
static int t_exit(const void* ctx);   /* run_pt1.sh puts it at the head of the exits: 1 = this is where the loop is left */
#include "rj_host.h"
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>
static uint32_t EXA, EXB;   /* the exits */
#define EXC 0x9788u         /* 70EC: a further test of a particle (byte 0x158 at r97), with calls of its own; the native leaves it all */
static int t_exit(const void* ctx) { const uint32_t pc = (uint32_t)((const spu_context*)ctx)->pc & SPU_LS_MASK; return pc == EXA || pc == EXB || pc == EXC; }
/* until an exit; the loops go round by direct jumps as shipped, or one transfer at a time through here */
static void go(spu_context* c, uint32_t entry)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    void (*f)(spu_context*) = rj_find(entry); if (!f) rj_die("no entry", c);
    for (long k = 0;; k++) {
        f(c); f = g_spu_trampoline_fn; g_spu_trampoline_fn = 0;
        if (t_exit(c)) return;
        if (!f || k > 100000000) rj_die("lost", c);
    }
}
static int s_plain;
static uint32_t pick(uint32_t n) { return rnd() % n; }
static float uf(float a, float b) { const unsigned m = _mm_getcsr(); _mm_setcsr(0x1F80); const float r = a + (b - a) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; _mm_setcsr(m); return r; }
static uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint32_t nasty(void)
{
    static const uint32_t t[] = { 0u, 0x80000000u, 1u, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7F800001u, 0x7FC00000u,
        0x7FFFFFFFu, 0xFFFFFFFFu, 0x7E800000u, 0xFE999999u, 0x4AFFFFFFu, 0x4B000000u, 0x4F000000u, 0xCF000000u, 0x7F000000u, 0x00FFFFFFu };
    const uint32_t k = pick(30);
    return k < 22 ? t[k] : k < 24 ? rnd() : k < 26 ? (rnd() & 0x807FFFFFu) : (rnd() & 0x80FFFFFFu) | 0x7E000000u;
}
static int s_bad;   /* this trial's share of nasty numbers, in 1/1000 */
static uint32_t F(float a, float b) { return s_bad && pick(1000) < (uint32_t)s_bad ? nasty() : bits(uf(a, b)); }
static spu_context* z;
static void w32(uint32_t ea, uint32_t v) { v = __builtin_bswap32(v); memcpy(z->ls + (ea & SPU_LS_MASK & ~3u), &v, 4); }
static uint32_t r32(uint32_t ea) { uint32_t v; memcpy(&v, z->ls + (ea & SPU_LS_MASK & ~3u), 4); return __builtin_bswap32(v); }
static void q4(uint32_t ea, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { w32(ea, a); w32(ea + 4, b); w32(ea + 8, c); w32(ea + 12, d); }
static void R(int r, uint32_t v) { z->gpr[r]._u32[0] = v; }                               /* the word used; the others stay random */
static void S(int r, uint32_t v) { for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = v; }
static void V(int r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { z->gpr[r]._u32[0] = a; z->gpr[r]._u32[1] = b; z->gpr[r]._u32[2] = c; z->gpr[r]._u32[3] = d; }
static void cwds(int a) { V(a, 0x00010203, 0x14151617, 0x18191A1B, 0x1C1D1E1F); V(a + 1, 0x10111213, 0x00010203, 0x18191A1B, 0x1C1D1E1F); V(a + 2, 0x10111213, 0x14151617, 0x00010203, 0x1C1D1E1F); V(a + 3, 0x10111213, 0x14151617, 0x18191A1B, 0x00010203); }
/* a count: mostly a batch, 1 and 2 often */
static uint32_t count(uint32_t most) { const uint32_t k = pick(16); return s_plain ? 16 + pick(48) : k == 0 ? 1 : k == 1 ? 2 : k == 2 ? 3 + pick(most - 3) : 2 + pick(40); }
/* a place for n things: any quadword that is free, at times one that is not, the very end of the local store or over it */
static uint32_t s_used[16][2]; static int s_nused;
static uint32_t place(uint32_t n, uint32_t size)
{
    const uint32_t need = n * size, k = s_plain ? 99 : pick(40), room = SPU_LS_SIZE - 0x15000u;
    uint32_t at = 0x14000u;
    if (need > room) return at;
    if (k == 0) at = SPU_LS_SIZE - need;
    else if (k == 1) at = SPU_LS_SIZE - need + 16u * (1 + pick(8));
    else if (k == 2) at += pick(room - need + 1u);
    else for (int i = 0; i < 200; i++) {
        at = 0x14000u + 16u * pick((room - need) / 16u + 1u);
        int hit = 0;
        for (int j = 0; j < s_nused; j++) hit |= at < s_used[j][1] && s_used[j][0] < at + need;
        if (!hit || k == 3) break;
    }
    if (s_nused < 16) { s_used[s_nused][0] = at; s_used[s_nused++][1] = at + need; }
    return at;
}
#define SOME(n) (!s_plain && !pick(n))

/* ---- the states ---- */
static uint32_t mk_7f58(void)
{
    const uint32_t n = count(400), b = place(n, 160), i0 = SOME(3) ? pick(1000) : 0;
    R(20, b); R(22, i0); R(84, i0 + n);
    S(24, 0x3F22F983); S(25, 0x3FC90FD9); S(26, 0x33A22168); S(27, 0xBAB24992); S(28, 0x3D2AA035); S(29, 0xB94C8C6D); S(30, 0x3C088342); S(31, 0xBEFFFFDF); S(32, 0xBE2AAAA1);
    S(36, 0x3F000000); S(37, 0x3F800000); S(21, 0x80000000); S(23, 0x00010203); V(33, 0, 0, ~0u, 0); V(34, 0, ~0u, 0, 0); V(35, ~0u, 0, 0, 0);
    V(99, F(-2, 2), F(-2, 2), F(-2, 2), F(-2, 2));
    if (SOME(60)) z->gpr[24 + pick(14)]._u32[pick(4)] ^= 1u << pick(32);
    for (uint32_t k = 0; k < n; k++) { w32(b + 160 * k + 0x70, F(0, 40)); w32(b + 160 * k + 0x7C, SOME(8) ? F(-8e6f, 8e6f) : F(-20, 20)); }
    EXA = EXB = 0x68D8; return n;
}
static void mk_rand(int r) { for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = pick(4) || s_plain ? bits((float)pick(65537) * (1.0f / 65536.0f)) : F(-1, 3); }
static uint32_t mk_5920(void)
{
    const uint32_t m = 1 + pick(s_plain ? 10 : pick(6) ? 14 : 400), pi = place(m, 4), pv = place(m, 16), to = place(1, 160);
    S(12, 0x10001); S(15, 75); S(17, 0x37000000); cwds(61); R(13, SOME(30) ? pi + pick(4) : pi & ~3u); R(14, pv); R(40, SOME(20) ? pv + 16 * pick(4) : to); R(16, 0); R(87, m); mk_rand(41);
    if (SOME(60)) z->gpr[(int[]){ 12, 15, 17, 61, 62, 63, 64 }[pick(7)]]._u32[pick(4)] ^= 1u << pick(32);
    if (!z->gpr[12]._u32[0]) R(12, 1);
    for (uint32_t k = 0; k < m; k++) { w32(pi + 4 * k, SOME(200) ? rnd() : pick(10)); q4(pv + 16 * k, F(-9, 9), F(-9, 9), F(-9, 9), F(-9, 9)); }
    EXA = EXB = 0x5AD8; return m;
}
static uint32_t s_sp;
static uint32_t mk_5698(void)
{
    const uint32_t n = count(300), m = pick(5) ? 1 + pick(10) : 0, to = place(n, 160), sp = s_sp, from = place(1, 160), pi = place(m, 4) & ~3u, pv = place(m, 16), life = place(1, 16), st = 16 * (1 + pick(12)), at = place(n, st < 200 ? st : 200);
    R(1, sp); R(40, to); R(81, SOME(30) ? to + 16 * pick(8) : from); R(43, 0); R(84, n); S(46, 0x00010203); R(44, m ? ~0u : 0u); R(87, m); mk_rand(41); (void)life;
    R(42, 0); R(45, st); w32(sp + 0x140, at); w32(sp + 0x2D0, pv); w32(sp + 0x100, pi); w32(sp + 0xF0, F(0, 100));
    for (uint32_t k = 0; k < n; k++) w32(at + st * k + 12, F(0, 100));
    for (uint32_t k = 0; k < m; k++) { w32(pi + 4 * k, SOME(300) ? rnd() : pick(10)); q4(pv + 16 * k, F(-9, 9), F(-9, 9), F(-9, 9), F(-9, 9)); }
    for (uint32_t k = 0; k < 40; k++) w32(z->gpr[81]._u32[0] + 4 * k, F(-10, 10));
    w32(z->gpr[81]._u32[0] + 0x84, F(0.1f, 20));
    EXA = EXB = 0x5B40; return n;
}
static uint32_t mk_cb90(void)
{
    const uint32_t n = count(400), st = 16 * (1 + pick(12)), b = place(n, 160), src = place(n, st), mat = place(1, 64);
    R(0, 0x3456C); R(23, n); R(14, 0); R(11, b); S(10, st); S(12, 0x00010203); V(13, 0, 0, 0, 0); R(25, src); R(24, SOME(3) ? src + 16 : place(n, st)); R(16, mat);
    if (SOME(12)) { R(25, b + 16 * pick(10)); S(10, 160); } if (SOME(12)) { R(24, b + 16 * pick(10)); S(10, 160); } if (SOME(30)) R(16, b + 16 * pick(10)); if (SOME(60)) z->gpr[12]._u32[pick(4)] ^= 1;
    const uint32_t s2 = z->gpr[10]._u32[0];
    for (uint32_t k = 0; k < n; k++) { q4(z->gpr[25]._u32[0] + s2 * k, F(-90, 90), F(-90, 90), F(-90, 90), F(0, 1)); q4(z->gpr[24]._u32[0] + s2 * k, F(-90, 90), F(-90, 90), F(-90, 90), F(0, 1)); }
    for (uint32_t k = 0; k < 4; k++) q4(z->gpr[16]._u32[0] + 16 * k, F(-1, 1), F(-1, 1), F(-1, 1), F(-1, 1));
    EXA = EXB = 0x3456C; return n;
}
static uint32_t mk_54d8(void)
{
    const uint32_t n = 1 + pick(s_plain ? 60 : pick(5) ? 30 : 500); mk_rand(3); S(12, 0x10001); S(13, 75); S(16, 0x37000000); cwds(61); R(15, 0); R(14, n);
    if (SOME(60)) z->gpr[(int[]){ 13, 16, 61, 62, 63, 64 }[pick(6)]]._u32[pick(4)] ^= 1u << pick(32);
    EXA = EXB = 0x566C; return n;
}
static uint32_t mk_8188(void)
{
    const uint32_t n = count(400), b = place(n, 160); R(12, b); R(13, 0); R(84, n); R(16, F(-3, 3)); R(17, F(-3, 3)); R(19, F(-3, 3));
    for (uint32_t k = 0; k < n; k++) { w32(b + 160 * k + 0x80, F(0, 1)); w32(b + 160 * k + 0x74, F(-5, 5)); w32(b + 160 * k + 0x7C, F(-9, 9)); }
    EXA = EXB = 0x64B8; return n;
}
static uint32_t mk_8320(void)
{
    const uint32_t n = count(400), b = place(n, 160); R(10, b); R(11, 0); R(84, n); R(12, F(0, 1)); R(14, F(0, 1)); R(15, F(0, 10)); R(16, F(10, 200)); R(17, F(0, 1)); S(13, 0x80000000); S(18, 0x00010203);
    for (uint32_t k = 0; k < n; k++) w32(b + 160 * k + 0x38, F(-200, 5));
    EXA = EXB = 0x6A48; return n;
}
static uint32_t mk_6670(void)
{
    const uint32_t n = count(400), b = place(n, 160), p = place(1, 16) & ~15u; R(9, b); R(10, 0); R(84, n); R(88, (SOME(20) ? b + 16 * pick(40) : p) - 0x1C0);
    for (uint32_t k = 0; k < n; k++) q4(b + 160 * k + 0x50, F(0, 1), F(0, 1), F(0, 1), F(0, 1));
    w32(z->gpr[88]._u32[0] + 0x1CC, F(0, 3));
    EXA = EXB = 0x66D0; return n;
}
static uint32_t copy_n(void) { return s_plain ? 60 + pick(400) : count(2000); }
/* a second place: free, or close to the first on either side */
static uint32_t close_to(uint32_t a, uint32_t n, uint32_t size) { return SOME(3) ? (a + size * (pick(80) - 40u)) : place(n, size) & ~(size - 1u); }
static uint32_t mk_4b78(void)
{
    const uint32_t n = copy_n(), i0 = SOME(4) ? pick(50) : 0, s = place(n, 2) & ~1u, d = close_to(s, n, 2);
    R(8, i0); R(11, i0 + n); R(7, SOME(40) ? d + 1 : d); R(9, s - 2 * i0 + (SOME(40) ? 1 : 0)); EXA = EXB = 0x4BB0; return n;
}
static uint32_t mk_4c10(void) { const uint32_t n = copy_n(), s = place(n, 4) & ~3u, d = close_to(s, n, 4); R(9, 0); R(10, n); R(7, SOME(40) ? s + pick(4) : s); R(6, SOME(40) ? d + pick(4) : d); EXA = EXB = 0x4C40; return n; }
static uint32_t mk_4c68(void) { const uint32_t n = copy_n(), s = place(n, 4) & ~3u, d = close_to(s, n, 4); R(7, 0); R(9, n); R(6, SOME(40) ? s + pick(4) : s); R(8, SOME(40) ? d + pick(4) : d); EXA = EXB = 0x4C98; return n; }
static void shuffles(void)
{
    q4(0x10970, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213); q4(0x10980, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617); q4(0x10B60, 0x04050607, 0x08090A0B, 0x00010203, 0x00010203);
    if (SOME(100)) z->ls[(uint32_t[]){ 0x10970, 0x10980, 0x10B60 }[pick(3)] + pick(16)] ^= 1u << pick(8);
}
static uint32_t mk_d230(void)
{
    const uint32_t sp = SOME(40) ? 16 * pick(20) : s_sp, at = SOME(40) ? sp - 0x100 + 4 * pick(80) : place(1, 64) & ~3u, k = pick(4), tab = SOME(40) ? sp - 0x140 + 16 * pick(30) : place(4, 176);
    shuffles(); R(0, 0x3456C); V(1, sp, rnd(), rnd(), rnd()); R(3, at); R(5, k | (rnd() & ~255u)); S(6, SOME(10) ? F(-1, 2) : 0x3F333333); if (SOME(10)) z->gpr[6]._u32[pick(4)] = F(-1, 2);
    q4(0x30FE0, bits(0.27f), bits(0.67f), bits(0.06f), F(0, 1));
    V(4, F(0, 3), F(0, 3), F(0, 3), F(0, 1)); if (pick(12) == 0) V(4, F(0, 0.002f), F(0, 0.002f), F(0, 0.002f), F(0, 1));
    w32(at + 60, tab);
    const uint32_t e = tab + k * 176;
    q4(e, F(-1, 6), F(0, 1), F(0, 0.1f), pick(2) ? F(0.1f, 1) : SOME(4) ? F(-1, 0) : 0); q4(e + 16, F(-0.5f, 0.5f), F(0, 1), F(-1, 1), F(0.5f, 2)); q4(e + 32, F(0, 6), F(0.01f, 1), F(0, 0.1f), F(0.5f, 2));
    EXA = EXB = 0x3456C; return 1;
}
static uint32_t s_p82;
static uint32_t mk_70ec(void)
{
    const uint32_t n = s_plain ? 16 + pick(48) : count(200), sp = s_sp;
    /* at times over the corners' place at 0x10B90 or the tables before it */
    const uint32_t rec = SOME(30) ? 0x10900u + 16 * pick(0x30) : place(n, 160), p97 = SOME(60) ? 0x10180u + 16 * pick(12) : place(1, 0xA10) & ~15u, cam = SOME(60) ? 0x10A40u + 16 * pick(0x20) : place(1, 0x140) & ~15u, vp = SOME(3) ? place(1, 0x40) & ~15u : cam + 0x40, st = 16 * (1 + pick(12)), born = place(n, st);
    const uint32_t frames = 1 + pick(8); uint32_t tab;
    do tab = place(1, 4 * 9 + 9 * 16 * 14) & ~3u; while (tab > SPU_LS_SIZE - 0x2000u);
    shuffles();
    R(1, sp); R(82, rec); R(97, p97); S(118, 0); R(84, n); R(123, tab); S(104, st); S(99, 0); s_p82 = rec;
    w32(sp + 0xC0, cam); w32(sp + 0x3F0, vp); w32(sp + 0x140, born); w32(sp + 0x70, pick(2) ? rnd() | 1 : rnd() & ~255u);
    S(111, 0x3F000000); V(112, ~0u, ~0u, ~0u, 0); V(113, 0, 0, 0, ~0u); S(114, 0x80000000); S(105, 0x3A83126E);
    if (SOME(80)) z->gpr[111 + pick(4)]._u32[pick(4)] ^= 1u << pick(32);
    S(101, SOME(40) ? nasty() : F(1, 4)); S(115, SOME(40) ? nasty() : F(0.1f, 1)); S(120, rec >= 0x14000u && rec + 160 * n <= sp && p97 >= 0x14000u && SOME(40) ? nasty() : bits((float)frames)); S(121, SOME(40) ? nasty() : F(0, 1)); S(122, pick(2) ? 0u : bits((float)(1 + pick(30))));
    z->ls[p97 + 0x158] = SOME(60) ? 1 : 0; w32(p97 + 0xA08, pick(100));
    q4(cam + 0x100, F(-1, 1), F(0.5f, 2), F(0.5f, 2), F(-1, 1)); q4(cam + 0x110, F(0.5f, 2), F(-1, 1), F(0.5f, 2), F(-1, 1));
    { const uint32_t f = SOME(12) ? nasty() : SOME(10) ? F(-10, 500) : F(80, 500); q4(cam + 0x120, f, SOME(12) ? nasty() : f, f, SOME(10) ? F(-10, 500) : f); } { const uint32_t f = SOME(12) ? nasty() : F(0.1f, 2); q4(cam + 0x130, f, SOME(12) ? nasty() : f, f, SOME(10) ? F(-1, 100) : f); }
    q4(cam + 0x40, F(0.5f, 2), F(-0.1f, 0.1f), F(-0.1f, 0.1f), F(-0.01f, 0.01f)); q4(vp + 0x10, F(-0.1f, 0.1f), F(0.5f, 2), F(-0.1f, 0.1f), F(-0.01f, 0.01f)); q4(vp + 0x20, F(-0.1f, 0.1f), F(-0.1f, 0.1f), F(1, 1.1f), F(0.9f, 1.1f)); q4(vp + 0x30, F(-1, 1), F(-1, 1), F(-1, 1), F(-0.1f, 0.1f));
    uint32_t at = frames + 1 + pick(3);
    for (uint32_t k = 0; k <= frames; k++) {
        const uint32_t v = pick(3) ? 4 : SOME(12) ? pick(16) : 3 + pick(s_plain ? 3 : 10);
        w32(tab + 4 * k, at);
        for (uint32_t j = 0; j < v; j++) q4(tab + 4 * at + 16 * j, F(-1, 1), F(-1, 1), F(-1, 1), F(-1, 1));
        at += 4 * v + (SOME(30) ? pick(4) : 0);
    }
    if (SOME(40)) { const uint32_t o = ((SOME(2) ? sp + 16 * pick(60) : 0x10B40 + 4 * pick(80)) - tab) / 4; for (uint32_t k = 0; k <= frames; k++) w32(tab + 4 * k, o + 16 * k); }   /* corners in what is written */
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t p = rec + 160 * k; const float d = uf(-3, 110), s = uf(0.05f, 6);
        q4(p, F(-s, s), F(-s, s), F(-s, s), F(-s, s)); q4(p + 0x10, F(-s, s), F(-s, s), F(-s, s), F(-s, s)); q4(p + 0x30, F(-1.4f * d, 1.4f * d), F(-1.4f * d, 1.4f * d), bits(d), F(0, 1));
        w32(p + 0x5C, pick(12) ? F(0, 1) : 0); w32(p + 0x78, F(0, 1)); w32(p + 0x80, pick(12) ? F(0, 1) : F(-1, 0)); w32(p + 0x88, pick(12) ? F(0, 1) : F(-1, 0)); w32(p + 0x90, pick(12) ? 0 : rnd());
        w32(born + st * k + 12, pick(12) ? F(0, 50) : F(-1, 0));
    }
    /* a number out of the range can lead past the table; the lifted code goes round for as many corners as it finds there:
     * the particles with very many are dead ones, and those that find them in what is written on the way */
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t p = rec + 160 * k; const u128 zero = spu_zero(), one = spu_splat_u32(0x3F800000);
        u128 t = spu_fma(z->gpr[121], spu_splat_u32(r32(p + 0x80)), spu_splat_u32(r32(p + 0x78)));
        if (!spu_fceq(z->gpr[122], zero)._u32[0]) { t = spu_selb(t, zero, spu_fcgt(zero, t)); t = spu_selb(spu_splat_u32(0x3F7FFF58), t, spu_fcgt(one, t)); }
        u128 g = t;
        if (spu_fcmgt(spu_splat_u32(0x4B000000), t)._u32[0]) { const u128 q = spu_cflts(t, 173); g = spu_csflt(q, 155); if (spu_fcgt(g, t)._u32[0]) g = spu_csflt(spu_ai(q, -1), 155); }
        const uint32_t e = tab + 4 * spu_cflts(spu_fm(z->gpr[120], spu_fs(t, g)), 173)._u32[0];
        const int32_t d = (int32_t)(r32(e + 4) - r32(e));
        const uint32_t i = e & SPU_LS_MASK;
        if (d > 4 * 64 || i >= SPU_LS_SIZE - 0x1010u || i - 0x10B80u < 0xD0u || (i + 8u > rec && i < rec + 160 * n) || (i + 8u > p97 + 0xA00u && i < p97 + 0xA10u)) w32(p + 0x90, 1);
    }
    EXA = 0x9CE8; EXB = 0x6E30; return n;
}

/* Registers not compared, by function and exit: the lifted code uses them on the way (70EC: the area's and the corners'
 * temporaries, D230: every caller-saved one) and every way on from the exit writes them before it reads them, read off the
 * lifted code by a liveness pass over the whole program (calls and jump tables followed; the saves of r80..r127 at a
 * function's entry, put back at its end, are not reads). All the others, r0 .. r127, must be equal. */
#define ALLOF { 0, 0, 0, 0 }
static const uint32_t s_dead[4][4] = { ALLOF,
    { 0xFFFFFFFDu, 0x1FFFFFFFu, 0xFE69FFFFu, 0x00006044u },   /* 70EC to 9CE8: r0 r2-r60 r64-r80 r83 r85 r86 r89-r95 r98 r102 r109 r110 */
    { 0xFFFFFFF9u, 0xFFFFFFFFu, 0xFE69FFFFu, 0x00306444u },   /* 70EC to 6E30: r0 r3-r80 r83 r85 r86 r89-r95 r98 r102 r106 r109 r110 r116 r117 */
    { 0xFFFFFFF4u, 0xFFFFFFFFu, 0x0000FFE7u, 0u } };          /* D230: r2 r4-r66 r69-r79 */
static const struct fn { const char* name; uint32_t entry; uint32_t (*mk)(void); } s_fn[] = {
    { "70EC", 0x70EC, mk_70ec }, { "D230", 0xD230, mk_d230 }, { "7F58", 0x7F58, mk_7f58 }, { "5698", 0x5698, mk_5698 }, { "5920", 0x5920, mk_5920 },
    { "CB90", 0xCB90, mk_cb90 }, { "54D8", 0x54D8, mk_54d8 }, { "8188", 0x8188, mk_8188 }, { "8320", 0x8320, mk_8320 }, { "6670", 0x6670, mk_6670 },
    { "4B78", 0x4B78, mk_4b78 }, { "4C10", 0x4C10, mk_4c10 }, { "4C68", 0x4C68, mk_4c68 } };

/* Some made states (particles over r1's frame) give the lifted code a count of billions of corners: a state it is not
 * through with after two seconds is thrown away and counted. A native that does not end is a difference. */
static sigjmp_buf s_jb;
static void late(int sig) { (void)sig; siglongjmp(s_jb, 1); }
static __attribute__((noinline)) int go_timed(spu_context* c, uint32_t entry, double* ns)
{
    const unsigned m = _mm_getcsr();
    if (sigsetjmp(s_jb, 1)) { _mm_setcsr(m); return 0; }
    alarm(2);
    const double t = now_ns();
    go(c, entry);
    *ns += now_ns() - t;
    alarm(0);
    return 1;
}
static long run(const struct fn* f, long trials, uint64_t seed)
{
    static spu_context *a, *b;
    if (!a) { a = rj_new(); b = rj_new(); z = rj_new(); }
    s_rng = seed * 0x9E3779B97F4A7C15ull + 99; for (int i = 0; i < 9; i++) rnd();
    for (long i = 0; i < SPU_LS_SIZE; i += 4) { const uint32_t v = pick(4) ? bits(uf(-20, 20)) : rnd(); memcpy(z->ls + i, &v, 4); }
    char hook[16]; snprintf(hook, sizeof hook, "P1/%s", f->name);
    int id = -1; for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], hook)) id = i;
    if (id < 0) { fprintf(stderr, "no hook %s\n", hook); exit(2); }
    memset(g_edge_off, 0, sizeof g_edge_off);
    const int cull = f->entry == 0x70EC;
    long bad = 0, took = 0, items = 0, clean = 0, cleantook = 0, legs = 0, out1 = 0, whole = 0, lost = 0; double tl = 0, tn = 0;
    for (long t = 0; t < trials; t++) {
        for (int r = 0; r < 128; r++) for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = rnd();
        for (int k = 0; k < 64; k++) { const uint32_t v = rnd(); memcpy(z->ls + (rnd() & 0x3FFF0u), &v, 4); }
        s_bad = s_plain || pick(4) ? 0 : pick(2) ? 5 : 1 + pick(200);
        s_sp = SPU_LS_SIZE - 0x1000u + 16u * pick(0xB0);
        s_nused = 0; t_spu_direct.depth = s_plain || pick(2) ? 1u : ~0u; t_spu_direct.ret = ~0u;
        uint32_t n = f->mk();
        rj_copy(a, z); rj_copy(b, z);
        const uint64_t d0 = g_edge_stat[id].done, c0 = g_edge_stat[id].calls;
        uint32_t in = f->entry; int stop = 0;
        /* 70EC: a particle that is left goes to 0x9CE8; after it the program comes back with the next one */
        for (uint32_t leg = 0; !stop; leg++) {
            g_edge_mode = 0; if (!go_timed(a, in, &tl)) { lost++; break; }
            g_edge_mode = 1; const int ended = go_timed(b, in, &tn); g_edge_mode = 0; legs++;
            if (!ended) { bad++; printf("%s trial %ld leg %u n %u: the native does not end\n", f->name, t, leg, n); break; }
            const uint32_t pa = (uint32_t)a->pc & SPU_LS_MASK, pb = (uint32_t)b->pc & SPU_LS_MASK;
            const uint32_t* dead = s_dead[cull && pa != EXC ? (pa == 0x9CE8 ? 1 : 2) : f->entry == 0xD230 ? 3 : 0];
            long p = -1; int r = -1;
            if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) for (p = 0; a->ls[p] == b->ls[p]; p++) {}
            for (int k = 0; k < 128 && r < 0; k++) if (!(dead[k >> 5] >> (k & 31) & 1) && memcmp(&a->gpr[k], &b->gpr[k], 16)) r = k;
            if (p >= 0 || r >= 0 || pa != pb) {
                if (bad++ < 4) printf("%s trial %ld leg %u n %u: exit %05X %05X, local store %lX, r%d: %08X lifted %08X native\n", f->name, t, leg, n, pa, pb, p, r, r < 0 ? 0 : a->gpr[r]._u32[0], r < 0 ? 0 : b->gpr[r]._u32[0]);
                break;
            }
            stop = !cull || pa != 0x9CE8;
            if (!stop) {
                out1++;
                spu_context* c[2] = { a, b };
                for (int i = 0; i < 2; i++) for (int j = 0; j < 4; j++) { c[i]->gpr[118]._u32[j]++; c[i]->gpr[82]._u32[j] += 160; c[i]->gpr[99]._u32[j] += c[i]->gpr[104]._u32[j]; }
                stop = a->gpr[118]._u32[0] == a->gpr[84]._u32[0];
            }
        }
        items += n;
        const int tk = g_edge_stat[id].done > d0;
        whole += cull && g_edge_stat[id].done - d0 == g_edge_stat[id].calls - c0;
        took += tk; if (!s_bad && (n > 1 || f->entry == 0xD230)) { clean++; cleantook += tk; }
    }
    printf("%-5s seed %-3llu %6ld trials, %8ld items, different %ld, taken %5.1f %% (of those with ordinary numbers and more than one pass: %5.1f %%), an item: lifted %7.2f ns, native %6.2f ns, %.2f times",
           f->name, (unsigned long long)seed, trials, items, bad, 100.0 * took / trials, clean ? 100.0 * cleantook / clean : 0, tl / items, tn / items, tl / tn);
    if (cull) printf("; %ld left, every call done natively in %.1f %% of the trials", out1, 100.0 * whole / trials);
    if (lost) printf("; %ld states thrown away", lost);
    printf("\n"); fflush(stdout);
    return bad;
}
int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    signal(SIGALRM, late);
    s_plain = argc > 4 && !strcmp(argv[4], "plain");
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    long bad = 0, ran = 0;
    for (size_t i = 0; i < sizeof s_fn / sizeof *s_fn; i++) if (!strcmp(argv[1], "all") || !strcmp(argv[1], s_fn[i].name)) { bad += run(&s_fn[i], atol(argv[2]), strtoull(argv[3], 0, 0)); ran++; }
    return bad || !ran;
}
