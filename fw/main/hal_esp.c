/*
 * hal_esp — ESP32-S3 / M5Stack PaperS3 HAL implementation.
 *
 * present():   blit the 2bpp 180x320 app framebuffer into the MSG
 *              960x180 1bpp canvas (rotation + 3-subpixel greyscale
 *              expansion), then block until the next panel VSYNC.
 *
 *              App pixel (x, y) with colour c maps to canvas
 *                  row = HAL_W-1-x, cols 3y .. 3y+2
 *              where the first c of the three subpixels are driven
 *              black — the paperboy GameBoy dithering mechanism, so
 *              grey levels 0..3 come out as 0/3, 1/3, 2/3, 3/3 dark.
 *
 *              Driver edge quirks (see msg.c video mode): canvas rows
 *              178-179 are never driven and row 179 drives at 1/3
 *              rate, i.e. logical columns 178-179 and (weakly) column
 *              0 — the app layout keeps content clear of those.
 *
 * full_refresh():  must use VIDEO-mode frames (msg_flip + memset), like
 *              paperboy's ui_clear_ghosting().  msg_display_image()
 *              (image mode) bypasses the video dithering state machine
 *              (msg.c statebuf), so resuming video afterwards NOPs every
 *              pixel whose stale state already matches the target —
 *              blank panel + partially drawn screens.  Image mode is
 *              only safe at boot, before video mode ever runs.
 */

#include <string.h>

#include "hal.h"
#include "msg/msg.h"
#include "touch.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

static const char *TAG = "hal-esp";

static uint8_t *s_back;   /* current MSG back-buffer (app-owned) */

/* ── Battery (M5PaperS3: GPIO3 = ADC1_CH2, R1=R2 half divider) ─────────── */

#define BAT_ADC_UNIT     ADC_UNIT_1
#define BAT_ADC_CHANNEL  ADC_CHANNEL_2   /* GPIO3 on ESP32-S3   */
#define BAT_ADC_ATTEN    ADC_ATTEN_DB_12 /* 0-~2.5 V input      */
#define BAT_SAMPLES      8
#define BAT_DIVIDER      2

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static bool                      s_cali_valid;
static bool                      s_bat_ready;

static void battery_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = { .unit_id = BAT_ADC_UNIT };
    if (adc_oneshot_new_unit(&unit_cfg, &s_adc) != ESP_OK) {
        ESP_LOGW(TAG, "battery ADC init failed");
        return;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten    = BAT_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_oneshot_config_channel(s_adc, BAT_ADC_CHANNEL, &chan_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "battery ADC channel config failed");
        return;
    }

    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id  = BAT_ADC_UNIT,
        .atten    = BAT_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    s_cali_valid = (adc_cali_create_scheme_curve_fitting(&cali_cfg,
                                                         &s_cali) == ESP_OK);
    s_bat_ready = true;
}

uint32_t hal_battery_mv(void)
{
    if (!s_bat_ready) {
        return 0;
    }

    int sum = 0;
    for (int i = 0; i < BAT_SAMPLES; i++) {
        int raw = 0;
        adc_oneshot_read(s_adc, BAT_ADC_CHANNEL, &raw);
        sum += raw;
    }
    const int avg_raw = sum / BAT_SAMPLES;

    int mv_pin = 0;
    if (s_cali_valid) {
        adc_cali_raw_to_voltage(s_cali, avg_raw, &mv_pin);
    } else {
        mv_pin = (int)((int64_t)avg_raw * 2500 / 4095);
    }
    return (uint32_t)(mv_pin * BAT_DIVIDER);
}

static const char *reset_reason_str(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int wdt";
    case ESP_RST_TASK_WDT:  return "task wdt";
    case ESP_RST_WDT:       return "wdt";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_USB:       return "usb";
    default:                return "other";
    }
}

void hal_sysinfo(hal_sysinfo_t *out)
{
    static char s_build[48];

    memset(out, 0, sizeof(*out));

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    out->platform = "ESP32-S3";
    out->cores = (uint32_t)chip.cores;
    out->cpu_mhz = (uint32_t)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;

    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK) {
        out->flash_mb = flash_size / (1024u * 1024u);
    }
    out->heap_free = (uint32_t)esp_get_free_heap_size();

    const esp_app_desc_t *app = esp_app_get_description();
    if (app != NULL) {
        out->version = app->version;
        snprintf(s_build, sizeof(s_build), "%s %s", app->date, app->time);
        out->build = s_build;
    } else {
        out->version = "-";
        out->build = "-";
    }
    out->idf = esp_get_idf_version();
    out->reset = reset_reason_str();

    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        memcpy(out->mac, mac, sizeof(mac));
        out->has_mac = true;
    }
}

void hal_full_refresh(void)
{
    /* e-ink ghosting clear, same mechanism as paperboy's
     * ui_clear_ghosting(): 5 all-black then 5 all-white VIDEO frames
     * submitted through msg_flip().
     *
     * Do NOT use image mode here: msg_display_image() bypasses the video
     * dithering state machine (msg.c statebuf).  Returning to video mode
     * afterwards would NOP every pixel whose stale state already matches
     * the new target, leaving a blank panel and partially drawn screens.
     *
     * The flips change front_buffer, so re-acquire the HAL back-buffer
     * at the end; the app's next hal_present() overwrites it fully. */
    uint8_t *vb = msg_flip();

    for (int i = 0; i < 5; i++) {
        memset(vb, 0x00, EPD_VIDEO_FB_SIZE);
        vb = msg_flip();
    }
    for (int i = 0; i < 5; i++) {
        memset(vb, 0xFF, EPD_VIDEO_FB_SIZE);
        vb = msg_flip();
    }

    s_back = vb;
}

/* ── Touch beep (M5PaperS3 passive buzzer, GPIO21) ────────────────────────
 * Same drive scheme as paperboy's audio_poly_pwm: LEDC square wave, 50%
 * duty.  A short fixed-frequency tone is enough for UI feedback. */

#define BEEP_GPIO        21
#define BEEP_FREQ_HZ     2000
#define BEEP_MS          25
#define BEEP_DUTY_HALF   (1u << 11)   /* 50% of the 12-bit range */

static bool s_beep_ready;
static esp_timer_handle_t s_beep_timer;

/* esp_timer one-shot callback: stop the tone without blocking the caller. */
static void beep_stop(void *arg)
{
    (void)arg;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void beep_init(void)
{
    ledc_timer_config_t tcfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .timer_num       = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_12_BIT,
        .freq_hz         = BEEP_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&tcfg) != ESP_OK) {
        ESP_LOGW(TAG, "beep timer init failed");
        return;
    }

    ledc_channel_config_t ccfg = {
        .gpio_num   = BEEP_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
    };
    s_beep_ready = (ledc_channel_config(&ccfg) == ESP_OK);
    if (!s_beep_ready) {
        ESP_LOGW(TAG, "beep channel init failed");
        return;
    }

    const esp_timer_create_args_t targs = {
        .callback = beep_stop,
        .name     = "beep_stop",
    };
    if (esp_timer_create(&targs, &s_beep_timer) != ESP_OK) {
        s_beep_timer = NULL;
        ESP_LOGW(TAG, "beep timer create failed");
    }
}

void hal_beep(void)
{
    if (!s_beep_ready) {
        return;
    }
    if (s_beep_timer != NULL) {
        esp_timer_stop(s_beep_timer);
    }
    ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, BEEP_FREQ_HZ);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, BEEP_DUTY_HALF);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    if (s_beep_timer != NULL) {
        esp_timer_start_once(s_beep_timer, (uint64_t)BEEP_MS * 1000u);
    } else {
        beep_stop(NULL);
    }
}

void hal_power_off(void)
{
    /* The e-ink image is bistable: release the panel rails, then sleep
     * (GPIOs drop, the placard stays on screen).  The power button is a
     * reset, so pressing it reboots the firmware. */
    msg_power_down();
    esp_deep_sleep_start();
}

void hal_init(void)
{
    /* Display + touch bring-up (touch is non-fatal if absent). */
    msg_init();
    msg_start();
    tp_init();
    battery_init();
    beep_init();

    /* Condition the panel and establish a white background:
     * one full-black push followed by one full-white push
     * (each takes EPD_IMAGE_FIELDS frames; 600 ms covers it). */
    uint8_t *clear_fb = (uint8_t *)heap_caps_calloc(1, EPD_FB_SIZE,
                                                    MALLOC_CAP_INTERNAL);
    if (clear_fb != NULL) {
        memset(clear_fb, 0xFF, EPD_FB_SIZE);
        msg_display_image(clear_fb, false);   /* drive everything black */
        vTaskDelay(pdMS_TO_TICKS(600));
        msg_display_image(clear_fb, true);    /* drive everything white */
        vTaskDelay(pdMS_TO_TICKS(600));
        heap_caps_free(clear_fb);
    } else {
        ESP_LOGW(TAG, "boot clear buffer allocation failed, "
                 "skipping panel conditioning");
    }

    msg_enable_video(true);
    s_back = msg_flip();
}

void hal_present(const uint8_t *fb)
{
    /* 2bpp app fb → 1bpp MSG canvas (see file header for the mapping). */
    const int canvas_pitch = EPD_VIDEO_WIDTH / 8;   /* 120 bytes */

    for (int x = 0; x < HAL_W; x++) {
        uint8_t *crow = &s_back[(size_t)(HAL_W - 1 - x) * canvas_pitch];
        const int ashift = 6 - 2 * (x & 3);

        for (int y = 0; y < HAL_H; y++) {
            const int c =
                (fb[y * APP_PITCH + (x >> 2)] >> ashift) & 0x3;
            const int col = 3 * y;

            for (int i = 0; i < 3; i++) {
                const int cc = col + i;
                uint8_t *p    = &crow[cc >> 3];
                uint8_t  mask = (uint8_t)(0x80u >> (cc & 7));
                if (i < c) {
                    *p |= mask;
                } else {
                    *p &= (uint8_t)~mask;
                }
            }
        }
    }

    /* Submit at the next VSYNC (~57 fps), get a fresh back-buffer. */
    s_back = msg_flip();
}

bool hal_touch_read(int *x, int *y)
{
    const tp_point_t tp = tp_read_point();
    if (!tp.touched) {
        return false;
    }

    int sx, sy;
    tp_map_screen(tp.raw_x, tp.raw_y, &sx, &sy);
    *x = (HAL_W - 1) - sy / 3;
    *y = sx / 3;
    return true;
}

uint32_t hal_ticks_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

bool hal_quit(void)
{
    return false;   /* firmware never quits */
}

const char *hal_boot_screen(void)
{
    return NULL;    /* firmware always boots into the menu */
}
