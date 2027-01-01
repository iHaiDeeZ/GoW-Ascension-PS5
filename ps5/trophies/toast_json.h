/* The PS5's own trophy pop-up, as the text sceNotificationSend takes (libSceNotification; the fields are the console's: its trophy
 * template, channel, sound and use case). For kit/ps5_trophy_toast.c. Nothing here touches a trophy file. */
#ifndef GOWA_TOAST_JSON_H
#define GOWA_TOAST_JSON_H
#include <stdio.h>
#include <string.h>
#include <time.h>
typedef struct {
    int id, grade;                      /* 1 platinum, 2 gold, 3 silver, 4 bronze */
    const char *name, *game, *heading;  /* UTF-8 */
    const char *icon, *set_icon;        /* addresses the console's own screens can open */
    const char *l_earned, *l_progress;  /* two small labels of the opened card */
    int percent, have[5];               /* earned of each grade, [1..4] */
    long long now;                      /* unix time */
} toast_info;
/* a text inside "...": quotes and backslashes escaped, control characters dropped, never cut inside a UTF-8 character */
static void toast_str(char* o, size_t cap, const char* s)
{
    size_t n = 0;
    while (*s && n + 7 < cap) {
        const unsigned char c = (unsigned char)*s;
        const int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (c < 0x20 || c == 0x7F) { s++; continue; }
        if (c == '"' || c == '\\') o[n++] = '\\';
        for (int i = 0; i < len && *s; i++) o[n++] = *s++;
    }
    o[n] = 0;
}
static int toast_json(char* out, size_t cap, const toast_info* t)   /* the length, 0 = no room */
{
    static const char* const cup[5] = { "", "trophy_grade1_platinum", "trophy_grade2_gold", "trophy_grade3_silver", "trophy_grade4_bronze" };
    const int g = t->grade >= 1 && t->grade <= 4 ? t->grade : 4;
    char name[400], game[200], head[120], icon[300], set[300], le[80], lp[80], when[40];
    toast_str(name, sizeof name, t->name); toast_str(game, sizeof game, t->game); toast_str(head, sizeof head, t->heading);
    toast_str(icon, sizeof icon, t->icon); toast_str(set, sizeof set, t->set_icon); toast_str(le, sizeof le, t->l_earned); toast_str(lp, sizeof lp, t->l_progress);
    const time_t now = (time_t)t->now; struct tm tm;
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S.000Z", gmtime_r(&now, &tm));
    const int n = snprintf(out, cap,
        "{\"createdDateTime\":\"%s\",\"localNotificationId\":\"%lld%03d\",\"rawData\":{"
        "\"viewTemplateType\":\"InteractiveToastTrophy\",\"useCaseId\":\"NUC55\",\"channelType\":\"Trophies\",\"bundleName\":\"local:Trophy\","
        "\"soundEffect\":\"%s\",\"toastOverwriteType\":\"No\",\"isImmediate\":true,\"priority\":1,"
        "\"viewData\":{"
            "\"icon\":{\"type\":\"Url\",\"parameters\":{\"url\":\"%s\"}},"
            "\"message\":{\"body\":\"%s\"},\"subMessage\":{\"body\":\"%s\"},"
            "\"parameters\":{\"useCaseId\":\"NUC55\",\"secondaryText\":\"%s\","
                "\"trophy\":{\"name\":\"%s\",\"gradeIcon\":\"%s\",\"uri\":\"%s\"},"
                "\"game\":{\"trophySetName\":\"%s\",\"trophySetIcon\":\"%s\",\"progressText\":\"%d%%\","
                    "\"unlockedPlatinum\":%d,\"unlockedGold\":%d,\"unlockedSilver\":%d,\"unlockedBronze\":%d},"
                "\"label\":{\"earned\":\"%s\",\"progress\":\"%s\"}}},"
        "\"platformViews\":{\"previewDisabled\":{\"viewData\":{\"icon\":{\"type\":\"Predefined\",\"parameters\":{\"icon\":\"trophies\"}},"
            "\"message\":{\"body\":\"%s\"}}}}}}",
        when, t->now, t->id % 1000, g == 1 ? "psfx_platinum_trophy_toast" : "psfx_trophy_toast", icon, name, head, game, name, cup[g], icon,
        game, set, t->percent, t->have[1], t->have[2], t->have[3], t->have[4], le, lp, head);
    return n > 0 && (size_t)n < cap ? n : 0;
}
#endif
