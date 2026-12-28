/* v01.09, LD_MESH_POOL (default on; 0: off; the lab's "sw mpool 0|1|2"): EDGE's kept meshes (rsx_mesh.h) stay in the GPU's memory too. Included
 * by rsx_live_draw.c after rsx_vtx_late.h.
 *
 * A kept mesh's vertexes and indexes do not change, but each of its draws still had them converted into the frame's rings, and in a heavy scene
 * (chapter 22's opening: ~4,200 draws a frame, three of four of kept meshes) that was the largest part of what the draw thread and the
 * recorder did. Now the first draw of a mesh with a given vertex layout has them converted a second time, by the recorder, into a pool behind the
 * vertex ring and one behind the index ring (the same buffers, longer), and the block's header says where; from the next draw on only
 * the two addresses are set. A mesh whose job left its lights to the GPU is read there by the lighting pass and written lit into this
 * draw's place in the lit copy, as before (rsx_edge_light.h; the segment says how far behind the ring its vertexes are).
 *
 * Both pools are logs: a copy counts until LD_MP_*ZONE of the log's length before its place is written again, and a frame adds
 * LD_MP_FRAME bytes at most, so that what the GPU still reads (three frames at the most) stays.
 * A lit draw reads its texture coordinates from the title's own memory, beside the block, in one stream or several. Their addresses count with the layout, and what is
 * there is hashed when the copy is made and again every LD_MP_CHECK frames; when it has changed the copy is made anew, and from the third time on
 * the mesh is drawn the old way.
 * A mesh that moves (its instance has placed positions, g_ld_mv: a log behind the vertex pool, written by the jobs) is drawn from the same copy with
 * another attribute 0: a layout of that alone binds the placed ones; any other goes through the lighting pass, which puts them in while it copies
 * (with its lights, or without: ld_eg_move). Drawn the old way they are written over the converted ones (ld_mv_patch).
 * Not from the pool: a draw with another primitive, a part of the list, more than four such streams, a divided
 * attribute, a base index. =2: the draw is made the old way and compared with the pool's copy ("[mesh-pool] MISMATCH"). [mesh-pool]
 * every 5 s with LD_MESH_POOL_STATS=1. */
#define LD_MP_VB    (384u << 20)
#define LD_MP_IB    (48u << 20)
#define LD_MP_ZONE  (96u << 20)
#define LD_MP_IZONE (12u << 20)
#define LD_MP_FRAME (12u << 20)
#define LD_MP_SIGS 48u
#define LD_MP_CHECK 16u
volatile int g_ld_mesh_pool = -1;
static int g_ld_mp_stats = -1;
#define LD_MP_XS 4u
/* a layout: for each slot the format register, the stream, the place in the vertex, the attribute (a constant one: its value's hash). x: the streams beside the
 * block: their stride, what is read of each (from 64 bytes before the first attribute's place on) */
typedef struct { u64 w[16]; u32 count, stride; int lit; struct { u32 stride, lo, hi; } x[LD_MP_XS]; } ld_mp_sig;
static struct __attribute__((aligned(64))) {
    int on;                        /* this draw is the pool's */
    int fill;                      /* this draw's vertexes go there too */
    int chk;                       /* this draw's are compared (=2) */
    u32 v_off, i_off, adv;         /* its places in the two buffers; the bytes of the vertex ring it takes (its lit copy's place) */
    u32 sig, k;                    /* its layout's number, 1.. ; the header's place for it */
    u32 xa[LD_MP_XS];              /* the RSX addresses of the streams beside the block (bit 31: main memory; 0: no more) */
    u32 ext, hash;                 /* one number for all of them (0: none), and their hash. */
    ld_mesh_hdr* h; u32 lo, nv;
    u32 mv;                        /* its placed positions, from vertex lo on, in the vertex buffer; 0: the mesh's own */
    u64 v_head, i_head;            /* the logs' heads, counted from the start */
    u32 frame, spent;              /* this frame's new bytes */
    u32 n_sig;
    long long hits, lits, fills, bytes, late, why[8], n, bad, unlit, checks, changed, mv_pos, mv_seg, mv_old, mv_late, mv_bad;
} s_mp;
static ld_mp_sig s_mp_sig[LD_MP_SIGS];

/* How much longer the ring buffers are made (0: no pool). */
static u32 ld_mp_extra(int index)
{
    if (g_ld_mesh_pool < 0) {
        const char* e = getenv("LD_MESH_POOL"); const char* m = getenv("GOWA_EDGE_MESH");
        g_ld_mesh_pool = !m || !*m || *m == '0' ? 0 : e && *e ? atoi(e) : 1;
        s_mp.v_head = LD_MP_VB; s_mp.i_head = LD_MP_IB;   /* (so that place 0 counts as long gone) */
        if (!g_ld_mesh_pool) return 0;
    }
    return !s_mp.v_head ? 0 : index ? LD_MP_IB : LD_MP_VB + LD_MV_BYTES;
}
/* The vertex buffer is mapped: the jobs may place positions in it. */
static void ld_mv_open(void)
{
    if (!ld_mp_extra(0) || !g.vb_mapped) return;
    __atomic_store_n(&g_ld_mv.head, LD_MV_BYTES, __ATOMIC_RELAXED);
    __atomic_store_n(&g_ld_mv.base, g.vb_mapped + VERT_BUFFER_SIZE + LD_MP_VB, __ATOMIC_RELEASE);
}
__attribute__((target("sse4.2"))) static u32 ld_mp_hash(const u8* p, u32 n)
{
    u64 a = 0x9E3779B9u, b = 0x7F4A7C15u, c = n, w[3];
    for (; n >= 24u; n -= 24u, p += 24) { memcpy(w, p, 24); a = _mm_crc32_u64(a, w[0]); b = _mm_crc32_u64(b, w[1]); c = _mm_crc32_u64(c, w[2]); }
    if (n) { w[0] = w[1] = w[2] = 0; memcpy(w, p, n); a = _mm_crc32_u64(a, w[0]); b = _mm_crc32_u64(b, w[1]); c = _mm_crc32_u64(c, w[2]); }
    return (u32)_mm_crc32_u64(_mm_crc32_u64(a, b), c);
}
/* The layout's number for the current draw's registers, 0: none of the pool's. `base`: the RSX offset of the block's vertexes. */
static u32 ld_mp_elem(u32 f)
{
    static const u8 b[8] = { 0, 2, 4, 2, 1, 2, 4, 1 };
    return (f & 0xFu) == RSX_VTX_TYPE_CMP32 ? 4u : b[f & 7u] * ((f >> 4) & 0xFu);
}
/* LD_MESH_POOL_STATS=1: the first layouts that are none of the pool's */
static __attribute__((noinline, cold)) u32 ld_mp_no(const rsx_vertex_layout_plan* L, u32 base, int why, u32 slot)
{
    static u32 seen[24], n; u32 h = (u32)why * 31u + slot + L->count * 1000003u;
    for (u32 s = 0; s < L->count && s < 16u; s++) h = (h ^ rsx_dsp_reg(&g.rsx, 0x1740u + 4u * L->attrs[s]) ^ (u32)L->attrs[s] << 24) * 16777619u;
    for (u32 i = 0; i < n; i++) if (seen[i] == h) return 0;
    if (n >= 24u || g_ld_mp_stats <= 0) return 0;
    seen[n++] = h;
    char b[900]; int o = 0; const u32 at0 = rsx_dsp_reg(&g.rsx, 0x1738u) - base;
    for (u32 s = 0; s < L->count && s < 16u; s++) { const u32 a = L->attrs[s], f = rsx_dsp_reg(&g.rsx, 0x1740u + 4u * a), v = rsx_dsp_reg(&g.rsx, 0x1680u + 4u * a); o += snprintf(b + o, sizeof b - (size_t)o, " a%u %08X@%c%X", a, f, v >> 31 ? 'M' : 'L', (v & 0x7FFFFFFFu) + at0); }
    fprintf(stderr, "[mesh-pool] no such layout (%d, slot %u, stride %u, of %u):%s%c", why, slot, L->stride, L->count, b, 10);
    return 0;
}
static u32 ld_mp_sig_of(const rsx_vertex_layout_plan* L, u32 base, u32* ext)
{
    static u32 last[2];
    ld_mp_sig c;
    if (!L->count || L->count > 16u || L->stride != L->count * 16u) return ld_mp_no(L, base, 1, 0);
    const u32 at0 = rsx_dsp_reg(&g.rsx, 0x1738u) - base;
    u32 nx = 0, x0[LD_MP_XS];
    memset(c.x, 0, sizeof c.x);
    for (u32 s = 0; s < L->count; s++) {
        const u32 a = L->attrs[s], f = rsx_dsp_reg(&g.rsx, 0x1740u + 4u * a), o = rsx_dsp_reg(&g.rsx, 0x1680u + 4u * a);
        const u32 rel = (o & 0x7FFFFFFFu) + at0;
        if ((f >> 16) > 1u) return ld_mp_no(L, base, 2, s);
        if (!(f & 0xF0u)) {   /* no array: the attribute's constant value */
            float v[4]; rsx_dsp_vertex_default(&g.rsx, a, v);
            c.w[s] = (u64)ld_mp_hash((const u8*)v, 16u) << 32 | 0xFFu << 24 | a;
            continue;
        }   /* (a constant, a divided one) */
        if ((o >> 31) && rel < 256u) c.w[s] = (u64)f << 32 | (u64)rel << 8 | a;
        else {
            const u32 st = (f >> 8) & 0xFFu; u32 j = 0;
            while (j < nx && (o - x0[j] + 64u >= 128u || c.x[j].stride != st)) j++;   /* (a stream: attributes near each other and with one stride) */
            if (!st || j == LD_MP_XS) return ld_mp_no(L, base, 3, s);
            if (j == nx) { x0[j] = o; c.x[j].stride = st; c.x[j].lo = 64u; nx++; }
            const u32 d = o - x0[j] + 64u;
            if (d < c.x[j].lo) c.x[j].lo = d;
            if (d + ld_mp_elem(f) > c.x[j].hi) c.x[j].hi = d + ld_mp_elem(f);
            c.w[s] = (u64)f << 32 | (1u + j) << 24 | (u64)d << 8 | a;
        }
    }
    c.count = L->count; c.stride = L->stride;
    memset(s_mp.xa, 0, sizeof s_mp.xa);
    u32 all = 0;
    for (u32 j = 0; j < nx; j++) { s_mp.xa[j] = x0[j] + rsx_dsp_reg(&g.rsx, 0x1738u); all = (all ^ s_mp.xa[j]) * (j ? 0x9E3779B1u : 1u); }
    *ext = nx && !all ? 1u : all;
    for (u32 m = 0; m < 2u; m++) {
        const u32 i = last[m];
        if (i && s_mp_sig[i - 1u].count == c.count && !memcmp(s_mp_sig[i - 1u].w, c.w, 8u * c.count)) { if (m) { last[1] = last[0]; last[0] = i; } return i; }
    }
    u32 i = 0;
    while (i < s_mp.n_sig && (s_mp_sig[i].count != c.count || memcmp(s_mp_sig[i].w, c.w, 8u * c.count))) i++;
    if (i == s_mp.n_sig) {
        if (i >= LD_MP_SIGS) return ld_mp_no(L, base, 4, 0);
        /* does the lighting pass take it? (ld_eg_note_draw's table, by the raw registers: 54 bytes a vertex, each attribute at its place) */
        c.lit = L->count <= 15u;
        static const u8 k[7][4] = { { 0, RSX_VTX_TYPE_FLOAT, 3, 0 }, { 4, RSX_VTX_TYPE_SNORM16, 4, 12 }, { 5, RSX_VTX_TYPE_CMP32, 0, 20 }, { 7, RSX_VTX_TYPE_FLOAT, 3, 24 },
                                    { 8, RSX_VTX_TYPE_HALF, 3, 36 }, { 14, RSX_VTX_TYPE_HALF, 3, 42 }, { 15, RSX_VTX_TYPE_HALF, 3, 48 } };
        for (u32 j = 0; j < 7u; j++) {
            const u32 f = rsx_dsp_reg(&g.rsx, 0x1740u + 4u * k[j][0]), o = rsx_dsp_reg(&g.rsx, 0x1680u + 4u * k[j][0]);
            if ((f & 0xFu) != k[j][1] || (k[j][2] && ((f >> 4) & 0xFu) != k[j][2]) || ((f >> 8) & 0xFFu) != 54u || (f >> 16) > 1u || (o & 0x7FFFFFFFu) + at0 != k[j][3]) c.lit = 0;
        }
        if (L->slot_by_attr[0] < 0 || L->slot_by_attr[7] < 0 || L->slot_by_attr[4] < 0) c.lit = 0;
        s_mp_sig[i] = c;
        s_mp.n_sig++;
    }
    last[1] = last[0]; last[0] = i + 1u;
    return i + 1u;
}
/* The hash of the streams beside the block, as far as the draw reads them. 0: one is not mapped in one piece. */
static u32 ld_mp_ext_hash(u32 sig, u32 lo, u32 nv)
{
    const ld_mp_sig* const c = &s_mp_sig[sig - 1u]; u32 h = 0;
    for (u32 j = 0; j < LD_MP_XS && c->x[j].stride; j++) {
        const u32 at = (s_mp.xa[j] & 0x7FFFFFFFu) - 64u + c->x[j].lo + lo * c->x[j].stride, n = (nv - 1u) * c->x[j].stride + c->x[j].hi - c->x[j].lo;
        const u8* const p = guest_ptr(s_mp.xa[j] >> 31, at, n);
        if (!p) return 0;
        h = (j ? h * 0x9E3779B1u : 0u) ^ ld_mp_hash(p, n);
    }
    return h ? h : 1u;
}
static inline int ld_mp_there(const ld_mesh_hdr* h, u32 sig, u32 k) { return h->g_sig[k] == sig && h->g_ext[k] == s_mp.ext && s_mp.v_head - h->g_pos[k] <= LD_MP_VB - LD_MP_ZONE; }
/* The current draw. 1: it is the pool's (s_mp says where), 0: the old way (and perhaps a copy for the next time: s_mp.fill). */
static int ld_mp_find(u32 prim, const rsx_vertex_layout_plan* L, ld_mesh_inst* in)
{
    const ld_mesh_hdr* const h = s_mp.v_head ? ld_mesh_cur(in) : NULL;
    if (h && in->mpos) {
        if (g_ld_mv.head - in->mpos > LD_MV_BYTES - (24u << 20)) s_mp.mv_late++;   /* (about to be written over) */
        s_mp.lo = h->lo; s_mp.nv = h->hi - h->lo + 1u;
        s_mp.mv = VERT_BUFFER_SIZE + LD_MP_VB + (u32)(in->mpos % LD_MV_BYTES) + 16u * h->lo;
    }
    if (g_ld_mesh_pool <= 0) return 0;
    if (!h || prim != 5u /* PRIM_TRIANGLES */ || dc.n_arr || !dc.n_idx || !dc.fetch_ok || dc.inl || dc.n_cuts || !ld_vertex_compact_payload() || s_gg_ceil || s_gp_mode > 0 ||
        g_ld_oc_in_draw || !g_w2_idx_act) { if (h) s_mp.why[0]++; return 0; }
    rsx_dsp_index_array ia;
    rsx_dsp_get_index_array(&g.rsx, &ia);
    u32 n = 0, b = 0;
    for (; b < dc.n_idx && dc.idx[b].first == n; b++) n += dc.idx[b].count;
    if (b != dc.n_idx || n != h->ni || ia.is_u32 || !h->ni || h->ni % 3u || h->hi < h->lo || rsx_dsp_vertex_data_base_index(&g.rsx)) { s_mp.why[1]++; return 0; }
    if (rsx_dsp_restart_index_enabled(&g.rsx, 0)) { const u32 r = rsx_dsp_restart_index(&g.rsx); if (r >= h->lo && r <= h->hi) { s_mp.why[2]++; return 0; } }
    const u32 sig = ld_mp_sig_of(L, LD_MESH_IO + in->off + h->vat, &s_mp.ext);
    if (!sig) { s_mp.why[3]++; return 0; }
    s_mp.h = (ld_mesh_hdr*)h; s_mp.sig = sig; s_mp.lo = h->lo; s_mp.nv = h->hi - h->lo + 1u;
    u32 k = ld_mp_there(h, sig, 0) ? 0u : ld_mp_there(h, sig, 1) ? 1u : ld_mp_there(h, sig, 2) ? 2u : 3u;
    if (s_mp.ext && h->g_strikes >= 3u) { s_mp.why[5]++; return 0; }
    if (k < 3u && s_mp.ext && !((g_ld_frames + (u32)(h->pos >> 7)) % LD_MP_CHECK)) {
        s_mp.checks++;
        if (ld_mp_ext_hash(sig, h->lo, s_mp.nv) != h->g_hash[k]) { s_mp.changed++; s_mp.h->g_strikes++; s_mp.h->g_sig[k] = 0; k = 3u; }
    }
    if (k == 3u || s_mp.i_head - h->i_pos > LD_MP_IB - LD_MP_IZONE) {
        if (k == 3u) { k = 0; for (u32 q = 1; q < 3u; q++) if (h->g_pos[q] < h->g_pos[k]) k = q; }   /* (the oldest's place; an empty one's is 0) */
        s_mp.k = k;
        s_mp.fill = 1;
        s_mp.why[4]++;
        return 0;
    }
    s_mp.v_off = VERT_BUFFER_SIZE + (u32)(h->g_pos[k] % LD_MP_VB);
    s_mp.i_off = INDEX_BUFFER_SIZE + (u32)(h->i_pos % LD_MP_IB);
    if (g_ld_mesh_pool == 2) { s_mp.chk = 1; return 0; }
    if (s_mp.mv) {
        const int s0 = L->slot_by_attr[0];
        if (L->count == 1u && !s0) { s_mp.v_off = s_mp.mv; s_mp.mv = 0; s_mp.mv_pos++; }
        else if (s0 < 0 || L->count > 14u || (g.vb_used & 3u) || s_eg.state <= 0 || s_eg.nt_state <= 0 || s_eg.seg_at + 128u > s_eg.seg_end) return 0;
    }
    s_mp.on = 1;
    s_mp.hits++;
    return 1;
}
static u64 ld_mp_room(u64* head, u32 size, u32 bytes)
{
    u64 p = (*head + 63u) & ~(u64)63u;
    if (p % size + bytes > size) p += size - p % size;   /* in one piece */
    *head = p + bytes;
    return p;
}
/* After the draw's own upload: its vertexes (s_vr, dc.fetch_plan) and its list once more, into the pool. */
static __attribute__((noinline)) void ld_mp_fill(u32 stride)
{
    ld_mesh_hdr* const h = s_mp.h;
    s_mp.fill = 0;
    if (!s_vr.on || s_vr.v0 != s_mp.lo || s_vr.base || dc.n_refs != s_mp.nv || dc.fetch_plan.skip || !ld_vh_on()) { s_mp.why[5]++; return; }
    if (s_mp.frame != g_ld_frames) { s_mp.frame = g_ld_frames; s_mp.spent = 0; }
    const u32 vb = s_mp.nv * stride, ib = h->ni * 2u;
    if (s_mp.spent + vb + ib > LD_MP_FRAME) { s_mp.why[6]++; return; }
    u8* const end = s_vh.end; u8* const iend = s_vh.iend;   /* (they are about the rings) */
    if (s_mp.i_head - h->i_pos > LD_MP_IB - LD_MP_IZONE) {
        const u64 p = ld_mp_room(&s_mp.i_head, LD_MP_IB, ib);
        u8* const d = (u8*)g.ib_mapped + INDEX_BUFFER_SIZE + (u32)(p % LD_MP_IB);
        const u8* const src = (const u8*)h + 128;
        if (!ld_vh_index(d, src, h->ni)) { ld_vh_swap16(d, src, h->ni); _mm_sfence(); }
        h->i_pos = p; s_mp.spent += ib;
    }
    if (!ld_mp_there(h, s_mp.sig, s_mp.k)) {
        const u32 hash = s_mp.ext ? ld_mp_ext_hash(s_mp.sig, s_mp.lo, s_mp.nv) : 0u;
        if (s_mp.ext && !hash) { s_mp.why[5]++; s_vh.end = end; s_vh.iend = iend; return; }
        const u64 was = s_mp.v_head, p = ld_mp_room(&s_mp.v_head, LD_MP_VB, vb);
        if (ld_vh_take(2u, stride, g.vb_mapped + VERT_BUFFER_SIZE + (u32)(p % LD_MP_VB), 0)) {
            h->g_pos[s_mp.k] = p; h->g_sig[s_mp.k] = s_mp.sig; h->g_ext[s_mp.k] = s_mp.ext; h->g_hash[s_mp.k] = hash;
            s_mp.spent += vb; s_mp.fills++; s_mp.bytes += vb;
        } else { s_mp.v_head = was; s_mp.why[7]++; }
    }
    s_vh.end = end; s_vh.iend = iend;
}
/* =2: what the draw put in the rings against the pool's. */
static __attribute__((noinline, cold)) void ld_mp_compare(u32 stride, u32 n_idx)
{
    ld_vh_join();
    s_mp.chk = 0; s_mp.n++;
    const u8* const a = g.vb_mapped + g.vb_used; const u8* const b = g.vb_mapped + s_mp.v_off;
    const u16* const i = (const u16*)((const u8*)g.ib_mapped + g.ib_used); const u16* const j = (const u16*)((const u8*)g.ib_mapped + s_mp.i_off);
    u32 bad = 0, at = 0; const u32 skip = s_vl.skipped | (s_mp.mv && dc.layout.slot_by_attr[0] >= 0 ? 1u << dc.layout.slot_by_attr[0] : 0u);
    for (u32 v = 0; v < s_mp.nv; v++)
        for (u32 s = 0; s < stride / 16u; s++)
            if (!((skip >> s) & 1u) && memcmp(a + (size_t)v * stride + 16u * s, b + (size_t)v * stride + 16u * s, 16) && !bad++) at = v << 8 | s;
    u32 ibad = 0;
    for (u32 k = 0; k < n_idx; k++) ibad += i[k] != j[k];
    if ((bad || ibad || dc.n_refs != s_mp.nv || dc.w2_lo != s_mp.lo) && ++s_mp.bad <= 12)
        fprintf(stderr, "[mesh-pool] MISMATCH %lld frame %u: %u slot values of %u vertices (%u), first vertex %u slot %u; %u of %u indices; lowest %u, %u%c", s_mp.bad, g_ld_frames, bad, s_mp.nv,
                dc.n_refs, at >> 8, at & 255u, ibad, n_idx, s_mp.lo, dc.w2_lo, 10);
}
/* A draw from the pool whose lights the GPU makes: its segment. */
static inline void ld_mp_light(const rsx_vertex_layout_plan* L, const ld_mesh_inst* in)
{
    s_eg.cur = 0; s_mp.adv = 0;
    const u32 bytes = s_mp.nv * L->stride;
    if (s_mp.mv) {   /* one that moves: with its lights, or only its positions put in */
        s_eg.mv = s_mp.mv;
        if (s_mp.h->lit && in->gen && s_mp_sig[s_mp.sig - 1u].lit) ld_eg_segment(L, L->stride, bytes, NULL, s_mp.h, in, s_mp.v_off - g.vb_used);
        if (s_eg.cur) s_mp.lits++; else ld_eg_move(L, L->stride, s_mp.nv, s_mp.v_off - g.vb_used);
        s_eg.mv = 0; s_eg.batch_nt = 1; s_mp.adv = bytes; s_mp.mv_seg++; s_mp.mv = 0;
        return;
    }
    if (!s_mp.h->lit || !in->gen) return;
    if (s_mp_sig[s_mp.sig - 1u].lit && s_eg.state > 0 && s_eg.nt_state > 0) ld_eg_segment(L, L->stride, bytes, NULL, s_mp.h, in, s_mp.v_off - g.vb_used);
    if (s_eg.cur) { s_mp.adv = bytes; s_mp.lits++; s_eg.batch_nt = 1; } else s_mp.unlit++;
}
/* ld_vl_vb and the index buffer's address for the current draw. */
static inline D3D12_GPU_VIRTUAL_ADDRESS ld_mp_vb(D3D12_GPU_VIRTUAL_ADDRESS ring)
{
    if (!s_mp.on) return ld_vl_vb(ring);
    const D3D12_GPU_VIRTUAL_ADDRESS r = ld_eg_vb(ring);
    if (r != ring) return r;
    if (s_mp.adv) s_mp.late++;   /* (a flush in the middle of the draw: its place in the lit copy is gone) */
    return ring - g.vb_used + s_mp.v_off;
}
/* A mesh that moves, drawn the old way: its converted vertexes are in the ring (or the helper is at them) with the positions of another frame;
 * the placed ones over them. */
static __attribute__((noinline, cold, target("sse4.1"))) void ld_mv_patch(const rsx_vertex_layout_plan* L, u32 stride)
{
    const int s0 = L->slot_by_attr[0]; const u32 mv = s_mp.mv;
    s_mp.mv = 0; s_mp.mv_old++;
    if (s0 < 0) return;                                     /* (the vertex program reads no position) */
    if (dc.raw || dc.vx_pending || !ld_vertex_compact_payload() || stride != L->count * 16u) { s_mp.mv_bad++; return; }
    ld_vh_join();
    u8* const d = g.vb_mapped + g.vb_used + 16u * (u32)s0; const u8* const p = g.vb_mapped + mv;
    for (u32 i = 0; i < dc.n_refs; i++) {
        const u32 v = (s_vr.on ? s_vr.v0 + i + s_vr.base : dc.refs[i].vertex_id + dc.refs[i].base_index) - s_mp.lo;
        if (v >= s_mp.nv) { s_mp.mv_bad++; continue; }
        _mm_stream_si128((__m128i*)(d + (size_t)i * stride), _mm_stream_load_si128((__m128i*)(p + 16u * (size_t)v)));
    }
    _mm_sfence();
}
static inline u32 ld_mp_ib(void) { return s_mp.on ? s_mp.i_off : g.ib_used; }
static void ld_mp_report(void)
{
    static long long p[14], bad, q[3];
    if (g_ld_mp_stats < 0) { const char* e = getenv("LD_MESH_POOL_STATS"); g_ld_mp_stats = e && *e && *e != '0'; }
    const int st = g_ld_mp_stats;
    const long long v[14] = { s_mp.hits, s_mp.lits, s_mp.fills, s_mp.bytes, s_mp.unlit, s_mp.why[0], s_mp.why[1], s_mp.why[2], s_mp.why[3], s_mp.why[4], s_mp.why[5], s_mp.why[6], s_mp.why[7], s_mp.n };
    if (st || g_ld_mesh_pool == 2 || bad != s_mp.bad)
        fprintf(stderr, "[mesh-pool] per 5s (LD_MESH_POOL=%d): %lld draws from the pool (%lld lit on the GPU); %lld copies made (%.1f MB); lit ones drawn as they are %lld, late in all %lld; not: another kind %lld, "
                "not the whole list %lld, restart %lld, layout %lld (of %u); no copy yet %lld (no run, or changing %lld, frame's limit %lld, queue full %lld); compared %lld, mismatches in all %lld; the streams beside looked at %lld times in all, changed %lld%c", g_ld_mesh_pool,
                v[0] - p[0], v[1] - p[1], v[2] - p[2], (double)(v[3] - p[3]) / 1048576.0, v[4] - p[4], s_mp.late, v[5] - p[5], v[6] - p[6], v[7] - p[7], v[8] - p[8], s_mp.n_sig, v[9] - p[9],
                v[10] - p[10], v[11] - p[11], v[12] - p[12], v[13] - p[13], s_mp.bad, s_mp.checks, s_mp.changed, 10);
    if (st && g_ld_mv.head > LD_MV_BYTES) fprintf(stderr, "[mesh-pool] per 5s, meshes that move: %lld draws with the placed positions alone, %lld with them put in by the pass, %lld the old way; in all late %lld, wrong %lld; %llu MB placed%c",
                s_mp.mv_pos - q[0], s_mp.mv_seg - q[1], s_mp.mv_old - q[2], s_mp.mv_late, s_mp.mv_bad, (unsigned long long)((g_ld_mv.head - LD_MV_BYTES) >> 20), 10);
    q[0] = s_mp.mv_pos; q[1] = s_mp.mv_seg; q[2] = s_mp.mv_old;
    memcpy(p, v, sizeof p); bad = s_mp.bad;
}
