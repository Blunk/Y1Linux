/* Files, sound and the web. libasound and libcurl are the player's own, opened when they are needed, so an app
 * builds without their headers. SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "y2internal.h"
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- The app's own files ---- */

static int own_path(const char *name, const char *ending, char *path, size_t size) {
    const char *folder = getenv("Y2_PROGRAM_DATA");
    if (!folder || !*name || *name == '.' || strchr(name, '/')) { errno = EINVAL; return -1; }
    if ((size_t)snprintf(path, size, "%s/%s%s", folder, name, ending) >= size) { errno = ENAMETOOLONG; return -1; }
    return 0;
}
int y2_save(y2_program *p, const char *name, const void *data, size_t size) {
    (void)p;
    char path[512], new[512];
    if (own_path(name, "", path, sizeof(path)) || own_path(name, ".new", new, sizeof(new))) return -1;
    int fd = open(new, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    const char *from = data;
    while (size) {
        ssize_t n = write(fd, from, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) goto fail;
        from += n; size -= (size_t)n;
    }
    if (fsync(fd)) goto fail;
    close(fd);
    return rename(new, path);
fail:;
    int error = errno;
    close(fd); unlink(new);
    errno = error;
    return -1;
}
char *y2_load(y2_program *p, const char *name, size_t *size) {
    (void)p;
    char path[512];
    struct stat found;
    if (own_path(name, "", path, sizeof(path))) return NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    char *data = NULL;
    size_t used = 0;
    if (!fstat(fd, &found) && (data = malloc((size_t)found.st_size + 1))) {
        ssize_t n;
        while (used < (size_t)found.st_size && (n = read(fd, data + used, (size_t)found.st_size - used)) != 0) {
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) { free(data); close(fd); return NULL; }
            used += (size_t)n;
        }
        data[used] = 0;
        if (size) *size = used;
    }
    close(fd);
    return data;
}

/* ---- Awake ---- */

static void awake(y2_program *p, bool *who, bool on) {
    bool before = p->awake_app || p->awake_sound;
    *who = on;
    if (before != (p->awake_app || p->awake_sound)) y2i_awake(p, !before);
}
void y2_keep_awake(y2_program *p, bool on) { awake(p, &p->awake_app, on); }

/* ---- The storages ---- */

int y2_open_file(y2_program *p, const char *name) {
    int fd = y2i_storage(p, name);
    struct stat found;
    if (fd >= 0 && (fstat(fd, &found) || !S_ISREG(found.st_mode))) { close(fd); errno = EISDIR; return -1; }
    return fd;
}
static int by_name(const void *a, const void *b) {
    const y2_entry *x = a, *y = b;
    return x->folder != y->folder ? (int)y->folder - (int)x->folder : strcasecmp(x->name, y->name);
}
int y2_list(y2_program *p, const char *name, y2_entry **entries) {
    *entries = NULL;
    int fd = y2i_storage(p, name);
    if (fd < 0) return -1;
    DIR *folder = fdopendir(fd);
    if (!folder) { close(fd); return -1; }
    int count = 0, room = 0;
    y2_entry *all = NULL;
    for (struct dirent *e; (e = readdir(folder));) {
        if (*e->d_name == '.' || (e->d_type != DT_DIR && e->d_type != DT_REG)) continue;
        if (count == room) {
            y2_entry *more = realloc(all, (size_t)(room = room ? room * 2 : 32) * sizeof(*all));
            if (!more) { free(all); closedir(folder); return -1; }
            all = more;
        }
        snprintf(all[count].name, sizeof(all->name), "%s", e->d_name);
        all[count++].folder = e->d_type == DT_DIR;
    }
    closedir(folder);
    if (count) qsort(all, (size_t)count, sizeof(*all), by_name);
    *entries = all;
    return count;
}

/* ---- Sound ---- */

static void *library(const char *name) {
    void *found = dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (!found) { fprintf(stderr, "%s\n", dlerror()); errno = ENOSYS; }
    return found;
}
/* A function of `from`, whatever its type. */
static bool find(void *from, const char *name, void *function) {
    void *symbol = dlsym(from, name);
    memcpy(function, &symbol, sizeof(symbol));
    return symbol != NULL;
}
struct y2_sound {
    y2_program *p;
    void *pcm, *alsa;
    int channels, rate, output, until_asked;
    bool silent;                     /* no real output: the clock takes the frames */
    int64_t since, written;
    long (*writei)(void *, const void *, unsigned long);
    int (*recover)(void *, int, int), (*drop)(void *), (*shut)(void *);
};
static int64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
y2_sound *y2_sound_open(y2_program *p, int rate, int channels) {
    if (rate < 8000 || rate > 192000 || channels < 1 || channels > 2) { errno = EINVAL; return NULL; }
    y2_sound *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    int (*start)(void **, const char *, int, int);
    int (*set)(void *, int, int, unsigned, unsigned, int, unsigned);
    s->p = p; s->channels = channels; s->rate = rate; s->until_asked = rate * 2;
    s->output = y2i_output(p);
    s->silent = !strcmp(y2i_sound_device, "null");
    s->since = now_ms();
    if (s->output < 0) goto fail;
    if (s->silent) return s;
    s->alsa = library("libasound.so.2");
    if (!s->alsa || !find(s->alsa, "snd_pcm_open", &start) || !find(s->alsa, "snd_pcm_set_params", &set)
        || !find(s->alsa, "snd_pcm_writei", &s->writei) || !find(s->alsa, "snd_pcm_recover", &s->recover)
        || !find(s->alsa, "snd_pcm_drop", &s->drop) || !find(s->alsa, "snd_pcm_close", &s->shut)) goto fail;
    int error = start(&s->pcm, y2i_sound_device, 0 /* playback */, 1 /* not blocking */);
    if (error < 0) { s->pcm = NULL; errno = -error; goto fail; }
    /* S16_LE, interleaved, converted if the DAC has another rate, 0.2 s. */
    error = set(s->pcm, 2, 3, 2, (unsigned)rate, 1, 200000);
    if (error < 0) { errno = -error; goto fail; }
    awake(p, &p->awake_sound, true);
    return s;
fail:;
    int why = errno;
    if (s->pcm) s->shut(s->pcm);
    if (s->output > 0) y2i_output_off(p);
    if (s->alsa) dlclose(s->alsa);
    free(s);
    errno = why;
    return NULL;
}
int y2_sound_write(y2_sound *s, const int16_t *samples, int frames) {
    int16_t out[2 * 512];
    int done = 0;
    if (s->until_asked <= 0) {
        s->until_asked = s->rate * 2;
        int now = y2i_output(s->p);
        /* Headphones pulled out: nobody wants the rest on the speaker. */
        if (now < 0 || (s->output == 1 && now == 2)) { errno = ENODEV; return -1; }
        s->output = now;
    }
    if (s->silent) {
        int64_t room = (now_ms() - s->since + 200) * s->rate / 1000 - s->written;
        done = room < 0 ? 0 : room < frames ? (int)room : frames;
        s->written += done;
        return done;
    }
    while (done < frames) {
        int part = frames - done < 512 ? frames - done : 512;
        for (int i = 0; i < part; i++) {
            const int16_t *frame = samples + (done + i) * s->channels;
            int left = frame[0], right = frame[s->channels - 1];
            if (s->output == 2) left = right = (left + right) / 2;   /* it plays the left one alone */
            out[2 * i] = (int16_t)left; out[2 * i + 1] = (int16_t)right;
        }
        long n = s->writei(s->pcm, out, (unsigned long)part);
        if (n == -EAGAIN) break;
        if (n < 0 && s->recover(s->pcm, (int)n, 1) < 0) { errno = (int)-n; return -1; }
        if (n > 0) { done += (int)n; s->until_asked -= (int)n; }
        if (n >= 0 && n < part) break;
    }
    return done;
}
void y2_sound_close(y2_sound *s) {
    if (!s) return;
    if (s->silent) { free(s); return; }
    s->drop(s->pcm);
    s->shut(s->pcm);
    y2i_output_off(s->p);
    awake(s->p, &s->p->awake_sound, false);
    dlclose(s->alsa);
    free(s);
}
int y2_volume(y2_program *p, int steps) { return y2i_volume(p, steps); }

/* ---- The web ---- */

#define BODY_MAX (8u << 20)
struct body { char *data; size_t used, room; };
static size_t take(char *part, size_t one, size_t count, void *to) {
    struct body *body = to;
    size_t size = one * count;
    if (size > BODY_MAX - body->used) return 0;
    if (body->used + size + 1 > body->room) {
        size_t room = (body->used + size + 1) * 2;
        char *more = realloc(body->data, room);
        if (!more) return 0;
        body->data = more; body->room = room;
    }
    memcpy(body->data + body->used, part, size);
    body->used += size; body->data[body->used] = 0;
    return size;
}
static int go_on(void *p, int64_t a, int64_t b, int64_t c, int64_t d) {
    (void)p; (void)a; (void)b; (void)c; (void)d;
    return y2i_ended;
}
int y2_fetch(y2_program *p, const char *url, char **body, size_t *size) {
    /* <curl/curl.h> */
    enum { WRITEDATA = 10001, URL = 10002, USERAGENT = 10018, ACCEPT_ENCODING = 10102, WRITEFUNCTION = 20011,
           LOW_SPEED_LIMIT = 19, LOW_SPEED_TIME = 20, NOPROGRESS = 43, FOLLOWLOCATION = 52, MAXREDIRS = 68,
           CONNECTTIMEOUT = 78, NOSIGNAL = 99, XFERINFOFUNCTION = 20219, PROTOCOLS_STR = 10318,
           REDIR_PROTOCOLS_STR = 10319, RESPONSE_CODE = 0x200002 };
    static void *curl;
    void *(*init)(void);
    int (*set)(void *, int, ...), (*perform)(void *), (*info)(void *, int, ...);
    void (*cleanup)(void *);
    const char *(*words)(int);
    *body = NULL;
    if (size) *size = 0;
    if (!y2i_online(p)) { errno = EACCES; return -1; }
    if (!curl) curl = library("libcurl.so.4");
    if (!curl || !find(curl, "curl_easy_init", &init) || !find(curl, "curl_easy_setopt", &set)
        || !find(curl, "curl_easy_perform", &perform) || !find(curl, "curl_easy_getinfo", &info)
        || !find(curl, "curl_easy_cleanup", &cleanup) || !find(curl, "curl_easy_strerror", &words)) return -1;
    void *ask = init();
    if (!ask) { errno = ENOMEM; return -1; }
    struct body answer = {0};
    long status = -1;
    set(ask, URL, url); set(ask, USERAGENT, "Y2Linux-app"); set(ask, ACCEPT_ENCODING, "");
    set(ask, PROTOCOLS_STR, "http,https"); set(ask, REDIR_PROTOCOLS_STR, "http,https");
    set(ask, FOLLOWLOCATION, 1L); set(ask, MAXREDIRS, 5L); set(ask, NOSIGNAL, 1L);
    set(ask, CONNECTTIMEOUT, 20L); set(ask, LOW_SPEED_LIMIT, 1L); set(ask, LOW_SPEED_TIME, 20L);
    set(ask, WRITEFUNCTION, take); set(ask, WRITEDATA, &answer);
    set(ask, NOPROGRESS, 0L); set(ask, XFERINFOFUNCTION, go_on);
    int failed = perform(ask);
    if (failed) fprintf(stderr, "y2_fetch: %s\n", words(failed));
    else info(ask, RESPONSE_CODE, &status);
    cleanup(ask);
    if (failed) { free(answer.data); errno = EIO; return -1; }
    *body = answer.data ? answer.data : calloc(1, 1);
    if (size) *size = answer.used;
    return (int)status;
}
