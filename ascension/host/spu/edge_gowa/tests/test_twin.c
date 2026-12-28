/* ../edge_twin.h alone (run_twin.sh): which pieces reach the tracker, with what, and what the job then finds in its slot copy; and with the vertex
 * stream left out of its inputs (spu_lazy.h). */
#include <stdio.h>
#include <stdlib.h>
#include "../edge_twin.h"
#include "spu_lazy.h"
uint8_t* vm_base; volatile int g_spu_lazy = 2; uint64_t g_spu_lazy_tab[SPU_LAZY_N];
static spu_context C; static uint8_t c_ls[0x40000 + 64];
static int calls, ans; static uint32_t g_ea, g_key, g_shape, g_pose; static int g_wait;
int gcm_twin_enabled(void) { return 1; }
int gcm_twin_job(uint32_t ea, int w, uint32_t k, uint32_t s, uint32_t p) { calls++; g_ea = ea; g_wait = w; g_key = k; g_shape = s; g_pose = p; return ans; }
static uint8_t ls[0x40000 + 64]; static int fails;
static void w(uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(ls + a, &v, 4); }
static uint32_t r(uint32_t a) { return edge_twin_be(ls + a); }
#define CK(c) do { if (!(c)) { fails++; printf("FAIL line %d\n", __LINE__); } } while (0)
static void piece(uint32_t base, uint32_t list, uint32_t kind, int glow, int bones, uint32_t mark, uint32_t count)
{
    memset(ls, 0, sizeof ls); calls = 0;
    const uint32_t e6 = base + 0x100, e11 = base + 0x800, e16 = base + 0x40;
    w(0x1065C, kind); w(0x106C8, bones ? e6 : 0); w(0x106DC, e11); w(0x106F0, e16);
    ls[e16] = 3; for (int i = 0; i < 3; i++) ls[e16 + 8 + 8 * i + 3] = (uint8_t)(i == 1 && glow ? 20 : 5 + i);
    for (int i = 0; i < 0x400; i++) { ls[e11 + i] = (uint8_t)(i * 7); ls[e6 + i] = (uint8_t)(i * 13 + 1); }
    w(list + 88, 0x80000000u | 0x400); w(list + 92, 0x1A9D1790); w(list + 48, bones ? 0x300 : 0); w(list + 52, 0x11000000);
    w(0x10710, 0x01020304); w(0x10714, 0x05060708); w(0x10718, count); w(0x1071C, mark);
}
int main(void)
{
    vm_base = calloc(1, 1u << 20); C.ls = c_ls;
    const uint32_t B[2][2] = { { 0x11000, 0x1CF50 }, { 0x1D000, 0x28F50 } };
    for (int b = 0; b < 2; b++) for (int k = 0; k < 2; k++) for (int f8 = 0; f8 < 2; f8++) {
        const uint32_t kind = (k ? 0x3200520Cu : 0x3204520Cu) | (f8 ? 0x800u : 0);
        ans = 1;
        piece(B[b][0], B[b][1], kind, 1, 1, 0xFFFFFFFFu, 0xFFFFFFFFu); edge_twin_4a7c(&C, ls, 0x1125FD00);   /* before the report */
        CK(calls == 1 && g_wait == 1 && g_key == 0x1A9D1790 && g_ea == 0x1125FD00 && g_shape && g_pose); CK(!r(0x10718) && !r(0x1071C)); CK(r(0x10710) == 0x01020304 && r(0x10714) == 0x05060708);
        const uint32_t s0 = g_shape;
        piece(B[b][0], B[b][1], kind, 1, 1, 0, 0xFFFF); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(calls == 1 && !g_wait && g_shape == s0 && !r(0x10718));   /* late count */
        piece(B[b][0], B[b][1], kind, 1, 1, 0, 77); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(calls == 1 && r(0x10718) == 77);                            /* a true count stays */
        piece(B[b][0], B[b][1], kind, 1, 1, 0, 0); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(calls == 1 && !r(0x10718));                                  /* told of a 0 too */
        ans = 0; piece(B[b][0], B[b][1], kind, 1, 1, 0, 0xFFFF); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(calls == 1 && r(0x10718) == 0xFFFF);
        ans = 1;                                                                    /* left out: the same shape, from main memory */
        for (uint32_t off = 0; off < 16; off += 4) {
            piece(B[b][0], B[b][1], kind, 1, 1, 0, 0xFFFF);
            const uint32_t e11 = B[b][0] + 0x800 + off, ea = 0x20000 + off; w(0x106DC, e11); w(B[b][1] + 92, ea);
            for (int i = 0; i < 0x400; i++) vm_base[ea + i] = (uint8_t)(i * 7);
            spu_lazy_mark(ea, 0x400); spu_context* const c = &C; uint8_t* const own = c->ls; memcpy(own, ls, 0x40000);
            CK(spu_lazy_take(c, B[b][1] + 88, e11, ea, 0x400, 0x44) == 1); CK(own[e11] == 0xEE && own[e11 + 0x3FF] == 0xEE);
            edge_twin_4a7c(c, own, 0x1125FD00); CK(calls == 1 && g_shape == s0 && g_key == ea); CK(!edge_twin_be(own + 0x10718));
            c->lazy[1].size = c->lazy[3].size = 0;                                  /* fetched or forgotten: the local store counts again */
            memcpy(own, ls, 0x40000); for (int i = 0; i < 0x400; i++) own[e11 + i] = (uint8_t)(i * 7);
            memset(vm_base + ea, 0x55, 0x400); edge_twin_4a7c(c, own, 0x1125FD00); CK(calls == 2 && g_shape == s0);
        }
        ans = 1; piece(B[b][0], B[b][1], kind, 0, 1, 0, 0xFFFF); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(!calls && r(0x10718) == 0xFFFF);                /* no glow attribute */
        piece(B[b][0], B[b][1], kind, 1, 0, 0, 0xFFFF); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(k ? !calls : calls == 1 && !g_pose);                     /* eyes: one kind only */
    }
    piece(0x11000, 0x1CF50, 0x32045204u, 1, 1, 0, 0xFFFF); edge_twin_4a7c(&C, ls, 0x1125FD00); CK(!calls);
    printf("edge_twin: %s\n", fails ? "FAILED" : "all right"); return fails != 0;
}
