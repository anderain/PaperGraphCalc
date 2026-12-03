#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/*
 * GT911 capacitive touch point, in the controller's native coordinate space.
 *
 * M5PaperS3 panel orientation (offset_rotation=1):
 *   raw_x : 0 .. 539  along the EPD short axis  (540 px)
 *   raw_y : 0 .. 959  along the EPD long axis   (960 px)
 *
 * Mapping to the 960x540 EPD landscape screen:
 *   EPD_x = raw_y
 *   EPD_y = 539 - raw_x
 */
typedef struct {
	bool     touched;   /* a finger is on the panel in this sample      */
	uint8_t  count;     /* number of simultaneous points (0..5)        */
	uint16_t raw_x;     /* first point, native x (0..539)              */
	uint16_t raw_y;     /* first point, native y (0..959)              */
} tp_point_t;

/**
 * Initialise the GT911 capacitive touchscreen over I2C.
 *
 * M5PaperS3 wiring:
 *   SDA  = GPIO 41
 *   SCL  = GPIO 42
 *   INT  = GPIO 48  (active-low when touch data is ready)
 *   I2C  = I2C_NUM_1 @ 400 kHz
 *   Addresses probed: 0x5D, 0x14 (GT911 supports both)
 *
 * Safe to call even if the hardware is absent; tp_read_point() will then
 * always return touched = false.
 */
esp_err_t tp_init(void);

/**
 * Poll the touchscreen.  Non-blocking: only touches the I2C bus when the
 * GT911 INT pin signals that a fresh sample is pending.
 */
tp_point_t tp_read_point(void);

/**
 * Map GT911 native coordinates to EPD screen coordinates (960x540).
 *
 * The demo draws in portrait logical coordinates (see gfx.h) with the
 * device held left-edge-up; conversion from EPD screen coordinates to
 * those logical coordinates is owned by the gfx layer, not the driver.
 */
static inline void tp_map_screen(uint16_t raw_x, uint16_t raw_y,
                                 int *sx, int *sy)
{
	*sx = (int)raw_y;
	*sy = 539 - (int)raw_x;
}
