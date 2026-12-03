/*
 * hal_sdl — host PC HAL implementation (SDL2).
 *
 * Shows the 180x320 app screen in a 540x960 window (3x integer scale,
 * same proportions as the PaperS3 panel).  The mouse stands in for the
 * touchscreen: press and drag = touch and drag.
 *
 * Colours are maximum-contrast by design (no e-ink tint): pure white,
 * pure black, and the two exact grey fractions the firmware drives
 * (1/3 and 2/3 dark).
 *
 * Controls:
 *   ESC / window close : quit (hal_quit() → app_run returns)
 *   F12                : save a BMP snapshot of the composed screen
 *   G                  : toggle the logical-pixel grid overlay
 *
 * Headless verification (no display needed):
 *   SDL_VIDEODRIVER=dummy PAPER_SNAP_FRAMES=3 ./paper-sdl
 *   → renders 3 frames, saves "snapshot.bmp", exits.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "SDL.h"

#include "hal.h"

#define SCALE     3
#define WINDOW_W  (HAL_W * SCALE)   /* 540 */
#define WINDOW_H  (HAL_H * SCALE)   /* 960 */

/* 0 = white, 1 = light grey (1/3 dark), 2 = dark grey (2/3 dark),
 * 3 = black.  Matches the subpixel fractions driven by hal_esp. */
static const uint32_t s_palette[4] = {
    0xFFFFFFFFu,   /* 0 white      */
    0xFF555555u,   /* 1 light grey */
    0xFFAAAAAAu,   /* 2 dark grey  */
    0xFF000000u,   /* 3 black      */
};
#define GRID_COLOR 0xFF909090u

static SDL_Window   *s_win;
static SDL_Renderer *s_rend;
static SDL_Texture  *s_tex;
static uint32_t     *s_screen;        /* WINDOW_W x WINDOW_H ARGB8888 */

static bool     s_quit;
static bool     s_show_grid;
static bool     s_touch;
static int      s_touch_x, s_touch_y;

static uint32_t s_autosnap;           /* PAPER_SNAP_FRAMES, 0 = off */
static uint32_t s_frame;
static uint32_t s_snap_seq;
static uint32_t s_last_present;
static uint32_t s_title_frames;
static uint32_t s_title_start;

/* ── BMP snapshot writer (little-endian, 24bpp, bottom-up) ─────────────── */

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void save_bmp(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "snapshot: cannot open %s\n", path);
        return;
    }

    const uint32_t w = WINDOW_W, h = WINDOW_H;
    const uint32_t row_bytes = w * 3;
    const uint32_t pad = (4 - (row_bytes % 4)) % 4;
    const uint32_t data_size = (row_bytes + pad) * h;
    const uint32_t file_size = 54 + data_size;

    uint8_t hdr[54] = {0};
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_u32(&hdr[2],  file_size);
    put_u32(&hdr[10], 54);            /* pixel data offset          */
    put_u32(&hdr[14], 40);            /* BITMAPINFOHEADER size      */
    put_u32(&hdr[18], w);             /* width (bottom-up: positive) */
    put_u32(&hdr[22], h);             /* height                     */
    put_u16(&hdr[26], 1);             /* planes                     */
    put_u16(&hdr[28], 24);            /* bits per pixel             */
    put_u32(&hdr[34], data_size);     /* image size                 */
    fwrite(hdr, 1, sizeof(hdr), f);

    uint8_t line[WINDOW_W * 3];
    for (uint32_t y = h; y-- > 0;) {
        const uint32_t *src = &s_screen[y * WINDOW_W];
        for (uint32_t x = 0; x < w; x++) {
            const uint32_t px = src[x];
            line[x * 3 + 0] = (uint8_t)(px & 0xFF);          /* B */
            line[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFF);   /* G */
            line[x * 3 + 2] = (uint8_t)((px >> 16) & 0xFF);  /* R */
        }
        fwrite(line, 1, row_bytes, f);
        static const uint8_t zeros[3] = {0};
        fwrite(zeros, 1, pad, f);
    }
    fclose(f);
    printf("snapshot: %s\n", path);
}

/* ── Event pumping / touch translation ──────────────────────────────────── */

static void pump_events(void)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT:
            s_quit = true;
            break;

        case SDL_KEYDOWN:
            if (e.key.keysym.sym == SDLK_ESCAPE) {
                s_quit = true;
            } else if (e.key.keysym.sym == SDLK_F12) {
                char path[32];
                snprintf(path, sizeof(path), "snap_%03u.bmp", ++s_snap_seq);
                save_bmp(path);
            } else if (e.key.keysym.sym == SDLK_g) {
                s_show_grid = !s_show_grid;
                printf("pixel grid: %s\n", s_show_grid ? "on" : "off");
            }
            break;

        case SDL_MOUSEBUTTONDOWN:
            if (e.button.button == SDL_BUTTON_LEFT) {
                s_touch = true;
                s_touch_x = e.button.x / SCALE;
                s_touch_y = e.button.y / SCALE;
            }
            break;

        case SDL_MOUSEMOTION:
            if (e.motion.state & SDL_BUTTON_LMASK) {
                s_touch_x = e.motion.x / SCALE;
                s_touch_y = e.motion.y / SCALE;
            }
            break;

        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT) {
                s_touch = false;
            }
            break;

        default:
            break;
        }
    }
}

/* ── HAL implementation ─────────────────────────────────────────────────── */

void hal_init(void)
{
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        exit(1);
    }

    s_win = SDL_CreateWindow("paper-sdl  (ESC quit, F12 snapshot, G grid)",
                             SDL_WINDOWPOS_CENTERED,
                             SDL_WINDOWPOS_CENTERED,
                             WINDOW_W, WINDOW_H, 0);
    if (s_win == NULL) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        exit(1);
    }

    /* Software renderer: works everywhere, including the dummy driver
     * used for headless verification. */
    s_rend = SDL_CreateRenderer(s_win, -1, SDL_RENDERER_SOFTWARE);
    s_tex = SDL_CreateTexture(s_rend, SDL_PIXELFORMAT_ARGB8888,
                              SDL_TEXTUREACCESS_STREAMING,
                              WINDOW_W, WINDOW_H);
    s_screen = (uint32_t *)malloc((size_t)WINDOW_W * WINDOW_H * 4);

    const char *as = getenv("PAPER_SNAP_FRAMES");
    s_autosnap = (as != NULL) ? (uint32_t)atoi(as) : 0;

    s_last_present = SDL_GetTicks();
    s_title_start = s_last_present;
}

void hal_present(const uint8_t *fb)
{
    pump_events();

    /* Compose the scaled screen: each 2bpp app pixel becomes a
     * 3x3 block of its palette colour. */
    for (int y = 0; y < HAL_H; y++) {
        const uint8_t *row = &fb[y * APP_PITCH];
        uint32_t *dst = &s_screen[(size_t)y * SCALE * WINDOW_W];

        for (int x = 0; x < HAL_W; x++) {
            const int c = (row[x >> 2] >> (6 - 2 * (x & 3))) & 0x3;
            const uint32_t col = s_palette[c];
            uint32_t *d = &dst[x * SCALE];
            for (int i = 0; i < SCALE; i++) {
                d[i] = col;
            }
        }
        for (int r = 1; r < SCALE; r++) {
            memcpy(&s_screen[((size_t)y * SCALE + r) * WINDOW_W],
                   dst, (size_t)WINDOW_W * 4);
        }
    }

    if (s_show_grid) {
        for (int y = 0; y < HAL_H; y++) {
            uint32_t *dst = &s_screen[(size_t)y * SCALE * WINDOW_W];
            for (int x = 0; x < HAL_W; x++) {
                dst[x * SCALE] = GRID_COLOR;
            }
        }
    }

    SDL_UpdateTexture(s_tex, NULL, s_screen, WINDOW_W * 4);
    SDL_RenderClear(s_rend);
    SDL_RenderCopy(s_rend, s_tex, NULL, NULL);
    SDL_RenderPresent(s_rend);

    /* Pace to the panel rate (~57 fps) like hal_esp's msg_flip(). */
    const uint32_t now = SDL_GetTicks();
    if (now - s_last_present < 17) {
        SDL_Delay(17 - (now - s_last_present));
    }
    s_last_present = SDL_GetTicks();

    s_frame++;
    if (s_autosnap != 0 && s_frame >= s_autosnap) {
        size_t fb_nz = 0, scr_nw = 0;
        for (size_t i = 0; i < APP_FB_SIZE; i++) {
            if (fb[i] != 0) fb_nz++;
        }
        for (size_t i = 0; i < (size_t)WINDOW_W * WINDOW_H; i++) {
            if (s_screen[i] != s_palette[0]) scr_nw++;
        }
        printf("autosnap: fb nonzero=%lu screen non-white=%lu\n",
               (unsigned long)fb_nz, (unsigned long)scr_nw);
        save_bmp("snapshot.bmp");
        s_quit = true;
    }

    /* FPS in the window title roughly once per second. */
    if (++s_title_frames >= 60) {
        char title[64];
        const uint32_t ms = s_last_present - s_title_start;
        if (ms > 0) {
            snprintf(title, sizeof(title),
                     "paper-sdl  %u fps  (ESC quit, F12 snapshot, G grid)",
                     (uint32_t)((uint64_t)s_title_frames * 1000 / ms));
            SDL_SetWindowTitle(s_win, title);
        }
        s_title_frames = 0;
        s_title_start = s_last_present;
    }
}

bool hal_touch_read(int *x, int *y)
{
    pump_events();
    if (!s_touch) {
        return false;
    }
    if (s_touch_x < 0)      s_touch_x = 0;
    if (s_touch_x >= HAL_W) s_touch_x = HAL_W - 1;
    if (s_touch_y < 0)      s_touch_y = 0;
    if (s_touch_y >= HAL_H) s_touch_y = HAL_H - 1;
    *x = s_touch_x;
    *y = s_touch_y;
    return true;
}

uint32_t hal_ticks_ms(void)
{
    return SDL_GetTicks();
}

bool hal_quit(void)
{
    return s_quit;
}

const char *hal_boot_screen(void)
{
    return getenv("PAPER_SCREEN");
}

uint32_t hal_battery_mv(void)
{
    return 4120;   /* host build: plausible fixed LiPo voltage */
}

void hal_sysinfo(hal_sysinfo_t *out)
{
    memset(out, 0, sizeof(*out));
    out->platform = "SDL2 (host)";
    out->version = "host build";
    out->idf = "-";
    out->build = __DATE__ " " __TIME__;
    out->reset = "-";
}

/* Persistent storage on the host.
 *
 * PAPER_HISTORY controls the backend:
 *   unset          -> pgc_history.cfg (interactive runs)
 *   none           -> disabled; reads miss, writes pretend to succeed
 *   fail           -> reads miss, writes fail
 *   <path>         -> use that file
 * Headless snapshot runs (PAPER_SNAP_FRAMES set) default to disabled so
 * checked-in regression expectations never depend on a local history file. */
static bool storage_disabled(void)
{
    const char *p = getenv("PAPER_HISTORY");

    if (p != NULL) {
        return strcmp(p, "none") == 0;
    }
    return getenv("PAPER_SNAP_FRAMES") != NULL;
}

static bool storage_always_fails(void)
{
    const char *p = getenv("PAPER_HISTORY");

    return p != NULL && strcmp(p, "fail") == 0;
}

static const char *storage_path(void)
{
    const char *p = getenv("PAPER_HISTORY");

    if (p != NULL && p[0] != '\0' &&
        strcmp(p, "none") != 0 && strcmp(p, "fail") != 0) {
        return p;
    }
    return "pgc_history.cfg";
}

hal_storage_result_t hal_storage_read(const char *name, char *buf,
                                      size_t cap, size_t *out_len)
{
    const char *path;
    FILE *f;
    long size;
    size_t rd;

    (void)name;
    if (storage_disabled() || storage_always_fails()) {
        return HAL_STORAGE_NOT_FOUND;
    }
    if (buf == NULL || cap == 0) {
        return HAL_STORAGE_IO_ERROR;
    }

    path = storage_path();
    f = fopen(path, "rb");
    if (f == NULL) {
        return HAL_STORAGE_NOT_FOUND;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return HAL_STORAGE_IO_ERROR;
    }
    size = ftell(f);
    if (size < 0) {
        fclose(f);
        return HAL_STORAGE_IO_ERROR;
    }
    if ((size_t)size >= cap) {
        fclose(f);
        return HAL_STORAGE_TOO_LARGE;
    }
    rewind(f);

    rd = fread(buf, 1, (size_t)size, f);
    if (fclose(f) != 0 || rd != (size_t)size) {
        return HAL_STORAGE_IO_ERROR;
    }
    buf[rd] = '\0';
    if (out_len != NULL) {
        *out_len = rd;
    }
    return HAL_STORAGE_OK;
}

hal_storage_result_t hal_storage_write(const char *name, const char *buf,
                                       size_t len)
{
    const char *path;
    FILE *f;
    size_t wr;

    (void)name;
    if (storage_disabled()) {
        return HAL_STORAGE_OK;
    }
    if (storage_always_fails()) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (buf == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }

    path = storage_path();
    f = fopen(path, "wb");
    if (f == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }
    wr = fwrite(buf, 1, len, f);
    if (fclose(f) != 0 || wr != len) {
        return HAL_STORAGE_IO_ERROR;
    }
    return HAL_STORAGE_OK;
}

hal_storage_result_t hal_storage_remove(const char *name)
{
    const char *path;

    (void)name;
    if (storage_disabled()) {
        return HAL_STORAGE_NOT_FOUND;
    }
    if (storage_always_fails()) {
        return HAL_STORAGE_IO_ERROR;
    }

    path = storage_path();
    if (remove(path) != 0) {
        return (errno == ENOENT) ? HAL_STORAGE_NOT_FOUND
                                 : HAL_STORAGE_IO_ERROR;
    }
    return HAL_STORAGE_OK;
}

void hal_beep(void)
{
    /* Host build: silent. */
}

void hal_power_off(void)
{
    /* Host build: end the app. */
    s_quit = true;
}

void hal_full_refresh(void)
{
    /* Visual feedback: flash the window black then white. */
    const size_t n = (size_t)WINDOW_W * WINDOW_H;

    for (size_t i = 0; i < n; i++) {
        s_screen[i] = 0xFF000000u;
    }
    SDL_UpdateTexture(s_tex, NULL, s_screen, WINDOW_W * 4);
    SDL_RenderClear(s_rend);
    SDL_RenderCopy(s_rend, s_tex, NULL, NULL);
    SDL_RenderPresent(s_rend);
    SDL_Delay(120);

    for (size_t i = 0; i < n; i++) {
        s_screen[i] = 0xFFFFFFFFu;
    }
    SDL_UpdateTexture(s_tex, NULL, s_screen, WINDOW_W * 4);
    SDL_RenderClear(s_rend);
    SDL_RenderCopy(s_rend, s_tex, NULL, NULL);
    SDL_RenderPresent(s_rend);
    SDL_Delay(120);
}

int main(void)
{
    hal_init();
    app_run();

    SDL_DestroyTexture(s_tex);
    SDL_DestroyRenderer(s_rend);
    SDL_DestroyWindow(s_win);
    free(s_screen);
    SDL_Quit();
    return 0;
}
