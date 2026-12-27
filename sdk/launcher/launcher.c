/* A small home: lists the programs on the player and opens them. An image without Reborn starts it.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "../c/y2program.h"
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define ROWS 64
typedef enum { OPEN, HOME, OFF } action;
typedef struct { char id[64], name[64]; action does; } row;
static row rows[ROWS];
static int count;

/* The text of "key" in a manifest; the platform has checked the file already. */
static bool field(const char *text, const char *key, char *value, size_t size) {
    char quoted[32]; snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *at = strstr(text, quoted);
    if (!at || !(at = strchr(at + strlen(quoted), ':')) || !(at = strchr(at, '"'))) return false;
    size_t length = strcspn(++at, "\"");
    if (length >= size) length = size - 1;
    memcpy(value, at, length); value[length] = 0;
    return true;
}
static void add(const char *path) {
    static char text[16385];
    char role[16], name[64];
    const char *self = getenv("Y2_PROGRAM_ID");
    FILE *file = fopen(path, "r");
    if (!file) return;
    text[fread(text, 1, sizeof(text) - 1, file)] = 0;
    fclose(file);
    row *r = &rows[count];
    if (count >= ROWS - 1 || !field(text, "id", r->id, sizeof(r->id)) || !field(text, "name", name, sizeof(name)) ||
        !field(text, "role", role, sizeof(role)) || (self && !strcmp(self, r->id))) return;
    r->does = strcmp(role, "home") ? OPEN : HOME;
    snprintf(r->name, sizeof(r->name), r->does == HOME ? "Use %.50s" : "%.60s", name);
    count++;
}
static void list(void) {
    static const char *const places[] = {"/data/apps/*/app/manifest.json", "/usr/share/y2linux/programs/*.json"};
    count = 0;
    for (int i = 0; i < 2; i++) {
        glob_t found;
        if (!glob(places[i], 0, NULL, &found))
            for (size_t k = 0; k < found.gl_pathc; k++) add(found.gl_pathv[k]);
        globfree(&found);
    }
    rows[count++] = (row){.name = "Power Off", .does = OFF};
}
/* Ask the player; whether it agreed. An opened program ends this one with SIGTERM. */
static bool run(const row *r) {
    pid_t child = fork();
    if (!child) {
        const char *platform = "/usr/sbin/y2-platform";
        if (r->does == OFF) execl(platform, platform, "shutdown", "poweroff", (char *)NULL);
        execl(platform, platform, "app", r->does == HOME ? "home" : "open", "--id", r->id, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status);
}
static void draw(y2_program *p, int chosen, const char *note) {
    int line = y2_text_height() + 14, top = 64, fit = (y2_height(p) - top - 44) / line;
    int first = chosen >= fit ? chosen - fit + 1 : 0;
    y2_fill(p, 0, 0, y2_width(p), y2_height(p), 0x101418);
    y2_text(p, 24, 18, "Y2Linux", 0xffffff);
    for (int i = first; i < count && i < first + fit; i++) {
        int y = top + (i - first) * line;
        if (i == chosen) y2_fill(p, 12, y, y2_width(p) - 24, line - 4, 0x24504c);
        y2_text(p, 24, y + 5, rows[i].name, i == chosen ? 0xffffff : 0xb6bec6);
    }
    y2_text(p, 24, y2_height(p) - 36, note, 0x8a949e);
    y2_present(p);
}
int main(void) {
    y2_program *p = y2_open();
    if (!p) { perror("y2_open"); return 1; }
    int chosen = 0;
    const char *note = "Hold Back in an app to return here.";
    list();
    draw(p, chosen, note);
    for (;;) {
        y2_event e = y2_wait(p, -1);
        if (e.kind == Y2_END) break;
        if (e.kind == Y2_REDRAW) list();
        else if (e.kind != Y2_PRESSED) continue;
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_ON) chosen++;
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_BACK) chosen--;
        if (chosen >= count) chosen = count - 1;
        if (chosen < 0) chosen = 0;
        if (e.kind == Y2_PRESSED && e.button == Y2_SELECT) note = run(&rows[chosen]) ? "One moment ..." : "That did not work.";
        draw(p, chosen, note);
    }
    y2_close(p);
    return 0;
}
