#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/*
 * HAL — the only platform dependency of the app layer.
 *
 * Each target links its own implementation:
 *   fw/main/hal_esp.c   — M5Stack PaperS3 (ESP32-S3 e-paper firmware)
 *   sdl/hal_sdl.c       — host PC (SDL2 window)
 *
 * Screen: portrait 180 x 320 square logical pixels, held with the
 * device's LEFT edge up (opposite of paperboy's GameBoy orientation).
 *
 * App framebuffer (owned by the app, presented verbatim):
 *   2bpp, MSB-first, 4 pixels per byte, row-major, APP_PITCH per row.
 *   Size: 180 px * 2 bit = 45 bytes — exactly byte aligned, no padding.
 *
 * Colours:
 *   0 = white          1 = light grey (1/3 dark subpixels)
 *   2 = dark grey      3 = black
 */

#define HAL_W        180
#define HAL_H        320
#define APP_PITCH    45                     /* bytes per row        */
#define APP_FB_SIZE (APP_PITCH * HAL_H)     /* 14400 bytes          */

#define COL_WHITE       0
#define COL_GREY_LIGHT  1
#define COL_GREY_DARK   2
#define COL_BLACK       3

/* Bring the platform up (display, touch, everything). */
void hal_init(void);

/* Push the framebuffer to the display.  Blocks until the next frame
 * boundary (~57 fps) — the natural frame pacer for the app loop. */
void hal_present(const uint8_t *fb);

/* Current touch state in logical coordinates.  Returns true while a
 * finger (or host mouse button) is down; x/y are only written then. */
bool hal_touch_read(int *x, int *y);

/* Monotonic milliseconds. */
uint32_t hal_ticks_ms(void);

/* True when the host asks to shut down (SDL: ESC / window close).
 * Always false on the firmware. */
bool hal_quit(void);

/* Optional boot-screen override for headless testing.
 * SDL: value of the PAPER_SCREEN environment variable ("menu" / "main" /
 * "window" / "g2d" / "g2dview" / "implicit" / "implicitplot" /
 * "impsamples" / "portal" / "param" / "samples" / "graph3d" /
 * "graphparm" / "dialog" / "off" / "info" / "settings" /
 * "program" / "programfiles" / "programsave" / "programrun");
 * firmware: always NULL (normal menu boot). */
const char *hal_boot_screen(void);

/* Battery voltage in millivolts (0 = unavailable). */
uint32_t hal_battery_mv(void);

/* Static platform / build information for the Info screen.  Strings are
 * constant for the lifetime of the program; `has_mac` is false on hosts. */
typedef struct {
    const char *platform;   /* "ESP32-S3" / "SDL2 (host)" */
    const char *version;    /* firmware version (git describe) */
    const char *idf;        /* ESP-IDF version / "-" on hosts */
    const char *build;      /* build date + time */
    const char *reset;      /* reset reason / "-" on hosts */
    uint32_t    cores;
    uint32_t    cpu_mhz;
    uint32_t    flash_mb;
    uint32_t    heap_free;  /* bytes, 0 = not applicable */
    bool        has_mac;
    uint8_t     mac[6];
} hal_sysinfo_t;

void hal_sysinfo(hal_sysinfo_t *out);

/* ── Persistent storage ─────────────────────────────────────────────────── */

typedef enum {
    HAL_STORAGE_OK = 0,
    HAL_STORAGE_NO_MEDIA,     /* no SD card / mount failed */
    HAL_STORAGE_NOT_FOUND,    /* file does not exist */
    HAL_STORAGE_IO_ERROR,
    HAL_STORAGE_TOO_LARGE,    /* file does not fit in `cap` */
} hal_storage_result_t;

/* Read/write a whole file using a logical name (e.g. "pgc_history.cfg").
 * The firmware maps it to the SD card root; the host build maps it to a
 * local file.  `read` NUL-terminates the buffer and excludes the NUL from
 * *out_len. */
hal_storage_result_t hal_storage_read(const char *name, char *buf,
                                      size_t cap, size_t *out_len);
hal_storage_result_t hal_storage_write(const char *name, const char *buf,
                                       size_t len);
hal_storage_result_t hal_storage_remove(const char *name);

/* List regular files in the storage root whose names end with `ext`
 * (case-insensitive, e.g. ".iz").  Basenames are copied into names[]; the
 * list is bounded by `max`.  `out_count` receives the number of entries. */
#define HAL_STORAGE_NAME_MAX 64
hal_storage_result_t hal_storage_list(const char *ext,
                                      char names[][HAL_STORAGE_NAME_MAX],
                                      int max, int *out_count);

/* Force a full-panel refresh (e-ink ghosting clear).  May take a few
 * hundred milliseconds; the app redraws the screen afterwards. */
void hal_full_refresh(void);

/* Short touch-feedback beep.  Firmware: ~25 ms square wave on the
 * M5PaperS3 buzzer (GPIO21), stopped by a one-shot timer (non-blocking);
 * SDL: no-op. */
void hal_beep(void);

/* Powered-off state.  Firmware: release the panel rails and enter deep
 * sleep (the e-ink placard stays visible; the power button is a reset, so
 * it reboots).  SDL: quits the app.  Never returns on the firmware. */
void hal_power_off(void);

/* Application entry point, implemented by the app layer and called by
 * each platform's main once the HAL is up.  Does not return on the
 * firmware; returns on the host after hal_quit(). */
void app_run(void);
