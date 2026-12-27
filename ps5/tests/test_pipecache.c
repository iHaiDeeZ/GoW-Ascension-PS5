/* ps5/kit/ps5_pipecache.c on the PC: clang -O2 -pthread ps5/tests/test_pipecache.c -lz -o /tmp/pc && /tmp/pc /tmp/pcd
 * (a folder of its own: the test's files are made there and deleted). Every step is a process of its own, as a start of the game is. */
#include <assert.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>
#define MAX_FILE ((size_t)64 << 20)
#include "../kit/ps5_pipecache.c"
struct disk_cache { int x; };
#define N 12000
static struct disk_cache* c;
static int s_real_puts, s_real_gets, s_mesa;   /* s_mesa: Mesa's own files hold the entries below it */
static size_t size_of(int i) { return i % 997 == 0 ? 300000 + i : 200 + (size_t)(i * 7919u) % 9000; }   /* a few over Mesa's 64 KB limit */
static void key_of(int i, uint8_t* k) { uint32_t s = (uint32_t)i * 2654435761u + 1; for (int j = 0; j < 32; j++) { s = s * 1664525u + 1013904223u; k[j] = (uint8_t)(s >> 24); } }
static void fill(int i, uint8_t* p) { for (size_t j = 0; j < size_of(i); j++) p[j] = (uint8_t)((i + (j >> 3)) * 31 >> (j & 3)); }
struct disk_cache* __real_disk_cache_create(const char* g, const char* d, uint64_t f) { (void)g; (void)d; (void)f; return calloc(1, sizeof(struct disk_cache)); }
void* __real_disk_cache_get(struct disk_cache* x, const uint8_t* k, size_t* s) {
    (void)x; __atomic_add_fetch(&s_real_gets, 1, __ATOMIC_RELAXED);
    for (int i = 0; i < s_mesa; i++) { uint8_t w[32]; key_of(i, w); if (memcmp(w, k, 32)) continue; uint8_t* p = malloc(size_of(i)); fill(i, p); *s = size_of(i); return p; }
    return NULL;
}
void __real_disk_cache_put(struct disk_cache* x, const uint8_t* k, const void* d, size_t s, struct cache_item_metadata* m) { (void)x; (void)k; (void)d; (void)s; (void)m; s_real_puts++; }
size_t util_compress_max_compressed_len(size_t n) { return compressBound(n); }
bool util_compress_inflate(const uint8_t* i, size_t in, uint8_t* o, size_t on) { uLongf k = on; return uncompress(o, &k, i, in) == Z_OK && k == on; }
size_t util_compress_deflate(const uint8_t* i, size_t in, uint8_t* o, size_t on) { uLongf k = on; return compress2(o, &k, i, in, 1) == Z_OK ? k : 0; }

static int check(int i) { uint8_t k[32]; key_of(i, k); size_t n; uint8_t* p = __wrap_disk_cache_get(c, k, &n); if (!p) return 0; uint8_t* w = malloc(size_of(i)); fill(i, w); assert(n == size_of(i) && !memcmp(p, w, n)); free(w); free(p); return 1; }
static int have(int n) { int h = 0; for (int i = 0; i < n; i++) h += check(i); return h; }
static void put_one(int i) { uint8_t k[32]; key_of(i, k); uint8_t* p = malloc(size_of(i)); fill(i, p); __wrap_disk_cache_put(c, k, p, size_of(i), NULL); free(p); }
static void* work(void* a) { const int t = (int)(intptr_t)a; for (int i = 0; i < N; i++) { const int j = (i + t * 1500) % N; if (check(j)) continue; put_one(j); assert(check(j)); } return NULL; }
/* until nothing is left to write */
static void written(void) { unsigned long long o[5]; do { usleep(50000); ps5_pipecache_counts(o); } while (o[4]); usleep(400000); }

enum { FILL = 1, AGAIN, ADD, MESA, OFF };
static char s_file[512];
/* One start: want entries of the first n are there; sure: what the list is told. */
static void start(const char* what, int mode, const char* id, int n, int want, int sure)
{
    fflush(stdout);
    const pid_t p = fork();
    if (!p) {
        if (mode == OFF) setenv("GOWA_PIPE_CACHE", "0", 1);
        if (mode == MESA) s_mesa = 300;
        c = __wrap_disk_cache_create("RADV", id, 0);
        const int s = ps5_pipecache_sure(1), w = ps5_pipecache_sure(0), h = have(n);
        printf("%-44s %5d of %5d there, list %s\n", what, h, n, s ? "believed" : "not believed");
        assert(h == want && s == sure && w == (mode != OFF));
        if (mode == FILL) { pthread_t t[8]; for (int i = 0; i < 8; i++) pthread_create(&t[i], NULL, work, (void*)(intptr_t)i); for (int i = 0; i < 8; i++) pthread_join(t[i], NULL); assert(have(N) == N); }
        if (mode == ADD) for (int i = 0; i < 500; i++) put_one(n + i);
        if (mode == MESA) { const int g = s_real_gets; assert(g == n && have(want) == want && s_real_gets == g); }   /* asked for once, then here */
        else assert(!s_real_gets || mode == OFF);
        if (mode != AGAIN && mode != OFF) { put_one(2 * N + mode);   /* one more, just now */
             assert(ps5_pipecache_sure(0) == -1); written(); assert(ps5_pipecache_sure(0) == 1); }   /* no list before they are in the file */
        assert(!s_real_puts); fflush(stdout); _exit(0);
    }
    int st; waitpid(p, &st, 0); assert(WIFEXITED(st) && !WEXITSTATUS(st));
}
static size_t size_now(void) { struct stat st; assert(!stat(s_file, &st)); return (size_t)st.st_size; }
static void cut(size_t by) { assert(!truncate(s_file, (off_t)(size_now() - by))); }
int main(int argc, char** argv)
{
    if (argc < 2 || (mkdir(argv[1], 0777) && errno != EEXIST)) { fprintf(stderr, "test_pipecache <folder>\n"); return 2; }
    setenv("MESA_SHADER_CACHE_DIR", argv[1], 1); snprintf(s_file, sizeof s_file, "%s/pipelines_v1.bin", argv[1]); unlink(s_file);
    start("new, 8 threads add", FILL, "build-a", N, 0, 0);
    start("started again", AGAIN, "build-a", N, N, 1);
    start("GOWA_PIPE_CACHE=0", OFF, "build-a", 10, 0, 0);
    { const size_t was = size_now(); cut(9); start("the last entry torn", AGAIN, "build-a", N, N, 0); assert(size_now() < was - 9); }   /* that one was the last put_one's: all of it is cut off */
    start("another build of the driver", ADD, "build-b", 0, 0, 0);
    /* an entry whose padding is torn: nothing is lost, and what is added after it is found again */
    { FILE* f = fopen(s_file, "rb"); size_t at = 64, pad = 0; entry_t e; long end = 0; const size_t size = size_now();
      while (!pad && at < size) { assert(!fseek(f, (long)at, SEEK_SET) && fread(&e, sizeof e, 1, f) == 1); const size_t raw = sizeof e + e.stored; pad = (8 - raw % 8) % 8; end = (long)(at + raw); at += raw + pad; }
      fclose(f); assert(pad); assert(!truncate(s_file, end)); }
    { fflush(stdout); const pid_t p = fork(); if (!p) { c = __wrap_disk_cache_create("RADV", "build-b", 0); const uint32_t was = s_count; assert(was && ps5_pipecache_sure(1)); for (int i = 1000; i < 1500; i++) put_one(i); written(); printf("%-44s %5u entries, 500 added\n", "torn inside the padding", was); fflush(stdout); _exit(0); }
      int st; waitpid(p, &st, 0); assert(WIFEXITED(st) && !WEXITSTATUS(st)); }
    { fflush(stdout); const pid_t p = fork(); if (!p) { c = __wrap_disk_cache_create("RADV", "build-b", 0); int h = 0; for (int i = 1000; i < 1500; i++) h += check(i); printf("%-44s %5d of   500 there\n", "started again", h); assert(h == 500 && ps5_pipecache_sure(1)); fflush(stdout); _exit(0); }
      int st; waitpid(p, &st, 0); assert(WIFEXITED(st) && !WEXITSTATUS(st)); }
    /* files an earlier version left as Mesa's own */
    char d[600]; snprintf(d, sizeof d, "%s/mesa_shader_cache", argv[1]); mkdir(d, 0777); snprintf(d, sizeof d, "%s/mesa_shader_cache/a7", argv[1]); mkdir(d, 0777); unlink(s_file);
    start("Mesa's own files from before", MESA, "build-a", 400, 300, 0);
    rmdir(d); start("started again without them", AGAIN, "build-a", 400, 300, 1);
    assert(!truncate(s_file, (off_t)MAX_FILE + 1)); start("over the limit", AGAIN, "build-a", 400, 0, 0); assert(size_now() == 64);
    unlink(s_file); snprintf(d, sizeof d, "%s/mesa_shader_cache", argv[1]); rmdir(d); rmdir(argv[1]);
    printf("all right\n");
    return 0;
}
