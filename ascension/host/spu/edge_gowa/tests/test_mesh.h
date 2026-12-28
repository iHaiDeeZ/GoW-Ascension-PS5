/* ---- mesh [seed] [rounds]: GOWA_EDGE_MESH (edge_mesh.c) on the recorded jobs, whole: three frames of each, the third with its mesh kept.
 * Against the same job without: every command but those a hit leaves out, the local store's job data, the draw commands word for word but the
 * addresses, the index counts and the instance; the kept vertexes are the ones the job writes, its indexes hold the job's triangles in their
 * order; the light record (GPU=1) is the one the lighting stage makes. */
#include "ps3emu/ld_mesh.h"
ld_mesh_inst g_ld_mesh_inst[LD_MESH_INSTS]; volatile int g_ld_mesh_up = 1; ld_mv_log g_ld_mv;
static int s_mvtest;   /* "move": another matrix in every frame (GOWA_EDGE_MOVE): seen, copied, proven, and the fourth is placed by the job */
static float mesh_f(const uint8_t* p) { uint32_t v = rt_be32(p); float f; memcpy(&f, &v, 4); return f; }
static void mesh_pf(uint8_t* p, float f) { uint32_t v; memcpy(&v, &f, 4); v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static void mesh_shake(spu_context* t, const uint8_t* m0)
{
    const uint32_t mat = rt_be32(t->ls + 0x106F8); if (!s_mvtest || mat <= 0x10C00u || mat >= 0x3F000u) return;
#define RN(a) ((float)((int)(rt_rnd() & 0xFFFF) - 32768) / 32768.0f * (a))
    const float a = RN(0.05f), s = (rt_rnd() & 1) ? 1.0f : 1.0f + RN(0.03f), co = __builtin_cosf(a) * s, si = __builtin_sinf(a) * s; float m[16];
    for (int q = 0; q < 16; q++) m[q] = mesh_f(m0 + 4 * q);
    for (int q = 0; q < 4; q++) { const float x = m[q], y = m[4 + q]; mesh_pf(t->ls + mat + 4 * q, x * co + y * si); mesh_pf(t->ls + mat + 16 + 4 * q, y * co - x * si); mesh_pf(t->ls + mat + 32 + 4 * q, m[8 + q] * s); }
    for (int q = 0; q < 3; q++) mesh_pf(t->ls + mat + 48 + 4 * q, m[12 + q] + RN(0.2f));
#undef RN
}
extern uint32_t g_em_now; extern const edge_mesh_job* real_mesh_begin(spu_context* ctx, uint32_t c, uint32_t mat, uint32_t flags, uint32_t r96);
#ifdef EDGE_GPU
extern int gpu_keep_mat; extern void gpu_lights(uint8_t* ls); extern int gpu_last(uint8_t* out, uint32_t cap, uint64_t* at);
#else
int edge_gpu_light_nt_ready(void) { return 0; }
int edge_gpu_light_rec(spu_context* ctx, uint32_t set, uint32_t flags, float inten, const void* nt, const uint8_t* pos0, uint32_t n, uint32_t* rec16, uint32_t* gen) { (void)ctx; (void)set; (void)flags; (void)inten; (void)nt; (void)pos0; (void)n; (void)rec16; (void)gen; return 0; }
#endif
int edge_mesh_commit(uint32_t ea, uint32_t n) { (void)ea; (void)n; return 0; }
static int s_mhit; extern void edge_mesh_off(int off);
const edge_mesh_job* edge_mesh_begin(spu_context* ctx, uint32_t c, uint32_t mat, uint32_t flags, uint32_t r96)
{
    const edge_mesh_job* j = real_mesh_begin(ctx, c, mat, flags, r96); s_mhit = j != 0;
#ifdef EDGE_GPU
    if (j && j->lit) gpu_lights(ctx->ls);
#endif
    return j;
}
typedef struct { int seen, n, ops, hit, halt; uint32_t w[8192], iea, vea, io, vo, ni, nv; uint8_t* idx; uint8_t* vtx; rt_op log[2048]; uint8_t rec[4096]; int rl; } mrun;
static mrun* s_mr;
void edge_mesh_hole(const spu_context* c)
{
    if (!s_mr) return;
    const uint32_t r = c->gpr[4]._u32[0], a = rt_be32(c->ls + r), b = rt_be32(c->ls + r + 8), k = c->gpr[3]._u32[0]; s_mr->seen++; s_mr->n = 0;
    for (uint32_t p = a; p < b && s_mr->n < 8192; p += 4) s_mr->w[s_mr->n++] = rt_be32(c->ls + p);
    s_mr->iea = rt_be32(c->ls + r + 0x20); s_mr->io = rt_be32(c->ls + r + 0x24); s_mr->vea = rt_be32(c->ls + r - 0x20); s_mr->vo = rt_be32(c->ls + r - 0x1C);
    s_mr->ni = (uint32_t)c->ls[k + 0x190] << 8 | c->ls[k + 0x191]; s_mr->nv = (uint32_t)c->ls[k + 8] << 8 | c->ls[k + 9];
}
static int f_mesh(spu_context* c) { return ergn_run(c); }
static void mrun_go(mrun* m, const spu_context* s, spu_context* c, unsigned long long lit_seed)
{
    m->seen = 0; m->rl = 0; s_mr = m; s_mhit = 0;
#ifdef EDGE_GPU
    gpu_seed = lit_seed;
#endif
    (void)lit_seed;
    rt_copy(c, s); rt_on = rt_quiet = 1; const uint32_t ret = s->gpr[0]._u32[0] & SPU_LS_MASK; m->halt = run_native(c, f_mesh, ret, 1) | s_late | s_segv; rt_on = rt_quiet = 0; s_mr = 0;
    m->hit = s_mhit; m->ops = rt_n < 2048 ? rt_n : 2048; memcpy(m->log, rt_log, sizeof(rt_op) * (size_t)m->ops);
    if (m->seen == 1 && m->ni) { memcpy(m->idx, vm_base + m->iea, 2 * m->ni); memcpy(m->vtx, vm_base + m->vea, 64 * m->nv); }
#ifdef EDGE_GPU
    uint64_t at; m->rl = gpu_last(m->rec, sizeof m->rec, &at);
#endif
}
/* the commands of a hole: a register's address, or the rest */
static int mesh_same(const mrun* a, const mrun* b, char* why)
{
    int i = 0, j = 0; uint32_t na = 0, nb = 0, dv = 0; int have = 0;
#define NO(...) { sprintf(why, __VA_ARGS__); return 0; }
    while (i < a->n && j < b->n) {
        const uint32_t h = a->w[i], g = b->w[j], m = h & 0x1FFFCu, mg = g & 0x1FFFCu, cnt = h >> 18 & 0x7FFu;
        if (m == 0x1824 || mg == 0x1824) {   /* the pieces of the list */
            if (m == 0x1824) { for (uint32_t k = 0; k < cnt; k++) { const uint32_t v = a->w[i + 1 + (int)k]; if ((v & 0xFFFFFFu) != na) NO("a piece at %u, not %u", v & 0xFFFFFFu, na) na += (v >> 24) + 1u; } i += 1 + (int)cnt; }
            if (mg == 0x1824) { const uint32_t c2 = g >> 18 & 0x7FFu; for (uint32_t k = 0; k < c2; k++) { const uint32_t v = b->w[j + 1 + (int)k]; if ((v & 0xFFFFFFu) != nb) NO("hit: a piece at %u, not %u", v & 0xFFFFFFu, nb) nb += (v >> 24) + 1u; } j += 1 + (int)c2; }
            continue;
        }
        if (m == 0x1808 && a->w[i + 1] == 0) { if (na != a->ni || (nb && nb != b->ni)) NO("pieces of %u and %u indexes, lists of %u and %u", na, nb, a->ni, b->ni) na = 0; }
        if (mg == 0x1808 && b->w[j + 1] == 0) { if (nb != b->ni) NO("hit: pieces of %u indexes, a list of %u", nb, b->ni) nb = 0; }
        if (h != g) NO("command %08X / %08X at %d %d", h, g, i, j)
        i++; j++;
        if ((h & 0xE0030003u) || !cnt) continue;
        for (uint32_t k = 0; k < cnt && i < a->n && j < b->n; k++, i++, j++) {
            const uint32_t x = a->w[i], y = b->w[j], r = (h & 0x40000000u) ? m : m + 4 * k;
            if (x == y && r != 0x1714 && r != 0x181C) continue;
            if (r >= 0x1680 && r < 0x16C0) { if (!have) { have = 1; dv = y - x; } if (y - x != dv || dv != b->vo - a->vo) NO("vertex offset %08X / %08X", x, y) continue; }
            if (r == 0x181C) { if (x != a->io || y != b->io) NO("index offset %08X %08X (%08X %08X)", x, y, a->io, b->io) continue; }
            if (r == 0x1714) { if (x || (y & 0xF0000000u) != LD_MESH_TAG) NO("0x1714: %08X / %08X", x, y) const ld_mesh_inst* t = &g_ld_mesh_inst[(y & 0x0FFFFFFFu) % LD_MESH_INSTS]; if (t->tag != y || t->off + 128u + LD_MESH_IO != b->io) NO("the instance") continue; }
            NO("register %04X: %08X / %08X", r, x, y)
        }
    }
    if (i != a->n || j != b->n) NO("%d of %d words, %d of %d", i, a->n, j, b->n)
#undef NO
    return 1;
}
static int mesh_test(uint32_t seed, long rounds)
{
    if (!g_ld_mv.base) { g_ld_mv.base = aligned_alloc(4096, LD_MV_BYTES); g_ld_mv.head = LD_MV_BYTES; }
    long placed = 0;
#ifdef EDGE_GPU
    gpu_keep_mat = s_mvtest;
#endif
    setenv("GOWA_EDGE_MESH", "1", 1); setenv("GOWA_EDGE_MESH_STATS", "0", 1); region(1); rt_rng = 0x9E3779B97F4A7C15ull * (uint64_t)seed;
    static mrun R[4]; for (int k = 0; k < 4; k++) { R[k].idx = malloc(1 << 17); R[k].vtx = malloc(1 << 22); }
    long whole = 0, hits = 0, lit = 0, none = 0, bad = 0, tri = 0, tri0 = 0, reclen = 0; int shown = 0; double tn = 0, th = 0; char why[256];
    spu_context* t = rt_new(); g_em_now = 1000;
    for (long r = 0; r < rounds; r++) {
        const int i = (int)(r < s_nst ? r : (long)(rt_rnd() % (uint32_t)s_nst)); if (s_st[i].e != 0x44E0) continue;
        rt_copy(t, s_st[i].s); whole++;
        /* a mesh of its own each round (another address of a piece of code that is there already), its place moved a little now and then */
        const uint32_t li = rt_be32(t->ls + 0x106F8) >= 0x1D000u ? 0x28F50u : 0x1CF50u, rnd = 0x700000u + (uint32_t)r * 16u, rb = __builtin_bswap32(rnd); memcpy(t->ls + li + 8 * 2 + 4, &rb, 4);
        const uint32_t mat = rt_be32(t->ls + 0x106F8); if (!s_mvtest && r % 3 == 2 && mat > 0x10C00u && mat < 0x3F000u) for (int q = 0; q < 3; q++) { uint32_t v; memcpy(&v, t->ls + mat + 48 + 4 * q, 4); v = __builtin_bswap32(v); float f; memcpy(&f, &v, 4); f += (float)(rt_rnd() % 200u) / 100.0f; memcpy(&v, &f, 4); v = __builtin_bswap32(v); memcpy(t->ls + mat + 48 + 4 * q, &v, 4); }
        const unsigned long long sd = rt_rnd(); const uint32_t u = rt_rnd() % 0x20000u & ~127u;
#ifdef EDGE_GPU
        gpu_lit = (int)(rt_rnd() & 1);
#endif
        uint8_t m0[64]; memcpy(m0, t->ls + (mat < 0x3F000u ? mat : 0u), 64);
        s_uv = u; s_uc = 0; s_ub = 0;
        if (s_mvtest) for (int k = 0; k < 3; k++) { g_em_now += 1650; mesh_shake(t, m0); mrun_go(&R[k], t, A, sd); if (R[k].hit) { printf("round %ld: a hit in frame %d\n", r, k); bad++; } }
        mesh_shake(t, m0);
        edge_mesh_off(1); mrun_go(&R[3], t, B, sd); edge_mesh_off(0);
        for (int k = s_mvtest ? 2 : 0; k < 3; k++) { g_em_now += 1650; mrun_go(&R[k], t, A, sd); }
        if (R[0].halt || R[1].halt || R[2].halt || R[3].halt || !R[2].hit) { none++; continue; }
        hits++; const mrun *a = &R[3], *b = &R[2]; int ok = 1; why[0] = 0;
        if (a->seen != 1 || b->seen != 1) { sprintf(why, "holes: %d, %d", a->seen, b->seen); ok = !a->seen && b->seen == 1; if (!ok) goto out; tri0 += b->ni / 3; continue; }   /* (culled whole: a hit draws it) */
        ok = mesh_same(a, b, why); if (!ok) goto out;
        const ld_mesh_hdr* const h = (const ld_mesh_hdr*)(vm_base + LD_MESH_EA + (b->io - LD_MESH_IO - 128u));
        if (h->magic != LD_MESH_MAGIC || h->ni != b->ni || b->vea != LD_MESH_EA + (b->io - LD_MESH_IO - 128u) + h->vat) { sprintf(why, "the block"); ok = 0; goto out; }
        lit += h->lit; const uint32_t stride = h->vbytes / a->nv; const uint32_t nb = stride * a->nv;
        for (int q = 0; q + 1 < b->n; q++) if (b->w[q] == 0x41714u) {   /* the placed ones instead of the block's */
            const ld_mesh_inst* const in = &g_ld_mesh_inst[(b->w[q + 1] & 0x0FFFFFFFu) % LD_MESH_INSTS]; if (!in->mpos) break;
            const uint8_t* const o = g_ld_mv.base + in->mpos % LD_MV_BYTES; placed++;
            for (uint32_t v = 0; v < a->nv; v++) for (uint32_t z = 0; z < 12u; z++) b->vtx[v * stride + z] = v < h->n ? o[16 * v + (z ^ 3u)] : a->vtx[v * stride + z];
            for (uint32_t v = 0; v < h->n; v++) if (memcmp(o + 16 * v + 12, "\0\0\x80\x3F", 4)) { sprintf(why, "w of vertex %u", v); ok = 0; }
            break;
        }
        if (s_mvtest && !h->mat) { sprintf(why, "not one without its matrix"); ok = 0; }
        for (uint32_t q = 0; q < nb && ok; q++) if (a->vtx[q] != b->vtx[q] && !(h->lit && q >= 36 && q < 54)) { sprintf(why, "vertex byte %u of %u (stride %u): %02X %02X", q, nb, stride, a->vtx[q], b->vtx[q]); ok = 0; }
        if (!ok) goto out;
        {   uint32_t p = 0; for (uint32_t q = 0; q + 2 < a->ni; q += 3) { while (p + 2 < b->ni && memcmp(a->idx + 2 * q, b->idx + 2 * p, 6)) p += 3; if (p + 2 >= b->ni) { sprintf(why, "triangle %u of %u is not in the list (%u)", q / 3, a->ni / 3, b->ni / 3); ok = 0; break; } p += 3; }
            uint32_t lo = 65535, hi = 0; for (uint32_t q = 0; q < b->ni; q++) { const uint32_t v = (uint32_t)b->idx[2 * q] << 8 | b->idx[2 * q + 1]; if (v < lo) lo = v; if (v > hi) hi = v; } if (ok && (lo != h->lo || hi != h->hi || hi >= a->nv)) { sprintf(why, "range %u..%u, %u..%u of %u", lo, hi, h->lo, h->hi, a->nv); ok = 0; } }
        if (!ok) goto out;
        tri += b->ni / 3; tri0 += a->ni / 3;
        if (h->lit) { reclen += b->rl; if (a->rl != b->rl || !a->rl || memcmp(a->rec, b->rec, (size_t)a->rl)) { int q = 0; while (q < a->rl && q < b->rl && a->rec[q] == b->rec[q]) q++; sprintf(why, "the light record: %d and %d bytes, from %d", a->rl, b->rl, q); ok = 0; goto out; } }
        /* the commands to the MFC: a hit's are the job's without some */
        {   int p = 0; for (int q = 0; q < b->ops && ok; q++) { const rt_op* o = &b->log[q]; while (p < a->ops && (a->log[p].kind != o->kind || (o->kind < 0x1000 && (o->kind != a->log[p].kind || a->log[p].b != o->b)))) p++; if (p == a->ops && o->kind < 0x1000) { sprintf(why, "command %d (%X lsa %05X ea %08X n %X) is not the job's", q, o->kind, o->a, o->b, o->c); ok = 0; } else if (p == a->ops) p = 0; else p++; } }
        {   double x = 1e30, y = 1e30; if (hits <= 400) for (int k = 0; k < 6; k++) { g_em_now += 1650; mrun_go(&R[1], t, B, sd); if (R[1].hit && s_dt < y) y = s_dt; edge_mesh_off(1); mrun_go(&R[1], t, B, sd); edge_mesh_off(0); if (s_dt < x) x = s_dt; } if (x < 1e29 && y < 1e29) { tn += x; th += y; } }
    out:
        if (!ok) { bad++; if (shown++ < 12) printf("round %ld state %d (%s): %s\n", r, i, s_st[i].what, why); }
    }
    char o[2048]; edge_mesh_lab("", o, sizeof o); printf("%s", o); if (s_mvtest) printf("placed by the job: %ld\n", placed);
    printf("%ld jobs, three frames each: %ld with a kept mesh (%ld lit), %ld never; %ld DIFFERENT; triangles %ld, before %ld; time with %.1f us, without %.1f us\n", whole, hits, lit, none, bad, tri, tri0, th / 1e3, tn / 1e3);
    return bad != 0 || !hits;
}
