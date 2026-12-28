/* v01.09, GOWA_EDGE_MESH: the renderer's side of EDGE's kept meshes (ps3emu/ld_mesh.h; made by ascension host/spu/edge_mesh.c). Included by
 * rsx_live_draw.c. A draw of such a mesh has its index list and its vertexes in the window; the value of its NV4097 0x1714 names its instance. */
ld_mesh_inst g_ld_mesh_inst[LD_MESH_INSTS] __attribute__((aligned(64)));
volatile int g_ld_mesh_up;
ld_mv_log g_ld_mv __attribute__((aligned(64)));   /* the placed positions of meshes that move (rsx_mesh_pool.h) */
static long long g_ld_mesh_draws, g_ld_mesh_lost;
/* The current draw's block (NULL: it is not of the window) and a copy of its instance. */
static const ld_mesh_hdr* ld_mesh_cur(ld_mesh_inst* in)
{
    if (!g_ld_mesh_up) return NULL;
    const u32 tag = rsx_dsp_reg(&g.rsx, 0x1714u);
    if ((tag & 0xF0000000u) != LD_MESH_TAG) return NULL;
    const u32 at = (rsx_dsp_reg(&g.rsx, 0x181Cu) & 0x1FFFFFFFu) - LD_MESH_IO;
    if (at >= LD_MESH_BYTES) return NULL;                                     /* (an old value, another kind of draw) */
    const ld_mesh_inst* const t = &g_ld_mesh_inst[(tag & 0x0FFFFFFFu) % LD_MESH_INSTS];
    if (__atomic_load_n(&t->tag, __ATOMIC_ACQUIRE) == tag) {
        *in = *t;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&t->tag, __ATOMIC_RELAXED) == tag && in->off + 128u == at) {
            const ld_mesh_hdr* const h = (const ld_mesh_hdr*)(vm_base + LD_MESH_EA + in->off);
            if (__atomic_load_n(&h->magic, __ATOMIC_ACQUIRE) == LD_MESH_MAGIC && h->pos == in->pos) return h;
        }
    }
    if (++g_ld_mesh_lost <= 16) fprintf(stderr, "[mesh] frame %u: a draw at 0x%08X with the instance 0x%08X, which is not there (%lld)%c", g_ld_frames, at, tag, g_ld_mesh_lost, 10);
    return NULL;
}
