/* An app for Y2Linux: the screen, the buttons, text, files, sound and the web, in one small library.
 * SPDX-License-Identifier: MIT
 *
 * The guide is docs/developer/APP-GUIDE.md. What an app may use is in its manifest.json; a call that needs a
 * permission it has not got fails, here and on a PC.
 *
 * One program is in front and has the screen and the buttons to itself. The player owns Power: it
 * tells the program when the screen goes dark and comes back (y2_wait handles both), puts the
 * player to sleep, and ends the program with SIGTERM. Holding Back leaves an app. */
#ifndef Y2PROGRAM_H
#define Y2PROGRAM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct y2_program y2_program;

/* ---- Start and end ------------------------------------------------------------------------- */

/* Open the screen and the buttons and connect to the session; NULL with errno set. */
y2_program *y2_open(void);
void y2_close(y2_program *);

/* ---- Buttons ------------------------------------------------------------------------------- */

enum y2_button { Y2_SELECT = 28, Y2_WHEEL_BACK = 103, Y2_PREVIOUS = 105, Y2_NEXT = 106,
                 Y2_WHEEL_ON = 108, Y2_BACK = 158, Y2_PLAY = 164 };

typedef enum {
    Y2_NOTHING,   /* the time passed */
    Y2_PRESSED,   /* `button` went down, or the wheel moved one step */
    Y2_RELEASED,
    Y2_REDRAW,    /* the screen is back: draw and y2_present() */
    Y2_END        /* leave now (SIGTERM) */
} y2_event_kind;

typedef struct { y2_event_kind kind; int button; } y2_event;

/* The next event, waiting at most `ms` (-1: for good). */
y2_event y2_wait(y2_program *, int ms);

/* ---- Drawing ------------------------------------------------------------------------------- */

int y2_width(const y2_program *);
int y2_height(const y2_program *);
/* The picture to draw: 0xRRGGBB, y2_width() pixels a row, kept between frames. */
uint32_t *y2_pixels(y2_program *);
void y2_fill(y2_program *, int x, int y, int w, int h, uint32_t colour);
/* A picture of w x h pixels, 0xAARRGGBB (AA 255: solid, 0: nothing). */
void y2_image(y2_program *, int x, int y, int w, int h, const uint32_t *pixels);
/* Show the picture. The first one ends the start: the light goes on. Nothing while dark. */
int y2_present(y2_program *);

/* Text is UTF-8: Latin, Greek and Cyrillic letters and common signs; others show as a box. */
typedef enum { Y2_SMALL, Y2_NORMAL, Y2_LARGE } y2_size;
/* Text of normal size with its top left corner at x, y; the x after it. */
int y2_text(y2_program *, int x, int y, const char *text, uint32_t colour);
int y2_text_height(void);
int y2_text_sized(y2_program *, int x, int y, const char *text, uint32_t colour, y2_size size);
int y2_text_width(const char *text, y2_size size);
int y2_line_height(y2_size size);
/* How many bytes of `text` fit into `width`, ending at a space where there is one. */
size_t y2_text_fit(const char *text, int width, y2_size size);

/* ---- Dark screen and sleep ----------------------------------------------------------------- */

/* The screen is on. Stop animations while it is not. */
bool y2_lit(const y2_program *);
/* Keep the player awake while the screen is dark (it plays sound, it copies files). */
void y2_keep_awake(y2_program *, bool on);

/* ---- The app's own files (no permission needed) -------------------------------------------- */

/* Save `size` bytes as `name`, whole or not at all; 0, or -1 with errno set. */
int y2_save(y2_program *, const char *name, const void *data, size_t size);
/* What was saved as `name`, with a 0 after it, to free(); NULL when there is none. */
char *y2_load(y2_program *, const char *name, size_t *size);

/* ---- Internal Storage and the SD card, to read: permission "files" ------------------------- */

/* `name` is "internal/..." or "sd/...". A descriptor to read from, or -1. */
int y2_open_file(y2_program *, const char *name);
typedef struct { char name[256]; bool folder; } y2_entry;
/* What a folder holds, sorted, folders first: the number of entries, and the entries to free(); or -1. */
int y2_list(y2_program *, const char *name, y2_entry **entries);

/* ---- Sound: permission "sound" ------------------------------------------------------------- */

typedef struct y2_sound y2_sound;
/* Open the output for 16 bit samples of 1 or 2 channels; NULL when there is none. The player stays
 * awake while it is open. */
y2_sound *y2_sound_open(y2_program *, int rate, int channels);
/* Give it frames; how many it took (it holds about 0.2 s: 0 means full, wait a little), or -1. */
int y2_sound_write(y2_sound *, const int16_t *samples, int frames);
void y2_sound_close(y2_sound *);
/* Change the volume by `steps` (0: only ask); the volume from 0 to 100, or -1. */
int y2_volume(y2_program *, int steps);

/* ---- The web: permission "network" --------------------------------------------------------- */

/* GET an http or https address (at most 8 MB, 20 s without an answer): the status (200), or -1 without an answer. `body` is to free()
 * and has a 0 after it. Waits: show something first. */
int y2_fetch(y2_program *, const char *url, char **body, size_t *size);

/* ---- The motor: permission "vibration" ----------------------------------------------------- */

/* Vibrate for `ms`, at most 1000; -1 without a motor. */
int y2_vibrate(y2_program *, int ms);

#ifdef __cplusplus
}
#endif
#endif
