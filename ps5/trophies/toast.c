/* toast.c: a small payload the game sends to the console's ELF loader (127.0.0.1:9021), since a title cannot ask for this itself: it
 * shows one of the console's own pop-ups and ends. It reads JOB/toast.txt ("job <number>\n" and the pop-up's text, toast_json.h),
 * gives it to the console, and answers in JOB/toast-result.txt: "result <what the console said> job <number>". It opens no other
 * file, so nothing of the profile and none of the console's trophy files is read or changed. */
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef JOB
#define JOB "/data/GOWA/gamedata/trophies/ps5"
#endif
int sceNotificationSend(int user, bool logged, const char* payload);
int main(void)
{
    static char b[8192]; unsigned job = 0; int used = 0; size_t n = 0; ssize_t k = 0;
    const int in = open(JOB "/toast.txt", O_RDONLY); if (in < 0) return 1;
    while (n + 1 < sizeof b && (k = read(in, b + n, sizeof b - 1 - n)) > 0) n += (size_t)k;
    close(in); b[n] = 0;
    if (sscanf(b, "job %u\n%n", &job, &used) != 1 || b[used] != '{' || b[n - 1] != '}') return 2;   /* not whole */
    const int r = sceNotificationSend(0xFE, true, b + used);   /* 0xFE: whoever plays */
    char a[64]; const int len = snprintf(a, sizeof a, "result %d job %u\n", r, job);
    const int out = open(JOB "/toast-result.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0666); if (out < 0) return 3;
    fchmod(out, 0666);   /* the title reads it with other rights */
    const int bad = write(out, a, (size_t)len) != len;
    if (close(out) || bad || rename(JOB "/toast-result.tmp", JOB "/toast-result.txt")) return 3;
    return 0;
}
