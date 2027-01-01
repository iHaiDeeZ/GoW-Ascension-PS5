/* The particle loops of ../pt3_particles.h, the lifted code against the natives through their hooks, on made states.
 *   test_pt3 <function> <trials> <seed> [most passes: for the times of short loops]
 * Compared where the loop is left: the exit, the whole local store and every register but the loop's own (s_fn's lists). The module is
 * a copy of the shipped source whose functions at the exits stop here (run_pt3.sh puts PT3_STOP at their start); so the pieces of a loop
 * go to each other directly, as in the game, and the times are its. Times: only of the states without odd numbers, each run just after
 * its state was copied. */
#include <stdint.h>
static uint32_t s_stop[2], s_out;
#define PT3_STOP(a) if (s_stop[0] == (a) || s_stop[1] == (a)) { s_out = (a); return; }
#include "rj_host.h"

/* ---- the functions: entry, exits (0xFFFFF: the return), and the registers the loop writes that nothing reads after the exit before
 * writing them again: found by following the lifted code from each exit through its transfers and calls (6118's: from its only caller's
 * return address). A register the loop writes that is read after it is not listed: r13 (50D8), r12 (5E9C), r16 (8520), r58 (89E0),
 * r18 r24 (7708), r26 r28 (6330). ---- */
#define RET_AT 0x3FFFCu
#define R(a, b) { a, b }
typedef struct { const char* name; uint32_t in, out[2]; int (*nat)(spu_context*); int part; uint8_t dead[12][2]; } fn_t;
static const fn_t s_fn[] = {
    { "6118", 0x6118, { RET_AT, RET_AT }, pt3_6118, 1, { R(2, 18), R(21, 21), R(25, 26), R(28, 28), R(53, 79) } },
    { "6330", 0x6330, { 0x6318, RET_AT }, pt3_6330, 0, { R(2, 14), R(17, 18), R(53, 59), R(61, 79) } },
    { "61E8", 0x61E8, { 0x6324, 0x6290 }, pt3_61e8, 0, { R(2, 6), R(9, 17), R(68, 79) } },
    { "7708", 0x7708, { 0x7858, 0x7858 }, pt3_7708, 0, { R(2, 17), R(19, 21), R(23, 23), R(25, 26), R(43, 73), R(75, 83), R(86, 87), R(89, 90) } },
    { "41F0", 0x41F0, { 0x4310, 0x4310 }, pt3_41f0, 0, { R(2, 11), R(13, 14), R(59, 79) } },
    { "48D8", 0x48D8, { 0x40E0, 0x40E0 }, pt3_48d8, 0, { R(2, 10), R(12, 12), R(15, 15), R(17, 17), R(32, 39), R(41, 46), R(48, 49), R(59, 79) } },
    { "89E0", 0x89E0, { 0x8B98, 0x8B98 }, pt3_89e0, 0, { R(2, 4), R(8, 11), R(13, 14), R(16, 16), R(22, 26), R(31, 40), R(44, 46), R(48, 55), R(76, 76), R(78, 78) } },
    { "50D8", 0x50D8, { 0x5198, 0x5198 }, pt3_50d8, 0, { R(14, 14), R(17, 17), R(28, 30), R(32, 61), R(63, 71) } },
    { "5030", 0x5030, { 0x5080, 0x5080 }, pt3_5030, 1, { R(3, 3), R(5, 9), R(14, 22) } },
    { "40C0", 0x40C0, { 0x40E0, 0x40E0 }, pt3_40c0, 0, { R(4, 6), R(17, 18), R(20, 20) } },
    { "4328", 0x4328, { 0x4348, 0x4348 }, pt3_4328, 0, { R(5, 6), R(10, 10), R(12, 13), R(20, 20) } },
    { "45D8", 0x45D8, { 0x40E0, 0x40E0 }, pt3_45d8, 0, { R(3, 4), R(23, 23) } },
    { "4000", 0x4000, { 0x4018, 0x4018 }, pt3_4000, 0, { R(2, 3), R(6, 6) } },
    { "5E9C", 0x5E9C, { 0x6050, 0x6050 }, pt3_5e9c, 0, { R(2, 3), R(5, 5), R(8, 8), R(10, 11), R(14, 14), R(28, 37), R(42, 50), R(53, 54) } },
    { "8520", 0x8520, { 0x86B8, 0x86B8 }, pt3_8520, 0, { R(2, 3), R(5, 6), R(8, 8), R(10, 11), R(14, 14), R(24, 26), R(41, 58), R(60, 60) } },
};

static uint32_t go(spu_context* c, const fn_t* f)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = f->in; g_spu_trampoline_fn = 0; t_spu_direct.depth = 1; t_spu_direct.ret = RET_AT;
    s_stop[0] = f->out[0]; s_stop[1] = f->out[1]; s_out = 0;
    void (*p)(spu_context*) = rj_find(f->in); if (!p) rj_die("no entry", c);
    while (p) { p(c); p = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; if (s_out) return s_out; }
    return (uint32_t)c->pc & SPU_LS_MASK;
}

/* ---- the states ---- */
static spu_context* z;
static uint32_t s_odd;   /* one number in s_odd is an odd one (0: none) */
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float un(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }            /* 0 to 1 */
static float sy(float r) { return (un() * 2.0f - 1.0f) * r; }
static int one_in(uint32_t n) { return rnd() % n == 0; }
static uint32_t odd_bits(void)
{
    const uint32_t s = rnd() & 0x80000000u, m = rnd() & 0x7FFFFFu;
    switch (rnd() % 12) {
    case 0: return 0; case 1: return 0x80000000u; case 2: return s | m; case 3: return s | 0x7F7FFFFFu; case 4: return s | 0x7F800000u; case 5: return s | 0x7F800000u | m;
    case 6: return s | 0x7FFFFFFFu; case 7: return s | (187u + rnd() % 68u) << 23 | m; case 8: return s | (1u + rnd() % 60u) << 23 | m; case 9: return s | (150u + rnd() % 38u) << 23 | m;
    case 10: return rnd(); default: return s | 0x00800000u;
    }
}
static uint32_t nb(float f) { return s_odd && one_in(s_odd) ? odd_bits() : fb(f); }
static void sp(int r, uint32_t v) { for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = v; }
static void adr(int r, uint32_t v) { z->gpr[r]._u32[0] = v; }                         /* a pointer or count: the other words are noise */
static void sv(int r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { z->gpr[r]._u32[0] = a; z->gpr[r]._u32[1] = b; z->gpr[r]._u32[2] = c; z->gpr[r]._u32[3] = d; }
static void nv(int r, float a, float b, float c, float d) { sv(r, nb(a), nb(b), nb(c), nb(d)); }
static void w4(uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(z->ls + (a & 0x3FFFCu), &v, 4); }
static void lv(uint32_t a, float x, float y, float zz, float w) { w4(a, nb(x)); w4(a + 4, nb(y)); w4(a + 8, nb(zz)); w4(a + 12, nb(w)); }
static void cwd(int a, int b, int c, int d) { sv(a, 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu); sv(b, 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu); sv(c, 0x10111213u, 0x14151617u, 0x00010203u, 0x1C1D1E1Fu); sv(d, 0x10111213u, 0x14151617u, 0x18191A1Bu, 0x00010203u); }
static uint32_t s_most;
static uint32_t count(void) { return s_most ? 1u + rnd() % s_most : rnd() % 12 == 0 ? 1u + rnd() % 2u : rnd() % 12 == 0 ? 1u + rnd() % 300u : 1u + rnd() % 64u; }
/* a base for n records st apart: anywhere, at the local store's end one time in 12, past it one in 40 */
static uint32_t place(uint32_t n, uint32_t st)
{
    const uint32_t len = n * st; if (one_in(12)) return SPU_LS_SIZE - len; if (one_in(40)) return SPU_LS_SIZE - (rnd() % (n + 1u)) * st;
    return 0x10000u + (rnd() % (0x1C000u - len) & ~15u);
}
static const float BOX = 40.0f;

static uint32_t mk_6118(int just_vel)
{
    const uint32_t n = count(), st = 16u * (2u + rnd() % 7u), at = place(n, st), sep = one_in(4), i0 = rnd() % 3u;
    const uint32_t vel = sep ? 0x4000u + (rnd() % 0x800u & ~15u) : at + 16u * (1u + rnd() % (st / 16u - 1u));
    uint32_t m = 0x2F000u + (rnd() % 0x800u & ~15u), c = 0x30000u + (rnd() % 0x800u & ~15u);
    adr(26, i0); adr(32, i0 + n); sp(33, st); sp(21, at); sp(25, vel);
    if (one_in(60)) m = at + 16u * (rnd() % (n * st / 16u));
    adr(19, m); adr(23, m + 0x40u);
    /* the box, as in the game: the first matrix to 0..1 of it, the second back */
    const float o = 0.5f + sy(0.2f), wrap = one_in(3) ? 0.0f : one_in(3) ? 0.6f : 0.05f;
    for (int j = 0; j < 3; j++) {
        lv(m + 16u * j, j == 0 ? 1.0f / BOX : sy(0.001f), j == 1 ? 1.0f / BOX : sy(0.001f), j == 2 ? 1.0f / BOX : sy(0.001f), 0.0f);
        lv(m + 0x40u + 16u * j, j == 0 ? BOX : 0.0f, j == 1 ? BOX : 0.0f, j == 2 ? BOX : 0.0f, 0.0f);
    }
    lv(m + 0x30u, o, o, o, 1.0f); lv(m + 0x70u, -o * BOX, -o * BOX, -o * BOX, 1.0f);
    for (uint32_t k = 0; k < n; k++) {
        const float r = un() < wrap ? BOX * 1.4f : BOX * 0.29f;
        lv(at + k * st, sy(r), sy(r), sy(r), one_in(2) ? -1.0f : 1999.0f); lv(vel + k * st, sy(5), sy(5), sy(5), un());
    }
    /* the hulls: planes round points in the box */
    adr(34, one_in(5) ? 0u : one_in(2) ? 1u : ~0u); adr(24, c); adr(20, c + 16u);
    uint32_t h = one_in(8) ? 16u : one_in(12) ? 0u : 1u + rnd() % 3u, a = c + 16u;
    memset(z->ls + c, 0, 16);
    for (uint32_t i = 0; i < h; i++) {
        const uint32_t k = one_in(3) ? 6u : 1u + rnd() % 20u; const float x = sy(15), y = sy(15), w = sy(15), r = one_in(4) ? 60.0f : 2.0f + un() * 12.0f;
        z->ls[c + i] = (uint8_t)k;
        for (uint32_t j = 0; j < k; j++, a += 16u) { const float p = sy(1), q = sy(1), s = sy(1); lv(a, p, q, s, -(p * x + q * y + s * w) - r * 0.6f); }
    }
    if (s_odd && one_in(30)) z->ls[c + rnd() % 16u] = (uint8_t)rnd();
    sp(22, 0x00010203u); sp(30, 0x3F7FFFFFu); sp(31, 0x007FFFFFu); sp(35, 0x3F800000u); sv(46, 0, 0, 0, ~0u); sp(44, 0); sp(45, 0x00800000u); sp(47, 0x3F000000u);
    sp(52, 0x0DA2425Fu); sp(27, 65537); sp(29, 75); sp(43, 0x37000000u); sv(42, ~0u, ~0u, ~0u, 0); cwd(48, 49, 50, 51);
    nv(36, 2, 2, 2, 1); nv(37, -1, -1, -1, 0); nv(28, (float)(rnd() % 65537u) / 65536.0f, un(), un(), one_in(9) ? 0.0f : 1.0f);
    { const float v = un() * 4.0f; nv(39, v, v, v, v); nv(38, v * 0.5f, v * 0.5f, v * 0.5f, v * 0.5f); } nv(40, un() * 3, un() * 3, un() * 3, 0); nv(41, sy(2), sy(2), sy(2), 0);
    if (just_vel) {   /* 6330: as 6298 leaves it for that */
        sp(12, 0x00010203u); sv(13, 0x04050607u, rnd(), rnd(), rnd()); sv(14, 0x08090A0Bu, rnd(), rnd(), rnd()); nv(15, sy(BOX), sy(BOX), sy(BOX), -1.0f); sp(16, 0x3F000000u); sp(17, 0x3F800000u); sv(18, 0, 0, 0, ~0u);
        if (one_in(8)) adr(32, i0 + 1u);
        if (one_in(8)) z->gpr[28]._u32[rnd() & 3] = 0;
        if (one_in(8)) sp(25, rnd()); if (one_in(16)) sp(21, z->gpr[25]._u32[0]);
        return 1;
    }
    if (s_odd && one_in(6)) sp(25, rnd() & 1 ? at : at + st * (rnd() % n));
    if (s_odd && one_in(10)) sp(33, rnd() & 1 ? 0u - st : 16u * (rnd() % 3u));
    if (s_odd && one_in(12)) z->gpr[one_in(2) ? 21 : 25]._u32[0] += 1u + rnd() % 15u;
    if (s_odd && one_in(20)) sp(24, rnd() & 0x3FFFFu);
    if (s_odd && one_in(20)) { const uint32_t q = at + 16u * (rnd() % (n * st / 16u)); adr(24, q); adr(20, q + 16u); }
    if (s_odd && one_in(20)) sp(one_in(2) ? 21 : 25, 0xCEB0u + 16u * (rnd() % 3u) - st * (rnd() % n));   /* over the lifted code's constants */
    return n;
}
static uint32_t mk_61E8(void)
{
    mk_6118(0);
    uint32_t c = z->gpr[24]._u32[0] & SPU_LS_MASK, a = z->gpr[20]._u32[0], h = rnd() % 4u, items = 0;
    if (!z->ls[c]) z->ls[c] = 6;
    while (h-- && z->ls[c + 1u] && c + 1u < a) a += 16u * z->ls[c++];
    a = z->gpr[20]._u32[0]; for (uint32_t j = z->gpr[24]._u32[0] & SPU_LS_MASK; j < c; j++) a += 16u * z->ls[j];
    adr(17, c); adr(9, one_in(40) ? SPU_LS_SIZE - 16u * z->ls[c] : a); adr(2, (rnd() & ~255u) | z->ls[c]);
    nv(8, sy(20), sy(20), sy(20), 1.0f);
    if (s_odd && one_in(20)) z->gpr[9]._u32[0] += rnd() % 16u;
    for (uint32_t j = c; j < c + 16u && z->ls[j]; j++) items += z->ls[j];
    return items;
}
static uint32_t mk_7708(void)   /* (and 50D8: one in four a small ball far from 0, where the centre's rounding shows) */
{
    const uint32_t n = count(), st = 16u * (2u + rnd() % 6u), at = place(n, st), base = rnd() & 0x3FFF0u, i0 = rnd() % 3u;
    const uint32_t vel = one_in(4) ? 0x4000u : at + 16u * (rnd() % (st / 16u));
    const float x = sy(300), y = sy(300), w = sy(300), r = one_in(4) ? 0.002f : 5.0f, dead = one_in(3) ? 0.0f : un();
    sp(17, base); sp(31, at - base); sp(32, vel - base); sp(28, st); adr(20, i0); adr(30, i0 + n); adr(27, one_in(3) || r < 1.0f); nv(29, 7.0f, 7.0f, 7.0f, 7.0f);
    nv(38, sy(3), -4.9f, sy(3), 0); sp(22, 0x00010203u); sp(39, 0); sp(35, 0x3F800001u); sp(42, 0x3F800000u); sp(40, 0x3F800000u); sp(36, 0); sv(37, 0, 0, 0, ~0u); sp(41, 0x00800000u);
    sv(34, 0x04050607u, rnd(), rnd(), rnd()); sv(33, 0x08090A0Bu, rnd(), rnd(), rnd());
    for (uint32_t k = 0; k < n; k++) { lv(vel + k * st, sy(6), sy(6), sy(6), un()); lv(at + k * st, x + sy(r), y + sy(r), w + sy(r), un() < dead ? -1.0f : one_in(20) ? 0.0f : un() * 7.0f); }
    static const uint32_t seen[] = { 1, 1, ~0u, 0, 0, 0x100u, 0x10000u, 0xFFu, 0x01010101u };
    sp(26, seen[rnd() % 9u]); { const float v = one_in(2) ? un() * 300.0f : 0.0f; sp(24, nb(v)); } nv(18, x + sy(r), y + sy(r), w + sy(r), un() * r * 2.0f);
    if (s_odd && one_in(12)) sp(28, rnd() % 3u ? 0u - st : 16u * (rnd() % 3u));
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 31 : 32]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_50D8(void)
{
    const uint32_t n = count(), st = 16u * (1u + rnd() % 7u), at = place(n, st), i0 = rnd() % 3u; const float x = sy(3000), y = sy(300), w = sy(3000), r = one_in(4) ? 0.001f : 5.0f;
    adr(17, i0); adr(82, i0 + n); sp(14, at); sp(20, st); sp(16, 0x00010203u); sp(19, 0x3F800001u); sp(23, 0x3F800000u); sp(21, 0x3F800000u); sp(15, 0x3F000000u); sp(22, 0x00800000u);
    sp(27, 0); sv(26, 0, 0, 0, ~0u); sv(25, 0x04050607u, rnd(), rnd(), rnd()); sv(24, 0x08090A0Bu, rnd(), rnd(), rnd());
    for (uint32_t k = 0; k < n; k++) lv(at + k * st, x + sy(r), y + sy(r), w + sy(r), un());
    { const uint32_t q = at + st * (rnd() % n); float v[3] = { x + sy(r), y + sy(r), w + sy(r) }; if (one_in(2)) for (int j = 0; j < 3; j++) { uint32_t u; memcpy(&u, z->ls + ((q + 4u * j) & 0x3FFFCu), 4); u = __builtin_bswap32(u); memcpy(&v[j], &u, 4); }
      nv(13, v[0], v[1], v[2], one_in(3) ? 0.0f : un() * r * 2.0f); }
    if (s_odd && one_in(12)) sp(20, rnd() % 3u ? 0u - st : 0u);
    if (s_odd && one_in(12)) sp(14, at + 1u + rnd() % 15u);
    return n;
}
static uint32_t mk_41F0(void)
{
    const uint32_t n = count(), st = 16u * (1u + rnd() % 7u), at = place(n, st), to = place(n, 16), i0 = rnd() % 3u, b0 = rnd() & 0x3FFF0u, b1 = rnd() & 0x3FFF0u;
    static const uint32_t k[] = { 12, 0x3F800000u, 15, 0x80000000u, 17, 0, 18, 0, 20, 0x3EFFFFFDu, 21, 0xBE2AAA4Fu, 22, 0x3D2AA0E5u, 23, 0xBC08026Du, 24, 0x3AAE4F6Fu, 25, 0xB9142E40u, 26, 0x3F317217u, 27, 0x3F7FFFFFu, 28, 0x3FB8AA10u,
        30, 0xBF389E54u, 31, 0x3EF5162Du, 32, 0xBEB1D206u, 33, 0xBE0CD4FDu, 34, 0x3E77ADBDu, 37, 0x3D5541C9u, 38, 0xBC188B0Du, 42, 0xBF800000u, 43, 0x00800000u, 44, 0x3F000000u, 48, 0x00010203u, 49, 0x3F800000u };
    for (unsigned j = 0; j < sizeof k / 8; j++) sp((int)k[2 * j], k[2 * j + 1]);
    adr(14, i0); adr(19, i0 + n); sp(13, b0); sp(47, at - b0); sp(36, st); sp(11, b1); sp(29, to - b1); sp(35, rnd() & 1 ? ~0u : 0); { const float e = one_in(4) ? -2.0f : one_in(4) ? 0.0f : sy(3); sp(39, nb(e)); }
    sv(45, 0x04050607u, rnd(), rnd(), rnd()); sv(46, 0x08090A0Bu, rnd(), rnd(), rnd());
    const float x = sy(300), y = sy(30), w = sy(300), r = one_in(4) ? 100.0f : 5.0f; nv(41, x, y, w, 0);
    for (uint32_t j = 0; j < n; j++) { lv(at + j * st, one_in(50) ? x : x + sy(r), one_in(50) ? y : y + sy(r), one_in(50) ? w : w + sy(r), un()); lv(to + j * 16u, sy(9), sy(9), sy(9), sy(9)); }
    if (s_odd && one_in(12)) sp(36, rnd() % 3u ? 0u - st : 0u);
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 13 : 11]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_48D8(void)
{
    const uint32_t n = count(), st = 16u * (1u + rnd() % 7u), at = place(n, st), to = one_in(30) ? 0x2D480u - 16u * (rnd() % (n + 8u)) : place(n, 16), i0 = rnd() % 3u, b0 = rnd() & 0x3FFF0u;
    adr(17, i0); adr(19, i0 + n); sp(15, b0); sp(47, at - b0); sp(22, st); sp(12, to); sp(13, 0x00010203u); sp(25, 0); sp(20, 0x3F7FFFFFu); sp(21, 0x007FFFFFu); sp(24, 0x37000000u); sp(14, 75); sp(11, 65537); cwd(28, 30, 31, 26);
    nv(27, sy(100), sy(100), sy(100), sy(1)); nv(18, 0.5f, 0.5f, 0.5f, 0); { const float a = un() * 5.0f; nv(23, a, a, a, a); }
    for (uint32_t j = 0; j < n; j++) { lv(at + j * st, sy(50), sy(50), sy(50), un()); if (one_in(30)) lv(at + j * st, 0, 0, 0, 0); }
    for (uint32_t j = 0; j < 4; j++) lv(0x2D430u + 16u * j, sy(40), sy(40), sy(40), sy(40));
    if (s_odd && one_in(12)) sp(22, rnd() % 3u ? 0u - st : 0u);
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 15 : 12]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_89E0(void)
{
    const uint32_t n = one_in(4) ? count() : 1u + rnd() % 16u, i0 = rnd() % 3u, ix = place(n, 4) + 4u * (rnd() & 3u), a = place(n, 16), base = 0x8000u + (rnd() & 0x3FF0u);
    adr(16, i0); adr(59, i0 + n); sp(13, ix); sp(14, a); adr(56, base); sp(17, 0x37000000u); sp(15, 75); sp(12, 65537); cwd(21, 20, 19, 18); nv(58, (float)(rnd() % 65537u) / 65536.0f, un(), un(), un());
    for (uint32_t j = 0; j < n; j++) { w4(ix + 4u * j, one_in(40) ? rnd() : rnd() % 64u); lv(a + 16u * j, sy(5), sy(5), sy(5), sy(5)); }
    for (uint32_t j = 0; j < 64; j++) lv(base + 16u * j, sy(5), sy(5), sy(5), sy(5));
    if (s_odd && one_in(10)) adr(56, rnd());
    if (s_odd && one_in(10)) sp(14, base + 4u * (rnd() % 256u));
    if (s_odd && one_in(10)) sp(13, ix + rnd() % 16u);
    return n;
}
static uint32_t mk_5030(void)
{
    const uint32_t n = count(), st = 16u * (2u + rnd() % 7u), at = place(n, st), base = rnd() & 0x3FFF0u, i0 = rnd() % 3u, kv = 1u + rnd() % (st / 16u - 1u);
    const uint32_t to = one_in(3) ? 0x4000u : at, a = one_in(20) ? at + 16u * (rnd() % n) : 0x3000u + 16u * (rnd() & 63u);
    adr(9, i0); adr(82, i0 + n); sp(8, base); sp(10, st); sp(87, at - base); sp(84, at + 16u * kv - base); sp(81, to - base); sp(86, to + 16u * kv - base); sp(14, a);
    sp(12, 0x00010203u); sv(13, 0, 0, 0, ~0u); sp(11, 0); { const float t = 0.033f; nv(80, t, t, t, t); } nv(85, 7, 7, 7, 7);
    for (uint32_t j = 0; j < n; j++) { lv(at + j * st + 16u * kv, sy(6), sy(6), sy(6), un()); lv(at + j * st, sy(200), sy(200), sy(200), one_in(4) ? 7.0f - un() * 0.05f : un() * 7.0f); lv(a + 16u * j, sy(6), sy(6), sy(6), 0); }
    if (s_odd && one_in(6)) z->gpr[rnd() & 1 ? 81 : 86]._u32[0] += rnd() & 1 ? st : 0u - st;
    if (s_odd && one_in(12)) sp(10, rnd() % 3u ? 0u - st : 0u);
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 87 : 14]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_40C0(void)
{
    const uint32_t n = count(), st = 16u * (1u + rnd() % 7u), at = place(n, st), b = rnd() & 0x3FFF0u, i0 = rnd() % 3u;
    adr(6, i0); adr(19, i0 + n); sp(5, b); sp(51, at - b); sp(7, st); sp(4, place(n, 16)); nv(8, -0.4f, -0.4f, -0.4f, -0.4f);
    for (uint32_t j = 0; j < n; j++) lv(at + j * st, sy(6), sy(6), sy(6), un());
    if (s_odd && one_in(6)) sp(4, at + 16u * (rnd() % 8u) - 64u);
    if (s_odd && one_in(12)) sp(7, rnd() % 3u ? 0u - st : 0u);
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 4 : 5]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_4328(void)
{
    const uint32_t n = count(), at = place(n, 16), to = place(n, 16), b = rnd() & 0x3FFF0u, i0 = rnd() % 3u;
    adr(6, i0); adr(19, i0 + n); sp(5, b); adr(40, to - b); adr(29, at - b);
    for (uint32_t j = 0; j < n; j++) { lv(at + j * 16u, sy(6), sy(6), sy(6), sy(6)); lv(to + j * 16u, sy(6), sy(6), sy(6), sy(6)); }
    if (s_odd && one_in(6)) adr(40, at - b + 16u * (rnd() % 8u) - 64u);
    if (s_odd && one_in(12)) z->gpr[rnd() & 1 ? 40 : 29]._u32[0] += 1u + rnd() % 15u;
    return n;
}
static uint32_t mk_fill(int cnt, int val)
{
    const uint32_t n = count(), i0 = rnd() % 3u;
    adr(cnt, i0); adr(19, i0 + n); sp(3, place(n, 16) + (one_in(8) ? rnd() % 16u : 0u)); if (one_in(2)) sp(val, 0);
    return n;
}
static uint32_t mk_rnd(int e, int a, int b, int c, int d)
{
    const uint32_t n = s_most ? count() : one_in(4) ? 1u + rnd() % 600u : 1u + rnd() % 40u, i0 = rnd() % 3u; (void)e;
    adr(14, i0); adr(15, i0 + n); sp(16, 0x37000000u); sp(13, 75); sp(12, 65537); cwd(a, b, c, d);
    if (one_in(3)) nv(3, un(), un(), un(), un()); else for (int j = 0; j < 4; j++) z->gpr[3]._u32[j] = nb((float)(one_in(12) ? 65536u : rnd() % 65537u) / 65536.0f);
    return n;
}
static uint32_t make(const fn_t* f)
{
    switch (f->in) {
    case 0x6118: return mk_6118(0); case 0x6330: return mk_6118(1); case 0x61E8: return mk_61E8(); case 0x7708: return mk_7708(); case 0x41F0: return mk_41F0(); case 0x48D8: return mk_48D8();
    case 0x89E0: return mk_89E0(); case 0x50D8: return mk_50D8(); case 0x5030: return mk_5030(); case 0x40C0: return mk_40C0(); case 0x4328: return mk_4328(); case 0x45D8: return mk_fill(4, 8);
    case 0x4000: return mk_fill(6, 7); case 0x5E9C: return mk_rnd(0, 20, 21, 17, 18); default: return mk_rnd(1, 21, 20, 19, 18);
    }
}

int main(int argc, char** argv)
{
    const fn_t* f = 0; for (unsigned i = 0; i < sizeof s_fn / sizeof *s_fn; i++) if (argc >= 4 && !strcmp(argv[1], s_fn[i].name)) f = &s_fn[i];
    if (!f) { fprintf(stderr, "test_pt3 <function> <trials> <seed> [most passes]\n"); return 2; }
    if (argc > 4) s_most = (uint32_t)atoi(argv[4]);
    const long trials = atol(argv[2]); s_rng = strtoull(argv[3], 0, 0) * 0x9E3779B97F4A7C15ull + f->in; for (int i = 0; i < 9; i++) rnd();
    { char h[16]; snprintf(h, sizeof h, "P3/%s", f->name); int i = 0; while (i < EDGE_HOOK_MAX && !(s_hook_name[i] && !strcmp(s_hook_name[i], h))) i++; if (i == EDGE_HOOK_MAX) { fprintf(stderr, "no hook %s\n", h); return 2; } }
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    uint8_t dead[128] = { 0 }; for (int i = 0; i < 12; i++) for (int r = f->dead[i][0]; r && r <= f->dead[i][1]; r++) dead[r] = 1;
    spu_context *a = rj_new(), *b = rj_new(), *c = rj_new(); z = rj_new();
    c->ls = (uint8_t*)aligned_alloc(64, SPU_LS_SIZE);   /* a block of its own: with -fsanitize=address a read past the end is seen */
    for (long i = 0; i < SPU_LS_SIZE; i += 4) w4((uint32_t)i, rnd());
    double tick = 1e9; for (int i = 0; i < 1000; i++) { const double t = now_ns(), d = now_ns() - t; if (d < tick) tick = d; }
    long bad = 0, took = 0, part = 0, clean = 0, ctook = 0, items = 0, outs[2] = { 0, 0 }; double tl = 0, tn = 0;
    for (long t = 0; t < trials; t++) {
        for (int r = 0; r < 128; r++) for (int j = 0; j < 4; j++) z->gpr[r]._u32[j] = rnd();
        adr(0, RET_AT);
        for (int j = 0; j < 4; j++) { w4(0xCEB0u + 4u * j, 0x04050607u + 0x04040404u * j); w4(0xCEC0u + 4u * j, 0x08090A0Bu); w4(0xCED0u + 4u * j, 0x0C0D0E0Fu); }
        s_odd = rnd() % 5 < 3 ? 0u : 2u << (rnd() % 11u);
        const uint32_t n = make(f); int flip = 0;
        if (s_odd && one_in(3)) {   /* a bit of a register the lifted code reads: a constant that is not one */
            const int r = rnd() & 127; flip = r && r != 0; if (r == 19 || r == 26 || r == 32 || r == 30 || r == 59 || r == 82 || r == 9 || r == 14 || r == 15 || r == 16 || r == 17 || r == 20 || r == 4 || r == 6) z->gpr[r]._u32[1 + rnd() % 3] ^= 1u << (rnd() & 31);   /* (counts: not the count itself) */
            else if (r) z->gpr[r]._u32[rnd() & 3] ^= 1u << (rnd() & 31);
        }
        if ((f->in == 0x5E9C || f->in == 0x8520 || f->in == 0x89E0) && !z->gpr[12]._u32[0]) adr(12, 65537);
        /* the native alone: was it taken; a refusal leaves everything as it was */
        rj_copy(c, z); c->host_depth = 1; const int k = f->nat(c);
        took += k != 0;
        if (!k && (memcmp(c->gpr, z->gpr, 2048) || memcmp(c->ls, z->ls, SPU_LS_SIZE))) { part++; if (!f->part && bad++ < 4) printf("trial %ld n %u: refused, but changed the state\n", t, n); }
        if (t % 64 == 0) {   /* an interrupt waits: the lifted code's */
            rj_copy(c, z); c->int_enable = 1; c->event_status = c->event_mask = 1;
            if (f->nat(c) || memcmp(c->gpr, z->gpr, 2048) || memcmp(c->ls, z->ls, SPU_LS_SIZE)) if (bad++ < 4) printf("trial %ld: ran with an interrupt waiting\n", t);
            c->int_enable = 0; c->event_status = c->event_mask = 0;
        }
        rj_copy(a, z); g_edge_mode = 0; const double t0 = now_ns(); const uint32_t oa = go(a, f); const double t1 = now_ns();
        rj_copy(b, z); g_edge_mode = 1; const double t2 = now_ns(); const uint32_t ob = go(b, f); const double t3 = now_ns(); g_edge_mode = 0;
        if (!s_odd) { clean++; ctook += k != 0; if (k) { items += n; tl += t1 - t0 - tick; tn += t3 - t2 - tick; } }
        outs[oa == f->out[1]]++;
        long p = -1; int r = -1;
        if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) for (p = 0; a->ls[p] == b->ls[p]; p++) {}
        for (int i = 0; i < 128 && r < 0; i++) if (!dead[i] && memcmp(&a->gpr[i], &b->gpr[i], 16)) r = i;
        if (p >= 0 || r >= 0 || oa != ob) if (bad++ < 4) {
            printf("trial %ld n %u odd %u flip %d taken %d: exit %05X lifted %05X native, local store %lX, r%d:", t, n, s_odd, flip, k, oa, ob, p, r);
            if (r >= 0) for (int j = 0; j < 4; j++) printf(" %08X/%08X", a->gpr[r]._u32[j], b->gpr[r]._u32[j]);
            if (p >= 0) for (int j = 0; j < 4; j++) { uint32_t u, v; memcpy(&u, a->ls + (p & ~15l) + 4 * j, 4); memcpy(&v, b->ls + (p & ~15l) + 4 * j, 4); printf(" %08X/%08X", __builtin_bswap32(u), __builtin_bswap32(v)); }
            printf("\n");
        }
    }
    printf("%s: %ld trials (exits %ld, %ld), different %ld; taken %.1f %% (of the %ld plain states %.1f %%; in part %ld); lifted %.2f, native %.2f ns an element (%.1f a call)\n",
           f->name, trials, outs[0], outs[1], bad, 100.0 * took / trials, clean, clean ? 100.0 * ctook / clean : 0.0, part, tl / items, tn / items, ctook ? (double)items / ctook : 0.0);
    return bad != 0;
}
