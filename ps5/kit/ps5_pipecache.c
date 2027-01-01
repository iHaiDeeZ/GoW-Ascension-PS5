/* ps5_pipecache.c -- the graphics driver's compiled pipelines: all of them in memory, and in one file.
 *
 * Mesa keeps them as one small file each (its other formats read slowly on the console). After the shader screen that is 11,000 new files,
 * and the console's drive makes three of them a second once it has 4,000 to do: it was still at it when the game was closed nine minutes
 * later, and until then every other small write waited behind them for 0.3-1 s: a new shader's file, so its frame gave up
 * after 150 ms and was shown without it (21 of 21), and the menu's settings.
 * Here an entry is compressed by the thread that made it, kept in memory, and added to the end of <MESA_SHADER_CACHE_DIR>/pipelines_v1.bin
 * by one thread of low priority, everything of the last second in one write. Reading needs no drive. An entry lost when the title is closed
 * is compiled again another day. The file belongs to one build of the driver (its name is in the header): another build starts it anew, and
 * so does a file over MAX_FILE. What an earlier version of the port left as Mesa's own files is still found there, and goes into the file when it
 * is asked for.
 * GOWA_PIPE_CACHE=0: Mesa's own files. Linked with --wrap (cmake/ps5.cmake). Test: ps5/tests/test_pipecache.c. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct disk_cache;
struct cache_item_metadata;
extern struct disk_cache* __real_disk_cache_create(const char* gpu_name, const char* driver_id, uint64_t driver_flags);
extern void* __real_disk_cache_get(struct disk_cache* cache, const uint8_t* key, size_t* size);
extern void __real_disk_cache_put(struct disk_cache* cache, const uint8_t* key, const void* data, size_t size, struct cache_item_metadata* meta);
extern size_t util_compress_max_compressed_len(size_t in_size);
extern bool util_compress_inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size);
extern size_t util_compress_deflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size);
#if defined(__PROSPERO__)
int scePthreadSetprio(void* thread, int prio);
#endif

#define KEY 32u                             /* disk_cache.h CACHE_KEY_SIZE (BLAKE3) */
#define FILE_MAGIC 0x31435047u              /* "GPC1" */
#define ENTRY_MAGIC 0x31455047u             /* "GPE1" */
#define MAX_ENTRY (64u << 20)
#ifndef MAX_FILE
#define MAX_FILE ((size_t)512 << 20)          /* all of it is in memory */
#endif
typedef struct { uint32_t magic, header; char driver[56]; } file_header_t;                       /* 64 bytes */
typedef struct { uint32_t magic, stored, size, check; uint8_t key[KEY]; } entry_t;                /* 48 bytes, then the stored (compressed) bytes */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_more = PTHREAD_COND_INITIALIZER;
static struct disk_cache* s_cache;          /* the one this file serves; NULL: none, Mesa's own way */
static const entry_t** s_table;             /* open addressing by the key's first bytes; entries never move or go away */
static uint32_t s_cap, s_count;
static uint8_t* s_new;                      /* added since the last write */
static size_t s_new_size, s_new_cap;
static int s_fd = -1, s_writer;
static int s_writing;                       /* the writer has some that are not in the file yet */
static int s_whole;                         /* the file was there at the start and all of it could be used */
static int s_old;                           /* there are files of Mesa's own from before */
static struct { unsigned long long hits, misses, puts, writes, bytes, slowest_us; } s_st;

static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }

static uint32_t check_of(const entry_t* e, const uint8_t* bytes) {
    uint64_t h = 0xcbf29ce484222325ull ^ e->stored ^ (uint64_t)e->size << 32;
    for (uint32_t i = 0; i < KEY; i++) h = (h ^ e->key[i]) * 0x100000001b3ull;
    uint32_t i = 0;
    for (; i + 8 <= e->stored; i += 8) { uint64_t v; memcpy(&v, bytes + i, 8); h = (h ^ v) * 0x100000001b3ull; h ^= h >> 29; }
    for (; i < e->stored; i++) h = (h ^ bytes[i]) * 0x100000001b3ull;
    return (uint32_t)(h ^ h >> 32);
}

/* The key's place: its entry, or the free one where it goes. With the lock held. */
static uint32_t place_of(const entry_t* const* table, uint32_t cap, const uint8_t* key) {
    uint32_t h; memcpy(&h, key, 4);
    for (uint32_t i = h & (cap - 1);; i = (i + 1) & (cap - 1))
        if (!table[i] || !memcmp(table[i]->key, key, KEY)) return i;
}
static bool table_add(const entry_t* e) {   /* false: there already, or no memory */
    if ((s_count + 1) * 2 > s_cap) {
        const uint32_t cap = s_cap ? s_cap * 2 : 32768;
        const entry_t** const t = (const entry_t**)calloc(cap, sizeof *t);
        if (!t) return false;
        for (uint32_t i = 0; i < s_cap; i++) if (s_table[i]) t[place_of(t, cap, s_table[i]->key)] = s_table[i];
        free(s_table); s_table = t; s_cap = cap;
    }
    const uint32_t i = place_of(s_table, s_cap, e->key);
    if (s_table[i]) return false;
    s_table[i] = e; s_count++;
    return true;
}

static bool write_all(int fd, const uint8_t* p, size_t n) {
    while (n) {
        const ssize_t k = write(fd, p, n > (1u << 20) ? 1u << 20 : n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        p += k; n -= (size_t)k;
    }
    return true;
}

static void* writer(void* unused) {
    (void)unused;
#if defined(__PROSPERO__)
    scePthreadSetprio((void*)pthread_self(), 760);   /* behind every thread of the game's (700) */
#endif
    for (;;) {
        pthread_mutex_lock(&s_lock);
        while (!s_new_size) pthread_cond_wait(&s_more, &s_lock);
        pthread_mutex_unlock(&s_lock);
        const struct timespec second = {1, 0};
        nanosleep(&second, NULL);                    /* what else comes meanwhile goes into the same write */
        pthread_mutex_lock(&s_lock);
        uint8_t* const p = s_new; const size_t n = s_new_size;
        s_new = NULL; s_new_size = s_new_cap = 0; s_writing = 1;
        pthread_mutex_unlock(&s_lock);
        const uint64_t t0 = now_us();
        const bool ok = write_all(s_fd, p, n);
        const uint64_t us = now_us() - t0;
        free(p);
        pthread_mutex_lock(&s_lock);
        s_writing = 0; s_st.writes++; s_st.bytes += n; if (us > s_st.slowest_us) s_st.slowest_us = us;
        const unsigned long long w = s_st.writes; const uint32_t c = s_count;
        pthread_mutex_unlock(&s_lock);
        if (!ok || w <= 4 || us > 100000 || !(w % 64))
            printf("[pipe-cache] %u pipelines; write %llu: %zu KiB in %.1f ms%s (%llu KiB in all, slowest %.1f ms)\n", c, w, n >> 10, us / 1000.0,
                   ok ? "" : " FAILED: kept in memory only from here on", s_st.bytes >> 10, s_st.slowest_us / 1000.0);
        if (!ok) {   /* a torn end is cut off at the next start; no more is written */
            pthread_mutex_lock(&s_lock); s_writer = -1; free(s_new); s_new = NULL; s_new_size = s_new_cap = 0; pthread_mutex_unlock(&s_lock);
            return NULL;
        }
    }
}

/* The file's entries into the table. False: no file can be used (then Mesa's own way). */
static bool load(const char* path, const char* driver) {
    const uint64_t t0 = now_us();
    file_header_t want; memset(&want, 0, sizeof want);
    want.magic = FILE_MAGIC; want.header = sizeof want; snprintf(want.driver, sizeof want.driver, "%s", driver ? driver : "");
    s_fd = open(path, O_RDWR | O_CREAT, 0666);
    if (s_fd < 0) { printf("[pipe-cache] cannot open %s (errno %d): the driver's own files\n", path, errno); return false; }
    struct stat st;
    const size_t size = fstat(s_fd, &st) == 0 && st.st_size > 0 ? (size_t)st.st_size : 0;
    size_t good = 0;
    const char* why = size ? "" : " (a new file)";
    if (size > MAX_FILE) why = " (over its limit: begun anew)";
    else if (size >= sizeof want) {
        uint8_t* const b = (uint8_t*)malloc(size);   /* stays: the table points into it */
        size_t got = 0;
        while (b && got < size) { const ssize_t k = read(s_fd, b + got, size - got > (4u << 20) ? 4u << 20 : size - got); if (k < 0 && errno == EINTR) continue; if (k <= 0) break; got += (size_t)k; }
        if (got < size) {   /* nothing is wrong with the file: it stays as it is */
            printf("[pipe-cache] %s: %s: the driver's own files\n", path, b ? "cannot be read" : "no memory for it"); free(b); close(s_fd); s_fd = -1; return false; }
        if (!memcmp(b, &want, sizeof want)) {
            good = sizeof want;
            while (good + sizeof(entry_t) <= got) {
                const entry_t* const e = (const entry_t*)(b + good);
                if (e->magic != ENTRY_MAGIC || e->stored > MAX_ENTRY || e->size > MAX_ENTRY || good + sizeof *e + e->stored > got || check_of(e, (const uint8_t*)(e + 1)) != e->check) break;
                table_add(e);
                good += (sizeof *e + e->stored + 7u) & ~(size_t)7u;
            }
            if (good < size) why = " (a torn end cut off)"; else s_whole = 1;   /* good > size: only the last entry's padding is missing */
        } else { why = " (another build's file: begun anew)"; free(b); }
    }
    if (!good) {
        if (ftruncate(s_fd, 0) != 0 || lseek(s_fd, 0, SEEK_SET) != 0 || !write_all(s_fd, (const uint8_t*)&want, sizeof want)) {
            printf("[pipe-cache] cannot begin %s (errno %d): the driver's own files\n", path, errno); close(s_fd); s_fd = -1; return false; }
    } else if ((good < size && ftruncate(s_fd, (off_t)good) != 0) || lseek(s_fd, (off_t)(good < size ? good : size), SEEK_SET) < 0 ||
               (good > size && !write_all(s_fd, (const uint8_t[8]){0}, good - size))) {
        printf("[pipe-cache] cannot go on with %s (errno %d): the driver's own files\n", path, errno); close(s_fd); s_fd = -1; return false; }
    printf("[pipe-cache] %s: %u pipelines, %zu KiB in %.1f ms%s; driver %.16s\n", path, s_count, good >> 10, (now_us() - t0) / 1000.0, why, want.driver);
    return true;
}

struct disk_cache* __wrap_disk_cache_create(const char* gpu_name, const char* driver_id, uint64_t driver_flags) {
    struct disk_cache* const c = __real_disk_cache_create(gpu_name, driver_id, driver_flags);
    const char* const e = getenv("GOWA_PIPE_CACHE");
    const char* const dir = getenv("MESA_SHADER_CACHE_DIR");
    if (!c || !dir || !dir[0] || (e && e[0] == '0') || !gpu_name || strcmp(gpu_name, "RADV")) return c;
    pthread_mutex_lock(&s_lock);
    if (!s_cache && s_fd < 0) {
        char path[512]; snprintf(path, sizeof path, "%s/pipelines_v1.bin", dir);
        if (load(path, driver_id)) s_cache = c;
        snprintf(path, sizeof path, "%s/mesa_shader_cache", dir);   /* its folders are named by a key's first two digits */
        DIR* const d = s_cache ? opendir(path) : NULL;
        for (struct dirent* f; d && !s_old && (f = readdir(d));) s_old = isxdigit((unsigned char)f->d_name[0]) && isxdigit((unsigned char)f->d_name[1]) && !f->d_name[2];
        if (d) closedir(d);
        if (s_old) printf("[pipe-cache] %s: files from before: looked at when a pipeline is not in the file\n", path);
    }
    pthread_mutex_unlock(&s_lock);
    return c;
}

static void add(const uint8_t* key, const void* data, size_t size);

void* __wrap_disk_cache_get(struct disk_cache* cache, const uint8_t* key, size_t* size) {
    if (!cache || cache != __atomic_load_n(&s_cache, __ATOMIC_ACQUIRE)) return __real_disk_cache_get(cache, key, size);
    if (size) *size = 0;
    pthread_mutex_lock(&s_lock);
    const entry_t* const e = s_cap ? s_table[place_of(s_table, s_cap, key)] : NULL;
    if (e) s_st.hits++; else s_st.misses++;
    pthread_mutex_unlock(&s_lock);
    if (!e) {
        if (!s_old) return NULL;
        size_t n = 0;
        void* const old = __real_disk_cache_get(cache, key, &n);
        if (old) { add(key, old, n); if (size) *size = n; }
        return old;
    }
    uint8_t* const out = (uint8_t*)malloc(e->size ? e->size : 1);   /* the caller frees it, as Mesa's */
    if (out && !util_compress_inflate((const uint8_t*)(e + 1), e->stored, out, e->size)) { free(out); return NULL; }
    if (out && size) *size = e->size;
    return out;
}

void __wrap_disk_cache_put(struct disk_cache* cache, const uint8_t* key, const void* data, size_t size, struct cache_item_metadata* meta) {
    if (!cache || cache != __atomic_load_n(&s_cache, __ATOMIC_ACQUIRE)) __real_disk_cache_put(cache, key, data, size, meta);
    else add(key, data, size);
}

static void add(const uint8_t* key, const void* data, size_t size) {
    if (!data || !size || size > MAX_ENTRY / 2) return;
    pthread_mutex_lock(&s_lock);
    const bool there = s_cap && s_table[place_of(s_table, s_cap, key)];
    pthread_mutex_unlock(&s_lock);
    if (there) return;
    const size_t room = util_compress_max_compressed_len(size);
    entry_t* big = (entry_t*)malloc(sizeof *big + room);
    if (!big) return;
    const size_t stored = util_compress_deflate((const uint8_t*)data, size, (uint8_t*)(big + 1), room);
    const size_t whole = (sizeof *big + stored + 7u) & ~(size_t)7u;
    entry_t* const e = stored && stored <= room ? (entry_t*)calloc(1, whole) : NULL;   /* kept: only what it needs */
    if (!e) { free(big); return; }
    memcpy(e + 1, big + 1, stored);
    free(big);
    e->magic = ENTRY_MAGIC; e->stored = (uint32_t)stored; e->size = (uint32_t)size; memcpy(e->key, key, KEY);
    e->check = check_of(e, (const uint8_t*)(e + 1));
    pthread_mutex_lock(&s_lock);
    if (!table_add(e)) { pthread_mutex_unlock(&s_lock); free(e); return; }   /* another thread made the same one */
    s_st.puts++;
    if (s_writer >= 0) {
        if (s_new_size + whole > s_new_cap) {
            const size_t cap = (s_new_size + whole) * 2 + 65536;
            uint8_t* const p = (uint8_t*)realloc(s_new, cap);
            if (p) { s_new = p; s_new_cap = cap; }
        }
        if (s_new_size + whole <= s_new_cap) { memcpy(s_new + s_new_size, e, whole); s_new_size += whole; }
        if (!s_writer) {
            pthread_t t; s_writer = 1;
            if (pthread_create(&t, NULL, writer, NULL) == 0) pthread_detach(t);
            else { s_writer = -1; free(s_new); s_new = NULL; s_new_size = s_new_cap = 0; printf("[pipe-cache] no thread to write with: kept in memory only\n"); }
        }
        pthread_cond_signal(&s_more);
    }
    pthread_mutex_unlock(&s_lock);
}

/* For a list of what is compiled (rsx_live_draw.c, the ready list). at_start: 1 = the file came through whole, so the list written for it may be
 * believed. Else: 1 = everything compiled so far is in the file, so a list may be written; -1 = not yet (some seconds); 0 = it does not get there. */
int ps5_pipecache_sure(int at_start) {
    pthread_mutex_lock(&s_lock);
    const int r = !s_cache || (at_start ? !s_whole : s_writer < 0) ? 0 : !at_start && (s_new_size || s_writing) ? -1 : 1;
    pthread_mutex_unlock(&s_lock);
    return r;
}
/* For the test. */
void ps5_pipecache_counts(unsigned long long out[5]) {
    pthread_mutex_lock(&s_lock);
    out[0] = s_count; out[1] = s_st.hits; out[2] = s_st.misses; out[3] = s_st.puts; out[4] = s_new_size;
    pthread_mutex_unlock(&s_lock);
}
