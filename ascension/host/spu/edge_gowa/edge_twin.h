/* EDGE_TWIN in the EDGE job (ps3kit/libs/video/rsx_twin.inc says what for and how; =0 off).
 *
 * The game sends a character twice in some scenes: the one to be seen, and one in a glowing material at the same place.
 * The job builds no geometry for a piece whose ZPASS report counted 0, and that keeps the glowing one away. A report
 * whose count came too late reads 0xFFFF ("visible") here, and the glowing piece would be built. For such a piece the
 * answer comes from its own last counts instead.
 *
 * Called at 0x4A7C of the job (tools/make_regions.py: --step 4A7C), where the piece has a report (its address: r82) and
 * the slot's copy is at 0x10710, before the job looks at it: count 0 and mark 0 = no geometry. A piece to be left out
 * gets exactly that. A true count always decides itself. */
#ifndef GOWA_EDGE_TWIN_H
#define GOWA_EDGE_TWIN_H
#include <stdint.h>
#include <string.h>
#include "spu_context.h"   /* spu_lazy_note */
extern int gcm_twin_job(uint32_t rep_ea, int waiting, uint32_t key, uint32_t shape, uint32_t pose) __attribute__((weak));   /* cellGcmSys.c */
extern int gcm_twin_enabled(void) __attribute__((weak));
extern uint8_t* vm_base;
static inline uint32_t edge_twin_be(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static inline uint32_t edge_twin_hash(const uint8_t* p, uint32_t n)
{
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    if (n > 512u) n = 512u;
    for (uint32_t i = 0; i + 8u <= n; i += 8u) { uint64_t v; memcpy(&v, p + i, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull; h ^= h >> 29; }
    return (uint32_t)(h ^ h >> 32) | 1u;
}
/* Element 11, the vertex stream. A job that finds itself hidden never reads it, and then it is left out of the next one's inputs (spu_lazy.h): the
 * local store has something else there. A glowing piece is just such a job, so its bytes are looked at where they would come from. */
static inline const uint8_t* edge_twin_stream(const spu_context* ctx, const uint8_t* ls, uint32_t e11)
{
    const spu_lazy_note* const p = &ctx->lazy[e11 >= 0x1D000u ? 3 : 1]; const uint32_t at = e11 - (p->lsa & SPU_LS_MASK);
    return at < p->size ? vm_base + p->ea + at : ls + e11;
}
static __attribute__((noinline)) void edge_twin_piece(const spu_context* ctx, uint8_t* ls, uint32_t kind, uint32_t zp)
{
    /* the elements' addresses (22 words at 0x106B0): 6 the bones, 11 the vertex stream, 16 the output's format. */
    const uint32_t e6 = edge_twin_be(ls + 0x106C8u) & SPU_LS_MASK, e11 = edge_twin_be(ls + 0x106DCu) & SPU_LS_MASK,
                   e16 = edge_twin_be(ls + 0x106F0u) & SPU_LS_MASK;
    if (!e11 || !e16 || (!e6 && kind != 0x3204520Cu)) return;   /* a character's pieces without bones (eyes, teeth) are of that kind */
    if (e6 > 0x3F800u || e11 > 0x3F800u || e16 > 0x3F000u) return;
    uint32_t i = 0; const uint32_t n = ls[e16];
    while (i < n && ls[e16 + 8u + 8u * i + 3u] != 20) i++;      /* the glowing material's attribute, in both sets' formats */
    if (i == n) return;
    const uint8_t* const list = ls + (e11 >= 0x1D000u ? 0x28F50u : 0x1CF50u);   /* the inputs, size and address: the end of their buffer */
    const uint32_t mark = edge_twin_be(ls + 0x1071Cu), count = edge_twin_be(ls + 0x10718u);
    const int out = gcm_twin_job(zp, mark != 0u, edge_twin_be(list + 8u * 11u + 4u), edge_twin_hash(edge_twin_stream(ctx, ls, e11), edge_twin_be(list + 8u * 11u) & 0x7FFFu),
                                 e6 ? edge_twin_hash(ls + e6, edge_twin_be(list + 8u * 6u) & 0x7FFFu) : 0u);
    if (out && (mark != 0u || count == 0xFFFFu || count == 0xFFFFFFFFu)) memset(ls + 0x10718u, 0, 8);
}
static inline void edge_twin_4a7c(spu_context* ctx, uint8_t* ls, uint32_t zp)
{
    const uint32_t kind = edge_twin_be(ls + 0x1065Cu) & ~0x800u;   /* the lit pass; the job itself may have set 0x800 by now */
    if ((kind == 0x3204520Cu || kind == 0x3200520Cu) && gcm_twin_job && gcm_twin_enabled()) edge_twin_piece(ctx, ls, kind, zp);
}
#endif
