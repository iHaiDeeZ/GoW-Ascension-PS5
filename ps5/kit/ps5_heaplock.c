// The lock of the title's heap, for its waiters (v01.12).
//
// malloc and free are dlmalloc in the SDK's platform library (mspace.o), eight heaps for all threads. Its lock spins and calls sched_yield
// every 64 tries. Seen in tests of v01.12, in 2 of about 80 starts, right after a loading screen: 60 and 87 s of system time in 10 s (5 is
// usual). One time the drawing thread stood in that loop for 6.3 s (436 of 460 stack samples) and the game went on; the other time the
// title was gone. What fits that: sched_yield gives way to threads of the same priority only, so a thread of low priority (the
// background builder of pipelines, the writer of their file) that loses its processor while it holds the lock gets none back as long as
// the others spin for it.
// Here a waiter spins ~20 us, longer than a thread that runs usually holds the lock, and then sleeps 50 us at a time: that
// leaves a processor to the one that holds it.
//
// ps5-link.sh takes mspace.o out of the library and sends its sched_yield here (ps5_heap_yield); nothing else changes.
//   PS5_HEAP_LOCK=0          sched_yield, as before
//   PS5_TEST_HEAP_LOCK=<s>   test: the case above made on purpose for s seconds at the start; one line says how it went
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <x86intrin.h>

int sceKernelUsleep(unsigned int microseconds);
int scePthreadSetprio(void* thread, int prio);

// A waiter is known by its stack (no thread-locals here: the emulated ones allocate). Two that meet in one place only sleep sooner or later.
static struct { uint64_t last, since; uint32_t n; uint32_t pad; } s_wait[256];
static volatile int s_mode = 1;                        // 1 as above, 0 sched_yield (ps5_heap_lock_start)
static unsigned long long s_sleeps, s_longest;         // cycles, at most the longest wait that came to a sleep (two waiters in one place count as one)
#define CYCLES_US 1596u                                // the PS5's time-stamp counter

int ps5_heap_yield(void) {
    if (!s_mode) return sched_yield();
    const unsigned k = (uint32_t)((uintptr_t)__builtin_frame_address(0) >> 14) * 2654435761u >> 24;
    const uint64_t t = __rdtsc();
    uint32_t n = t - s_wait[k].last < 20u * CYCLES_US ? s_wait[k].n + 1u : 0u;
    if (!n) s_wait[k].since = t;
    if (n < 16u) for (int i = 0; i < 32; i++) _mm_pause();   // ~1.3 us
    else {
        sceKernelUsleep(50);
        __atomic_fetch_add(&s_sleeps, 1, __ATOMIC_RELAXED);
        const uint64_t w = __rdtsc() - s_wait[k].since;
        if (w > __atomic_load_n(&s_longest, __ATOMIC_RELAXED)) __atomic_store_n(&s_longest, w, __ATOMIC_RELAXED);
    }
    s_wait[k].n = n; s_wait[k].last = __rdtsc();
    return 0;
}

void ps5_heap_lock_counts(unsigned long long* sleeps, double* longest_ms) {
    *sleeps = __atomic_load_n(&s_sleeps, __ATOMIC_RELAXED);
    *longest_ms = (double)__atomic_load_n(&s_longest, __ATOMIC_RELAXED) / (CYCLES_US * 1000.0);
}

// ---- the test ----------------------------------------------------------------------------------------
static volatile int s_stop;
static struct { unsigned long long ops; uint64_t gap; char pad[48]; } s_t[33];
static void* test_thread(void* arg) {
    const int i = (int)(intptr_t)arg; void* p[16] = {0}; uint64_t last = __rdtsc(); unsigned r = 12345u + (unsigned)i;
    if (i == 32) scePthreadSetprio((void*)pthread_self(), 760);
    while (!s_stop) {
        r = r * 1103515245u + 12345u; const unsigned k = r >> 20 & 15u;
        free(p[k]); p[k] = malloc(64u + (r >> 8 & 0x3FFFu));
        const uint64_t t = __rdtsc(); if (t - last > s_t[i].gap) s_t[i].gap = t - last;
        last = t; s_t[i].ops++;
    }
    for (int k = 0; k < 16; k++) free(p[k]);
    return NULL;
}
// Once env.txt has been read.
void ps5_heap_lock_start(void) {
    const char* const m = getenv("PS5_HEAP_LOCK"); s_mode = !(m && m[0] == '0');
    const char* const e = getenv("PS5_TEST_HEAP_LOCK"); const int secs = e ? atoi(e) : 0;
    if (secs <= 0 || secs > 60) return;
    pthread_t th[33]; int made = 0;
    for (int i = 32; i >= 0; i--) if (pthread_create(&th[made], NULL, test_thread, (void*)(intptr_t)i) == 0) made++;
    for (int s = 0; s < secs * 10; s++) sceKernelUsleep(100000);
    s_stop = 1; for (int i = 0; i < made; i++) pthread_join(th[i], NULL);
    unsigned long long ops = 0; uint64_t gap = 0; for (int i = 0; i < 32; i++) { ops += s_t[i].ops; if (s_t[i].gap > gap) gap = s_t[i].gap; }
    unsigned long long sl; double lm; ps5_heap_lock_counts(&sl, &lm);
    printf("[heap-lock] test, PS5_HEAP_LOCK=%d, %d s: 32 threads %llu mallocs, longest gap %.1f ms; the one of low priority %llu, longest gap %.1f ms; "
           "%llu sleeps, longest wait %.1f ms\n", s_mode != 0, secs, ops, (double)gap / (CYCLES_US * 1000.0), s_t[32].ops, (double)s_t[32].gap / (CYCLES_US * 1000.0), sl, lm);
    fflush(stdout);
}
