/* ps5_trophy_toast.c (2026-12-28): a trophy earned in the game shows as the PS5's own trophy pop-up, with the console's look and sound and
 * the trophy's own picture. The console does not take such a pop-up from a title, so a small payload (ps5/trophies/toast.c, inside this
 * program) goes to its ELF loader on 127.0.0.1:9021, as the trophy list's helper does (ps5_trophies.c). No trophy file is touched.
 * When there is no loader or the console says no, the game's own card shows instead (rsx_trophy_toast.inc asks
 * ps5_trophy_toast_refused every frame).
 * A scripted test (the variables of ps5_trophies.c) asks the console for nothing: the game's own card.
 *   GOWA_TROPHY_TOAST=0    always the game's own card */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#if defined(__PROSPERO__)
#include <pthread_np.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "../trophies/toast_json.h"
#include "../../ps3kit/libs/network/np_trophy_data.h"
#ifndef TOAST_JOB
#define TOAST_JOB "/data/GOWA/gamedata/trophies/ps5"
#define TOAST_PORT 9021
/* the trophy pictures as the console's own screens see them (a title's /data is /user/data there) */
#define TOAST_ICONS "/user/data/GOWA/gamedata/trophies"
#endif
extern const unsigned char gowa_toast_elf[], gowa_toast_elf_end[];
__asm__(".section .rodata\n.balign 16\n.globl gowa_toast_elf\n.globl gowa_toast_elf_end\ngowa_toast_elf:\n.incbin \"" GOWA_TOAST_ELF "\"\n"
        "gowa_toast_elf_end:\n.byte 0\n.text\n");

#define TOAST_Q 16
static struct { int id; char grade; } s_q[TOAST_Q];
static np_trophy_event s_no[TOAST_Q];
static int s_n, s_running, s_on = -1;
static volatile int s_nno;
static int s_have[5], s_total, s_earned;
static unsigned char s_got[256];   /* the earned ones, by id */
static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;
static int grade_ix(char g) { return g == 'P' ? 1 : g == 'G' ? 2 : g == 'S' ? 3 : 4; }

static int put(const char* p, const char* b, size_t n)
{
    char t[256]; snprintf(t, sizeof t, "%s.tmp", p);
    const int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (fd < 0) return -1;
    int bad = 0;
    while (n && !bad) { const ssize_t k = write(fd, b, n); if (k <= 0) bad = 1; else { b += k; n -= (size_t)k; } }
    bad |= close(fd) != 0;
    if (bad || rename(t, p)) { unlink(t); return -1; }
    return 0;
}
static int send_payload(void)   /* 0 = the loader took it */
{
    const char* b = (const char*)gowa_toast_elf; size_t n = (size_t)(gowa_toast_elf_end - gowa_toast_elf); int r = -1, one = 1;
    const int sk = socket(AF_INET, SOCK_STREAM, 0); if (sk < 0) return -1;
    struct timeval tv = { 5, 0 }; setsockopt(sk, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
    setsockopt(sk, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
    (void)one;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(TOAST_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (!connect(sk, (struct sockaddr*)&a, sizeof a)) {
        ssize_t k = 1;
        while (n && (k = send(sk, b, n, MSG_NOSIGNAL)) > 0) { b += k; n -= (size_t)k; }
        if (!n && !shutdown(sk, SHUT_WR)) r = 0;
    }
    const int e = errno; close(sk); errno = e;
    return r;
}
static int show(int i_id, char grade, int percent, const int have[5])   /* 1 = the console shows it */
{
    static const char* const text[4][3] = {   /* as the card's languages (ld_toast_lang) */
        { "Trophy earned!", "Earned", "Total trophy progress" },
        { "\xC2\xA1Trofeo conseguido!", "Conseguidos", "Progreso total de trofeos" },
        { "Trof\xC3\xA9u conquistado!", "Conquistados", "Progresso total de trof\xC3\xA9us" },
        { "Troph\xC3\xA9" "e obtenu !", "Obtenus", "Progression totale des troph\xC3\xA9" "es" } };
    static unsigned turn; static char b[6000];
    const np_trophy_def* d = np_trophy_data_get(i_id); if (!d) return 0;
    const char* e = getenv("PS3_SYS_LANG"); const int v = e && *e >= '0' && *e <= '9' ? atoi(e) : 1;
    const int l = v == 3 || v == 20 || v == 21 ? 1 : v == 7 || v == 17 ? 2 : v == 2 ? 3 : 0;
    /* the game's picture cache: <...>/<set>/TROP###.PNG, and the set's own picture beside it */
    char own[512], icon[160] = "", set[160] = ""; np_trophy_data_icon_path(i_id, own, sizeof own);
    char* f = strrchr(own, '/');
    if (f) { *f = 0; const char* s = strrchr(own, '/'); s = s ? s + 1 : own;
             snprintf(icon, sizeof icon, TOAST_ICONS "/%.40s/%.40s", s, f + 1); snprintf(set, sizeof set, TOAST_ICONS "/%.40s/ICON0.PNG", s); }
    toast_info t = { i_id, grade_ix(grade), d->name, "God of War: Ascension", text[l][0], icon, set, text[l][1], text[l][2], percent, { 0 }, (long long)time(NULL) };
    memcpy(t.have, have, sizeof t.have);
    const unsigned job = (unsigned)time(NULL) * 8 + (turn++ & 7);
    int n = snprintf(b, sizeof b, "job %u\n", job); const int m = toast_json(b + n, sizeof b - (size_t)n, &t);
    if (!m) return 0;
    if (mkdir(TOAST_JOB, 0777) && errno != EEXIST) { printf("[trophy] PS5 pop-up: no folder %s (errno %d)\n", TOAST_JOB, errno); return 0; }
    unlink(TOAST_JOB "/toast-result.txt");
    if (put(TOAST_JOB "/toast.txt", b, (size_t)(n + m))) { printf("[trophy] PS5 pop-up: toast.txt cannot be written (errno %d)\n", errno); return 0; }
    if (send_payload()) { printf("[trophy] PS5 pop-up: no ELF loader on port %d (errno %d)\n", TOAST_PORT, errno); return 0; }
    for (int i = 0; i < 50; i++) {
        char a[80]; int r = -1; unsigned j = 0; usleep(100000);
        const int fd = open(TOAST_JOB "/toast-result.txt", O_RDONLY); if (fd < 0) continue;
        const ssize_t k = read(fd, a, sizeof a - 1); close(fd); a[k > 0 ? k : 0] = 0;
        if (sscanf(a, "result %d job %u", &r, &j) != 2 || j != job) continue;
        printf("[trophy] PS5 pop-up for trophy %d (%c): the console said %d after %d ms\n", i_id, grade, r, (i + 1) * 100);
        return r == 0;
    }
    printf("[trophy] PS5 pop-up: no answer\n");
    return 0;
}
static void* worker(void* a)
{
    (void)a;
#if defined(__PROSPERO__)
    pthread_set_name_np(pthread_self(), "PS5 trophy pop-up");
#endif
    for (;;) {
        pthread_mutex_lock(&s_mx);
        if (!s_n) { s_running = 0; pthread_mutex_unlock(&s_mx); return NULL; }
        const int id = s_q[0].id; const char grade = s_q[0].grade; int have[5];
        memmove(s_q, s_q + 1, (size_t)--s_n * sizeof s_q[0]);
        pthread_mutex_unlock(&s_mx);
        usleep(300000);   /* the game counts the new one in right after it says so */
        pthread_mutex_lock(&s_mx);
        memcpy(have, s_have, sizeof have);
        const int late = id >= 0 && id < (int)sizeof s_got && !s_got[id];   /* its file is still being written */
        have[grade_ix(grade)] += late;
        const int percent = s_total > 0 ? (s_earned + late) * 100 / s_total : 0;
        pthread_mutex_unlock(&s_mx);
        const int ok = show(id, grade, percent, have); fflush(stdout);
        if (!ok) {
            pthread_mutex_lock(&s_mx);
            if (s_nno < TOAST_Q) { s_no[s_nno].id = id; s_no[s_nno].grade = grade; s_no[s_nno].unix_time = (unsigned long long)time(NULL); s_nno++; }
            pthread_mutex_unlock(&s_mx);
        }
    }
}
/* the whole set's state, beside the trophy list's hook (ps5_trophies.c ps5_trophies_state) */
void ps5_trophy_toast_state(int count, const char* grade, const unsigned long long* unix_time)
{
    pthread_mutex_lock(&s_mx);
    memset(s_have, 0, sizeof s_have); memset(s_got, 0, sizeof s_got); s_total = count; s_earned = 0;
    for (int i = 0; i < count; i++) if (unix_time[i]) { s_have[grade_ix(grade[i])]++; s_earned++; if (i < (int)sizeof s_got) s_got[i] = 1; }
    pthread_mutex_unlock(&s_mx);
}
/* A trophy was earned (the render thread, once each). 1 = taken: the console shows it, or ps5_trophy_toast_refused gives it back. */
int ps5_trophy_toast_ask(int id, char grade)
{
    if (s_on < 0) {
        static const char* const test[] = { "PS3_TROPHY_DIR", "PAD_SCRIPT", "PAD_FILE", "PS3_PAD_NO_HOST", "PS3_SAVEDATA_ROOT" };   /* as ps5_trophies.c */
        const char* e = getenv("GOWA_TROPHY_TOAST"); s_on = !(e && e[0] == '0');
        for (size_t i = 0; i < sizeof test / sizeof *test; i++) if ((e = getenv(test[i])) && *e) s_on = 0;
    }
    if (!s_on) return 0;
    int took = 0;
    pthread_mutex_lock(&s_mx);
    if (s_n < TOAST_Q) {
        s_q[s_n].id = id; s_q[s_n].grade = grade; s_n++; took = 1;
        if (!s_running) {
            pthread_t t; pthread_attr_t at; pthread_attr_init(&at);
            pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
            s_running = pthread_create(&t, &at, worker, NULL) == 0;
            pthread_attr_destroy(&at);
            if (!s_running) { s_n--; took = 0; }
        }
    }
    pthread_mutex_unlock(&s_mx);
    return took;
}
/* 1 = one the console did not show: the game draws its own card. Not one of a while ago (pop-ups were off meanwhile). */
int ps5_trophy_toast_refused(np_trophy_event* out)
{
    if (!s_nno) return 0;   /* the common case, no lock */
    int got = 0;
    pthread_mutex_lock(&s_mx);
    while (s_nno && !got) {
        *out = s_no[0]; s_nno--; memmove(s_no, s_no + 1, (size_t)s_nno * sizeof s_no[0]);
        got = (unsigned long long)time(NULL) < out->unix_time + 10;
    }
    pthread_mutex_unlock(&s_mx);
    return got;
}
