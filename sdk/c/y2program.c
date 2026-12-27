/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "y2program.h"
#include "font.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#define DEVICES 8
typedef struct { uint32_t handle, fb, pitch; size_t size; uint8_t *pixels; } buffer;
struct y2_program {
    int card, session, buttons[DEVICES], button_count;
    uint32_t connector, crtc;
    drmModeModeInfo mode;
    buffer buffers[2];
    int shown;               /* the buffer on the screen */
    uint32_t *picture;
    bool lit, set, ready;
    char line[512];
    size_t used;
};
static volatile sig_atomic_t ended;
static void end(int signal) { (void)signal; ended = 1; }

static void say(y2_program *p, const char *line) {
    if (p->session >= 0 && send(p->session, line, strlen(line), MSG_NOSIGNAL) < 0) {
        close(p->session); p->session = -1;
    }
}
static int connect_session(void) {
    const char *path = getenv("Y2_SESSION_SOCKET");
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (!path || strlen(path) >= sizeof(address.sun_path)) return -1;
    strcpy(address.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&address, sizeof(address))) { close(fd); fd = -1; }
    return fd;
}
static int open_card(void) {
    for (int i = 0; i < 8; i++) {
        char path[32]; snprintf(path, sizeof(path), "/dev/dri/card%d", i);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        drmModeRes *r = drmModeGetResources(fd);
        bool screen = r && r->count_connectors > 0 && r->count_crtcs > 0;
        drmModeFreeResources(r);
        if (screen) return fd;
        close(fd);
    }
    errno = ENODEV;
    return -1;
}
static int find_screen(y2_program *p) {
    drmModeRes *r = drmModeGetResources(p->card);
    if (!r) return -1;
    for (int i = 0; i < r->count_connectors && !p->crtc; i++) {
        drmModeConnector *c = drmModeGetConnector(p->card, r->connectors[i]);
        if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes) {
            p->connector = c->connector_id; p->mode = c->modes[0];
            for (int k = 0; k < c->count_encoders && !p->crtc; k++) {
                drmModeEncoder *e = drmModeGetEncoder(p->card, c->encoders[k]);
                for (int j = 0; e && !p->crtc && j < r->count_crtcs; j++)
                    if (e->possible_crtcs & (1u << j)) p->crtc = r->crtcs[j];
                drmModeFreeEncoder(e);
            }
        }
        drmModeFreeConnector(c);
    }
    drmModeFreeResources(r);
    if (!p->crtc) { errno = ENODEV; return -1; }
    return 0;
}
static int make_buffer(y2_program *p, buffer *b) {
    struct drm_mode_create_dumb create = {.width = p->mode.hdisplay, .height = p->mode.vdisplay, .bpp = 32};
    if (drmIoctl(p->card, DRM_IOCTL_MODE_CREATE_DUMB, &create)) return -1;
    b->handle = create.handle; b->pitch = create.pitch; b->size = create.size;
    uint32_t handles[4] = {b->handle}, pitches[4] = {b->pitch}, offsets[4] = {0};
    if (drmModeAddFB2(p->card, create.width, create.height, DRM_FORMAT_XRGB8888, handles, pitches, offsets, &b->fb, 0))
        return -1;
    struct drm_mode_map_dumb map = {.handle = b->handle};
    if (drmIoctl(p->card, DRM_IOCTL_MODE_MAP_DUMB, &map)) return -1;
    void *pixels = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, p->card, (off_t)map.offset);
    if (pixels == MAP_FAILED) return -1;
    b->pixels = pixels;
    return 0;
}
static void open_buttons(y2_program *p) {
    for (int i = 0; i < 16 && p->button_count < DEVICES; i++) {
        char path[32]; snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char kinds = 0;
        if (ioctl(fd, EVIOCGBIT(0, sizeof(kinds)), &kinds) >= 0 && kinds & 1 << EV_KEY)
            p->buttons[p->button_count++] = fd;
        else close(fd);
    }
}
y2_program *y2_open(void) {
    y2_program *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->card = p->session = -1; p->lit = true;
    struct sigaction action = {.sa_handler = end};   /* no SA_RESTART: poll returns */
    sigaction(SIGTERM, &action, NULL);
    p->card = open_card();
    if (p->card < 0 || find_screen(p) || make_buffer(p, &p->buffers[0]) || make_buffer(p, &p->buffers[1])) goto fail;
    p->picture = calloc((size_t)y2_width(p) * (size_t)y2_height(p), sizeof(uint32_t));
    if (!p->picture) goto fail;
    open_buttons(p);
    p->session = connect_session();
    return p;
fail:;
    int error = errno;
    y2_close(p);
    errno = error;
    return NULL;
}
void y2_close(y2_program *p) {
    if (!p) return;
    if (p->set) drmModeSetCrtc(p->card, p->crtc, 0, 0, 0, NULL, 0, NULL);
    for (int i = 0; i < 2; i++) {
        buffer *b = &p->buffers[i];
        if (b->pixels) munmap(b->pixels, b->size);
        if (b->fb) drmModeRmFB(p->card, b->fb);
        if (b->handle) {
            struct drm_mode_destroy_dumb destroy = {.handle = b->handle};
            drmIoctl(p->card, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        }
    }
    for (int i = 0; i < p->button_count; i++) close(p->buttons[i]);
    if (p->card >= 0) close(p->card);
    if (p->session >= 0) close(p->session);
    free(p->picture);
    free(p);
}
int y2_width(const y2_program *p) { return p->mode.hdisplay; }
int y2_height(const y2_program *p) { return p->mode.vdisplay; }
uint32_t *y2_pixels(y2_program *p) { return p->picture; }
bool y2_lit(const y2_program *p) { return p->lit; }
int y2_text_height(void) { return Y2_FONT_HEIGHT; }

void y2_fill(y2_program *p, int x, int y, int w, int h, uint32_t colour) {
    int right = x + w < y2_width(p) ? x + w : y2_width(p), bottom = y + h < y2_height(p) ? y + h : y2_height(p);
    for (int row = y < 0 ? 0 : y; row < bottom; row++)
        for (int col = x < 0 ? 0 : x; col < right; col++) p->picture[row * y2_width(p) + col] = colour;
}
static uint32_t mix(uint32_t under, uint32_t over, unsigned level /* 0..3 */) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8)
        out |= (((under >> shift & 255) * (3 - level) + (over >> shift & 255) * level) / 3) << shift;
    return out;
}
int y2_text(y2_program *p, int x, int y, const char *text, uint32_t colour) {
    for (; *text; text++) {
        unsigned c = (unsigned char)*text;
        if (c < 32 || c > 126) c = '?';
        int width = y2_glyphs[c - 32].width;
        const unsigned char *bits = y2_glyph_bits + y2_glyphs[c - 32].at;
        for (int i = 0; i < width * Y2_FONT_HEIGHT; i++) {
            unsigned level = bits[i / 4] >> (i % 4 * 2) & 3;
            int px = x + i % width, py = y + i / width;
            if (!level || px < 0 || py < 0 || px >= y2_width(p) || py >= y2_height(p)) continue;
            uint32_t *pixel = &p->picture[py * y2_width(p) + px];
            *pixel = mix(*pixel, colour, level);
        }
        x += width;
    }
    return x;
}
static int show(y2_program *p, int which) {
    buffer *b = &p->buffers[which];
    for (int y = 0; y < y2_height(p); y++)
        memcpy(b->pixels + (size_t)y * b->pitch, p->picture + y * y2_width(p), (size_t)y2_width(p) * 4);
    if (!p->set) {
        if (drmModeSetCrtc(p->card, p->crtc, b->fb, 0, 0, &p->connector, 1, &p->mode)) return -1;
        p->set = true;
    } else {
        if (drmModePageFlip(p->card, p->crtc, b->fb, DRM_MODE_PAGE_FLIP_EVENT, NULL)) return -1;
        /* The old buffer is free once the flip is done. */
        struct pollfd flip = {.fd = p->card, .events = POLLIN};
        char event[256];
        while (poll(&flip, 1, 200) < 0 && errno == EINTR) {}
        if (!(flip.revents & POLLIN) || read(p->card, event, sizeof(event)) <= 0) { errno = ETIMEDOUT; return -1; }
    }
    p->shown = which;
    return 0;
}
int y2_present(y2_program *p) {
    if (!p->lit) return 0;
    if (show(p, !p->shown)) return -1;
    if (!p->ready) { p->ready = true; say(p, "{\"op\":\"ready\"}\n"); }
    return 0;
}
void y2_keep_awake(y2_program *p, bool on) {
    say(p, on ? "{\"op\":\"keep_awake\",\"on\":true}\n" : "{\"op\":\"keep_awake\",\"on\":false}\n");
}
/* One line of the session: the screen goes off, or is back. */
static bool told(y2_program *p, const char *line) {
    if (strstr(line, "\"screen_off\"")) {
        p->lit = false;
        if (p->set && !drmModeSetCrtc(p->card, p->crtc, 0, 0, 0, NULL, 0, NULL)) p->set = false;
        if (!p->set) say(p, "{\"op\":\"screen_is_off\"}\n");
    } else if (strstr(line, "\"screen_on\"") && !p->lit) {
        p->lit = true;
        show(p, p->shown);   /* the last picture at once, a new one when the program draws */
        return true;
    }
    return false;
}
static bool hear(y2_program *p) {
    ssize_t n = recv(p->session, p->line + p->used, sizeof(p->line) - 1 - p->used, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return false;
    if (n <= 0) { close(p->session); p->session = -1; return false; }
    p->used += (size_t)n; p->line[p->used] = 0;
    bool redraw = false;
    char *end_of_line;
    while ((end_of_line = strchr(p->line, '\n'))) {
        *end_of_line = 0;
        redraw |= told(p, p->line);
        p->used -= (size_t)(end_of_line + 1 - p->line);
        memmove(p->line, end_of_line + 1, p->used + 1);
    }
    if (p->used == sizeof(p->line) - 1) p->used = 0;
    return redraw;
}
static int64_t now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
y2_event y2_wait(y2_program *p, int ms) {
    int64_t until = now_ms() + ms;
    for (;;) {
        if (ended) return (y2_event){.kind = Y2_END};
        for (int i = 0; i < p->button_count; i++) {
            struct input_event e;
            while (read(p->buttons[i], &e, sizeof(e)) == (ssize_t)sizeof(e))
                if (p->lit && e.type == EV_KEY && e.value <= 1 && e.code != KEY_POWER)
                    return (y2_event){.kind = e.value ? Y2_PRESSED : Y2_RELEASED, .button = e.code};
        }
        int64_t left = until - now_ms();
        if (ms >= 0 && left <= 0) return (y2_event){.kind = Y2_NOTHING};
        struct pollfd fds[DEVICES + 1];
        for (int i = 0; i < p->button_count; i++) fds[i] = (struct pollfd){.fd = p->buttons[i], .events = POLLIN};
        fds[p->button_count] = (struct pollfd){.fd = p->session, .events = POLLIN};
        /* A signal just before this poll is seen within a second. */
        int wait = ms >= 0 && left < 1000 ? (int)left : p->lit ? 1000 : 10000;
        if (poll(fds, (nfds_t)p->button_count + 1, wait) > 0 && fds[p->button_count].revents && hear(p))
            return (y2_event){.kind = Y2_REDRAW};
    }
}
