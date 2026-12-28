/* Drawing into the picture. SPDX-License-Identifier: MIT */
#include "y2internal.h"
#include "font.h"
#include <string.h>

int y2_width(const y2_program *p) { return p->width; }
int y2_height(const y2_program *p) { return p->height; }
uint32_t *y2_pixels(y2_program *p) { return p->picture; }
bool y2_lit(const y2_program *p) { return p->lit; }

void y2_fill(y2_program *p, int x, int y, int w, int h, uint32_t colour) {
    int right = x + w < p->width ? x + w : p->width, bottom = y + h < p->height ? y + h : p->height;
    for (int row = y < 0 ? 0 : y; row < bottom; row++)
        for (int col = x < 0 ? 0 : x; col < right; col++) p->picture[row * p->width + col] = colour;
}

static uint32_t mix(uint32_t under, uint32_t over, unsigned level, unsigned full) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8)
        out |= (((under >> shift & 255) * (full - level) + (over >> shift & 255) * level) / full) << shift;
    return out;
}

void y2_image(y2_program *p, int x, int y, int w, int h, const uint32_t *pixels) {
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int px = x + col, py = y + row;
            if (px < 0 || py < 0 || px >= p->width || py >= p->height) continue;
            uint32_t from = pixels[(size_t)row * (size_t)w + (size_t)col], *to = &p->picture[py * p->width + px];
            *to = mix(*to, from, from >> 24, 255);
        }
    }
}

/* The next character of UTF-8 text; what is no UTF-8 is U+FFFD, one byte at a time. */
static unsigned next(const char **text) {
    const unsigned char *s = (const unsigned char *)*text;
    unsigned code = *s, more = code < 0x80 ? 0 : code >> 5 == 6 ? 1 : code >> 4 == 14 ? 2 : code >> 3 == 30 ? 3 : 9;
    if (more == 9) { *text += 1; return 0xFFFD; }
    if (more) code &= 0x3Fu >> more;
    for (unsigned i = 1; i <= more; i++) {
        if ((s[i] & 0xC0) != 0x80) { *text += 1; return 0xFFFD; }
        code = code << 6 | (s[i] & 0x3F);
    }
    *text += more + 1;
    return code;
}

static int glyph(unsigned code) {
    int low = 0, high = Y2_GLYPHS - 1;
    while (low <= high) {
        int middle = (low + high) / 2;
        if (y2_glyph_codes[middle] == code) return middle;
        if (y2_glyph_codes[middle] < code) low = middle + 1; else high = middle - 1;
    }
    return code == 0xFFFD ? 0 : glyph(0xFFFD);
}

int y2_line_height(y2_size size) { return y2_fonts[size].height; }
int y2_text_height(void) { return y2_line_height(Y2_NORMAL); }

int y2_text_width(const char *text, y2_size size) {
    int width = 0;
    while (*text) width += y2_fonts[size].widths[glyph(next(&text))];
    return width;
}

size_t y2_text_fit(const char *text, int width, y2_size size) {
    const char *at = text, *space = NULL;
    int used = 0;
    while (*at && *at != '\n') {
        const char *before = at;
        unsigned code = next(&at);
        used += y2_fonts[size].widths[glyph(code)];
        if (code == ' ') space = before;
        if (used > width) {
            if (space && space > text) return (size_t)(space - text);
            return (size_t)((before > text ? before : at) - text);
        }
    }
    return (size_t)(at - text);
}

int y2_text_sized(y2_program *p, int x, int y, const char *text, uint32_t colour, y2_size size) {
    int height = y2_fonts[size].height;
    while (*text) {
        int which = glyph(next(&text)), width = y2_fonts[size].widths[which];
        const unsigned char *bits = y2_fonts[size].bits + y2_fonts[size].at[which];
        for (int i = 0; i < width * height; i++) {
            unsigned level = bits[i / 4] >> (i % 4 * 2) & 3;
            int px = x + i % width, py = y + i / width;
            if (!level || px < 0 || py < 0 || px >= p->width || py >= p->height) continue;
            uint32_t *pixel = &p->picture[py * p->width + px];
            *pixel = mix(*pixel, colour, level, 3);
        }
        x += width;
    }
    return x;
}
int y2_text(y2_program *p, int x, int y, const char *text, uint32_t colour) {
    return y2_text_sized(p, x, y, text, colour, Y2_NORMAL);
}
