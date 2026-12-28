/* v01.09, GOWA_EDGE_MESH: what EDGE's finished meshes, kept for the frames after (ascension host/spu/edge_mesh.c), share with the renderer.
 *
 * The window: LD_MESH_BYTES of guest memory of our own at LD_MESH_EA, which the RSX sees at the main-memory offset LD_MESH_IO, just past the
 * 256 MB a title can map (cellGcmSys.c gcm_map_extra). It is filled as a log: a block is a header (128 bytes), the whole index list and the
 * vertexes as the job's output piece packed them, and it is written once. A job that finds its mesh here puts these addresses into its draw
 * commands instead of its place in the frame's ring, so whatever reads the draw reads the right bytes, without knowing of any of this.
 *
 * What a draw has of its own (its lights) is an instance: its number is the value of the draw's NV4097 0x1714 (invalidate vertex cache: the
 * RSX does not look at it, nor does the renderer; EDGE writes 0), LD_MESH_TAG in the top four bits.
 *
 * A mesh that moves (another matrix every frame) is kept too: its block has, besides, the positions before the matrix, and the job puts the
 * placed ones (4 floats a vertex, as the converted attribute 0) straight into the renderer's memory, a log of LD_MV_BYTES (g_ld_mv). The
 * instance says where (mpos); the positions in the block's own vertexes are those of the job that made it and must not be drawn. */
#ifndef PS3EMU_LD_MESH_H
#define PS3EMU_LD_MESH_H
#include <stdint.h>
#define LD_MESH_EA    0x80000000u
#define LD_MESH_IO    0x10000000u
#define LD_MESH_BYTES 0x0F000000u
#define LD_MESH_MAGIC 0x4D455348u
#define LD_MESH_TAG   0xE0000000u
#define LD_MESH_INSTS 65536u
typedef struct {
    uint32_t magic, bytes;          /* the block's bytes, this header with them */
    uint32_t ni, n;                 /* the list's indexes; the vertexes */
    uint32_t vat, vbytes;           /* the vertexes' place from the header; their bytes (the list is at 128) */
    uint32_t lo, hi;                /* the lowest and the highest index */
    uint64_t pos;                   /* the block's place in the log, counted from the start of time */
    uint32_t lit, mat;              /* mat: the place of the positions before the matrix (3 floats a vertex, the host's order), 0: none. lit: 1: its normals and tangents are the mesh's own (EGL_FLAG_NT), the lights are an instance's */
    /* the renderer's own (rsx_mesh.h): the converted copies in its memory */
    uint64_t g_pos[3], i_pos;       /* (rsx_mesh_pool.h) */
    uint32_t g_sig[3], g_ext[3], g_hash[3], g_strikes, g_pad[2];
} ld_mesh_hdr;
_Static_assert(sizeof(ld_mesh_hdr) == 128, "ld_mesh_hdr");
typedef struct {
    volatile uint32_t tag;          /* the 0x1714 value; 0 while it is written */
    uint32_t off;                   /* the block's place in the window */
    uint32_t rec16, gen;            /* the light record (edge_gpu_light.c's ring: its place / 16, its generation); gen 0: none */
    uint64_t pos;
    uint64_t mpos;                  /* its placed positions in g_ld_mv, counted from the start of time; 0: the block's own */
} ld_mesh_inst;
#define LD_MV_BYTES (96u << 20)
typedef struct {
    uint8_t* volatile base;         /* the renderer's memory (NULL: none, no mesh is kept without its matrix) */
    uint64_t pad[7];
    volatile uint64_t head;         /* bytes given out since the start (from LD_MV_BYTES on: 0 is no place) */
} ld_mv_log;
extern ld_mv_log g_ld_mv;
#endif
