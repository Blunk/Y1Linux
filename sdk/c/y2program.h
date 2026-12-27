/* A program on Y2Linux: the screen, the buttons and the session, in one small library.
 * SPDX-License-Identifier: MIT
 *
 * One program is in front and has the screen and the buttons to itself. The player owns Power: it
 * tells the program when the screen goes dark and comes back (y2_wait handles both), puts the
 * player to sleep, and ends the program with SIGTERM. Holding Back leaves an app. */
#ifndef Y2PROGRAM_H
#define Y2PROGRAM_H
#include <stdbool.h>
#include <stdint.h>

typedef struct y2_program y2_program;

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

/* Open the screen and the buttons and connect to the session; NULL with errno set. */
y2_program *y2_open(void);
void y2_close(y2_program *);

int y2_width(const y2_program *);
int y2_height(const y2_program *);
/* The picture to draw: 0xRRGGBB, y2_width() pixels a row, kept between frames. */
uint32_t *y2_pixels(y2_program *);
void y2_fill(y2_program *, int x, int y, int w, int h, uint32_t colour);
/* ASCII text with its top left corner at x, y; the x after it. */
int y2_text(y2_program *, int x, int y, const char *text, uint32_t colour);
int y2_text_height(void);
/* Show the picture. The first one ends the start: the light goes on. Nothing while dark. */
int y2_present(y2_program *);

/* The next event, waiting at most `ms` (-1: for good). */
y2_event y2_wait(y2_program *, int ms);
/* The screen is on. Stop animations while it is not. */
bool y2_lit(const y2_program *);
/* Keep the player awake while the screen is dark (it plays sound, it copies files). */
void y2_keep_awake(y2_program *, bool on);
#endif
