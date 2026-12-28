/* v01.09, SPU_LAZY: streams of a job's input list that are fetched only when the job reads them.
 *
 * The job manager fetches the next job's inputs while a job runs. An EDGE geometry job whose mesh is kept (GOWA_EDGE_MESH) or that finds itself
 * hidden never reads its two large streams (elements 5 and 11 of its list: 6 KB of 9 to 12), and they come from memory no cache holds. So those
 * whose address and length the title marked (spu_lazy_mark) are left out here and noted in the context; the job fetches them when it does need
 * them (spu_lazy_fetch, an ordinary GET), else forgets them. The local store keeps what it had there.
 *
 * Only elements of a list at the end of one of the job manager's two buffer sets are looked at (0x1CF50, 0x28F50: 22 elements). A note stands until
 * the same set's next list, which may come before the job is over (it gives its inputs back once they are unpacked): seq says whose it is. g_spu_lazy: 0 off, 1 on, 2 the room is filled with 0xEE (a check: nothing may read it). */
#ifndef SPU_LAZY_H
#define SPU_LAZY_H
#include "spu_context.h"
#define SPU_LAZY_N 16384u
extern volatile int g_spu_lazy;
extern uint64_t g_spu_lazy_tab[SPU_LAZY_N];
static inline uint64_t* spu_lazy_at(uint32_t ea, uint32_t size) { return &g_spu_lazy_tab[((ea >> 4) * 0x9E3779B1u ^ size * 0x85EBCA6Bu) >> 18]; }
static inline void spu_lazy_mark(uint32_t ea, uint32_t size)
{
    uint64_t* const t = spu_lazy_at(ea, size); const uint64_t k = (uint64_t)ea << 32 | size;
    if (size >= 256u && __atomic_load_n(t, __ATOMIC_RELAXED) != k) __atomic_store_n(t, k, __ATOMIC_RELAXED);
}
/* an element of a list, before its transfer: 1 when it is left out */
static inline int spu_lazy_take(spu_context* spu, uint32_t el, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t cmd)
{
    const uint32_t set = el >= 0x28F50u ? 1u : 0u, at = el - (set ? 0x28F50u : 0x1CF50u);
    if (at != 8u * 5u && at != 8u * 11u) return 0;
    spu_lazy_note* const p = &spu->lazy[2u * set + (at == 8u * 11u)];
    p->size = 0; p->seq++;
    if (size < 256u || !(cmd & 0x40u) || (cmd & 0x20u)) return 0;
    if (__atomic_load_n(spu_lazy_at(ea, size), __ATOMIC_RELAXED) != ((uint64_t)ea << 32 | size)) return 0;
    p->lsa = lsa; p->ea = ea; p->size = size;
    if (g_spu_lazy == 2) memset(spu->ls + (lsa & 0x3FFFFu), 0xEE, size);
    return 1;
}
static inline int spu_lazy_any(const spu_context* spu, uint32_t set) { return (spu->lazy[2u * set].size | spu->lazy[2u * set + 1u].size) != 0; }
#ifdef __cplusplus
extern "C"
#endif
void spu_lazy_fetch(spu_context* spu, uint32_t set);   /* spu_channels.c */
#endif
