/* v01.09, GOWA_EDGE_MESH: EDGE's finished meshes kept (host/spu/edge_mesh.c). The region of the geometry job (edge_rgn.h) calls these. */
#ifndef GOWA_EDGE_MESH_H
#define GOWA_EDGE_MESH_H
#include <stdint.h>
#include "spu_context.h"
typedef struct {                    /* a job whose mesh is in the window */
    uint32_t off, ni, n, vat, vbytes, lit;
    uint64_t pos;
    uint32_t rec16, gen;            /* its light record, once made */
    const void* nt;                 /* lit: the transform's block (egl_nt) */
    uint8_t pos0[12];
    uint32_t mat;                   /* a mesh kept without its matrix: its positions before it (ld_mesh_hdr); 0 */
    uint64_t mpos;                  /* and this job's place for the placed ones */
} edge_mesh_job;
int edge_mesh_nt_want(const spu_context* ctx);                                                           /* such a one, lit: the normals' matrix is wanted */
void edge_mesh_nt_set(spu_context* ctx, const float rows[16], int norm);
void edge_mesh_f538(spu_context* ctx, uint32_t n, uint32_t in, uint32_t mat);                            /* a transform is about to run */
void edge_mesh_done(spu_context* ctx, const uint32_t in[4]); void edge_mesh_lazy(const spu_context* ctx, int late);   /* GOWA_EDGE_LAZY */
void edge_mesh_start(spu_context* ctx);                                                                  /* a job starts: nothing known of it */
const edge_mesh_job* edge_mesh_begin(spu_context* ctx, uint32_t c, uint32_t mat, uint32_t flags, uint32_t r96);   /* its mesh is here, or NULL */
const edge_mesh_job* edge_mesh_hit(const spu_context* ctx);                                              /* the same, later in the job */
void edge_mesh_light(spu_context* ctx, uint32_t rec16, uint32_t gen);
void edge_mesh_idx(spu_context* ctx, uint32_t c);                                                        /* the whole index list is made */
void edge_mesh_vtx(spu_context* ctx, uint32_t lsa, uint32_t bytes);                                      /* the packed vertexes go out */
void edge_mesh_lit(spu_context* ctx, const void* nt);                                                    /* the lighting stage: taken with the transform (its block), or not */
uint32_t edge_mesh_end(spu_context* ctx);                                                                /* the hole goes out: a hit's instance (else 0); a copy is published */
void edge_mesh_gcm_init(void);                                                                           /* cellGcmInit: the window */
void edge_mesh_lab(const char* arg, char* out, size_t size);
/* edge_gpu_light.c */
int edge_gpu_light_nt_ready(void);
int edge_gpu_light_rec(spu_context* ctx, uint32_t set, uint32_t flags, float inten, const void* nt, const uint8_t* pos0, uint32_t n, uint32_t* rec16, uint32_t* gen);
#endif
