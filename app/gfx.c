#include "gfx.h"

#include <stdlib.h>

/* ── Default bitmap font ──────────────────────────────────────────────────
 *
 * Plotter-Z "hybird_6x8" font (MIT licensed, from the Plotter-Z project).
 * 256 glyphs, 8 bytes each (one byte per row, MSB = leftmost column),
 * 6 px advance.  Extended positions carry mathematical symbols used by
 * the renderer-z typesetting (radicals, operators, arrows, ...).
 */
#include "plotter/hybird_6x8.h"

/* ── Mini bitmap font ─────────────────────────────────────────────────────
 *
 * Tom Thumb 4x6 font by Robey Pointer (MIT / CC0).
 * 203 glyphs covering ASCII + Latin-1 supplement (0x20..0xEA), stored as
 * 6 bytes per glyph (one byte per row, 4 pixels in the high nibble).
 */
#include "plotter/tom_thumb_4x6.h"

#define MINI_FIRST 0x20
#define MINI_LAST  0xEA
#define MINI_ADV   5

static bool s_clip_on;
static int  s_clip_x0, s_clip_y0, s_clip_x1, s_clip_y1;

void gfx_set_clip(int x0, int y0, int x1, int y1)
{
    if (x0 > x1) {
        const int t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1) {
        const int t = y0;
        y0 = y1;
        y1 = t;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= HAL_W) x1 = HAL_W - 1;
    if (y1 >= HAL_H) y1 = HAL_H - 1;

    s_clip_x0 = x0;
    s_clip_y0 = y0;
    s_clip_x1 = x1;
    s_clip_y1 = y1;
    s_clip_on = true;
}

void gfx_clear_clip(void)
{
    s_clip_on = false;
}

void gfx_put_pixel(uint8_t *fb, int x, int y, int c)
{
    if (x < 0 || x >= HAL_W || y < 0 || y >= HAL_H) {
        return;
    }
    if (s_clip_on &&
        (x < s_clip_x0 || x > s_clip_x1 ||
         y < s_clip_y0 || y > s_clip_y1)) {
        return;
    }

    /* 2bpp, MSB-first: pixel x occupies bits [6-2*(x%4)] of byte x/4. */
    uint8_t *p    = &fb[y * APP_PITCH + (x >> 2)];
    const int shift = 6 - 2 * (x & 3);
    const uint8_t mask = (uint8_t)(0x3u << shift);

    *p = (uint8_t)((*p & (uint8_t)~mask) |
                   (((uint8_t)c & 0x3u) << shift));
}

void gfx_fill_rect(uint8_t *fb, int x0, int y0, int x1, int y1, int c)
{
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            gfx_put_pixel(fb, x, y, c);
        }
    }
}

void gfx_draw_line(uint8_t *fb, int x0, int y0, int x1, int y1, int c)
{
    /* Classic integer Bresenham, handles all octants. */
    int dx = abs(x1 - x0);
    int dy = -abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        gfx_put_pixel(fb, x0, y0, c);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0  += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0  += sy;
        }
    }
}

void gfx_draw_char(uint8_t *fb, int x, int y, unsigned char ch, int scale, int c)
{
    const uint8_t *g = FONT_HYBIRD_6x8 + ((int)ch << 3);

    for (int row = 0; row < 8; row++) {
        const uint8_t bits = g[row];
        if (bits == 0) {
            continue;
        }
        for (int col = 0; col < 8; col++) {
            if ((bits >> (7 - col)) & 1u) {
                gfx_fill_rect(fb,
                              x + col * scale,
                              y + row * scale,
                              x + col * scale + scale - 1,
                              y + row * scale + scale - 1,
                              c);
            }
        }
    }
}

void gfx_draw_text(uint8_t *fb, int x, int y, const char *s, int scale, int c)
{
    int cx = x;

    for (; *s != '\0'; s++) {
        gfx_draw_char(fb, cx, y, (unsigned char)*s, scale, c);
        cx += 6 * scale;
    }
}

void gfx_draw_mini_char(uint8_t *fb, int x, int y, unsigned char ch, int c)
{
    if (ch < MINI_FIRST || ch > MINI_LAST) {
        ch = ' ';
    }
    const uint8_t *g = BYTES_TOM_THUMB_4x6 + ((int)ch - MINI_FIRST) * 6;

    for (int row = 0; row < 6; row++) {
        const uint8_t bits = g[row];
        if (bits == 0) {
            continue;
        }
        for (int col = 0; col < 4; col++) {
            if ((bits >> (7 - col)) & 1u) {
                gfx_put_pixel(fb, x + col, y + row, c);
            }
        }
    }
}

void gfx_draw_mini_text(uint8_t *fb, int x, int y, const char *s, int c)
{
    int cx = x;

    for (; *s != '\0'; s++) {
        gfx_draw_mini_char(fb, cx, y, (unsigned char)*s, c);
        cx += MINI_ADV;
    }
}

void gfx_draw_sprite(uint8_t *fb, int x, int y, const sprite_t *s, int c)
{
    if (s == NULL || s->data == NULL) {
        return;
    }
    const int stride = (s->w + 7) / 8;
    for (int row = 0; row < s->h; row++) {
        const uint8_t *src = s->data + (size_t)row * (size_t)stride;
        for (int col = 0; col < s->w; col++) {
            if ((src[col >> 3] & (0x80u >> (col & 7))) != 0) {
                gfx_put_pixel(fb, x + col, y + row, c);
            }
        }
    }
}
