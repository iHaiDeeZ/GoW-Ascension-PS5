// God of War: Ascension on the PS5: the part of ps4-kit's runtime that the game's shell
// (ascension/ps4/gowa_ps4.cpp, one shell for both consoles) and ps3kit's console backends call.
//
// The PS5 platform layer (mihawk-99/PS5_PayloadSDK platform/, linked by PS5_Vulkan's RADV title recipe)
// already does most of what ps4-kit's runtime is for on the PS4: malloc from direct memory (its arenas,
// libc's heap only past that), thread stacks of direct memory, the IEEE float state, the libc pieces the
// console lacks. This file adds what is left:
//   - the ps4_kit_* calls the shell makes: thread names and priorities, the CPU clock, the heap's report;
//     the PS4-only parts (lazy stacks, the starvation guard, the kernel's thread view, the hot-spot
//     profiler) answer that they are not here
//   - host thread stacks: ps3recomp asks 256 MiB for every guest thread (16 MiB for SPU threads), which the
//     PS5 would map whole from the title's ~400 MiB of flexible memory (the platform leaves stacks of 2 MiB
//     and more as asked). pthread_attr_setstacksize (--wrap) makes such a request just under 2 MiB, so the
//     platform gives the thread its 2 MiB stack of direct memory with a guard page. On the PS4 no game
//     thread ever went past 1 MiB (v00.14-v00.21: 0 growth faults of the lazily backed stacks).
//   - the data folder: the app's PS4_DIAG_DATA_DIR (/data/GOWA) when the title can write there, else
//     /app0/<its name> (the title's own folder, /data/homebrew/<title id> on the console)
//   - the boot trace: <data>/boot-trace.log, every line in the kernel log as well (klogsrv)
//   - a crash log: <data>/crash.log with the signal, the registers and the code addresses on the stack
//   - a register of the app's threads (ps5.cmake renames pthread_create in the game's and ps3kit's sources to
//     ps5_kit_pthread_create) and a stack sample of each on request: the lab's "threads", the watchdog's hang.log
//     (the PS5 refuses a title the kernel's thread records: kern.proc.all answers ENOENT)
#undef pthread_create   // this file calls the real one (the platform layer's wrap)
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <semaphore.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/ucontext.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <fnmatch.h>
#include <dirent.h>

#include <ps5platform/heap.h>
#include <ps5platform/klog.h>

#include "ps4_kit.h"
#include "ps4_kit_diag.h"

int scePthreadRename(void* thread, const char* name);
int pthread_getthreadid_np(void);
extern const char __eh_frame_hdr_start[] __attribute__((weak));   // PS5_Vulkan's ps5-pie-unwind.ld: right after .text
void* scePthreadSelf(void);
int scePthreadSetprio(void* thread, int prio);
int scePthreadGetprio(void* thread, int* prio);
int scePthreadSetaffinity(void* thread, uint64_t mask);
int scePthreadGetaffinity(void* thread, uint64_t* mask);
uint64_t sceKernelGetTscFrequency(void);

// --- The data folder ---------------------------------------------------------------------------

extern const char ps4_diag_config_data_dir[] __attribute__((weak));   // PS4_DIAG_DATA_DIR in the app

static char s_data_dir[160];
static pthread_once_t s_data_once = PTHREAD_ONCE_INIT;

static int dir_writable(const char* dir) {
    char probe[200];
    mkdir(dir, 0777);
    snprintf(probe, sizeof probe, "%s/.write-probe", dir);
    const int fd = open(probe, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return 0;
    close(fd);
    unlink(probe);
    return 1;
}

static void pick_data_dir(void) {
    const char* want = &ps4_diag_config_data_dir && ps4_diag_config_data_dir[0] ? ps4_diag_config_data_dir : "/data/ps4-kit";
    if (dir_writable(want)) {
        snprintf(s_data_dir, sizeof s_data_dir, "%s", want);
        return;
    }
    const char* name = strrchr(want, '/');
    snprintf(s_data_dir, sizeof s_data_dir, "/app0/%s", name && name[1] ? name + 1 : "data");
    if (!dir_writable(s_data_dir)) snprintf(s_data_dir, sizeof s_data_dir, "/app0");
}

const char* ps5_kit_data_dir(void) {
    pthread_once(&s_data_once, pick_data_dir);
    return s_data_dir;
}

// --- The boot trace ------------------------------------------------------------------------------

static unsigned long long s_t0_us;
static int s_trace_on = 1;

static unsigned long long mono_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000u;
}

void ps4_diag_set_boot_trace(int on) { s_trace_on = on; }
int ps4_diag_boot_trace_enabled(void) { return s_trace_on; }

void ps4_boot_trace(const char* stage) {
    if (!s_trace_on || !stage) return;
    char line[2100];
    const unsigned long long t = s_t0_us ? mono_us() - s_t0_us : 0;
    int n = snprintf(line, sizeof line, "[gowa %llu.%03llu] %s\n", t / 1000000ull, t / 1000ull % 1000ull, stage);
    if (n <= 0) return;
    if (n >= (int)sizeof line) n = (int)sizeof line - 1;
    sceKernelDebugOutText(0, line);   // the kernel log: klogsrv on the PC sees it even when no file can be written
    char path[200];
    snprintf(path, sizeof path, "%s/boot-trace.log", ps5_kit_data_dir());
    const int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        (void)!write(fd, line, (size_t)n);
        close(fd);
    }
}

void ps4_boot_tracef(const char* fmt, ...) {
    char text[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    ps4_boot_trace(text);
}

void ps4_trace_callers(const char* what) { (void)what; }

// --- Threads -------------------------------------------------------------------------------------

// The register: one slot per thread made through ps5_kit_pthread_create (alive 2 while it starts, 1 running, 0
// free), its name, and the last stack sample (sample_thread_signal, filled in on the thread itself).
#define KIT_MAX_THREADS 512
#define KIT_CODE_ADDRS 20
struct kit_thread {
    void* (*start)(void*);
    void* arg;
    pthread_t self;
    int tid;
    int alive;
    char name[32];
    volatile int sampled;
    uint64_t rip, rsp;
    uint64_t code[KIT_CODE_ADDRS];
    int ncode;
    void* altstack;
};
static struct kit_thread s_threads[KIT_MAX_THREADS];
static _Thread_local struct kit_thread* t_self;
static pthread_key_t s_thread_key;
static pthread_once_t s_thread_key_once = PTHREAD_ONCE_INIT;
static void dump_threads(int fd, const char* title);

static void kit_thread_gone(void* raw) {   // a pthread key's destructor: the thread is ending (returned or exited)
    struct kit_thread* t = (struct kit_thread*)raw;
    if (!t) return;
    void* stack = t->altstack;
    t->altstack = NULL;
    if (stack) {
        stack_t off;
        memset(&off, 0, sizeof off);
        off.ss_flags = SS_DISABLE;
        sigaltstack(&off, NULL);
        free(stack);
    }
    __atomic_store_n(&t->alive, 0, __ATOMIC_RELEASE);
}
static volatile int s_thread_key_made;
static void make_thread_key(void) {
    if (pthread_key_create(&s_thread_key, kit_thread_gone) == 0) __atomic_store_n(&s_thread_key_made, 1, __ATOMIC_RELEASE);
}
// v00.72 (ps5_emutls.c): on a kit thread whose emulated thread-locals were lost, is the kit's own key value gone too?
// (Every pthread key of the thread losing its value at once, or emutls's alone.) No thread-local here.
int ps5_kit_thread_key_lost(void) {
    return __atomic_load_n(&s_thread_key_made, __ATOMIC_ACQUIRE) && pthread_getspecific(s_thread_key) == NULL;
}
// ps5_emutls.c: this thread registered for its thread-locals (begin, before the first) and out again (end).
void ps5_emutls_thread_begin(void);
void ps5_emutls_thread_end(void);
void ps5_emutls_fast(int live, long out[3]);
// v00.72 (KIT_THREAD_END, default on; =0: off): what kit_thread_gone does at the thread's end -- the register slot
// freed, the signal stack -- done right after the start routine returns, instead of only from the key's destructor.
// v00.69-v00.71 left 446 slots of dead threads marked alive ("no answer (3)" in every thread dump): their key
// destructor never ran, and with 512 slots the register would soon have been full.
static int s_thread_end = -1;

static uint64_t s_all_cores;   // the title's processors (the main thread's set at startup, before any placement)
static uint64_t pin_rest_cores(void);   // the "*" placement rule (below): where unplaced threads run
static int pin_sweep(void);
static unsigned long long s_sweep_runs, s_sweep_moved;
// v00.71 (KIT_TLS_FRESH, default on; =0: off): with emulated thread-locals (GOWA_PS5_EMUTLS builds) a thread's
// thread-locals are an array behind one pthread key, made at the thread's first access. A thread starting here has
// touched none yet, so a value under that key now is not its own: a recycled thread's leftover, whose objects may
// already be freed and handed out again (the spear freeze, v00.69/70: SPURS task threads found every thread-local
// fresh in the middle of a run). Drop it before the first access. The key is found by the creator (kit_emutls_key).
_Bool ps5_heap_owns(const void* pointer);   // the SDK title heap (ps5platform/heap.h)
static int s_emutls_key = -2;   // -2: not looked for, -1: none (native thread-locals) or not found
static int s_tls_fresh = -1;
static volatile long s_tls_dropped;
static int kit_emutls_key(void) {
    int k = __atomic_load_n(&s_emutls_key, __ATOMIC_ACQUIRE);
    if (k != -2) return k;
    struct kit_thread* volatile* const self = &t_self;   // the creator's own emutls array now holds this object
    const uintptr_t want = (uintptr_t)(const void*)self;
    int found = -1;
    for (int i = 0; i < 1024 && found < 0; i++) {
        const uintptr_t* a = (const uintptr_t*)pthread_getspecific((pthread_key_t)i);
        if (!a || ((uintptr_t)a & 7u)) continue;
        if (!ps5_heap_owns(a)) continue;   // emutls's arrays come from the title heap (malloc's wrap)
        const uintptr_t n = a[1];          // skip_destructor_rounds, size, data[size]
        if (!n || n > 1024) continue;
        for (uintptr_t j = 0; j < n; j++)
            if (a[2 + j] == want) { found = i; break; }
    }
    __atomic_store_n(&s_emutls_key, found, __ATOMIC_RELEASE);
    return found;
}
static void kit_tls_fresh(void) {
    if (s_tls_fresh < 0) { const char* e = getenv("KIT_TLS_FRESH"); s_tls_fresh = !(e && e[0] == '0'); }
    const int k = __atomic_load_n(&s_emutls_key, __ATOMIC_ACQUIRE);
    if (!s_tls_fresh || k < 0) return;
    void* const left = pthread_getspecific((pthread_key_t)k);
    if (!left) return;
    pthread_setspecific((pthread_key_t)k, NULL);
    const long n = __atomic_add_fetch(&s_tls_dropped, 1, __ATOMIC_RELAXED);
    if (n <= 8 || !(n & (n - 1)))
        ps4_boot_tracef("thread %d began with another thread's emulated thread-locals (array %p): dropped (#%ld, "
                        "KIT_TLS_FRESH)", pthread_getthreadid_np(), left, n);
}
static void* kit_thread_entry(void* raw) {
    ps5_emutls_thread_begin();   // v00.72: registered for its thread-locals before its first one (ps5_emutls.c)
    kit_tls_fresh();   // v00.71: before this thread's first thread-local
    struct kit_thread* t = (struct kit_thread*)raw;
    t->self = pthread_self();
    // A new thread inherits its creator's CPU set. v00.15 pinned the PPU main thread (the game's thread maker) to
    // core 0 at boot: every thread it made after that (fios, SPU tasks, the audio mixer, sys_timer, the PSO
    // workers...) was squeezed onto those two processors beside it and the RSX walker, and the game froze for
    // 13-15 s at a time (the watchdog's dump: all of them "no answer"). Each thread starts on all of the title's
    // processors; a placement rule moves it when it takes its name.
    // v00.40: with a "*" rule, on that rule's processors instead (the ones no placed thread owns).
    const uint64_t start_cores = pin_rest_cores();
    if (start_cores) scePthreadSetaffinity(scePthreadSelf(), start_cores);
    t->tid = pthread_getthreadid_np();
    t_self = t;
    pthread_setspecific(s_thread_key, t);
    {   // v01.00 (GOWA_EMUTLS_FAST): said once, by a thread that has thread-locals now (t_self)
        static volatile int s_said;
        if (!__atomic_exchange_n(&s_said, 1, __ATOMIC_RELAXED)) {
            long f[3] = {0, 0, 0};
            ps5_emutls_fast(-1, f);
            if (f[0] >= 0) ps4_boot_tracef("thread-locals: by the thread pointer (word %ld of the control block)", f[0] / 8);
            else ps4_boot_trace("thread-locals: by pthread_getspecific (GOWA_EMUTLS_FAST=0, or no thread pointer found)");
        }
    }
    // a signal stack of its own: a crash report even when the thread ran out of stack
    t->altstack = malloc(64 * 1024);
    if (t->altstack) {
        stack_t ss;
        memset(&ss, 0, sizeof ss);
        ss.ss_sp = t->altstack;
        ss.ss_size = 64 * 1024;
        sigaltstack(&ss, NULL);
    }
    __atomic_store_n(&t->alive, 1, __ATOMIC_RELEASE);
    void* const result = t->start(t->arg);
    ps5_emutls_thread_end();   // v00.72: its thread id out of the thread-local table (ids are reused)
    if (s_thread_end < 0) { const char* e = getenv("KIT_THREAD_END"); s_thread_end = !(e && e[0] == '0'); }
    if (s_thread_end) {   // v00.72: the slot and the signal stack now, and the key's destructor has nothing left to do
        pthread_setspecific(s_thread_key, NULL);
        kit_thread_gone(t);
    }
    return result;
}

int ps5_kit_pthread_create(pthread_t* out, const pthread_attr_t* attr, void* (*start)(void*), void* arg) {
    pthread_once(&s_thread_key_once, make_thread_key);
    (void)kit_emutls_key();   // v00.71 (KIT_TLS_FRESH): found once, on a creator, before any kit thread needs it
    struct kit_thread* t = NULL;
    for (int i = 0; i < KIT_MAX_THREADS && !t; i++) {
        int expected = 0;
        if (__atomic_compare_exchange_n(&s_threads[i].alive, &expected, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            t = &s_threads[i];
    }
    if (!t) return pthread_create(out, attr, start, arg);
    t->start = start;
    t->arg = arg;
    t->name[0] = 0;
    t->tid = 0;
    t->ncode = 0;
    // v00.43: a new thread is born with its creator's CPU set and only takes the wide one in kit_thread_entry, once
    // it runs. With P1 main pinned alone to logical 0 (v00.40), a thread it made could not start while P1 main
    // busy-waited for it there (same priority, FIFO): about one boot in three hung with the save-data threads
    // created but never started. So the creator widens its own set for the create (the child inherits the wide
    // set) and takes its own back right after.
    uint64_t own = 0;
    const uint64_t wide = pin_rest_cores();
    const int widen = wide && scePthreadGetaffinity(scePthreadSelf(), &own) == 0 && own && (own & wide) != wide;
    if (widen) scePthreadSetaffinity(scePthreadSelf(), own | wide);
    const int r = pthread_create(out, attr, kit_thread_entry, t);
    if (widen) scePthreadSetaffinity(scePthreadSelf(), own);
    if (r) __atomic_store_n(&t->alive, 0, __ATOMIC_RELEASE);
    return r;
}

// --- Placement (v00.10): PS5_PIN in env.txt and the lab's "pin" ----------------------------------------
// The title has 13 logical processors (mask 0x1fff: cores 0-5 with both SMT threads, core 6 with one), and
// nothing placed the threads up to v00.09. Rules "name prefix=mask[;...]" (mask in hex): a thread whose name
// starts with a rule's prefix goes to those processors when it takes the name; the lab's "pin" sets a rule
// and moves the threads that already have the name. The first rule that matches wins.
static char s_pin_rules[600];
static int s_pin_read;
static pthread_mutex_t s_pin_lock = PTHREAD_MUTEX_INITIALIZER;
// v00.14's default (PS5_PIN unset; PS5_PIN=none: nothing placed): each SPU worker on a core of its own (logical
// processors 2, 4, ..., 12: the system had put some on one core's two threads), the PPU main thread and the RSX
// walker on core 0. Live on the PS5 in a heavy scene (2300 draws a frame): 11.8 -> 13.2 fps, SPURS runs
// 22k -> 30k/s, a run 252 -> 182 us; SPU workers on any even processor 12.8-13.0, PPU and walker each alone on
// one thread of core 0 13.2.
// v00.16: only the SPU workers. v00.14/v00.15 also put the PPU main thread and the RSX walker on core 0 (0x3), and
// everything the main thread created inherited that (see kit_thread_entry): freezes of 13-15 s. Live on v00.15
// with them free again: 25.8 fps in a 940-draw scene.
// v00.40: the PPU main thread alone on logical processor 0 and the RSX walker on 3 again, now safely. In the 1,200-draw
// corridor the frame is a latency chain through the PPU main thread (96% busy, it builds the frame and submits the
// SPU jobs); the lab's "pin 1 P1 main" + "pin 8 rsx walker" on v00.39: 26.0 -> 27.3 fps, the walker's waits for SPU
// segments 2.79 -> 2.45 s of 5, SPU 66 -> 70%. What froze v00.14/v00.15 was inheritance, and three things now keep
// the reserved processors to their owners:
//   - the rule "*=mask": every thread no rule names runs there. kit_thread_entry starts each new thread on it (not
//     on its creator's set), and a thread that takes a name without a rule goes there;
//   - threads the kit did not make (the system libraries', vkd3d's and RADV's own) inherit their creator's set
//     whatever kit_thread_entry does: pin_sweep (from the log writer: every second for the first two minutes, then
//     every two) takes every thread of the process that no rule names off the processors the "*" set leaves out
//     (onto the rest of its own set, or the "*" set when nothing is left) (PS5_PIN_SWEEP=0: no sweep);
//   - the main thread is named "P1 main (PPU)" only once the game's entry runs (host_pin_thread), long after the
//     kit's threads started, and its rule is applied on itself at that moment.
// The "*" set leaves out logical 0 and 1 (all of core 0: the PPU main thread is the critical path, an SMT sibling
// that works costs it 10-30%) and 3 (the walker; 2 is SPU worker 0, which runs beside it as measured). The SPU
// workers keep their processors 2, 4, ..., 12; other threads may still run there (the SPU workers idle ~30%).
// PS5_PIN=v16 gives back v00.16-v00.39's rules (SPU workers only); PS5_PIN=none places nothing.
// v00.79: the walker gets core 1 to itself (SPU worker 0 moves from logical 2 to 5, beside SPU worker 1; the "*" set
// leaves out 2 as well), and the split renderer's recorder ("rsx record", LD_SPLIT: 14% busy, it spins between
// batches) runs beside SPU workers 2-4 (7, 9, 11), never beside the main thread or the walker. Live on v00.78 in the
// user's fight (3,386 draws a frame, the walker the limit): 30.0 / 30.3 fps (v00.40-v00.78 rules) -> 34.0-34.5 with
// the walker's core free (whether SPU worker 0 went beside the main thread or SPU worker 1, the recorder anywhere
// else); the recorder alone beside the main thread: 31.1. PS5_PIN=v40 gives back the v00.40-v00.78 rules.
// v00.81: SPU worker 0 beside the main thread (logical 1) instead of beside SPU worker 1 (v00.79/80's 5): with the
// walker's core free the SPU workers became the limit (95%) at the user's fight-area save; draws a second over two
// boots each 96.1k (v00.80) -> 101.1k, 102.6k with the lazy recorder (LD_SPLIT_LAZY_KB=32). The quick menu's picture
// worker ("menu picture", busy only while a picture is made) runs beside the walker, not behind an SPU worker
// (v00.80 at 4K: 65-75 ms a picture there). PS5_PIN=v79 gives back the v00.79/80 rules.
// v00.99: the recorder beside the walker (logical 2), no longer beside SPU workers 2-4: in heavy scenes the SPU workers set
// the frame now and the walker has time to spare. Live at the third area's spot, eight windows there and back: 41.0 ->
// 41.9 fps, better in all four pairs. Never an SPU worker on the recorder's own processor: with equal FIFO priorities
// one of the two does not run at all (the game stood still until the worker was moved away). SPU workers 0 and 4 change
// places: 4 beside the main thread (any one: ZP_MUX=1 lets every worker run every SPU); gowa_ps4.cpp's place_governor moves it to
// logical 11 where the main thread is the limit. PS5_PIN=v98 gives back the old rules, and stops the governor.
// v01.05: the recorder stays beside the walker and also converts the vertices the walker hands it (LD_VTX_HELP): the two
// share the data in their core's caches. A thread of its own for that, with the recorder at 0xaa0: no better in chapter 18, 0.2 ms worse elsewhere.
static const char s_pin_default[] = "P1 main=1;rsx walker=8;"
                                    "SPU worker 0=400;SPU worker 1=10;SPU worker 2=40;SPU worker 3=100;"
                                    "SPU worker 4=2;SPU worker 5=1000;rsx record=4;menu picture=280;*=1ff0";
static const char s_pin_v98[] = "P1 main=1;rsx walker=8;"
                                "SPU worker 0=2;SPU worker 1=10;SPU worker 2=40;SPU worker 3=100;"
                                "SPU worker 4=400;SPU worker 5=1000;rsx record=a80;menu picture=4;*=1ff0";
static const char s_pin_v79[] = "P1 main=1;rsx walker=8;"
                                "SPU worker 0=20;SPU worker 1=10;SPU worker 2=40;SPU worker 3=100;"
                                "SPU worker 4=400;SPU worker 5=1000;rsx record=a80;*=1ff0";
static const char s_pin_v40[] = "P1 main=1;rsx walker=8;"
                                "SPU worker 0=4;SPU worker 1=10;SPU worker 2=40;SPU worker 3=100;"
                                "SPU worker 4=400;SPU worker 5=1000;*=1ff4";
static const char s_pin_v16[] = "SPU worker 0=4;SPU worker 1=10;SPU worker 2=40;SPU worker 3=100;"
                                "SPU worker 4=400;SPU worker 5=1000";
// The rules' first match for a name (a rule matches the names that start with its prefix; "*" names no thread).
// PIN-PURE-BEGIN (tests/pin_rules_test.c compiles this part on the PC)
static int pin_rules_lookup(const char* rules, const char* name, uint64_t* mask) {
    for (const char* r = rules; *r;) {
        const char* end = strchr(r, ';');
        const size_t len = end ? (size_t)(end - r) : strlen(r);
        const char* eq = (const char*)memchr(r, '=', len);
        if (eq && eq > r && strncmp(name, r, (size_t)(eq - r)) == 0) {
            const uint64_t m = strtoull(eq + 1, NULL, 16);
            if (m) {
                *mask = m;
                return 1;
            }
        }
        r += len + (end ? 1 : 0);
    }
    return 0;
}
// Where a thread no rule names runs: the "*" rule within the title's processors; without one (or with nothing
// left of it), all of them. 0: leave the thread as it is.
static uint64_t pin_rest_of(const char* rules, uint64_t all) {
    uint64_t m = 0;
    if (!all) return 0;
    if (pin_rules_lookup(rules, "*", &m) && (m & all)) return m & all;
    return all;
}
// PIN-PURE-END
static int pin_rule_mask(const char* name, uint64_t* mask) {
    if (!__atomic_load_n(&s_pin_read, __ATOMIC_ACQUIRE)) {
        pthread_mutex_lock(&s_pin_lock);
        if (!s_pin_read) {
            const char* e = getenv("PS5_PIN");
            if (!e) e = s_pin_default;
            else if (!strcmp(e, "none")) e = "";
            else if (!strcmp(e, "v16")) e = s_pin_v16;
            else if (!strcmp(e, "v40")) e = s_pin_v40;
            else if (!strcmp(e, "v79")) e = s_pin_v79;
            else if (!strcmp(e, "v98")) e = s_pin_v98;
            snprintf(s_pin_rules, sizeof s_pin_rules, "%s", e);
            __atomic_store_n(&s_pin_read, 1, __ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&s_pin_lock);
    }
    pthread_mutex_lock(&s_pin_lock);
    const int found = pin_rules_lookup(s_pin_rules, name, mask);
    pthread_mutex_unlock(&s_pin_lock);
    return found;
}

static uint64_t pin_rest_cores(void) {
    uint64_t unused;
    pin_rule_mask("", &unused);   // the rules read
    pthread_mutex_lock(&s_pin_lock);
    const uint64_t m = pin_rest_of(s_pin_rules, s_all_cores);
    pthread_mutex_unlock(&s_pin_lock);
    return m;
}

void ps4_kit_name_thread(const char* name) {
    if (!name) return;
    scePthreadRename(scePthreadSelf(), name);
    if (t_self) snprintf(t_self->name, sizeof t_self->name, "%s", name);
    uint64_t mask;
    if (pin_rule_mask(name, &mask)) scePthreadSetaffinity(scePthreadSelf(), mask);
    // v00.40: with a "*" rule, a name no rule matches (a thread renamed away from a placed name, one a pinned thread
    // made outside the kit) goes where unplaced threads run
    else if (pin_rule_mask("*", &mask) && (mask = pin_rest_cores()) != 0) scePthreadSetaffinity(scePthreadSelf(), mask);
}

// env.txt is read after the kit's own threads start: rules are taken again for the threads named after it.
void ps5_kit_pin_reload(void) {
    pthread_mutex_lock(&s_pin_lock);
    __atomic_store_n(&s_pin_read, 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&s_pin_lock);
}

// --- The CPU mode (v00.14): the lab's "cpumode" ---------------------------------------------------------
// The shell logs "ExpandCpuSetMode : disable" at every launch and the title gets 13 logical processors (0x1fff).
// libkernel has the PS4's CPU-mode calls (there, the 7th core for games); what the PS5's modes are is not known:
// the lab reads them, sets one when asked, and shows what the process may use afterwards.
int sceKernelGetCpumode(void);
int sceKernelGetCpumodeGame(void);
int sceKernelSetCpumodeGame(int mode);
int cpuset_getaffinity(int level, int which, int64_t id, size_t size, void* mask);
void ps5_kit_cpumode(const char* arg, char* out, size_t size) {
    size_t n = 0;
    if (arg && *arg) {
        const int want = atoi(arg);
        const int r = sceKernelSetCpumodeGame(want);
        n += (size_t)snprintf(out + n, size - n, "sceKernelSetCpumodeGame(%d) = 0x%x\n", want, (unsigned)r);
    }
    const int mode = sceKernelGetCpumode(), game = sceKernelGetCpumodeGame();
    uint64_t proc[2] = {0, 0}, self = 0;
    const int pr = cpuset_getaffinity(3 /* CPU_LEVEL_WHICH */, 2 /* CPU_WHICH_PID */, -1, sizeof proc, proc);
    scePthreadGetaffinity(scePthreadSelf(), &self);
    n += (size_t)snprintf(out + n, n < size ? size - n : 0,
                          "cpumode %d (0x%x), game cpumode %d (0x%x); the process's processors 0x%llx (%d), this "
                          "thread's 0x%llx\n", mode, (unsigned)mode, game, (unsigned)game, (unsigned long long)proc[0],
                          pr, (unsigned long long)self);
}

// v00.95: the named threads moved now, no rule kept (gowa_ps4.cpp's placement governor: a rule each time would fill the
// rules' buffer).
int ps5_kit_place(const char* prefix, uint64_t mask) {
    int moved = 0;
    for (int i = 0; i < KIT_MAX_THREADS; i++) {
        struct kit_thread* t = &s_threads[i];
        if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1 || strncmp(t->name, prefix, strlen(prefix))) continue;
        if (scePthreadSetaffinity((void*)t->self, mask) == 0) moved++;
    }
    return moved;
}

// The lab's "pin": with a prefix and a mask, a rule (in front of the others) and the named threads moved now;
// either way, every registered thread's processors.
void ps5_kit_pin(const char* prefix, uint64_t mask, char* out, size_t size) {
    size_t n = 0;
    if (prefix && *prefix && mask) {
        pin_rule_mask("", &mask);   // read PS5_PIN first
        pthread_mutex_lock(&s_pin_lock);
        char rest[sizeof s_pin_rules];
        snprintf(rest, sizeof rest, "%s", s_pin_rules);
        snprintf(s_pin_rules, sizeof s_pin_rules, "%s=%llx%s%s", prefix, (unsigned long long)mask, rest[0] ? ";" : "",
                 rest);
        pthread_mutex_unlock(&s_pin_lock);
        int moved = 0;
        for (int i = 0; i < KIT_MAX_THREADS; i++) {
            struct kit_thread* t = &s_threads[i];
            if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1 || strncmp(t->name, prefix, strlen(prefix))) continue;
            if (scePthreadSetaffinity((void*)t->self, mask) == 0) moved++;
        }
        if (!strcmp(prefix, "*")) {   // v00.40: "*" places every thread no rule names
            const int swept = pin_sweep();
            if (swept > 0) moved += swept;
        }
        n += (size_t)snprintf(out + n, size - n, "pin: %s -> 0x%llx, %d thread(s) moved\n", prefix,
                              (unsigned long long)mask, moved);
    }
    pthread_mutex_lock(&s_pin_lock);
    n += (size_t)snprintf(out + n, n < size ? size - n : 0, "rules: %s\n", s_pin_rules[0] ? s_pin_rules : "(none)");
    pthread_mutex_unlock(&s_pin_lock);
    n += (size_t)snprintf(out + n, n < size ? size - n : 0,
                          "unplaced threads on 0x%llx; sweeps %llu (PS5_PIN_SWEEP), %llu thread(s) moved by them\n",
                          (unsigned long long)pin_rest_cores(), s_sweep_runs, s_sweep_moved);
    for (int i = 0; i < KIT_MAX_THREADS && n + 80 < size; i++) {
        struct kit_thread* t = &s_threads[i];
        if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1 || !t->name[0]) continue;
        uint64_t m = 0;
        int prio = -1, policy = -1;
        struct sched_param sp;
        scePthreadGetaffinity((void*)t->self, &m);
        scePthreadGetprio((void*)t->self, &prio);
        if (pthread_getschedparam(t->self, &policy, &sp) != 0) policy = -1;
        n += (size_t)snprintf(out + n, size - n, "  %6d %-28s 0x%llx prio %d %s\n", t->tid, t->name,
                              (unsigned long long)m, prio, policy == SCHED_FIFO ? "fifo" : policy == SCHED_RR ? "rr" :
                              policy == SCHED_OTHER ? "other" : "?");
    }
}

void ps4_kit_set_thread_priority(int priority) { scePthreadSetprio(scePthreadSelf(), priority); }

int ps4_kit_thread_priority(void) {
    int p = -1;
    return scePthreadGetprio(scePthreadSelf(), &p) == 0 ? p : -1;
}

// New threads take their creator's priority and cores here as on the PS4, and the platform layer owns
// pthread_create: these set the calling thread's (the shell calls them on the main thread, before it starts
// any other).
int ps4_new_thread_priority;
uint64_t ps4_new_thread_cores;

void ps4_kit_set_new_thread_priority(int priority) {
    ps4_new_thread_priority = priority;
    if (priority >= 256 && priority <= 767) scePthreadSetprio(scePthreadSelf(), priority);
}

void ps4_kit_set_new_thread_cores(uint64_t mask) {
    ps4_new_thread_cores = mask;
    if (mask) scePthreadSetaffinity(scePthreadSelf(), mask);
}

void ps4_boost_thread(void) { ps4_kit_set_thread_priority(650); }
void ps4_kit_set_boost_priority(int priority) { (void)priority; }

// Stacks: see the top of the file. Anything above 2 MiB becomes just under it (a page less).
#define PS5_KIT_STACK_CAP (((size_t)2 << 20) - 0x4000)
static unsigned s_stacks_capped;
int __real_pthread_attr_setstacksize(pthread_attr_t* attr, size_t size);
int __wrap_pthread_attr_setstacksize(pthread_attr_t* attr, size_t size) {
    if (size > ((size_t)2 << 20)) {
        size = PS5_KIT_STACK_CAP;
        __atomic_add_fetch(&s_stacks_capped, 1, __ATOMIC_RELAXED);
    }
    return __real_pthread_attr_setstacksize(attr, size);
}

void ps4_kit_set_min_thread_stack(size_t bytes) { (void)bytes; }
void ps4_kit_set_default_thread_stack(size_t bytes) { (void)bytes; }
void ps4_kit_set_thread_stacks_from_heap(int on) { (void)on; }
void ps4_kit_set_lazy_thread_stacks(size_t from, size_t initial) { (void)from; (void)initial; }
void ps4_kit_lazy_stack_stats(ps4_kit_lazy_stack_stats_t* out) {
    memset(out, 0, sizeof *out);
    out->stacks = __atomic_load_n(&s_stacks_capped, __ATOMIC_RELAXED);   // the big requests made 2 MiB
}

// --- The CPU clock -------------------------------------------------------------------------------

unsigned ps4_kit_cpu_mhz(void) {
    // The PS5's TSC runs at a fixed rate (the cores' clock varies with load); its frequency is what there is.
    const uint64_t hz = sceKernelGetTscFrequency();
    return (unsigned)(hz / 1000000u);
}

// --- The heap (the platform's) -------------------------------------------------------------------

// The SDK PS5_Vulkan installs may be older than the platform's sources (no trim, no in-use count there):
// PS5_HEAP_TRIM marks the newer heap.h.
void ps4_heap_trim(void) {
#if defined(PS5_HEAP_TRIM)
    ps5_heap_trim();
#endif
}

void ps5_heap_lock_counts(unsigned long long* sleeps, double* longest_ms);   // ps5_heaplock.c
void ps4rt_heap_report(char* out, size_t size) {
    struct ps5_heap_stats s;
    ps5_heap_stats(&s);
#if defined(PS5_HEAP_TRIM)
    snprintf(out, size, "heap %zu MiB in use, %zu MiB mapped (peak %zu, %u segments, %u arenas, %llu to libc)",
             s.in_use_bytes >> 20, s.mapped_bytes >> 20, s.peak_bytes >> 20, s.segments, s.arenas,
             s.libc_fallbacks);
#else
    snprintf(out, size, "heap %zu MiB mapped (peak %zu, %u segments, %u arenas, %llu to libc)",
             s.mapped_bytes >> 20, s.peak_bytes >> 20, s.segments, s.arenas, s.libc_fallbacks);
#endif
    unsigned long long sleeps; double longest; ps5_heap_lock_counts(&sleeps, &longest);
    const size_t n = strlen(out);
    if (sleeps && n < size) snprintf(out + n, size - n, ", its lock slept for %llu times, longest wait %.1f ms", sleeps, longest);
}

// --- What the PS4 has and the PS5 build does not -------------------------------------------------

void ps4_kit_set_windows_paths(const char* root) { (void)root; }   // ps3kit's win32 shim reads '\' as '/'
// --- The hot-spot profiler (the PS5's: ITIMER_PROF) ------------------------------------------------
//
// Off unless asked (the lab's "profile on", GOWA_PROFILER=1). setitimer(ITIMER_PROF) sends SIGPROF every 10 ms of
// the process's CPU time to the thread that used it; the handler keeps its code address and thread id in a ring.
// Every 10 s <data>/profile.log gets the busiest threads and code addresses (64-byte buckets) with the image's
// eh_frame_hdr address: scripts/ps5/symbolize-profile.py names them with the linked ELF.
#define PROF_SLOTS 32768u
static uint64_t s_prof_rip[PROF_SLOTS];
static uint64_t s_prof_caller[PROF_SLOTS];   // a sample in the system's code: the first return address into the image
static uint64_t s_prof_caller2[PROF_SLOTS];  // ... and the next one (v00.14: the first alone named stale frames)
static uint32_t s_prof_tid[PROF_SLOTS];
static unsigned s_prof_head;
static int s_prof_on;
static pthread_t s_prof_thread;
static int s_prof_thread_started;

// Job tags (v00.26): a thread that runs SPU code binds two ints of its SPU context (the resident overlay: the job
// module, 200 + its index among the sorted jobmod names; and the image id). Each of its samples keeps their values,
// read when the sample is taken, so a report can charge the runtime's own time (DMA, dispatch, waits) to the job
// that was running. Nothing per sample while no thread is bound.
#define PROF_TAG_THREADS 64
static struct { uint32_t tid; const volatile int* volatile ovl; const volatile int* volatile img; }
    s_prof_bind[PROF_TAG_THREADS];
static unsigned s_prof_bind_n;
static pthread_mutex_t s_prof_bind_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t s_prof_tag[PROF_SLOTS];
#define PROF_TAG_NONE 0xFFFFFFFFu

// spu_run_with_halt (spu_channels.c) binds its context for the run and puts the previous binding (an outer run's
// context on the same thread, or none) back at its end, so no binding outlives the context. Returns 1 when it
// changed this thread's binding (the caller then restores *prev_*), 0 when it did nothing: a thread with no entry
// while the profiler is off. A thread's own entry is written only by that thread; the mutex guards adding one.
int ps5_prof_tag_bind(const volatile int* ovl, const volatile int* img, const volatile int** prev_ovl,
                      const volatile int** prev_img) {
    const uint32_t tid = (uint32_t)pthread_getthreadid_np();
    const unsigned n = __atomic_load_n(&s_prof_bind_n, __ATOMIC_ACQUIRE);
    for (unsigned k = 0; k < n; k++)
        if (s_prof_bind[k].tid == tid) {
            if (prev_ovl) *prev_ovl = s_prof_bind[k].ovl;
            if (prev_img) *prev_img = s_prof_bind[k].img;
            // (two pointer stores: a sample between them pairs one context's overlay with the other's image)
            s_prof_bind[k].ovl = ovl;
            s_prof_bind[k].img = img;
            return 1;
        }
    if (!ovl || !__atomic_load_n(&s_prof_on, __ATOMIC_RELAXED)) return 0;
    if (prev_ovl) *prev_ovl = NULL;
    if (prev_img) *prev_img = NULL;
    int added = 0;
    pthread_mutex_lock(&s_prof_bind_mu);
    const unsigned m = s_prof_bind_n;
    if (m < PROF_TAG_THREADS) {
        s_prof_bind[m].tid = tid;
        s_prof_bind[m].ovl = ovl;
        s_prof_bind[m].img = img;
        __atomic_store_n(&s_prof_bind_n, m + 1, __ATOMIC_RELEASE);
        added = 1;
    }
    pthread_mutex_unlock(&s_prof_bind_mu);
    return added;
}

// The system's modules (libkernel at 0x8_0000_0000, libc and the rest above it); the image's text runs from the
// title's base (0x400000 on the PS5) to where its eh_frame_hdr begins. (v00.12's bound, eh_frame_hdr - 256 MiB,
// went below zero for an image under 256 MiB: no caller was ever found.)
#define PROF_SYS_LO 0x800000000ull
#define PROF_SYS_HI 0x1000000000ull
static inline int prof_in_image(uint64_t v) {
    const uint64_t hi = (uint64_t)(uintptr_t)__eh_frame_hdr_start;
    return hi && v < hi && v >= 0x400000ull;
}

static void prof_signal(int sig, siginfo_t* si, void* ctx) {
    (void)sig;
    (void)si;
    const int saved = errno;
    const ucontext_t* uc = (const ucontext_t*)ctx;
    const unsigned i = __atomic_fetch_add(&s_prof_head, 1, __ATOMIC_RELAXED) & (PROF_SLOTS - 1);
    const uint64_t rip = (uint64_t)uc->uc_mcontext.mc_rip;
    uint64_t caller = 0, caller2 = 0;
    if (rip >= PROF_SYS_LO && rip < PROF_SYS_HI && !(uc->uc_mcontext.mc_rsp & 7)) {
        // a system call stub or a libkernel/libc function: who called it (the first return address into the
        // image on the stack; a leaf's is at [rsp]). Only words in rsp's own page: it is mapped, the next one
        // may not be (v00.12 crashed here reading past the top of a thread's stack, 2026-12-01).
        const uint64_t* sp = (const uint64_t*)(uintptr_t)uc->uc_mcontext.mc_rsp;
        const uintptr_t page_end = ((uintptr_t)sp | 0xfff) + 1;
        for (int k = 0; k < 48 && !caller2 && (uintptr_t)&sp[k] + 8 <= page_end; k++)
            if (prof_in_image(sp[k])) {
                if (!caller) caller = sp[k];
                else if (sp[k] != caller) caller2 = sp[k];
            }
    }
    s_prof_rip[i] = rip;
    s_prof_caller[i] = caller;
    s_prof_caller2[i] = caller2;
    const uint32_t tid = (uint32_t)pthread_getthreadid_np();
    s_prof_tid[i] = tid;
    uint32_t tag = PROF_TAG_NONE;
    const unsigned bn = __atomic_load_n(&s_prof_bind_n, __ATOMIC_ACQUIRE);
    for (unsigned k = 0; k < bn; k++)
        if (s_prof_bind[k].tid == tid) {
            const volatile int *o = s_prof_bind[k].ovl, *g = s_prof_bind[k].img;
            if (o && g) tag = ((uint32_t)*o & 0xFFFFu) | ((uint32_t)*g & 0xFFFFu) << 16;
            break;
        }
    s_prof_tag[i] = tag;
    errno = saved;
}

typedef struct { uint64_t a, b; } prof_pair;
typedef struct { uint64_t a, b; unsigned n; } prof_cnt;
static int cmp_pair(const void* x, const void* y) {
    const prof_pair *p = (const prof_pair*)x, *q = (const prof_pair*)y;
    if (p->a != q->a) return p->a < q->a ? -1 : 1;
    return p->b < q->b ? -1 : p->b > q->b;
}
static int cmp_cnt_desc(const void* x, const void* y) {
    const prof_cnt *p = (const prof_cnt*)x, *q = (const prof_cnt*)y;
    return p->n > q->n ? -1 : p->n < q->n;
}
// Counts of equal pairs, most first (pairs is sorted in place).
static unsigned prof_count(prof_pair* pairs, unsigned n, prof_cnt* out) {
    qsort(pairs, n, sizeof pairs[0], cmp_pair);
    unsigned m = 0;
    for (unsigned k = 0; k < n;) {
        unsigned e = k;
        while (e < n && pairs[e].a == pairs[k].a && pairs[e].b == pairs[k].b) e++;
        out[m++] = (prof_cnt){pairs[k].a, pairs[k].b, e - k};
        k = e;
    }
    qsort(out, m, sizeof out[0], cmp_cnt_desc);
    return m;
}

// The system functions the profile names (their addresses in this process: imports resolve through the GOT).
typedef struct { const char* name; uint64_t addr; } prof_sym;
static int cmp_sym(const void* x, const void* y) {
    const prof_sym *p = (const prof_sym*)x, *q = (const prof_sym*)y;
    return p->addr < q->addr ? -1 : p->addr > q->addr;
}
#define PSYM(f) {#f, (uint64_t)(uintptr_t)&f}
static prof_sym s_psyms[] = {
    PSYM(clock_gettime), PSYM(gettimeofday), PSYM(nanosleep), PSYM(usleep), PSYM(sched_yield),
    PSYM(pthread_getspecific), PSYM(pthread_setspecific), PSYM(pthread_self), PSYM(pthread_getthreadid_np),
    PSYM(pthread_mutex_lock), PSYM(pthread_mutex_trylock), PSYM(pthread_mutex_unlock), PSYM(pthread_cond_wait),
    PSYM(pthread_cond_timedwait), PSYM(pthread_cond_signal), PSYM(pthread_cond_broadcast),
    PSYM(pthread_rwlock_rdlock), PSYM(pthread_rwlock_wrlock), PSYM(pthread_rwlock_unlock), PSYM(sem_wait),
    PSYM(sem_timedwait), PSYM(sem_post), PSYM(sigprocmask), PSYM(pthread_sigmask), PSYM(getrusage), PSYM(getpid),
    PSYM(read), PSYM(write), PSYM(close), PSYM(mmap), PSYM(munmap), PSYM(mprotect), PSYM(sysctl), PSYM(__error),
    PSYM(sceKernelGetTscFrequency), PSYM(scePthreadGetprio), PSYM(scePthreadSetprio), PSYM(scePthreadSetaffinity),
    PSYM(scePthreadGetaffinity), PSYM(scePthreadSelf), PSYM(memcpy), PSYM(memmove), PSYM(memset), PSYM(memcmp),
    PSYM(strlen), PSYM(strcmp), PSYM(qsort), PSYM(setitimer),
};
static int s_psyms_sorted;
// "name+0xoff" for a system address near one of them (within 0x800 bytes past its start), else "".
static void prof_sym_name(uint64_t a, char* out, size_t size) {
    out[0] = 0;
    if (a < PROF_SYS_LO || a >= PROF_SYS_HI) return;
    const prof_sym* best = NULL;
    for (unsigned k = 0; k < sizeof s_psyms / sizeof s_psyms[0]; k++)
        if (s_psyms[k].addr <= a + 63 && (!best || s_psyms[k].addr > best->addr)) best = &s_psyms[k];
    if (best && a + 63 - best->addr < 0x800 + 63) {
        if (a >= best->addr) snprintf(out, size, " [%s+0x%llx]", best->name, (unsigned long long)(a - best->addr));
        else snprintf(out, size, " [%s]", best->name);
    }
}

static void prof_report(unsigned from, unsigned to, double seconds) {
    unsigned n = to - from;
    if (n > PROF_SLOTS) {
        from = to - PROF_SLOTS;
        n = PROF_SLOTS;
    }
    static prof_pair pairs[PROF_SLOTS];
    static prof_cnt cnt[PROF_SLOTS], thr[PROF_SLOTS];
    char path[200], nm[96];
    snprintf(path, sizeof path, "%s/profile.log", ps5_kit_data_dir());
    FILE* f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "== profile: %u samples in %.1f s (%.0f%% of one core); image eh_frame_hdr at %p\n", n, seconds,
            seconds > 0 ? n * 1.0 / seconds : 0.0, (const void*)__eh_frame_hdr_start);
    if (!s_psyms_sorted) {
        qsort(s_psyms, sizeof s_psyms / sizeof s_psyms[0], sizeof s_psyms[0], cmp_sym);
        s_psyms_sorted = 1;
    }
    fprintf(f, "  system functions:");
    for (unsigned k = 0; k < sizeof s_psyms / sizeof s_psyms[0]; k++)
        fprintf(f, " %s=0x%llx", s_psyms[k].name, (unsigned long long)s_psyms[k].addr);
    fprintf(f, "\n");
    // threads, most samples first, each with its own busiest code
    for (unsigned k = 0; k < n; k++) pairs[k] = (prof_pair){s_prof_tid[(from + k) & (PROF_SLOTS - 1)], 0};
    const unsigned nthr = prof_count(pairs, n, thr);
    for (unsigned k = 0; k < n; k++) {
        const unsigned i = (from + k) & (PROF_SLOTS - 1);
        pairs[k] = (prof_pair){s_prof_tid[i], s_prof_rip[i] & ~(uint64_t)63};
    }
    const unsigned ntc = prof_count(pairs, n, cnt);
    static ps4_kstate_thread_t names[256];
    const int nn = ps4_kstate_read(names, 256);
    for (unsigned t = 0; t < nthr && t < 14; t++) {
        const char* name = "?";
        for (int j = 0; j < nn; j++) if ((uint64_t)names[j].tid == thr[t].a) name = names[j].name;
        fprintf(f, "  thread %6llu %-22s %5u samples (%.0f%%):", (unsigned long long)thr[t].a, name, thr[t].n,
                n ? thr[t].n * 100.0 / n : 0.0);
        int shown = 0;
        for (unsigned c = 0; c < ntc && shown < 8; c++) {
            if (cnt[c].a != thr[t].a) continue;
            prof_sym_name(cnt[c].b, nm, sizeof nm);
            fprintf(f, " 0x%llx%s %u", (unsigned long long)cnt[c].b, nm, cnt[c].n);
            shown++;
        }
        fprintf(f, "\n");
    }
    // the system's code, with who called it
    unsigned ns = 0;
    for (unsigned k = 0; k < n; k++) {
        const unsigned i = (from + k) & (PROF_SLOTS - 1);
        if (s_prof_rip[i] >= PROF_SYS_LO && s_prof_rip[i] < PROF_SYS_HI)   // key: the stub's bucket and caller 1
            pairs[ns++] = (prof_pair){((s_prof_rip[i] & ~(uint64_t)63) - PROF_SYS_LO) << 28 |
                                      (s_prof_caller[i] & 0xFFFFFFFull), s_prof_caller2[i]};
    }
    const unsigned nsc = prof_count(pairs, ns, cnt);
    fprintf(f, "  system code %u samples (%.1f%%), by caller:\n", ns, n ? ns * 100.0 / n : 0.0);
    for (unsigned c = 0; c < nsc && c < 64; c++) {
        const uint64_t stub = (cnt[c].a >> 28) + PROF_SYS_LO, c1 = cnt[c].a & 0xFFFFFFFull;
        prof_sym_name(stub, nm, sizeof nm);
        fprintf(f, "  sys 0x%llx%s from 0x%llx via 0x%llx %5u samples (%.1f%%)\n", (unsigned long long)stub, nm,
                (unsigned long long)c1, (unsigned long long)cnt[c].b, cnt[c].n, n ? cnt[c].n * 100.0 / n : 0.0);
    }
    // code addresses (64-byte buckets), most samples first: all of them (v00.26; the first 600 held only ~61% of the
    // samples, the lifted SPU code's thin tail fell outside the per-kind sums)
    for (unsigned k = 0; k < n; k++) pairs[k] = (prof_pair){0, s_prof_rip[(from + k) & (PROF_SLOTS - 1)] & ~(uint64_t)63};
    const unsigned nc = prof_count(pairs, n, cnt);
    for (unsigned c = 0; c < nc; c++) {
        prof_sym_name(cnt[c].b, nm, sizeof nm);
        fprintf(f, "  code 0x%llx%s %5u samples (%.1f%%)\n", (unsigned long long)cnt[c].b, nm, cnt[c].n,
                n ? cnt[c].n * 100.0 / n : 0.0);
    }
    // job tags (threads that bound an SPU context): samples per tag (resident overlay | image id << 16), then per
    // tag and code bucket (scripts/ps5/symbolize-profile.py --tags sums them per job and kind of work)
    if (__atomic_load_n(&s_prof_bind_n, __ATOMIC_ACQUIRE)) {
        for (unsigned k = 0; k < n; k++) pairs[k] = (prof_pair){s_prof_tag[(from + k) & (PROF_SLOTS - 1)], 0};
        const unsigned nt = prof_count(pairs, n, cnt);
        for (unsigned c = 0; c < nt; c++)
            fprintf(f, "  tag 0x%08llx %5u samples (%.1f%%)\n", (unsigned long long)cnt[c].a, cnt[c].n,
                    n ? cnt[c].n * 100.0 / n : 0.0);
        for (unsigned k = 0; k < n; k++) {
            const unsigned i = (from + k) & (PROF_SLOTS - 1);
            pairs[k] = (prof_pair){s_prof_tag[i], s_prof_rip[i] & ~(uint64_t)63};
        }
        const unsigned np = prof_count(pairs, n, cnt);
        for (unsigned c = 0; c < np; c++)
            if (cnt[c].a != PROF_TAG_NONE)
                fprintf(f, "  tagcode 0x%08llx 0x%llx %u\n", (unsigned long long)cnt[c].a, (unsigned long long)cnt[c].b,
                        cnt[c].n);
    }
    fclose(f);
}

static void* prof_thread_main(void* arg) {
    (void)arg;
    ps4_kit_name_thread("gowa profiler");
    unsigned last = __atomic_load_n(&s_prof_head, __ATOMIC_RELAXED);
    unsigned long long t0 = mono_us();
    for (;;) {
        struct timespec ts = {10, 0};
        while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        }
        const unsigned now = __atomic_load_n(&s_prof_head, __ATOMIC_RELAXED);
        const unsigned long long t1 = mono_us();
        if (__atomic_load_n(&s_prof_on, __ATOMIC_RELAXED)) prof_report(last, now, (t1 - t0) / 1e6);
        last = now;
        t0 = t1;
    }
    return NULL;
}

void ps4_hot_profiler_set_enabled(int on) {
    static int installed;
    if (on && !installed) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = prof_signal;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGPROF, &sa, NULL);
        installed = 1;
    }
    if (on && !s_prof_thread_started && pthread_create(&s_prof_thread, NULL, prof_thread_main, NULL) == 0) {
        pthread_detach(s_prof_thread);
        s_prof_thread_started = 1;
    }
    __atomic_store_n(&s_prof_on, on ? 1 : 0, __ATOMIC_RELAXED);
    struct itimerval it;
    memset(&it, 0, sizeof it);
    if (on) {
        it.it_interval.tv_usec = 10000;
        it.it_value.tv_usec = 10000;
    }
    const int r = setitimer(ITIMER_PROF, &it, NULL);
    ps4_boot_tracef("profiler %s (setitimer ITIMER_PROF 10 ms: %d, errno %d)", on ? "on" : "off", r, r ? errno : 0);
}
int ps4_hot_profiler_enabled(void) { return __atomic_load_n(&s_prof_on, __ATOMIC_RELAXED); }

// The whole process's CPU time (getrusage), for the status line: the renderer's [perf] cpu figure comes from
// CLOCK_PROCESS_CPUTIME_ID, which may be the calling thread's only here (the self-test says).
void ps5_kit_cpu_report(char* out, size_t size) {
    static unsigned long long last_cpu, last_wall;
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    const unsigned long long cpu = (unsigned long long)ru.ru_utime.tv_sec * 1000000ull + ru.ru_utime.tv_usec +
                                   (unsigned long long)ru.ru_stime.tv_sec * 1000000ull + ru.ru_stime.tv_usec;
    const unsigned long long wall = mono_us();
    const double cores = last_wall && wall > last_wall ? (double)(cpu - last_cpu) / (double)(wall - last_wall) : 0.0;
    snprintf(out, size, "process CPU %.2f cores busy over %.1f s (user %.1f s, system %.1f s in all)", cores,
             last_wall ? (wall - last_wall) / 1e6 : 0.0, ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6,
             ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6);
    last_cpu = cpu;
    last_wall = wall;
}

// --- How the console keeps time (once at startup, into the boot trace) -----------------------------
static double ms_since(unsigned long long t0) { return (double)(mono_us() - t0) / 1000.0; }
static void add_ms(struct timespec* ts, long ms) {
    ts->tv_nsec += ms * 1000000L;
    while (ts->tv_nsec >= 1000000000L) {
        ts->tv_nsec -= 1000000000L;
        ts->tv_sec++;
    }
}

static void timing_selftest(void) {
    unsigned long long t0 = mono_us();
    for (int i = 0; i < 10; i++) {
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    const double sleep1 = ms_since(t0) / 10;
    t0 = mono_us();
    for (int i = 0; i < 10; i++) {
        struct timespec ts = {0, 50000};
        nanosleep(&ts, NULL);
    }
    const double sleep50 = ms_since(t0) / 10;
    t0 = mono_us();
    for (int i = 0; i < 1000; i++) sched_yield();
    const double yield_us = ms_since(t0);   // ms for 1000 = us each

    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t c = PTHREAD_COND_INITIALIZER;
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    add_ms(&dl, 20);
    pthread_mutex_lock(&m);
    t0 = mono_us();
    const int r1 = pthread_cond_timedwait(&c, &m, &dl);
    const double cw1 = ms_since(t0);
    pthread_mutex_unlock(&m);

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    const int sc = pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_t c2;
    pthread_cond_init(&c2, &ca);
    clock_gettime(CLOCK_MONOTONIC, &dl);
    add_ms(&dl, 20);
    pthread_mutex_lock(&m);
    t0 = mono_us();
    const int r2 = pthread_cond_timedwait(&c2, &m, &dl);
    const double cw2 = ms_since(t0);
    pthread_mutex_unlock(&m);
    pthread_cond_destroy(&c2);

    sem_t s;
    sem_init(&s, 0, 0);
    clock_gettime(CLOCK_REALTIME, &dl);
    add_ms(&dl, 20);
    t0 = mono_us();
    const int r3 = sem_timedwait(&s, &dl);
    const double sw = ms_since(t0);
    sem_destroy(&s);

    // the CPU clocks against getrusage over 30 ms of spinning on this thread
    struct timespec p0, p1, th0, th1;
    struct rusage u0, u1;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &p0);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &th0);
    getrusage(RUSAGE_SELF, &u0);
    t0 = mono_us();
    volatile unsigned long long spin = 0;
    while (mono_us() - t0 < 30000) spin++;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &p1);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &th1);
    getrusage(RUSAGE_SELF, &u1);
    const double pms = (p1.tv_sec - p0.tv_sec) * 1e3 + (p1.tv_nsec - p0.tv_nsec) / 1e6;
    const double tms = (th1.tv_sec - th0.tv_sec) * 1e3 + (th1.tv_nsec - th0.tv_nsec) / 1e6;
    const double rms = (u1.ru_utime.tv_sec - u0.ru_utime.tv_sec) * 1e3 + (u1.ru_utime.tv_usec - u0.ru_utime.tv_usec) / 1e3 +
                       (u1.ru_stime.tv_sec - u0.ru_stime.tv_sec) * 1e3 + (u1.ru_stime.tv_usec - u0.ru_stime.tv_usec) / 1e3;
    int prio = -1;
    scePthreadGetprio(scePthreadSelf(), &prio);
    ps4_boot_tracef("timing: nanosleep 1 ms -> %.2f ms, 50 us -> %.3f ms; sched_yield %.2f us; cond_timedwait 20 ms "
                    "realtime -> %.1f ms (%d), monotonic -> %.1f ms (setclock %d, %d); sem_timedwait 20 ms -> %.1f ms "
                    "(%d); 30 ms spin: process clock %.1f ms, thread clock %.1f ms, getrusage %.1f ms; main thread "
                    "priority %d",
                    sleep1, sleep50, yield_us, cw1, r1, cw2, sc, r2, sw, r3 ? errno : 0, pms, tms, rms, prio);
}
// The kernel's view of the app's threads (ps4-kit's ps4_kstate.c on the PS4, which had to find the record's
// layout itself): sysctl kern.proc.pid.<pid> with threads, read with the SDK's FreeBSD struct kinfo_proc (its
// ki_structsize is checked). Each thread's state, core, wait channel, CPU time and priority.
static pthread_mutex_t s_kstate_lock = PTHREAD_MUTEX_INITIALIZER;
static struct kinfo_proc s_kp[2][256];
static int s_kstate_bad;   // the record's size did not match: no view

// v00.04's kern.proc.pid with threads failed (the PS4 refuses it with ENOENT; ps4-kit reads kern.proc.all): every
// process's threads into one buffer, then this process's kept (at most max).
static struct kinfo_proc* s_kall;
static size_t s_kall_count = 4096;
static int s_kstate_errno;

static int kstate_snapshot(struct kinfo_proc* kp, int max) {
    if (!s_kall) s_kall = (struct kinfo_proc*)malloc(s_kall_count * sizeof *s_kall);
    if (!s_kall) return -1;
    static const int variants[][4] = {{CTL_KERN, KERN_PROC, KERN_PROC_ALL | KERN_PROC_INC_THREAD, 0},
                                      {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0}};
    size_t len = 0;
    int ok = 0;
    for (unsigned v = 0; v < 2 && !ok; v++) {
        int mib[4];
        memcpy(mib, variants[v], sizeof mib);
        len = s_kall_count * sizeof *s_kall;
        if (sysctl(mib, 3, s_kall, &len, NULL, 0) == 0 || errno == ENOMEM) ok = len >= sizeof *s_kall;
        else s_kstate_errno = errno;
    }
    if (!ok) return -1;
    if (s_kall[0].ki_structsize != (int)sizeof *s_kall) {
        s_kstate_bad = s_kall[0].ki_structsize ? s_kall[0].ki_structsize : -1;
        return -1;
    }
    const int pid = (int)getpid();
    int n = 0;
    for (size_t i = 0; i < len / sizeof *s_kall && n < max; i++)
        if (s_kall[i].ki_pid == pid) kp[n++] = s_kall[i];
    return n;
}

static void kstate_fill(ps4_kstate_thread_t* t, const struct kinfo_proc* k) {
    memset(t, 0, sizeof *t);
    t->tid = k->ki_tid;
    memcpy(t->name, k->ki_tdname, sizeof t->name - 1);
    t->stat = (unsigned char)k->ki_stat;
    t->oncpu = k->ki_oncpu < 0 || k->ki_oncpu > 254 ? 0xff : (unsigned char)k->ki_oncpu;
    t->lastcpu = k->ki_lastcpu < 0 || k->ki_lastcpu > 254 ? 0xff : (unsigned char)k->ki_lastcpu;
    t->on_lock = (k->ki_kiflag & KI_LOCKBLOCK) ? 1 : 0;
    memcpy(t->wmesg, k->ki_wmesg, sizeof t->wmesg - 1);
    memcpy(t->lockname, k->ki_lockname, sizeof t->lockname - 1);
    t->slptime = k->ki_slptime;
    t->runtime_us = k->ki_runtime;
    t->priority = k->ki_pri.pri_level;
    t->pri_raw[0] = k->ki_pri.pri_class;
    t->pri_raw[1] = k->ki_pri.pri_level;
    t->pri_raw[2] = k->ki_pri.pri_native;
    t->pri_raw[3] = k->ki_pri.pri_user;
}

int ps4_kstate_init(const char* own_name) {
    (void)own_name;
    pthread_mutex_lock(&s_kstate_lock);
    const int n = kstate_snapshot(s_kp[0], 256);
    pthread_mutex_unlock(&s_kstate_lock);
    return n > 0 ? 0 : -1;
}

const char* ps4_kstate_calibration(void) {
    static char text[160];
    if (s_kstate_bad)
        snprintf(text, sizeof text, "records of %d bytes, the SDK's kinfo_proc is %d: no view", s_kstate_bad,
                 (int)sizeof(struct kinfo_proc));
    else if (s_kstate_errno)
        snprintf(text, sizeof text, "sysctl kern.proc.all: errno %d", s_kstate_errno);
    else
        snprintf(text, sizeof text, "the SDK's struct kinfo_proc (%d bytes)", (int)sizeof(struct kinfo_proc));
    return text;
}

int ps4_kstate_read(ps4_kstate_thread_t* out, int max) {
    pthread_mutex_lock(&s_kstate_lock);
    const int n = kstate_snapshot(s_kp[0], 256);
    int i = 0;
    for (; i < n && i < max; i++) kstate_fill(&out[i], &s_kp[0][i]);
    pthread_mutex_unlock(&s_kstate_lock);
    return n < 0 ? -1 : i;
}

// --- The placement sweep (v00.40; see Placement) -----------------------------------------------------------
// Every thread of the process that no rule names leaves the processors the "*" set does not have (the reserved
// ones: the placed threads'): the threads the kit did not make (the system libraries', vkd3d's, RADV's) inherit
// their creator's set, a pinned one's too.
// A kit thread that took a placed name between the look and the move gets its rule again. PS5_PIN_SWEEP=0: none.
int cpuset_setaffinity(int level, int which, int64_t id, size_t size, const void* mask);
static struct kinfo_proc s_kp_sweep[256];
static int s_sweep_on = -1;
static pthread_mutex_t s_sweep_lock = PTHREAD_MUTEX_INITIALIZER;
static int pin_sweep_locked(void);
static int pin_sweep(void) {   // the log writer's and the lab's: one at a time
    pthread_mutex_lock(&s_sweep_lock);
    const int r = pin_sweep_locked();
    pthread_mutex_unlock(&s_sweep_lock);
    return r;
}
static int pin_sweep_locked(void) {
    if (s_sweep_on < 0) {
        const char* e = getenv("PS5_PIN_SWEEP");
        s_sweep_on = !(e && e[0] == '0');
    }
    uint64_t star = 0;
    if (!s_sweep_on || !pin_rule_mask("*", &star)) return 0;
    const uint64_t rest = pin_rest_cores();
    if (!rest) return 0;
    pthread_mutex_lock(&s_kstate_lock);
    const int n = kstate_snapshot(s_kp_sweep, 256);
    pthread_mutex_unlock(&s_kstate_lock);
    if (n <= 0) return -1;
    s_sweep_runs++;
    int moved = 0;
    char names[200];
    size_t nl = 0;
    names[0] = 0;
    for (int i = 0; i < n; i++) {
        const struct kinfo_proc* k = &s_kp_sweep[i];
        char name[sizeof k->ki_tdname + 1];
        memcpy(name, k->ki_tdname, sizeof k->ki_tdname);
        name[sizeof k->ki_tdname] = 0;
        uint64_t m;
        if (pin_rule_mask(name, &m)) continue;   // placed by its name
        int kit_placed = 0;   // or by the name the kit has for it (the kernel's may be cut short or not set)
        for (int j = 0; j < KIT_MAX_THREADS && !kit_placed; j++) {
            struct kit_thread* t = &s_threads[j];
            kit_placed = __atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) == 1 && t->tid == k->ki_tid && t->name[0] &&
                         pin_rule_mask(t->name, &m);
        }
        if (kit_placed) continue;
        uint64_t cur[2] = {0, 0};
        if (cpuset_getaffinity(3 /* CPU_LEVEL_WHICH */, 1 /* CPU_WHICH_TID */, k->ki_tid, sizeof cur, cur) != 0)
            continue;
        // only off the reserved processors: a thread's own narrower set elsewhere is kept (a system thread may want
        // one); one that had nothing but reserved processors (inherited from a pinned creator) gets the "*" set
        const uint64_t reserved = s_all_cores & ~rest;
        if (!(cur[0] & reserved)) continue;
        const uint64_t want[2] = {(cur[0] & rest) ? (cur[0] & rest) : rest, 0};
        if (cpuset_setaffinity(3, 1, k->ki_tid, sizeof want, want) != 0) continue;
        moved++;
        for (int j = 0; j < KIT_MAX_THREADS; j++) {   // a placed name taken meanwhile: its rule again
            struct kit_thread* t = &s_threads[j];
            if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1 || t->tid != k->ki_tid) continue;
            if (pin_rule_mask(t->name, &m)) scePthreadSetaffinity((void*)t->self, m);
        }
        if (nl + 24 < sizeof names)
            nl += (size_t)snprintf(names + nl, sizeof names - nl, "%s%s(0x%llx)", nl ? " " : "", name,
                                   (unsigned long long)cur[0]);
    }
    s_sweep_moved += (unsigned long long)moved;
    static int logged;
    if (moved && logged < 40) {
        logged++;
        ps4_boot_tracef("pin sweep: %d thread(s) onto 0x%llx: %s", moved, (unsigned long long)rest, names);
        printf("[ps5] pin sweep: %d thread(s) onto 0x%llx (name(processors before)): %s\n", moved,
               (unsigned long long)rest, names);
    }
    return moved;
}

// --- The driver's own threads (v01.05) -----------------------------------------------------------------
// vkd3d's fence worker (the only one that sees that the GPU has finished: every count of the hidden-object tests and every
// frame's end waits for it), RADV's submit and kick threads and vkd3d's device worker are not made through
// ps5_kit_pthread_create: they had their creator's processors and priority, and all of them were made by the draw thread: they
// shared processor 3 (0x8) with it, FIFO at the same priority. It does not give way in a heavy frame, so a finished GPU was seen
// only when the draw thread itself slept: in chapter 18 and the giant fights the fence worker's 20-100 us sleeps took 5-8 ms more
// than asked ("radv/ps5 waits: ... oversleep"), 1-2 ms in the light scenes: the counts came 4-8 ms late, or past the 8 ms after
// which an object counts as visible (its lighting job and its draw for nothing).
// Now they run on the processors no SPU worker has (0x2a0: 5, 7, 9) and ahead of the game's threads.
//   PS5_GPU_THREADS=0: as before. PS5_GPU_PRIO (500), PS5_GPU_CORES (2a0, hex): their priority and processors.
// The threads name themselves (vkd3d_set_thread_name) or are known by what they call (--wrap, ps5.cmake).
#define KIT_NSVC 16
static struct { pthread_t th; char name[24]; int prio0, prio; uint64_t mask0, mask; int own; volatile int used; } s_svc[KIT_NSVC];
static pthread_mutex_t s_svc_lock = PTHREAD_MUTEX_INITIALIZER;
volatile int g_ps5_gpu_threads = 1;
static int s_svc_on = -1, s_svc_prio = 500; static uint64_t s_svc_mask = 0x2a0;
static void svc_register(const char* name) {
    pthread_mutex_lock(&s_svc_lock);
    if (s_svc_on < 0) {
        const char* e = getenv("PS5_GPU_THREADS"); s_svc_on = !(e && e[0] == '0'); g_ps5_gpu_threads = s_svc_on;
        if ((e = getenv("PS5_GPU_PRIO")) && atoi(e) >= 256 && atoi(e) <= 767) s_svc_prio = atoi(e);
        if ((e = getenv("PS5_GPU_CORES"))) s_svc_mask = strtoull(e, NULL, 16);
    }
    const pthread_t me = pthread_self();
    int k = -1;
    for (int i = 0; i < KIT_NSVC && k < 0; i++)
        if (s_svc[i].used && pthread_equal(s_svc[i].th, me)) k = i;
    if (k < 0)
        for (int i = 0; i < KIT_NSVC && k < 0; i++)
            if (!s_svc[i].used) {
                k = i;
                s_svc[i].th = me; snprintf(s_svc[i].name, sizeof s_svc[i].name, "%s", name);
                scePthreadGetprio((void*)me, &s_svc[i].prio0); scePthreadGetaffinity((void*)me, &s_svc[i].mask0);
                int own = 0;   // one of the kit's threads that calls in here itself (the recorder) keeps its place
                for (int j = 0; j < KIT_MAX_THREADS && !own; j++)
                    own = __atomic_load_n(&s_threads[j].alive, __ATOMIC_ACQUIRE) == 1 && pthread_equal(s_threads[j].self, me);
                s_svc[i].own = own;
                if (s_svc_on && !own) {
                    scePthreadSetprio((void*)me, s_svc_prio);
                    if (s_svc_mask & s_all_cores) scePthreadSetaffinity((void*)me, s_svc_mask & s_all_cores);
                }
                scePthreadGetprio((void*)me, &s_svc[i].prio); scePthreadGetaffinity((void*)me, &s_svc[i].mask);
                ps4_boot_tracef("driver thread \"%s\"%s: priority %d -> %d, processors 0x%llx -> 0x%llx", name, own ? " (the kit's)" : "", s_svc[i].prio0,
                                s_svc[i].prio, (unsigned long long)s_svc[i].mask0, (unsigned long long)s_svc[i].mask);
                __atomic_store_n(&s_svc[i].used, 1, __ATOMIC_RELEASE);
            }
    pthread_mutex_unlock(&s_svc_lock);
}
// The lab's "sw gputhr 0|1": the driver's threads as they were, or in their place.
void ps5_kit_svc_apply(void) {
    pthread_mutex_lock(&s_svc_lock);
    const int on = g_ps5_gpu_threads != 0;
    if (s_svc_on >= 0 && s_svc_on != on) {
        s_svc_on = on;
        for (int i = 0; i < KIT_NSVC; i++) {
            if (!s_svc[i].used || s_svc[i].own) continue;
            scePthreadSetprio((void*)s_svc[i].th, on ? s_svc_prio : s_svc[i].prio0);
            scePthreadSetaffinity((void*)s_svc[i].th, on ? s_svc_mask & s_all_cores : s_svc[i].mask0);
        }
    }
    pthread_mutex_unlock(&s_svc_lock);
}
void __real_vkd3d_set_thread_name(const char* name);
void __wrap_vkd3d_set_thread_name(const char* name) { __real_vkd3d_set_thread_name(name); svc_register(name ? name : "vkd3d"); }
int __real_sceAgcSuspendPoint(void);
int __wrap_sceAgcSuspendPoint(void) {   // RADV's kick thread
    static pthread_t seen;
    if (!seen || !pthread_equal(seen, pthread_self())) { seen = pthread_self(); svc_register("radv kick"); }
    return __real_sceAgcSuspendPoint();
}
// The driver's flip thread (Mesa's videoout WSI): it waits for a frame's GPU work and hands its picture to the screen. The first Present made
// it, so it had that thread's processor (the draw thread's) and priority: a finished picture could wait until the processor was free.
int __real_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer, uint32_t mode, int64_t argument);
int __wrap_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer, uint32_t mode, int64_t argument) {
    static pthread_t seen;
    if (!seen || !pthread_equal(seen, pthread_self())) { seen = pthread_self(); svc_register("screen flip"); }
    return __real_sceVideoOutSubmitFlip(handle, buffer, mode, argument);
}
int __real_sceAgcDriverSubmitDcb(void* description);
int __wrap_sceAgcDriverSubmitDcb(void* description) {   // whoever submits: Mesa's queue thread, or the caller itself
    static pthread_t seen[2];
    const pthread_t me = pthread_self();
    if (!(seen[0] && pthread_equal(seen[0], me)) && !(seen[1] && pthread_equal(seen[1], me))) { seen[1] = seen[0]; seen[0] = me; svc_register("gpu submit"); }
    return __real_sceAgcDriverSubmitDcb(description);
}
// The lab's "tprio <name prefix> [priority] [processors, hex]": these threads, and the kit's own by name; priority and processors 0: only shown.
int ps5_kit_tprio(const char* prefix, int prio, uint64_t mask, char* out, size_t size) {
    size_t n = 0;
    int hits = 0;
    if (size) out[0] = 0;
    for (int i = 0; i < KIT_NSVC + KIT_MAX_THREADS; i++) {
        pthread_t th; const char* name;
        if (i < KIT_NSVC) { if (!__atomic_load_n(&s_svc[i].used, __ATOMIC_ACQUIRE)) continue; th = s_svc[i].th; name = s_svc[i].name; }
        else { struct kit_thread* t = &s_threads[i - KIT_NSVC]; if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1) continue; th = t->self; name = t->name; }
        if (strncmp(name, prefix, strlen(prefix))) continue;
        hits++;
        int p0 = -1, p1 = -1; uint64_t m0 = 0, m1 = 0;
        scePthreadGetprio((void*)th, &p0); scePthreadGetaffinity((void*)th, &m0);
        if (prio >= 256 && prio <= 767) scePthreadSetprio((void*)th, prio);
        if (mask) scePthreadSetaffinity((void*)th, mask);
        scePthreadGetprio((void*)th, &p1); scePthreadGetaffinity((void*)th, &m1);
        if (n + 160 < size) n += (size_t)snprintf(out + n, size - n, "  %-24s priority %d -> %d, processors 0x%llx -> 0x%llx\n", name, p0, p1, (unsigned long long)m0, (unsigned long long)m1);
    }
    return hits;
}

// Two looks interval_ms apart, into fd (write() only): every thread, the CPU time it got in between first. "READY"
// is a thread that wants a core and has none; with no CPU time in between, "STARVED".
void ps4_kstate_report(int fd, const char* title, int interval_ms) {
    static ps4_kstate_thread_t a[256], b[256];
    static int order[256];
    char line[320];
    pthread_mutex_lock(&s_kstate_lock);
    int na = kstate_snapshot(s_kp[0], 256);
    pthread_mutex_unlock(&s_kstate_lock);
    if (na > 0)
        for (int i = 0; i < na; i++) kstate_fill(&a[i], &s_kp[0][i]);
    struct timespec ts = {interval_ms / 1000, (long)(interval_ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
    pthread_mutex_lock(&s_kstate_lock);
    const int nb = kstate_snapshot(s_kp[1], 256);
    pthread_mutex_unlock(&s_kstate_lock);
    if (na <= 0 || nb <= 0) {
        const int n = snprintf(line, sizeof line, "== %s: no kernel thread view (%s): the threads' own stack samples\n",
                               title ? title : "", ps4_kstate_calibration());
        if (n > 0) (void)!write(fd, line, (size_t)n);
        dump_threads(fd, title);
        return;
    }
    long long delta[256];
    for (int i = 0; i < nb; i++) {
        kstate_fill(&b[i], &s_kp[1][i]);
        delta[i] = 0;
        for (int j = 0; j < na; j++)
            if (a[j].tid == b[i].tid) {
                delta[i] = (long long)(b[i].runtime_us - a[j].runtime_us);
                break;
            }
        order[i] = i;
    }
    for (int i = 1; i < nb; i++)   // most CPU time first
        for (int j = i; j > 0 && delta[order[j]] > delta[order[j - 1]]; j--) {
            const int t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    int n = snprintf(line, sizeof line, "== %s: %d threads, %d ms apart (CPU ms in that time, state, core, wait, "
                     "priority class/level)\n", title ? title : "", nb, interval_ms);
    if (n > 0) (void)!write(fd, line, (size_t)n);
    static const char* const states[] = {"?", "idle", "RUN", "sleep", "stop", "zomb", "wait", "LOCK"};
    for (int k = 0; k < nb; k++) {
        const ps4_kstate_thread_t* t = &b[order[k]];
        const char* st = t->stat < 8 ? states[t->stat] : "?";
        const int ready = t->stat == 2 && t->oncpu == 0xff;
        n = snprintf(line, sizeof line, "  %6d %-16s %5.1f ms  %-5s %s core %3d (last %3d)  %-8s%s%-8s  pri %u/%u%s\n",
                     t->tid, t->name, delta[order[k]] / 1000.0, st, ready ? (delta[order[k]] ? "READY  " : "STARVED")
                                                                             : "       ",
                     t->oncpu == 0xff ? -1 : t->oncpu, t->lastcpu == 0xff ? -1 : t->lastcpu, t->wmesg,
                     t->on_lock ? " lock " : " ", t->on_lock ? t->lockname : "", t->pri_raw[0], t->pri_raw[1],
                     t->slptime ? " (asleep)" : "");
        if (n > 0) (void)!write(fd, line, (size_t)n);
    }
}
void ps4_kit_start_starvation_guard(int period_ms, int starve_ms, int boost_priority, int log_fd) {
    (void)period_ms; (void)starve_ms; (void)boost_priority; (void)log_fd;
    printf("[ps5] starvation guard: not in the PS5 build (it reads the PS4 kernel's thread records)\n");
}
void ps4_guard_set_enabled(int on) { (void)on; }
void ps4_guard_report(char* out, size_t size, int top) {
    (void)top;
    if (size) out[0] = 0;
}
void ps4_dump_thread_stacks(const char* path, const char* reason) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) return;
    dump_threads(fd, reason);
    close(fd);
}
void ps4_install_signal_stack(void) {}

// --- C library functions the PS5's lacks ---------------------------------------------------------
// (the link's only misses: the renderer's menu text compare, cellRtcGetTick, cellFsSdataOpen's scratch file)

// The SDK's towlower is an inline over FreeBSD's rune tables (__getCurrentRuneLocale), which the console's
// libraries lack: ASCII and Latin-1 letters fold here (the renderer compares its menu's labels).
static unsigned fold_case(unsigned c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
    return c;
}

int wcscasecmp(const wchar_t* a, const wchar_t* b) {
    for (;; a++, b++) {
        const unsigned x = fold_case((unsigned)*a), y = fold_case((unsigned)*b);
        if (x != y || !x) return (int)x - (int)y;
    }
}

int wcsncasecmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (; n; n--, a++, b++) {
        const unsigned x = fold_case((unsigned)*a), y = fold_case((unsigned)*b);
        if (x != y || !x) return (int)x - (int)y;
    }
    return 0;
}

// UTC broken-down time to seconds since 1970 (days from the civil date: Howard Hinnant's algorithm)
time_t timegm(struct tm* tm) {
    long long y = tm->tm_year + 1900LL, m = tm->tm_mon;
    y += m / 12;
    m %= 12;
    if (m < 0) {
        m += 12;
        y--;
    }
    m += 1;            // 1..12
    y -= m <= 2;       // the year starts in March
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const long long yoe = y - era * 400;
    const long long doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + tm->tm_mday - 1;
    const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long long days = era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec);
}

// The SDK's stubs have these only in libraries a title does not get: readlink in libkernel_sys (a system
// process's libkernel), fnmatch, isatty and mkstemp in libScePosixForWebKit (the browser's). Linked from there,
// the title started with them NULL: v00.01 called readlink("/proc/self/exe") (ascension_defaults.cpp) at
// address 0. ps5-link.sh now links against the title's libraries only.

ssize_t readlink(const char* path, char* buf, size_t size) {
    (void)path;
    (void)buf;
    (void)size;
    errno = ENOENT;   // no /proc, no symbolic links the game needs
    return -1;
}

int isatty(int fd) {
    (void)fd;
    errno = ENOTTY;
    return 0;
}

int mkstemp(char* tmpl) {
    static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    static unsigned counter;
    const size_t n = strlen(tmpl);
    if (n < 6 || strcmp(tmpl + n - 6, "XXXXXX") != 0) {
        errno = EINVAL;
        return -1;
    }
    for (int attempt = 0; attempt < 100; attempt++) {
        unsigned long long r = mono_us() * 6364136223846793005ull +
                               __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED) * 1442695040888963407ull;
        for (int i = 0; i < 6; i++) {
            tmpl[n - 6 + i] = chars[r % 62];
            r /= 62;
        }
        const int fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    errno = EEXIST;
    return -1;
}

// fnmatch (FreeBSD's flags): * ? [...] (! or ^ negates, ranges), \ escapes, FNM_PATHNAME, FNM_PERIOD,
// FNM_LEADING_DIR, FNM_CASEFOLD
static int fnm_fold(int c, int flags) {
#ifdef FNM_CASEFOLD
    if ((flags & FNM_CASEFOLD) && c >= 'A' && c <= 'Z') return c + 32;
#endif
    (void)flags;
    return c;
}

static int fnm_leading_period(const char* s, const char* s0, int flags) {
    return *s == '.' && (flags & FNM_PERIOD) && (s == s0 || ((flags & FNM_PATHNAME) && s[-1] == '/'));
}

// 1 matched (*pp past the ']'), 0 not, -1 no closing ']' (the '[' is an ordinary character)
static int fnm_class(const char** pp, int c, int flags) {
    const char* p = *pp;
    int negate = 0, ok = 0, first = 1;
    if (*p == '!' || *p == '^') {
        negate = 1;
        p++;
    }
    while (*p && (first || *p != ']')) {
        first = 0;
        int lo = (unsigned char)*p++;
        if (lo == '\\' && !(flags & FNM_NOESCAPE) && *p) lo = (unsigned char)*p++;
        int hi = lo;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            hi = (unsigned char)*p++;
            if (hi == '\\' && !(flags & FNM_NOESCAPE) && *p) hi = (unsigned char)*p++;
        }
        if (fnm_fold(c, flags) >= fnm_fold(lo, flags) && fnm_fold(c, flags) <= fnm_fold(hi, flags)) ok = 1;
    }
    if (*p != ']') return -1;
    *pp = p + 1;
    return ok != negate;
}

static int fnm_match(const char* p, const char* s, const char* s0, int flags) {
    for (;;) {
        const int pc = (unsigned char)*p;
        if (pc == 0) return (*s == 0 || ((flags & FNM_LEADING_DIR) && *s == '/')) ? 0 : FNM_NOMATCH;
        if (pc == '*') {
            while (*p == '*') p++;
            if (fnm_leading_period(s, s0, flags)) return FNM_NOMATCH;
            for (;;) {
                if (fnm_match(p, s, s0, flags) == 0) return 0;
                if (!*s || (*s == '/' && (flags & FNM_PATHNAME))) return FNM_NOMATCH;
                s++;
            }
        }
        if (!*s) return FNM_NOMATCH;
        if (*s == '/' && (flags & FNM_PATHNAME) && pc != '/') return FNM_NOMATCH;
        if (pc == '?') {
            if (fnm_leading_period(s, s0, flags)) return FNM_NOMATCH;
            p++;
            s++;
            continue;
        }
        if (pc == '[') {
            if (fnm_leading_period(s, s0, flags)) return FNM_NOMATCH;
            const char* q = p + 1;
            const int r = fnm_class(&q, (unsigned char)*s, flags);
            if (r == 0) return FNM_NOMATCH;
            if (r > 0) {
                p = q;
                s++;
                continue;
            }
        }
        int lit = pc;
        if (pc == '\\' && !(flags & FNM_NOESCAPE) && p[1]) lit = (unsigned char)*++p;
        if (fnm_fold(lit, flags) != fnm_fold((unsigned char)*s, flags)) return FNM_NOMATCH;
        p++;
        s++;
    }
}

int fnmatch(const char* pattern, const char* string, int flags) {
    return fnm_match(pattern, string, string, flags);
}

// --- A working directory of the app's own ---------------------------------------------------------------
//
// A PS5 title may not chdir (EPERM: v00.07's "[ps4] chdir /data/GOWA: Operation not permitted"), and the runtime
// spells many paths relative to the folder the shell chdirs to: the saves (./gamedata/dev_hdd0/...: v00.07 could
// not make the game's profile), cellFs's /dev_flash, /app_home and /dev_usb mappings, the renderer's scratch\...
// caches, the trophy cache. ps4-kit made every path absolute on the PS4 (ps4_fileat.cpp); here chdir only records
// the folder, and these calls (--wrap, ps5.cmake) put it in front of a relative path, '\' read as '/', "." and ".."
// resolved by name.
static char s_cwd[512];

static void path_normalize(char* p) {   // an absolute path: "//", "/./" and "x/.." taken out
    char* out = p;
    const char* in = p;
    while (*in) {
        if (in[0] == '/') {
            while (in[1] == '/') in++;
            if (in[1] == '.' && (in[2] == '/' || !in[2])) { in += 2; continue; }
            if (in[1] == '.' && in[2] == '.' && (in[3] == '/' || !in[3])) {
                while (out > p && *--out != '/') {
                }
                in += 3;
                continue;
            }
        }
        *out++ = *in++;
    }
    if (out == p) *out++ = '/';
    *out = 0;
}

static const char* kit_path(const char* in, char* buf, size_t size) {
    if (!in || !*in) return in;
    const int relative = in[0] != '/' && in[0] != '\\';
    if (!relative && !strchr(in, '\\')) return in;
    if (relative && !s_cwd[0] && !strchr(in, '\\')) return in;
    size_t n = 0;
    if (relative && s_cwd[0]) {
        n = strlen(s_cwd);
        if (n + 2 >= size) return in;
        memcpy(buf, s_cwd, n);
        buf[n++] = '/';
    }
    for (const char* p = in; *p && n + 1 < size; p++) buf[n++] = *p == '\\' ? '/' : *p;
    buf[n] = 0;
    if (buf[0] == '/') path_normalize(buf);
    return buf;
}

size_t ps5_kit_kobj_free(void);   /* ps5_kobj.c */
void ps5_kobj_file(int dir, uintptr_t ra, size_t before);
int __real_open(const char* path, int flags, ...);
FILE* __real_fopen(const char* path, const char* mode);
FILE* __real_freopen(const char* path, const char* mode, FILE* f);
int __real_stat(const char* path, struct stat* st);
int __real_lstat(const char* path, struct stat* st);
int __real_mkdir(const char* path, mode_t mode);
int __real_rmdir(const char* path);
int __real_unlink(const char* path);
int __real_remove(const char* path);
int __real_rename(const char* from, const char* to);
DIR* __real_opendir(const char* path);
int __real_access(const char* path, int mode);
int __real_truncate(const char* path, off_t length);
char* __real_realpath(const char* path, char* resolved);
int __real_chdir(const char* path);
char* __real_getcwd(char* buf, size_t size);

// PS5_MPROTECT_STATS=1 (v00.60, diagnostic, off by default): every mprotect / sceKernelMprotect timed with rdtsc and
// its caller (return address) counted; every 5 s a "[mprotect]" line: calls, total and longest ms, and the callers
// that took the most time (addresses in the loaded image: subtract the load bias, as the profile tools do).
int __real_mprotect(void* addr, size_t len, int prot);
int32_t __real_sceKernelMprotect(const void* addr, size_t len, int prot);
#define MPS_SLOTS 64
static int s_mps_on = -1;
static uint64_t s_mps_last_print;
static struct { uintptr_t caller; uint64_t calls, ticks; } s_mps[MPS_SLOTS];
static uint64_t s_mps_calls, s_mps_ticks, s_mps_max, s_mps_lost;
static int mps_enabled(void) {
    if (s_mps_on < 0) {
        const char* e = getenv("PS5_MPROTECT_STATS");
        s_mps_on = e && *e == '1';
    }
    return s_mps_on;
}
static void mps_note(uintptr_t caller, uint64_t ticks) {
    __atomic_fetch_add(&s_mps_calls, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&s_mps_ticks, ticks, __ATOMIC_RELAXED);
    uint64_t m = __atomic_load_n(&s_mps_max, __ATOMIC_RELAXED);
    while (ticks > m && !__atomic_compare_exchange_n(&s_mps_max, &m, ticks, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    unsigned h = (unsigned)((caller >> 2) * 2654435761u) % MPS_SLOTS;
    for (int i = 0; i < MPS_SLOTS; i++, h = (h + 1) % MPS_SLOTS) {
        uintptr_t c = __atomic_load_n(&s_mps[h].caller, __ATOMIC_RELAXED);
        if (c == 0) {
            uintptr_t z = 0;
            if (__atomic_compare_exchange_n(&s_mps[h].caller, &z, caller, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) c = caller;
            else c = z;
        }
        if (c == caller) {
            __atomic_fetch_add(&s_mps[h].calls, 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&s_mps[h].ticks, ticks, __ATOMIC_RELAXED);
            break;
        }
        if (i == MPS_SLOTS - 1) __atomic_fetch_add(&s_mps_lost, 1, __ATOMIC_RELAXED);
    }
    const uint64_t now = __builtin_ia32_rdtsc();
    const uint64_t hz = sceKernelGetTscFrequency();
    uint64_t last = __atomic_load_n(&s_mps_last_print, __ATOMIC_RELAXED);
    if (last == 0) { __atomic_compare_exchange_n(&s_mps_last_print, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (hz == 0 || now - last < 5 * hz) return;
    if (!__atomic_compare_exchange_n(&s_mps_last_print, &last, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    const double ms = 1000.0 / (double)hz;
    const uint64_t n = __atomic_exchange_n(&s_mps_calls, 0, __ATOMIC_RELAXED);
    const uint64_t t = __atomic_exchange_n(&s_mps_ticks, 0, __ATOMIC_RELAXED);
    const uint64_t mx = __atomic_exchange_n(&s_mps_max, 0, __ATOMIC_RELAXED);
    // the top 6 callers by time this window (counts reset; slots kept)
    uintptr_t tc[6] = {0}; uint64_t tn[6] = {0}, tt[6] = {0};
    for (int i = 0; i < MPS_SLOTS; i++) {
        const uintptr_t c = __atomic_load_n(&s_mps[i].caller, __ATOMIC_RELAXED);
        if (!c) continue;
        const uint64_t cn = __atomic_exchange_n(&s_mps[i].calls, 0, __ATOMIC_RELAXED);
        const uint64_t ct = __atomic_exchange_n(&s_mps[i].ticks, 0, __ATOMIC_RELAXED);
        for (int k = 0; k < 6; k++)
            if (ct > tt[k]) {
                for (int j = 5; j > k; j--) { tc[j] = tc[j - 1]; tn[j] = tn[j - 1]; tt[j] = tt[j - 1]; }
                tc[k] = c; tn[k] = cn; tt[k] = ct; break;
            }
    }
    fprintf(stderr, "[mprotect] per 5s: %llu calls, %.1f ms (longest %.2f ms); by caller: "
                    "%#lx %llu/%.1f, %#lx %llu/%.1f, %#lx %llu/%.1f, %#lx %llu/%.1f, %#lx %llu/%.1f, %#lx %llu/%.1f; lost %llu\n",
            (unsigned long long)n, t * ms, mx * ms,
            (unsigned long)tc[0], (unsigned long long)tn[0], tt[0] * ms, (unsigned long)tc[1], (unsigned long long)tn[1], tt[1] * ms,
            (unsigned long)tc[2], (unsigned long long)tn[2], tt[2] * ms, (unsigned long)tc[3], (unsigned long long)tn[3], tt[3] * ms,
            (unsigned long)tc[4], (unsigned long long)tn[4], tt[4] * ms, (unsigned long)tc[5], (unsigned long long)tn[5], tt[5] * ms,
            (unsigned long long)__atomic_load_n(&s_mps_lost, __ATOMIC_RELAXED));
}
__attribute__((noinline)) int __wrap_mprotect(void* addr, size_t len, int prot) {
    if (!mps_enabled()) return __real_mprotect(addr, len, prot);
    const uint64_t t0 = __builtin_ia32_rdtsc();
    const int r = __real_mprotect(addr, len, prot);
    mps_note((uintptr_t)__builtin_return_address(0), __builtin_ia32_rdtsc() - t0);
    return r;
}
__attribute__((noinline)) int32_t __wrap_sceKernelMprotect(const void* addr, size_t len, int prot) {
    if (!mps_enabled()) return __real_sceKernelMprotect(addr, len, prot);
    const uint64_t t0 = __builtin_ia32_rdtsc();
    const int32_t r = __real_sceKernelMprotect(addr, len, prot);
    mps_note((uintptr_t)__builtin_return_address(0) | 1, __builtin_ia32_rdtsc() - t0);   // low bit: the sceKernel call
    return r;
}

int __wrap_open(const char* path, int flags, ...) {
    int mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    char b[1024];
    return __real_open(kit_path(path, b, sizeof b), flags, mode);
}
FILE* __wrap_fopen(const char* path, const char* mode) {
    char b[1024];
#if defined(GOWA_KOBJ_WIDE)
    const size_t before = ps5_kit_kobj_free();
    FILE* f = __real_fopen(kit_path(path, b, sizeof b), mode);
    ps5_kobj_file(0, (uintptr_t)__builtin_return_address(0), before);
    return f;
#else
    return __real_fopen(kit_path(path, b, sizeof b), mode);
#endif
}
FILE* __wrap_freopen(const char* path, const char* mode, FILE* f) {
    char b[1024];
    return __real_freopen(path ? kit_path(path, b, sizeof b) : path, mode, f);
}
int __wrap_stat(const char* path, struct stat* st) {
    char b[1024];
    return __real_stat(kit_path(path, b, sizeof b), st);
}
int __wrap_lstat(const char* path, struct stat* st) {
    char b[1024];
    return __real_lstat(kit_path(path, b, sizeof b), st);
}
int __wrap_mkdir(const char* path, mode_t mode) {
    char b[1024];
    return __real_mkdir(kit_path(path, b, sizeof b), mode);
}
int __wrap_rmdir(const char* path) {
    char b[1024];
    return __real_rmdir(kit_path(path, b, sizeof b));
}
int __wrap_unlink(const char* path) {
    char b[1024];
    return __real_unlink(kit_path(path, b, sizeof b));
}
int __wrap_remove(const char* path) {
    char b[1024];
    return __real_remove(kit_path(path, b, sizeof b));
}
int __wrap_rename(const char* from, const char* to) {
    char a[1024], b[1024];
    return __real_rename(kit_path(from, a, sizeof a), kit_path(to, b, sizeof b));
}
DIR* __wrap_opendir(const char* path) {
    char b[1024];
#if defined(GOWA_KOBJ_WIDE)
    const size_t before = ps5_kit_kobj_free();
    DIR* d = __real_opendir(kit_path(path, b, sizeof b));
    ps5_kobj_file(1, (uintptr_t)__builtin_return_address(0), before);
    return d;
#else
    return __real_opendir(kit_path(path, b, sizeof b));
#endif
}
int __wrap_access(const char* path, int mode) {
    char b[1024];
    return __real_access(kit_path(path, b, sizeof b), mode);
}
int __wrap_truncate(const char* path, off_t length) {
    char b[1024];
    return __real_truncate(kit_path(path, b, sizeof b), length);
}
char* __wrap_realpath(const char* path, char* resolved) {
    char b[1024];
    return __real_realpath(kit_path(path, b, sizeof b), resolved);
}
int __wrap_chdir(const char* path) {
    char b[1024];
    const char* p = kit_path(path, b, sizeof b);
    if (!p || p[0] != '/') {   // relative with no folder yet: from the root
        snprintf(b, sizeof b, "/%s", path ? path : "");
        path_normalize(b);
        p = b;
    }
    struct stat st;
    if (__real_stat(p, &st) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    snprintf(s_cwd, sizeof s_cwd, "%s", p);
    const size_t n = strlen(s_cwd);
    if (n > 1 && s_cwd[n - 1] == '/') s_cwd[n - 1] = 0;
    (void)__real_chdir(s_cwd);   // refused on the PS5; tried all the same
    return 0;
}
char* __wrap_getcwd(char* buf, size_t size) {
    if (!s_cwd[0]) return __real_getcwd(buf, size);
    const size_t n = strlen(s_cwd);
    if (!buf) {
        if (!size) size = n + 1;
        buf = (char*)malloc(size);
        if (!buf) return NULL;
    }
    if (n + 1 > size) {
        errno = ERANGE;
        return NULL;
    }
    memcpy(buf, s_cwd, n + 1);
    return buf;
}

// --- The log: asynchronous ----------------------------------------------------------------------------
//
// Every printf, vprintf, puts, putchar, perror and every fprintf, vfprintf, fputs, fputc, fwrite to stdout or stderr
// in the eboot (the game, ps3kit, vkd3d, RADV, FFmpeg: --wrap, ps5.cmake) is formatted on its own thread, copied into
// a 4 MiB ring under a mutex held for the copy, and written to the log file by one thread of the kit's. On the PS5
// those calls went through the C library's stream lock, one write() a line: v00.06's stack samples had the RSX
// walker and two SPU workers blocked in printf for over 10 s while the game idled. A full ring drops what does not
// fit (counted; never a wait). Until ps5_kit_log_open the calls go to the C library as they are.
#define LOG_RING (4u << 20)
static char s_log_ring[LOG_RING];
static unsigned long long s_log_head, s_log_tail;   // bytes ever put in / written out
static unsigned long long s_log_dropped, s_log_writes, s_log_slowest_us;
static pthread_mutex_t s_log_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_log_cv = PTHREAD_COND_INITIALIZER;
static int s_log_fd = -1;
static int s_log_writing;  // the writer has taken bytes that are not in the file yet (under s_log_lock)
static FILE* s_log_file;   // the stream stdout/stderr point at (the shell's fdopen): what counts as "the log"

int __real_vfprintf(FILE* f, const char* fmt, va_list ap);
int __real_fputs(const char* s, FILE* f);
int __real_fputc(int c, FILE* f);
size_t __real_fwrite(const void* p, size_t size, size_t n, FILE* f);

static int is_log(FILE* f) {
    return s_log_fd >= 0 && f && (f == s_log_file || f == stdout || f == stderr);
}

static void log_put(const char* p, size_t n) {
    if (!n) return;
    pthread_mutex_lock(&s_log_lock);
    const unsigned long long used = s_log_head - s_log_tail;
    if (used + n > LOG_RING) {
        s_log_dropped += n;
    } else {
        const size_t at = (size_t)(s_log_head % LOG_RING), first = n < LOG_RING - at ? n : LOG_RING - at;
        memcpy(s_log_ring + at, p, first);
        if (first < n) memcpy(s_log_ring, p + first, n - first);
        s_log_head += n;
        if (used < 4096 && used + n >= 4096) pthread_cond_signal(&s_log_cv);   // a burst: write soon
    }
    pthread_mutex_unlock(&s_log_lock);
}

static int log_vformat(const char* fmt, va_list ap) {
    char stack[2048];
    va_list copy;
    va_copy(copy, ap);
    const int n = vsnprintf(stack, sizeof stack, fmt, copy);
    va_end(copy);
    if (n < 0) return n;
    if ((size_t)n < sizeof stack) {
        log_put(stack, (size_t)n);
        return n;
    }
    char* big = (char*)malloc((size_t)n + 1);
    if (!big) return -1;
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    log_put(big, (size_t)n);
    free(big);
    return n;
}

// v00.89: the log has a size cap. v00.88's ran for days and a print whose "first 16" counter had wrapped (a signed
// int past 2^31: [spu-int] TAKEN at every SPU interrupt) grew it to 41 GB; the console's data drive filled and the
// game's save was cut short. GOWA_LOG_CAP_MB (env.txt; default 256, 0 = no cap): at the cap the file keeps its first
// part (the boot: up to 8 MiB) and goes on from there, after a line that says so; the newest lines are never lost.
static unsigned long long s_log_file_bytes, s_log_cuts;

static unsigned long long log_cap_bytes(void) {
    const char* e = getenv("GOWA_LOG_CAP_MB");
    if (!e || !*e) return 256ull << 20;
    return strtoull(e, NULL, 10) << 20;
}

static void log_cap_check(size_t n) {
    const unsigned long long cap = log_cap_bytes();
    if (!cap || s_log_file_bytes + n <= cap) return;
    const unsigned long long keep = cap / 4 < (8ull << 20) ? cap / 4 : (8ull << 20);
    if (s_log_file_bytes <= keep) return;
    if (ftruncate(s_log_fd, (off_t)keep) != 0 || lseek(s_log_fd, (off_t)keep, SEEK_SET) != (off_t)keep) return;
    s_log_file_bytes = keep;
    s_log_cuts++;
    char m[320];
    const int k = snprintf(m, sizeof m,
                           "\n[log] ---- the log reached its cap of %llu MiB (GOWA_LOG_CAP_MB in env.txt; 0 = no cap): "
                           "all after the first %llu MiB was cut and it goes on here (cut %llu times so far) ----\n",
                           cap >> 20, keep >> 20, s_log_cuts);
    if (k > 0 && write(s_log_fd, m, (size_t)k) == k) s_log_file_bytes += (unsigned long long)k;
}

static void* log_writer(void* arg) {
    (void)arg;
    ps4_kit_name_thread("gowa log writer");
    static char chunk[256 * 1024];
    for (;;) {
        pthread_mutex_lock(&s_log_lock);
        if (s_log_head == s_log_tail) {
            struct timespec dl;
            clock_gettime(CLOCK_REALTIME, &dl);
            dl.tv_nsec += 100000000L;   // at least every 100 ms
            if (dl.tv_nsec >= 1000000000L) {
                dl.tv_nsec -= 1000000000L;
                dl.tv_sec++;
            }
            pthread_cond_timedwait(&s_log_cv, &s_log_lock, &dl);
        }
        size_t n = (size_t)(s_log_head - s_log_tail);
        if (n > sizeof chunk) n = sizeof chunk;
        const size_t at = (size_t)(s_log_tail % LOG_RING), first = n < LOG_RING - at ? n : LOG_RING - at;
        memcpy(chunk, s_log_ring + at, first);
        if (first < n) memcpy(chunk + first, s_log_ring, n - first);
        s_log_tail += n;
        s_log_writing = n != 0;
        pthread_mutex_unlock(&s_log_lock);
        {   // v00.40: the placement sweep, every second for the first two minutes (the game makes most of its
            // threads while it starts), then every two (a kern.proc.all look, ~1-2 MB)
            static unsigned long long first_us, next_us;
            const unsigned long long now = mono_us();
            if (!first_us) first_us = now;
            if (now >= next_us) {
                pin_sweep();
                next_us = now + (now - first_us < 120000000ull ? 1000000ull : 2000000ull);
            }
        }
        if (n) {
            const unsigned long long t0 = mono_us();
            log_cap_check(n);
            size_t done = 0;
            while (done < n) {
                const ssize_t w = write(s_log_fd, chunk + done, n - done);
                if (w <= 0) break;
                done += (size_t)w;
            }
            s_log_file_bytes += done;
            const unsigned long long took = mono_us() - t0;
            s_log_writes++;
            if (took > s_log_slowest_us) s_log_slowest_us = took;
            pthread_mutex_lock(&s_log_lock);
            s_log_writing = 0;
            pthread_mutex_unlock(&s_log_lock);
        }
    }
    return NULL;
}

// What is still in the ring goes into the file before the C library closes it: a title that ended by itself in its first
// 100 ms left an empty gowa.log, and with it the reason was gone. Half a second at the most.
static void log_drain(void) {
    if (s_log_fd < 0) return;
    for (int i = 0; i < 100; i++) {
        pthread_mutex_lock(&s_log_lock);
        const int done = s_log_head == s_log_tail && !s_log_writing;
        if (!done) pthread_cond_signal(&s_log_cv);
        pthread_mutex_unlock(&s_log_lock);
        if (done) return;
        usleep(5000);
    }
}

// The shell's log file (its descriptor stays the kit's; `file` is the stream it gave stdout and stderr).
void ps5_kit_log_open(int fd, FILE* file) {
    s_log_file = file;
    __atomic_store_n(&s_log_fd, fd, __ATOMIC_RELEASE);
    pthread_t th;
    if (pthread_create(&th, NULL, log_writer, NULL) == 0) {
        pthread_detach(th);
        atexit(log_drain);
    }
}

// The title cannot start: the reason as a notification on the screen, in the boot trace and in the log, then the shell is
// asked to close the title. A PS5 title may not end its own process: _exit, and with it exit() and a return from main, is
// refused with SIGSYS, and the console then shows a crash with "signal 4" that says nothing about the reason.
int32_t sceKernelSendNotificationRequest(int32_t device, void* request, size_t size, int32_t blocking);
int sceSystemServiceLoadExec(const char* path, char* const argv[]);
__attribute__((noreturn)) void ps5_kit_stop(const char* why) {
    static struct {   // libkernel's request: the text at byte 45, 3120 bytes in all
        char head[45];
        char message[3075];
    } n;
    _Static_assert(sizeof n == 3120, "the notification request's size");
    ps4_boot_tracef("the title stops: %s", why);
    memset(&n, 0, sizeof n);
    memset(n.head + 16, 0xff, 4);   // the target: everybody (-1)
    snprintf(n.message, 1024, "God of War: Ascension cannot start. %s", why);
    sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
    log_drain();
    usleep(500000);
    sceSystemServiceLoadExec("exit", NULL);
    for (int i = 0; i < 100; i++) usleep(100000);   // the shell ends the process meanwhile
    _exit(1);
}

void ps5_kit_log_report(char* out, size_t size) {
    snprintf(out, size, "log: %llu KiB written in %llu writes (slowest %.1f ms), %llu KiB waiting, %llu bytes dropped; "
             "file %llu MiB (cut at the cap %llu times)",
             s_log_tail >> 10, s_log_writes, s_log_slowest_us / 1000.0, (s_log_head - s_log_tail) >> 10,
             s_log_dropped, s_log_file_bytes >> 20, s_log_cuts);
}

// The crash handler's last word: what the ring still holds, straight to the file (no lock: the crash may hold it).
static void log_flush_raw(void) {
    if (s_log_fd < 0) return;
    unsigned long long tail = s_log_tail;
    const unsigned long long head = s_log_head;
    if (head - tail > LOG_RING) tail = head - LOG_RING;
    while (tail < head) {
        const size_t at = (size_t)(tail % LOG_RING);
        size_t n = (size_t)(head - tail);
        if (n > LOG_RING - at) n = LOG_RING - at;
        if (write(s_log_fd, s_log_ring + at, n) <= 0) break;
        tail += n;
    }
}

int __wrap_vfprintf(FILE* f, const char* fmt, va_list ap) {
    return is_log(f) ? log_vformat(fmt, ap) : __real_vfprintf(f, fmt, ap);
}
int __wrap_fprintf(FILE* f, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const int r = __wrap_vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
int __wrap_vprintf(const char* fmt, va_list ap) { return __wrap_vfprintf(stdout, fmt, ap); }
int __wrap_printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const int r = __wrap_vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}
int __wrap_fputs(const char* s, FILE* f) {
    if (!is_log(f)) return __real_fputs(s, f);
    log_put(s, strlen(s));
    return 1;
}
int __wrap_puts(const char* s) {
    if (!is_log(stdout)) {
        if (__real_fputs(s, stdout) == EOF || __real_fputc('\n', stdout) == EOF) return EOF;
        return 1;
    }
    const size_t n = strlen(s);
    char line[1024];
    if (n + 1 <= sizeof line) {
        memcpy(line, s, n);
        line[n] = '\n';
        log_put(line, n + 1);
    } else {
        log_put(s, n);
        log_put("\n", 1);
    }
    return 1;
}
int __wrap_fputc(int c, FILE* f) {
    if (!is_log(f)) return __real_fputc(c, f);
    const char ch = (char)c;
    log_put(&ch, 1);
    return (unsigned char)c;
}
int __wrap_putchar(int c) { return __wrap_fputc(c, stdout); }
size_t __wrap_fwrite(const void* p, size_t size, size_t n, FILE* f) {
    if (!is_log(f)) return __real_fwrite(p, size, n, f);
    log_put((const char*)p, size * n);
    return n;
}
void __wrap_perror(const char* s) {
    const int e = errno;
    if (s && *s) __wrap_fprintf(stderr, "%s: %s\n", s, strerror(e));
    else __wrap_fprintf(stderr, "%s\n", strerror(e));
}

// An unnamed scratch file in the data folder (removed from it at once; gone when closed)
FILE* tmpfile(void) {
    static unsigned counter;
    char path[220];
    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof path, "%s/tmp-%d-%u.tmp", ps5_kit_data_dir(), (int)getpid(),
                 __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED));
        const int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return NULL;
        }
        unlink(path);
        FILE* f = fdopen(fd, "w+b");
        if (!f) close(fd);
        return f;
    }
    return NULL;
}

// --- The crash log ---------------------------------------------------------------------------------
//
// <data>/crash.log, written with write() only (no stdio, no heap: the crash may be in either). The code
// addresses come from the stack words that point into the eboot's code: below the start of .eh_frame_hdr,
// which the title's linker script puts right after the code (__eh_frame_hdr_start, PS5_Vulkan's
// ps5-pie-unwind.ld). Subtract the load bias, eh_frame_hdr's address here minus its address in the linked
// ELF (llvm-readelf -S), and llvm-symbolizer names them (scripts/ps5/symbolize-crash.py).

extern const char __eh_frame_hdr_start[] __attribute__((weak));

static char s_crash_path[200];
static int s_probe_pipe[2] = {-1, -1};
static struct sigaction s_old[32];
static volatile int s_in_crash;

static char* put_str(char* p, char* end, const char* s) {
    while (*s && p < end) *p++ = *s++;
    return p;
}
static char* put_hex(char* p, char* end, uint64_t v) {
    static const char digits[] = "0123456789abcdef";
    char tmp[18];
    int n = 0;
    do {
        tmp[n++] = digits[v & 15];
        v >>= 4;
    } while (v && n < 16);
    p = put_str(p, end, "0x");
    while (n && p < end) *p++ = tmp[--n];
    return p;
}
static char* put_dec(char* p, char* end, long long v) {
    char tmp[24];
    int n = 0;
    unsigned long long u = v < 0 ? (unsigned long long)(-v) : (unsigned long long)v;
    do {
        tmp[n++] = (char)('0' + u % 10);
        u /= 10;
    } while (u && n < 20);
    if (v < 0 && p < end) *p++ = '-';
    while (n && p < end) *p++ = tmp[--n];
    return p;
}

// Can this 16 KiB page be read? A write() from it into a pipe fails with EFAULT instead of faulting.
static int page_readable(uintptr_t page) {
    if (s_probe_pipe[1] < 0) return 0;
    if (write(s_probe_pipe[1], (const void*)page, 1) != 1) return 0;
    char c;
    (void)!read(s_probe_pipe[0], &c, 1);
    return 1;
}

static void crash_handler(int sig, siginfo_t* si, void* ctx) {
    if (__atomic_exchange_n(&s_in_crash, 1, __ATOMIC_ACQ_REL)) {
        // a second crash while the first is written: let it end the process
        signal(sig, SIG_DFL);
        return;
    }
    const ucontext_t* uc = (const ucontext_t*)ctx;
    const mcontext_t* m = &uc->uc_mcontext;
    static char buf[16384];
    char* p = buf;
    char* const end = buf + sizeof buf - 2;
    p = put_str(p, end, "== crash: signal ");
    p = put_dec(p, end, sig);
    p = put_str(p, end, " code ");
    p = put_dec(p, end, si ? si->si_code : 0);
    p = put_str(p, end, " at ");
    p = put_hex(p, end, si ? (uint64_t)(uintptr_t)si->si_addr : 0);
    p = put_str(p, end, "\nthread ");
    p = put_hex(p, end, (uint64_t)(uintptr_t)pthread_self());
    p = put_str(p, end, "\nimage: eh_frame_hdr at ");
    p = put_hex(p, end, (uint64_t)(uintptr_t)__eh_frame_hdr_start);
    p = put_str(p, end, " (the load bias: this minus .eh_frame_hdr's address in the ELF)\n");
    const struct {
        const char* name;
        uint64_t value;
    } regs[] = {
        {"rip", (uint64_t)m->mc_rip}, {"rsp", (uint64_t)m->mc_rsp}, {"rbp", (uint64_t)m->mc_rbp},
        {"rax", (uint64_t)m->mc_rax}, {"rbx", (uint64_t)m->mc_rbx}, {"rcx", (uint64_t)m->mc_rcx},
        {"rdx", (uint64_t)m->mc_rdx}, {"rsi", (uint64_t)m->mc_rsi}, {"rdi", (uint64_t)m->mc_rdi},
        {"r8", (uint64_t)m->mc_r8},   {"r9", (uint64_t)m->mc_r9},   {"r10", (uint64_t)m->mc_r10},
        {"r11", (uint64_t)m->mc_r11}, {"r12", (uint64_t)m->mc_r12}, {"r13", (uint64_t)m->mc_r13},
        {"r14", (uint64_t)m->mc_r14}, {"r15", (uint64_t)m->mc_r15}, {"rflags", (uint64_t)m->mc_rflags},
    };
    for (unsigned i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        p = put_str(p, end, regs[i].name);
        p = put_str(p, end, " ");
        p = put_hex(p, end, regs[i].value);
        p = put_str(p, end, (i % 3 == 2) ? "\n" : "  ");
    }
    p = put_str(p, end, "\ncode addresses on the stack (rip first):\n  ");
    p = put_hex(p, end, (uint64_t)m->mc_rip);
    p = put_str(p, end, "\n");
    const uintptr_t code_end = (uintptr_t)__eh_frame_hdr_start;
    const uintptr_t code_start = code_end > ((uintptr_t)1 << 30) ? code_end - ((uintptr_t)1 << 30) : 0;
    uintptr_t sp = (uintptr_t)m->mc_rsp & ~(uintptr_t)7;
    int found = 0;
    uintptr_t checked_page = 0;
    for (unsigned k = 0; k < 16384 && found < 48 && code_end; k++, sp += 8) {
        const uintptr_t page = sp & ~(uintptr_t)0x3fff;
        if (page != checked_page) {
            if (!page_readable(page)) break;
            checked_page = page;
        }
        const uint64_t v = *(const uint64_t*)sp;
        if (v >= code_start && v < code_end) {
            p = put_str(p, end, "  ");
            p = put_hex(p, end, v);
            p = put_str(p, end, "  [rsp+");
            p = put_hex(p, end, (uint64_t)(sp - ((uintptr_t)m->mc_rsp & ~(uintptr_t)7)));
            p = put_str(p, end, "]\n");
            found++;
        }
    }
    *p++ = '\n';
    const int fd = open(s_crash_path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        (void)!write(fd, buf, (size_t)(p - buf));
        close(fd);
    }
    log_flush_raw();   // what the log ring still holds, then the report into the log as well
    if (s_log_fd >= 0) (void)!write(s_log_fd, buf, (size_t)(p - buf));
    *p = 0;
    sceKernelDebugOutText(0, buf);
    // the system's own handling next: the console's crash report and the end of the process
    if (sig > 0 && sig < 32) sigaction(sig, &s_old[sig], NULL);
    else signal(sig, SIG_DFL);
    s_in_crash = 0;
    if (sig == SIGABRT) raise(sig);
}

// --- Stack samples of the registered threads ---------------------------------------------------------
//
// SIGRTMIN+6 to each: its handler, on that thread, keeps the code address it was at and the eboot's code
// addresses on its stack (the same scan as the crash report). dump_threads prints them with the image's
// eh_frame_hdr address: scripts/ps5/symbolize-crash.py names the "  0x..." lines.
#define SAMPLE_SIGNAL (SIGRTMIN + 6)

static void sample_thread_signal(int sig, siginfo_t* si, void* ctx) {
    (void)sig;
    (void)si;
    const int saved = errno;
    struct kit_thread* t = t_self;
    if (t) {
        const ucontext_t* uc = (const ucontext_t*)ctx;
        t->rip = (uint64_t)uc->uc_mcontext.mc_rip;
        t->rsp = (uint64_t)uc->uc_mcontext.mc_rsp;
        const uintptr_t code_end = (uintptr_t)__eh_frame_hdr_start;
        const uintptr_t code_start = code_end > ((uintptr_t)1 << 30) ? code_end - ((uintptr_t)1 << 30) : 0;
        uintptr_t sp = (uintptr_t)t->rsp & ~(uintptr_t)7, checked = 0;
        int n = 0;
        for (unsigned k = 0; k < 4096 && n < KIT_CODE_ADDRS && code_end; k++, sp += 8) {
            const uintptr_t page = sp & ~(uintptr_t)0x3fff;
            if (page != checked) {
                if (!page_readable(page)) break;
                checked = page;
            }
            const uint64_t v = *(const uint64_t*)sp;
            if (v >= code_start && v < code_end) t->code[n++] = v;
        }
        t->ncode = n;
        __atomic_store_n(&t->sampled, 1, __ATOMIC_RELEASE);
    }
    errno = saved;
}

static void dump_threads(int fd, const char* title) {
    static int installed;
    if (!installed) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = sample_thread_signal;
        sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(SAMPLE_SIGNAL, &sa, NULL);
        installed = 1;
    }
    char line[640];
    int n = snprintf(line, sizeof line, "== %s: the app's threads (image eh_frame_hdr at %p; the code addresses: where "
                     "each was, then those on its stack)\n", title ? title : "", (const void*)__eh_frame_hdr_start);
    if (n > 0) (void)!write(fd, line, (size_t)n);
    for (int i = 0; i < KIT_MAX_THREADS; i++) {
        struct kit_thread* t = &s_threads[i];
        if (__atomic_load_n(&t->alive, __ATOMIC_ACQUIRE) != 1) continue;
        __atomic_store_n(&t->sampled, 0, __ATOMIC_RELEASE);
        const int r = pthread_kill(t->self, SAMPLE_SIGNAL);
        int waited = 0;
        while (r == 0 && !__atomic_load_n(&t->sampled, __ATOMIC_ACQUIRE) && waited < 200) {
            struct timespec ts = {0, 1000000};
            nanosleep(&ts, NULL);
            waited++;
        }
        if (r != 0 || !t->sampled) {
            n = snprintf(line, sizeof line, "  thread %6d %-24s no answer (%d)\n", t->tid, t->name[0] ? t->name : "?", r);
            if (n > 0) (void)!write(fd, line, (size_t)n);
            continue;
        }
        n = snprintf(line, sizeof line, "  thread %6d %-24s rip 0x%llx rsp 0x%llx (answered in %d ms)\n", t->tid,
                     t->name[0] ? t->name : "?", (unsigned long long)t->rip, (unsigned long long)t->rsp, waited);
        if (n > 0) (void)!write(fd, line, (size_t)n);
        for (int k = 0; k < t->ncode; k++) {
            n = snprintf(line, sizeof line, "  0x%llx\n", (unsigned long long)t->code[k]);
            if (n > 0) (void)!write(fd, line, (size_t)n);
        }
    }
}

// --- Wake-up latencies (once, from a thread of its own, into the boot trace) --------------------------
static pthread_mutex_t s_wt_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wt_c = PTHREAD_COND_INITIALIZER;
static int s_wt_flag;
static unsigned long long s_wt_woke_us;
static sem_t s_wt_sem;
static volatile unsigned long long s_wt_started_us;

static void* wt_cond_waiter(void* arg) {
    (void)arg;
    pthread_mutex_lock(&s_wt_m);
    while (!s_wt_flag) {
        struct timespec dl;
        clock_gettime(CLOCK_REALTIME, &dl);
        add_ms(&dl, 2000);
        if (pthread_cond_timedwait(&s_wt_c, &s_wt_m, &dl) == ETIMEDOUT) break;
    }
    s_wt_woke_us = mono_us();
    pthread_mutex_unlock(&s_wt_m);
    return NULL;
}
static void* wt_sem_waiter(void* arg) {
    (void)arg;
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    add_ms(&dl, 2000);
    sem_timedwait(&s_wt_sem, &dl);
    s_wt_woke_us = mono_us();
    return NULL;
}
static void* wt_start_probe(void* arg) {
    (void)arg;
    s_wt_started_us = mono_us();
    return NULL;
}

static void* wake_test(void* arg) {
    (void)arg;
    double cond_ms[5], sem_ms[5], start_ms[5];
    sem_init(&s_wt_sem, 0, 0);
    for (int i = 0; i < 5; i++) {
        pthread_t th;
        s_wt_flag = 0;
        pthread_create(&th, NULL, wt_cond_waiter, NULL);
        struct timespec ts = {0, 30000000};
        nanosleep(&ts, NULL);   // let it wait
        pthread_mutex_lock(&s_wt_m);
        s_wt_flag = 1;
        const unsigned long long t0 = mono_us();
        pthread_cond_broadcast(&s_wt_c);
        pthread_mutex_unlock(&s_wt_m);
        pthread_join(th, NULL);
        cond_ms[i] = (double)(s_wt_woke_us - t0) / 1000.0;

        pthread_create(&th, NULL, wt_sem_waiter, NULL);
        nanosleep(&ts, NULL);
        const unsigned long long t1 = mono_us();
        sem_post(&s_wt_sem);
        pthread_join(th, NULL);
        sem_ms[i] = (double)(s_wt_woke_us - t1) / 1000.0;

        s_wt_started_us = 0;
        const unsigned long long t2 = mono_us();
        pthread_create(&th, NULL, wt_start_probe, NULL);
        pthread_join(th, NULL);
        start_ms[i] = (double)(s_wt_started_us - t2) / 1000.0;
    }
    sem_destroy(&s_wt_sem);
    ps4_boot_tracef("wake test: cond broadcast -> waiter %.2f %.2f %.2f %.2f %.2f ms; sem_post -> waiter %.2f %.2f %.2f "
                    "%.2f %.2f ms; pthread_create -> start %.2f %.2f %.2f %.2f %.2f ms",
                    cond_ms[0], cond_ms[1], cond_ms[2], cond_ms[3], cond_ms[4], sem_ms[0], sem_ms[1], sem_ms[2],
                    sem_ms[3], sem_ms[4], start_ms[0], start_ms[1], start_ms[2], start_ms[3], start_ms[4]);
    return NULL;
}

static void install_crash_handler(void) {
    snprintf(s_crash_path, sizeof s_crash_path, "%s/crash.log", ps5_kit_data_dir());
    if (pipe(s_probe_pipe) != 0) s_probe_pipe[0] = s_probe_pipe[1] = -1;
    static char altstack[64 * 1024] __attribute__((aligned(16)));
    stack_t ss;
    memset(&ss, 0, sizeof ss);
    ss.ss_sp = altstack;
    ss.ss_size = sizeof altstack;
    sigaltstack(&ss, NULL);
    static const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS};
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = crash_handler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(sigs[i], &sa, &s_old[sigs[i]]);
    }
}

// --- Native thread-locals (v00.10) ---------------------------------------------------------------------
// Up to v00.09 the PS5 build compiled thread-locals with -femulated-tls (every access a call to
// __emutls_get_address and libkernel's pthread_getspecific: ~10% of the CPU time). Native ones are
// %fs-relative, so the console's loader must put the title's PT_TLS block where lld expects it. The check:
// a block with known values (aligned 32: the target's most, and the alignment ps5-native-tool gives PT_TLS,
// so lld and the loader round the block's size alike) reads back on this
// thread and on a new one, and the new thread's writes stay its own. Otherwise the title stops, with the
// reason in the boot trace and the kernel log (the build's GOWA_PS5_EMUTLS=1 goes back to emulated ones).
static __thread uint64_t t_tls_probe[4] __attribute__((aligned(32))) = {
    0x50533554534c3031ull, 0x0123456789abcdefull, 0xfedcba9876543210ull, 0xa5a5a5a55a5a5a5aull};
static __thread uint64_t t_tls_zero[3];
static int tls_probe_ok(void) {
    return t_tls_probe[0] == 0x50533554534c3031ull && t_tls_probe[1] == 0x0123456789abcdefull &&
           t_tls_probe[2] == 0xfedcba9876543210ull && t_tls_probe[3] == 0xa5a5a5a55a5a5a5aull && !t_tls_zero[0] &&
           !t_tls_zero[1] && !t_tls_zero[2];
}
static void* tls_probe_thread(void* arg) {
    int ok = tls_probe_ok();
    t_tls_probe[1] = 42;
    t_tls_zero[1] = 7;
    ok = ok && t_tls_probe[1] == 42 && t_tls_zero[1] == 7;
    *(int*)arg = ok ? 1 : 2;
    return NULL;
}
static void tls_selfcheck(void) {
    uint64_t tp = 0;
    __asm__ volatile("movq %%fs:0, %0" : "=r"(tp));
    const int main_ok = tls_probe_ok();
    int thr = 0;
    pthread_t th;
    if (pthread_create(&th, NULL, tls_probe_thread, &thr) == 0) pthread_join(th, NULL);
    const int after = tls_probe_ok();
    const long off = (long)((uintptr_t)&t_tls_probe[0] - (uintptr_t)tp);
    if (main_ok && thr == 1 && after) {
        ps4_boot_tracef("thread-locals: native, checked (thread pointer %p, the title's block at %ld)", (void*)tp, off);
        return;
    }
    char msg[300];
    snprintf(msg, sizeof msg,
             "[gowa] thread-locals are not where the build put them (main thread %s, a new thread %s, after it %s; "
             "thread pointer %p, block at %ld, first word 0x%llx): build with GOWA_PS5_EMUTLS=1\n",
             main_ok ? "ok" : "WRONG", thr == 1 ? "ok" : thr == 2 ? "WRONG" : "not started", after ? "ok" : "WRONG",
             (void*)tp, off, (unsigned long long)t_tls_probe[0]);
    ps4_boot_trace(msg);   // the file and the kernel log
    // Where the loader put the block instead: the thread control block's first words (FreeBSD: self, DTV,
    // thread, spare), the DTV (generation, count, then a block address a module; the probe is at the build's
    // block + (off + its rounded size)), and the probe's values looked for from 1 MiB below the thread pointer.
    const uint64_t magic0 = 0x50533554534c3031ull, magic1 = 0x0123456789abcdefull;
    const uintptr_t probe_in_block = (uintptr_t)((long)0 - off);   // the build's distance from tp to the probe
    if (page_readable(tp & ~(uintptr_t)0xfff)) {
        const uint64_t* tcb = (const uint64_t*)(uintptr_t)tp;
        ps4_boot_tracef("tls: tcb words %llx %llx %llx %llx %llx %llx", (unsigned long long)tcb[0],
                        (unsigned long long)tcb[1], (unsigned long long)tcb[2], (unsigned long long)tcb[3],
                        (unsigned long long)tcb[4], (unsigned long long)tcb[5]);
        const uint64_t* dtv = (const uint64_t*)(uintptr_t)tcb[1];
        if (dtv && page_readable((uintptr_t)dtv & ~(uintptr_t)0xfff)) {
            char line[400];
            size_t n = (size_t)snprintf(line, sizeof line, "tls: dtv %p:", (const void*)dtv);
            for (int i = 0; i < 12 && n < sizeof line; i++)
                n += (size_t)snprintf(line + n, sizeof line - n, " %llx", (unsigned long long)dtv[i]);
            ps4_boot_trace(line);
            for (int i = 1; i < 12; i++) {
                const uintptr_t b = (uintptr_t)dtv[i];
                if (b < 0x10000 || !page_readable(b & ~(uintptr_t)0xfff)) continue;
                for (uintptr_t o = 0; o < 0x100; o += 8) {
                    if (!page_readable((b + o) & ~(uintptr_t)0xfff)) break;
                    if (*(const uint64_t*)(b + o) == magic0)
                        ps4_boot_tracef("tls: dtv[%d] = %p holds the probe at +0x%lx: the block is at tp - 0x%lx", i,
                                        (void*)b, (unsigned long)o, (unsigned long)(tp - b));
                }
            }
        }
    }
    int found = 0;
    const uintptr_t top = tp & ~(uintptr_t)0xfff;
    for (uintptr_t page = top - 0x100000; page <= top + 0x1000 && found < 8; page += 0x1000) {
        if (!page_readable(page)) continue;
        const uint64_t* w = (const uint64_t*)page;
        for (int k = 0; k + 1 < 512 && found < 8; k++)
            if (w[k] == magic0 && w[k + 1] == magic1) {
                const uintptr_t at = page + (uintptr_t)k * 8;
                ps4_boot_tracef("tls: the probe's values at %p = tp - 0x%lx (the build expects tp - 0x%lx)", (void*)at,
                                (unsigned long)(tp - at), (unsigned long)probe_in_block);
                found++;
            }
    }
    ps4_boot_tracef("tls: %d cop%s of the probe within 1 MiB below the thread pointer", found, found == 1 ? "y" : "ies");
    ps5_kit_stop("It was built without GOWA_PS5_EMUTLS=1, and this console puts thread-locals elsewhere. Build it again with "
                 "the current scripts/ps5/build-gowa-ps5.sh.");
}

// The console's thread-local layout, read only (v00.12; ps5_tls_probe.c): where lld's code reaches the native
// probe, and where the loader's copy of its values really is (a DTV entry, or a scan of the 1 MiB below the
// thread pointer). The boot trace gets both, and the game goes on (its own thread-locals are emulated).
const uint64_t* ps5_tls_probe_addr(void);
static void tls_layout_probe(void) {
    const uint64_t magic0 = 0x50533554534c3032ull, magic1 = 0x1122334455667788ull;
    uintptr_t tp = 0;
    __asm__ volatile("movq %%fs:0, %0" : "=r"(tp));
    const uintptr_t lld_at = (uintptr_t)ps5_tls_probe_addr();
    uint64_t seen = 0;
    if (page_readable(lld_at & ~(uintptr_t)0xfff)) seen = *(const uint64_t*)lld_at;
    ps4_boot_tracef("tls layout: thread pointer %p; lld reaches the probe at tp - 0x%lx and finds 0x%llx (%s)",
                    (void*)tp, (unsigned long)(tp - lld_at), (unsigned long long)seen,
                    seen == magic0 ? "right: native thread-locals would work" : "wrong");
    if (seen == magic0 || !page_readable(tp & ~(uintptr_t)0xfff)) return;
    const uint64_t* tcb = (const uint64_t*)tp;
    ps4_boot_tracef("tls layout: tcb words %llx %llx %llx %llx %llx %llx", (unsigned long long)tcb[0],
                    (unsigned long long)tcb[1], (unsigned long long)tcb[2], (unsigned long long)tcb[3],
                    (unsigned long long)tcb[4], (unsigned long long)tcb[5]);
    const uint64_t* dtv = (const uint64_t*)(uintptr_t)tcb[1];
    if (dtv && page_readable((uintptr_t)dtv & ~(uintptr_t)0xfff)) {
        char line[400];
        size_t n = (size_t)snprintf(line, sizeof line, "tls layout: dtv %p:", (const void*)dtv);
        for (int i = 0; i < 12 && n < sizeof line; i++)
            n += (size_t)snprintf(line + n, sizeof line - n, " %llx", (unsigned long long)dtv[i]);
        ps4_boot_trace(line);
        for (int i = 1; i < 12; i++) {
            const uintptr_t b = (uintptr_t)dtv[i];
            if (b < 0x10000 || !page_readable(b & ~(uintptr_t)0xfff) || !page_readable((b + 0x40) & ~(uintptr_t)0xfff))
                continue;
            for (uintptr_t o = 0; o < 0x40; o += 8)
                if (*(const uint64_t*)(b + o) == magic0)
                    ps4_boot_tracef("tls layout: dtv[%d] = %p has the probe at +0x%lx: tp - 0x%lx", i, (void*)b,
                                    (unsigned long)o, (unsigned long)(tp - b - o));
        }
    }
    int found = 0;
    const uintptr_t top = tp & ~(uintptr_t)0xfff;
    for (uintptr_t page = top - 0x100000; page <= top + 0x1000 && found < 8; page += 0x1000) {
        if (!page_readable(page)) continue;
        const uint64_t* w = (const uint64_t*)page;
        for (int k = 0; k + 1 < 512 && found < 8; k++)
            if (w[k] == magic0 && w[k + 1] == magic1) {
                const uintptr_t at = page + (uintptr_t)k * 8;
                ps4_boot_tracef("tls layout: the probe's values at tp - 0x%lx (lld: tp - 0x%lx)", (unsigned long)(tp - at),
                                (unsigned long)(tp - lld_at));
                found++;
            }
    }
    ps4_boot_tracef("tls layout: %d cop%s within 1 MiB below the thread pointer", found, found == 1 ? "y" : "ies");
}

// What one call costs on this console (rdtsc over 1000 calls; into the boot trace).
static void call_costs(void) {
    const double ghz = sceKernelGetTscFrequency() / 1e9;
    if (ghz <= 0) return;
    struct timespec ts;
    volatile unsigned long long sink = 0;
    // v00.71: no key of its own any more. This ran at constructor 101, before emulated TLS made its key; the key it
    // created and deleted was the number emutls's key then got (0), with this thread's value &key (a stack slot of
    // this function) still set under it. pthread_getspecific is timed on a key nothing sets instead.
    const pthread_key_t key = (pthread_key_t)255;
    unsigned long long c[6];
    c[0] = __builtin_ia32_rdtsc();
    for (int i = 0; i < 1000; i++) clock_gettime(CLOCK_MONOTONIC, &ts);
    c[1] = __builtin_ia32_rdtsc();
    for (int i = 0; i < 1000; i++) sink += (uintptr_t)pthread_getspecific(key);
    c[2] = __builtin_ia32_rdtsc();
    for (int i = 0; i < 1000; i++) sink += (unsigned long long)getpid();
    c[3] = __builtin_ia32_rdtsc();
    for (int i = 0; i < 1000; i++) sink += __builtin_ia32_rdtsc();
    c[4] = __builtin_ia32_rdtsc();
    for (int i = 0; i < 1000; i++) {
        t_tls_zero[2] = i;   // a native thread-local (written back below)
        sink += t_tls_zero[2];
    }
    t_tls_zero[2] = 0;
    c[5] = __builtin_ia32_rdtsc();
    ps4_boot_tracef("call costs: clock_gettime %.0f ns, pthread_getspecific %.0f ns, getpid %.0f ns, rdtsc %.1f ns, "
                    "thread-local write+read %.1f ns", (c[1] - c[0]) / ghz / 1000, (c[2] - c[1]) / ghz / 1000,
                    (c[3] - c[2]) / ghz / 1000, (c[4] - c[3]) / ghz / 1000, (c[5] - c[4]) / ghz / 1000);
    (void)sink;
}

// Before the app's own constructors (the shell's run at 200): the clock's zero, the data folder, the boot
// trace's file and the crash handler.
__attribute__((constructor(101))) static void ps5_kit_init(void) {
    s_t0_us = mono_us();
    const char* dir = ps5_kit_data_dir();
    char path[200], prev[200];
    snprintf(path, sizeof path, "%s/boot-trace.log", dir);
    snprintf(prev, sizeof prev, "%s/boot-trace.prev.log", dir);
    unlink(prev);
    rename(path, prev);
    install_crash_handler();
    tls_selfcheck();
    tls_layout_probe();
    call_costs();
    {   // the main thread (the guest's main PPU thread runs on it) in the register too
        pthread_once(&s_thread_key_once, make_thread_key);
        struct kit_thread* t = &s_threads[KIT_MAX_THREADS - 1];
        t->self = pthread_self();
        t->tid = pthread_getthreadid_np();
        snprintf(t->name, sizeof t->name, "main");
        t_self = t;
        __atomic_store_n(&t->alive, 1, __ATOMIC_RELEASE);
    }
    timing_selftest();
    {
        pthread_t th;
        if (pthread_create(&th, NULL, wake_test, NULL) == 0) pthread_detach(th);
    }
    {   // the CPU mode the title starts in (the lab's "cpumode" changes it as a test)
        char cm[200];
        ps5_kit_cpumode("", cm, sizeof cm);
        cm[strcspn(cm, "\n")] = 0;
        ps4_boot_tracef("%s", cm);
    }
    uint64_t cores = 0;
    scePthreadGetaffinity(scePthreadSelf(), &cores);
    s_all_cores = cores;   // kit_thread_entry: every new thread starts on all of them
    ps4_boot_tracef("ps5 kit: data folder %s, main thread cores 0x%llx, TSC %u MHz", dir, (unsigned long long)cores,
                    ps4_kit_cpu_mhz());
}
