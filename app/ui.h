#pragma once

#include <stdint.h>
#include <stdbool.h>

#include "sprites.h"

/*
 * UI widgets for the 180x320 logical screen.
 */

#define UI_TOPBAR_H 16
#define UI_BOTTOM_H 16
#define UI_BOTTOM_Y (HAL_H - UI_BOTTOM_H)   /* 304 */

typedef struct {
    int x0, y0, x1, y1;   /* inclusive */
} ui_rect_t;

/*
 * Grey TopMenu bar with black centered title, a bottom separator and the
 * 8x8 power icon at the right edge (tap = power off).
 */
void ui_topbar(uint8_t *fb, const char *title);
/* Same bar, but a centred 1bpp logo instead of the text title. */
void ui_topbar_logo(uint8_t *fb, const sprite_t *logo);
bool ui_topbar_power_hit(int x, int y);

/*
 * Grey BottomMenu bar with three touch zones:
 *   left   go-back icon (8x8)     -> parent screen
 *   middle battery icon + "NN%"   -> re-read the battery
 *   right  refresh icon (8x8)     -> full panel refresh
 * `can_back` hides the go-back icon on the root screen.
 */
#define UI_BOTTOM_NONE     0
#define UI_BOTTOM_BACK     1
#define UI_BOTTOM_BATTERY  2
#define UI_BOTTOM_REFRESH  3

void ui_bottom_menu(uint8_t *fb, uint32_t battery_mv, bool can_back);
int  ui_bottom_hit(int x, int y);

/* Battery voltage -> percent via the single-cell LiPo discharge curve
 * (clamped to 0..100). */
int ui_battery_pct(uint32_t mv);

/* Outlined box with centered label.  `active` inverts the box
 * (used for selected toggle buttons). */
void ui_box_button(uint8_t *fb, ui_rect_t r, const char *label, bool active);

/* Outlined box with a left-aligned label (8px inset, vertically centered)
 * and a right-aligned 1bpp icon (8px inset).  Used by the menu entries. */
void ui_box_button_icon(uint8_t *fb, ui_rect_t r, const char *label,
                        const sprite_t *icon);

/* Outlined row button: icon on the left, label immediately to its right,
 * both vertically centered.  The whole rect is the touch target. */
void ui_button_icon_left(uint8_t *fb, ui_rect_t r, const sprite_t *icon,
                         const char *label);

/* Frameless launcher cell: 48x32 icon horizontally centred with the
 * caption 8px below it, the whole block centred vertically.  Used by the
 * 2x3 menu grid. */
void ui_icon_cell(uint8_t *fb, ui_rect_t cell, const sprite_t *icon,
                  const char *label);

static inline bool ui_hit(ui_rect_t r, int x, int y)
{
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

/*
 * Shared touch-edge tracking for every screen and the input dialog.
 *
 * Must be used instead of raw hal_touch_read() + a local "was" flag:
 * the previous-touch state lives here, so a touch that is still held
 * while a new screen (or the dialog) opens does NOT produce a phantom
 * rising edge on the new UI.
 *
 * Returns true while the finger is down; *rising is set on the first
 * frame of a new touch.  Also emits the touch beep (hal_beep) once per
 * rising edge.
 */
bool ui_touch_poll(int *x, int *y, bool *rising);

/* InputDialog result codes. */
#define UI_DLG_OK      0
#define UI_DLG_CANCEL  1
#define UI_DLG_POWER   2   /* power icon tapped in the dialog's top bar */

/* Dialog caller context: only the calculator exposes the int/dif/sum/prd
 * shortcut keys on the FN2 page. */
typedef enum {
    UI_DLG_GENERAL = 0,
    UI_DLG_CALC
} ui_dlg_context_t;

/*
 * Modal input dialog: title bar, text field and the on-screen keyboard.
 *
 * `buf` holds the initial text; on UI_DLG_OK it receives the edited text
 * (truncated to bufsize); on CANCEL it is left untouched.
 * `ctx` selects the keyboard context: only UI_DLG_CALC exposes the
 * int/dif/sum/prd shortcut keys on FN2.
 *
 * No newline characters are ever inserted — `multiline` only enables
 * word-wrap style DISPLAY of long single-line text (the field then
 * spans several visual rows for easier editing).
 */
int ui_input_dialog(const char *title, char *buf, int bufsize,
                    bool multiline, ui_dlg_context_t ctx);

/* Simple full-screen Yes/No confirmation. */
#define UI_CONFIRM_NO     0
#define UI_CONFIRM_YES    1
#define UI_CONFIRM_POWER  2

int ui_confirm_dialog(const char *title, const char *message);
