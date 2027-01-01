/* rsx_ld_psokeys.h -- LD_PSO_KEYS (v01.10): which pipeline a draw's key led to, kept from one session to the next. Include once,
 * from rsx_live_draw.c, after ld_rdy_put.
 *
 * get_pso_full names a pipeline by a 64-bit key of the draw's programs and state. A key new to the session had both HLSL texts
 * made (or taken from LD_HLSL_MEMO, then rewritten for the key), hashed twice and looked up among the ready pipelines
 * (LD_PSO_RT_FREE), on the drawing thread: chapter 20's first frames bring 326 of them. The texts only serve to name the
 * pipeline there. So the two names (k1, k2: ld_pipe_keys) are kept by key, in pso_keys_v1.bin beside the recipes
 * (LD_PSO_RECIPES) and in pso_keys_ship_v1.bin (LD_PSO_SHIP); when the pipeline of that name is ready (built ahead by the
 * warm-up, LD_PSO_WARM) the draw takes it, and no text is made. Not ready, or not known: as before.
 *
 * What the names depend on beyond the key (which holds LD_RES_SCALE's scale too) -- the decompilers' sources, the switches below, LD_PSO_KEYS_GEN -- is in
 * each record's check sum, so records of another build or setting are passed over. LD_PSO_KEYS_GEN is raised by hand when the
 * rewrites of get_pso_full, ld_pso_desc_fill or ld_pipe_keys change what they make. In case that is forgotten the first 8 uses of a
 * session and every 64th after them are also made the long way and compared; one difference switches the table off for the
 * session (and this console's file is started over).
 *   LD_PSO_KEYS=0  off (default on)      LD_PSO_KEYS=2  every use is made the long way and compared, none is taken
 * Records are added by the drawing thread alone; the file is read before s_pk_ready is set. */
#ifndef RSX_LD_PSOKEYS_H
#define RSX_LD_PSOKEYS_H

#define LD_PSO_KEYS_GEN 1u
typedef struct { u64 key, k1, k2, sum; } ld_pkey_t;
#define LD_PKEY_SLOTS 65536u               /* at most half full */
static ld_pkey_t* s_pk;
static u32 s_pk_n;
static volatile LONG s_pk_ready;           /* the table may be used: 1; -1: a record was wrong, off for this session */
static u64 s_pk_sig;
static SRWLOCK s_pk_lock = SRWLOCK_INIT;   /* the records not written yet */
static ld_pkey_t* s_pk_new; static u32 s_pk_new_n, s_pk_new_cap;
static struct { long long used, checked, wrong, waiting, unknown; } s_pks;   /* the drawing thread's */
static unsigned long long g_ld_ht_text_us, g_ld_ht_text_n, g_ld_ht_keys_n;   /* LD_HITCH_MS: this frame's */

static int ld_pkeys_mode(void)
{
    static int m = -1;
    if (m < 0) { const char* e = getenv("LD_PSO_KEYS"); m = e && *e ? atoi(e) : 1; if (!ld_recipes_on()) m = 0; }
    return m;
}
/* What a name depends on besides its key. */
static u64 ld_pkeys_sig(void)
{
    static const char* const sw[] = {
        /* the decompilers' (as LD_HLSL_MEMO_FILE) */
        "LD_WPOS_SNAP", "LD_FP_PREC", "LD_FP_SRC2ABS", "LD_FP_FACE", "LD_FP_NRM_SAFE", "LD_FP_DP3_PRECISE", "LD_FP_BRANCH_ANY",
        "LD_FP_CC_PRED", "LD_FP_EXPORT_GATHER", "LD_FP_ALIAS_SYNC", "LD_EXP_TEX", "LD_FP_NO_PERSP_CORR", "LD_VP_CC_EITHER",
        /* get_pso_full's and what it calls */
        "LD_FORCE_COL0", "LD_FORCE_GREEN", "LD_FP_EXP_FLOAT", "LD_FP_PROBE", "LD_FP_PROBE_MARK", "LD_FP_SNAP", "LD_FP_SNAP2",
        "LD_HLSL_REPLACE", "LD_NO_SRGB", "LD_SHADOW", "LD_SHADOW_SWAP", "LD_SHADOW_EDGE", "LD_TEX_BIAS", "LD_WPOS_RAW",
        "RSX_FP_CTRL_AUTO", "LD_FULLRES_FX", "LD_FX_BOX", "LD_SURF_UNITS_1PASS", "LD_DEPTH_BIAS", "LD_DEPTH_EQUAL_LEQUAL",
        "LD_NO_DEPTH", "LD_ZCLIP", "LD_ZBIAS_VS", "LD_BLEND_FOLD", "LD_BLEND_FOLD_FORCE", "LD_BLEND_SCALE", "LD_BLEND_COLOR",
        /* ld_pipe_keys' */
        "LD_PSO_RT_CANON" };
#if defined(LD_HLSL_SRC_HASH)
    u64 h = fnv1a(LD_HLSL_SRC_HASH, sizeof LD_HLSL_SRC_HASH, 0x5359454Bull);
#else
    u64 h = 0x5359454Bull;
#endif
    const u32 gen[3] = { LD_PSO_KEYS_GEN, LD_RECIPE_GEN, (u32)sizeof(render_state_t) };
    h = fnv1a(gen, sizeof gen, h);
    for (u32 i = 0; i < sizeof sw / sizeof *sw; i++) {
        const char* v = getenv(sw[i]);
        h = fnv1a(&i, sizeof i, h);
        if (v && *v) h = fnv1a(v, (u32)strlen(v), h);
    }
    return h;
}
static u64 ld_pkey_sum(const ld_pkey_t* e) { return fnv1a(e, 24, s_pk_sig); }
static ld_pkey_t* ld_pkey_slot(u64 key)   /* the key's, or the empty one it goes to */
{
    u32 i = (u32)(key >> 20);
    while (s_pk[i & (LD_PKEY_SLOTS - 1u)].key && s_pk[i & (LD_PKEY_SLOTS - 1u)].key != key) i++;
    return &s_pk[i & (LD_PKEY_SLOTS - 1u)];
}
/* At the start, before any draw can ask (ld_recipes_start): this console's file, then the release's. */
static void ld_pkeys_open(void)
{
    if (!ld_pkeys_mode() || s_pk_ready) return;
    s_pk = (ld_pkey_t*)calloc(LD_PKEY_SLOTS, sizeof *s_pk);
    if (!s_pk) return;
    s_pk_sig = ld_pkeys_sig();
    u32 n[2] = { 0, 0 }, other = 0;
    for (int ship = 0; ship < 2; ship++) {
        char path[MAX_PATH];
        size_t sz = 0;
        u8* b = ld_recipe_file(path, "keys", ship) ? (u8*)ld_read_file(path, &sz) : NULL;
        if (!b) continue;
        for (size_t o = 0; o + sizeof(ld_pkey_t) <= sz; o += sizeof(ld_pkey_t)) {
            ld_pkey_t e;
            memcpy(&e, b + o, sizeof e);
            if (!e.key || e.sum != ld_pkey_sum(&e)) { other++; continue; }
            ld_pkey_t* at = ld_pkey_slot(e.key);
            if (at->key || s_pk_n >= LD_PKEY_SLOTS / 2u) continue;
            *at = e; s_pk_n++; n[ship]++;
        }
        free(b);
        /* a record cut short by the console going off would shift all that follow; a file full of other builds' is started over */
        if (!ship && (sz % sizeof(ld_pkey_t) || (sz > (1u << 20) && n[0] * sizeof(ld_pkey_t) < sz / 4u))) {
            HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            LARGE_INTEGER p;
            p.QuadPart = sz > (1u << 20) && n[0] * sizeof(ld_pkey_t) < sz / 4u ? 0 : (LONGLONG)(sz - sz % sizeof(ld_pkey_t));
            if (f != INVALID_HANDLE_VALUE) { if (SetFilePointerEx(f, p, NULL, FILE_BEGIN)) SetEndOfFile(f); CloseHandle(f); }
        }
    }
    fprintf(stderr, "[pso-keys] %u keys of earlier sessions, %u more of the release's; %u of another build or setting (LD_PSO_KEYS=%d)%c",
            n[0], n[1], other, ld_pkeys_mode(), 10);
    MemoryBarrier();
    InterlockedExchange(&s_pk_ready, 1);
}
static int ld_pkeys_pending(void) { return s_pk_new_n != 0; }
/* With the recipes (ld_recipes_save): what the drawing thread met since. */
static void ld_pkeys_save(void)
{
    AcquireSRWLockExclusive(&s_pk_lock);
    ld_pkey_t* p = s_pk_new; const u32 n = s_pk_new_n;
    s_pk_new = NULL; s_pk_new_n = s_pk_new_cap = 0;
    ReleaseSRWLockExclusive(&s_pk_lock);
    if (!n) { free(p); return; }
    char path[MAX_PATH];
    FILE* f = ld_recipe_file(path, "keys", 0) ? fopen(path, s_pk_ready < 0 ? "wb" : "ab") : NULL;
    if (f) {   /* (a record cut short is dropped at the next start) */
        const int ok = fwrite(p, sizeof *p, n, f) == n;
        if (fclose(f) != 0 || !ok) fprintf(stderr, "[pso-keys] %u keys could not be written%c", n, 10);
    }
    free(p);
}
/* The drawing thread: the pipeline of this key when its name is known and it is ready, with a reference; NULL: the long way.
 * *known: the record to compare with (ld_pkey_note). */
static ID3D12PipelineState* ld_pkey_take(u64 key, const ld_pkey_t** known)
{
    *known = NULL;
    if (s_pk_ready <= 0) return NULL;
    const ld_pkey_t* e = ld_pkey_slot(key);
    if (!e->key) { s_pks.unknown++; return NULL; }
    ID3D12PipelineState* p = ld_rdy_find(e->k1, e->k2, 1);
    if (!p) { s_pks.waiting++; *known = e; return NULL; }
    const long long turn = s_pks.used + s_pks.checked;
    if (ld_pkeys_mode() == 2 || turn < 8 || (turn & 63) == 0) { p->lpVtbl->Release(p); *known = e; return NULL; }
    s_pks.used++;
    g_ld_ht_keys_n++;
    return p;
}
/* The drawing thread, the long way: this key's name. */
static void ld_pkey_note(u64 key, const ld_pkey_t* known, u64 k1, u64 k2)
{
    if (s_pk_ready <= 0) return;
    if (known) {
        s_pks.checked++;
        if (known->k1 == k1 && known->k2 == k2) return;
        s_pks.wrong++;
        fprintf(stderr, "[pso-keys] WRONG: key %016llx led to %016llx/%016llx before and to %016llx/%016llx now: off for this session%c",
                (unsigned long long)key, (unsigned long long)known->k1, (unsigned long long)known->k2,
                (unsigned long long)k1, (unsigned long long)k2, 10);
        if (ld_pkeys_mode() != 2) InterlockedExchange(&s_pk_ready, -1);
        return;
    }
    if (s_pk_n >= LD_PKEY_SLOTS / 2u) return;
    ld_pkey_t* at = ld_pkey_slot(key);
    if (at->key) return;
    ld_pkey_t e = { key, k1, k2, 0 };
    e.sum = ld_pkey_sum(&e);
    *at = e; s_pk_n++;
    AcquireSRWLockExclusive(&s_pk_lock);
    if (s_pk_new_n == s_pk_new_cap) {
        const u32 cap = s_pk_new_cap ? s_pk_new_cap * 2u : 512u;
        ld_pkey_t* t = (ld_pkey_t*)realloc(s_pk_new, cap * sizeof *t);
        if (t) { s_pk_new = t; s_pk_new_cap = cap; }
    }
    if (s_pk_new_n < s_pk_new_cap) s_pk_new[s_pk_new_n++] = e;
    ReleaseSRWLockExclusive(&s_pk_lock);
}
/* A line when the count has doubled. */
static void ld_pkeys_say(void)
{
    static long long next = 100;
    const long long n = s_pks.used + s_pks.checked + s_pks.waiting + s_pks.unknown;
    if (n < next) return;
    next = n * 2;
    fprintf(stderr, "[pso-keys] keys new to the session %lld: taken at once %lld, compared %lld (wrong %lld), pipeline not ready %lld, "
                    "unknown %lld; %u kept%c", n, s_pks.used, s_pks.checked, s_pks.wrong, s_pks.waiting, s_pks.unknown, s_pk_n, 10);
}
#endif
