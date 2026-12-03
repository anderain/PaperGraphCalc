#include "ui.h"
#include "gfx.h"
#include "kb.h"
#include "hal.h"

#include <stdio.h>
#include <string.h>

/* ── TopMenu ────────────────────────────────────────────────────────────── */

#define TOPBAR_POWER_X   (HAL_W - 4 - 8)   /* 168 */
#define TOPBAR_POWER_Y   4

static void topbar_base(uint8_t *fb)
{
    /* Grey background, black bottom separator, power icon at the right. */
    gfx_fill_rect(fb, 0, 0, HAL_W - 1, UI_TOPBAR_H - 1, GFX_GREY_LIGHT);
    gfx_fill_rect(fb, 0, UI_TOPBAR_H - 1, HAL_W - 1, UI_TOPBAR_H - 1,
                  GFX_BLACK);
    gfx_draw_sprite(fb, TOPBAR_POWER_X, TOPBAR_POWER_Y, &SPR_POWER,
                    GFX_BLACK);
}

void ui_topbar(uint8_t *fb, const char *title)
{
    const int text_y = (UI_TOPBAR_H - 1 - 8) / 2;

    topbar_base(fb);

    const int w = (int)strlen(title) * 6;
    gfx_draw_text(fb, (HAL_W - w) / 2, text_y, title, 1, GFX_BLACK);
}

void ui_topbar_logo(uint8_t *fb, const sprite_t *logo)
{
    topbar_base(fb);

    if (logo != NULL && logo->data != NULL) {
        const int x = (HAL_W - logo->w) / 2;
        const int y = (UI_TOPBAR_H - logo->h) / 2;
        gfx_draw_sprite(fb, x, y, logo, GFX_BLACK);
    }
}

bool ui_topbar_power_hit(int x, int y)
{
    return y >= 0 && y < UI_TOPBAR_H && x >= HAL_W - 24;
}

/* ── BottomMenu ─────────────────────────────────────────────────────────── */

#define BOTTOM_LEFT_W   44
#define BOTTOM_RIGHT_X  135
#define BOTTOM_ICON_Y   ((UI_BOTTOM_H - 8) / 2)   /* 4 */

/* Single-cell LiPo discharge curve (mV -> %). */
typedef struct {
    uint16_t mv;
    uint8_t  pct;
} batt_point_t;

static const batt_point_t s_batt_curve[] = {
    { 4200, 100 }, { 4100, 93 }, { 4000, 84 }, { 3900, 74 },
    { 3820, 63 },  { 3750, 52 }, { 3700, 43 }, { 3650, 33 },
    { 3600, 24 },  { 3500, 11 }, { 3400, 3 },  { 3300, 0 },
};

static int battery_pct(uint32_t mv)
{
    const int n = (int)(sizeof(s_batt_curve) / sizeof(s_batt_curve[0]));
    if (mv >= s_batt_curve[0].mv) {
        return 100;
    }
    if (mv <= s_batt_curve[n - 1].mv) {
        return 0;
    }
    for (int i = 1; i < n; i++) {
        if (mv >= s_batt_curve[i].mv) {
            const uint32_t hi_mv = s_batt_curve[i - 1].mv;
            const uint32_t lo_mv = s_batt_curve[i].mv;
            const int hi = s_batt_curve[i - 1].pct;
            const int lo = s_batt_curve[i].pct;
            return lo + (int)((mv - lo_mv) * (uint32_t)(hi - lo) /
                              (hi_mv - lo_mv));
        }
    }
    return 0;
}

int ui_battery_pct(uint32_t mv)
{
    return battery_pct(mv);
}

/* Battery icon: 20x10 frame + 1px anode line, 16x6 inner fill area. */
static void draw_battery(uint8_t *fb, int x, int y, int pct)
{
    /* Outer frame (1px). */
    gfx_fill_rect(fb, x, y, x + 19, y, GFX_BLACK);
    gfx_fill_rect(fb, x, y + 9, x + 19, y + 9, GFX_BLACK);
    gfx_fill_rect(fb, x, y, x, y + 9, GFX_BLACK);
    gfx_fill_rect(fb, x + 19, y, x + 19, y + 9, GFX_BLACK);

    /* Anode bump: 1px gap, then a 1x4 line. */
    gfx_fill_rect(fb, x + 21, y + 3, x + 21, y + 6, GFX_BLACK);

    /* Inner fill: 1px white ring already separates it from the frame. */
    if (pct > 0) {
        int w = (16 * pct + 50) / 100;
        if (w < 1) {
            w = 1;
        }
        gfx_fill_rect(fb, x + 2, y + 2, x + 1 + w, y + 7, GFX_BLACK);
    }
}

void ui_bottom_menu(uint8_t *fb, uint32_t battery_mv, bool can_back)
{
    const int y0 = UI_BOTTOM_Y;
    const int y1 = HAL_H - 1;

    gfx_fill_rect(fb, 0, y0, HAL_W - 1, y1, GFX_GREY_LIGHT);
    gfx_fill_rect(fb, 0, y0, HAL_W - 1, y0, GFX_BLACK);
    gfx_fill_rect(fb, BOTTOM_LEFT_W, y0, BOTTOM_LEFT_W, y1, GFX_BLACK);
    gfx_fill_rect(fb, BOTTOM_RIGHT_X, y0, BOTTOM_RIGHT_X, y1, GFX_BLACK);

    /* Left: go back (hidden on the root screen). */
    if (can_back) {
        gfx_draw_sprite(fb, (BOTTOM_LEFT_W - 8) / 2, y0 + BOTTOM_ICON_Y,
                        &SPR_GO_BACK, GFX_BLACK);
    }

    /* Right: full refresh. */
    gfx_draw_sprite(fb, BOTTOM_RIGHT_X + 1 +
                    (HAL_W - BOTTOM_RIGHT_X - 1 - 8) / 2,
                    y0 + BOTTOM_ICON_Y, &SPR_REFRESH, GFX_BLACK);

    /* Middle: battery icon + percentage. */
    const int pct = (battery_mv > 0) ? battery_pct(battery_mv) : 0;
    char buf[8];
    if (battery_mv > 0) {
        snprintf(buf, sizeof(buf), "%d%%", pct);
    } else {
        snprintf(buf, sizeof(buf), "%s", "--%");
    }
    const int tw = (int)strlen(buf) * 6;
    const int total = 22 + 2 + tw;
    const int cx = (BOTTOM_LEFT_W + 1 + BOTTOM_RIGHT_X) / 2;
    const int bx = cx - total / 2;

    draw_battery(fb, bx, y0 + 3, pct);
    gfx_draw_text(fb, bx + 24, y0 + (UI_BOTTOM_H - 8) / 2, buf, 1,
                  GFX_BLACK);
}

int ui_bottom_hit(int x, int y)
{
    if (y < UI_BOTTOM_Y) {
        return UI_BOTTOM_NONE;
    }
    if (x < BOTTOM_LEFT_W) {
        return UI_BOTTOM_BACK;
    }
    if (x >= BOTTOM_RIGHT_X) {
        return UI_BOTTOM_REFRESH;
    }
    return UI_BOTTOM_BATTERY;
}

/* ── BoxButton ──────────────────────────────────────────────────────────── */

void ui_box_button(uint8_t *fb, ui_rect_t r, const char *label, bool active)
{
    if (active) {
        gfx_fill_rect(fb, r.x0, r.y0, r.x1, r.y1, GFX_BLACK);
    } else {
        gfx_fill_rect(fb, r.x0, r.y0, r.x1, r.y0, GFX_BLACK);
        gfx_fill_rect(fb, r.x0, r.y1, r.x1, r.y1, GFX_BLACK);
        gfx_fill_rect(fb, r.x0, r.y0, r.x0, r.y1, GFX_BLACK);
        gfx_fill_rect(fb, r.x1, r.y0, r.x1, r.y1, GFX_BLACK);
    }

    if (label[0] != '\0') {
        const int w = (int)strlen(label) * 6;
        const int tx = r.x0 + (r.x1 - r.x0 + 1 - w) / 2;
        const int ty = r.y0 + (r.y1 - r.y0 + 1 - 8) / 2;
        gfx_draw_text(fb, tx, ty, label, 1, active ? GFX_WHITE : GFX_BLACK);
    }
}

#define ICON_BTN_INSET 8

void ui_box_button_icon(uint8_t *fb, ui_rect_t r, const char *label,
                        const sprite_t *icon)
{
    gfx_fill_rect(fb, r.x0, r.y0, r.x1, r.y0, GFX_BLACK);
    gfx_fill_rect(fb, r.x0, r.y1, r.x1, r.y1, GFX_BLACK);
    gfx_fill_rect(fb, r.x0, r.y0, r.x0, r.y1, GFX_BLACK);
    gfx_fill_rect(fb, r.x1, r.y0, r.x1, r.y1, GFX_BLACK);

    if (label != NULL && label[0] != '\0') {
        const int ty = r.y0 + (r.y1 - r.y0 + 1 - 8) / 2;
        gfx_draw_text(fb, r.x0 + ICON_BTN_INSET, ty, label, 1, GFX_BLACK);
    }

    if (icon != NULL && icon->data != NULL) {
        const int ix = r.x1 - ICON_BTN_INSET - icon->w;
        const int iy = r.y0 + (r.y1 - r.y0 + 1 - icon->h) / 2;
        gfx_draw_sprite(fb, ix, iy, icon, GFX_BLACK);
    }
}

void ui_button_icon_left(uint8_t *fb, ui_rect_t r, const sprite_t *icon,
                         const char *label)
{
    gfx_fill_rect(fb, r.x0, r.y0, r.x1, r.y0, GFX_BLACK);
    gfx_fill_rect(fb, r.x0, r.y1, r.x1, r.y1, GFX_BLACK);
    gfx_fill_rect(fb, r.x0, r.y0, r.x0, r.y1, GFX_BLACK);
    gfx_fill_rect(fb, r.x1, r.y0, r.x1, r.y1, GFX_BLACK);

    int tx = r.x0 + 6;
    if (icon != NULL && icon->data != NULL) {
        const int iy = r.y0 + (r.y1 - r.y0 + 1 - icon->h) / 2;
        gfx_draw_sprite(fb, r.x0 + 6, iy, icon, GFX_BLACK);
        tx = r.x0 + 6 + icon->w + 10;
    }

    if (label != NULL && label[0] != '\0') {
        const int ty = r.y0 + (r.y1 - r.y0 + 1 - 8) / 2;
        gfx_draw_text(fb, tx, ty, label, 1, GFX_BLACK);
    }
}

#define ICON_CELL_GAP 8

void ui_icon_cell(uint8_t *fb, ui_rect_t cell, const sprite_t *icon,
                  const char *label)
{
    const int w = cell.x1 - cell.x0 + 1;
    const int h = cell.y1 - cell.y0 + 1;
    const int iw = (icon != NULL) ? icon->w : 0;
    const int ih = (icon != NULL) ? icon->h : 0;
    const int block = ih + ICON_CELL_GAP + 8;

    int y = cell.y0 + (h - block) / 2;

    if (icon != NULL) {
        gfx_draw_sprite(fb, cell.x0 + (w - iw) / 2, y, icon, GFX_BLACK);
        y += ih + ICON_CELL_GAP;
    }

    if (label != NULL && label[0] != '\0') {
        const int lw = (int)strlen(label) * 6;
        gfx_draw_text(fb, cell.x0 + (w - lw) / 2, y, label, 1, GFX_BLACK);
    }
}

/* ── Shared touch edge tracking ─────────────────────────────────────────── */

/* A release must be observed for this many consecutive no-touch frames
 * (~35 ms at 57 fps) before the press is considered over.  This swallows
 * one-frame GT911 sample dropouts during a light tap, which otherwise
 * produce a second rising edge (double key press). */
#define TOUCH_RELEASE_FRAMES 2

static bool s_touch_down;
static int  s_release_streak;

bool ui_touch_poll(int *x, int *y, bool *rising)
{
    const bool touched = hal_touch_read(x, y);

    bool now_down;
    if (touched) {
        now_down = true;
        s_release_streak = 0;
    } else if (s_touch_down) {
        s_release_streak++;
        now_down = (s_release_streak < TOUCH_RELEASE_FRAMES);
    } else {
        now_down = false;
        s_release_streak = 0;
    }

    if (rising != NULL) {
        *rising = touched && !s_touch_down;
        if (*rising) {
            hal_beep();
        }
    }
    s_touch_down = now_down;
    return touched;
}

/* ── InputDialog ────────────────────────────────────────────────────────── */

#define DLG_TEXT_MAX  160

#define DLG_FIELD_X0    4
#define DLG_FIELD_X1   (HAL_W - 5)
#define DLG_FIELD_MY     2
#define DLG_LINE_H      10
#define DLG_SINGLE_Y0   24
#define DLG_SINGLE_Y1   44
#define DLG_MULTI_Y0    20
#define DLG_MULTI_Y1   131

static char s_scratch[DLG_TEXT_MAX];

static int field_chars_per_line(void)
{
    return (DLG_FIELD_X1 - DLG_FIELD_X0 - 2 * DLG_FIELD_MY) / 6;
}

static void draw_field(uint8_t *fb, const char *text, int cursor, bool multiline,
                       int single_view_x)
{
    const int fx0 = DLG_FIELD_X0, fx1 = DLG_FIELD_X1;
    const int fy0 = multiline ? DLG_MULTI_Y0 : DLG_SINGLE_Y0;
    const int fy1 = multiline ? DLG_MULTI_Y1 : DLG_SINGLE_Y1;
    const int cpl = field_chars_per_line();
    const int max_rows = multiline ? (fy1 - fy0 - 2 * DLG_FIELD_MY) / DLG_LINE_H
                                   : 1;
    const int len = (int)strlen(text);

    /* Frame */
    gfx_fill_rect(fb, fx0, fy0, fx1, fy0, GFX_BLACK);
    gfx_fill_rect(fb, fx0, fy1, fx1, fy1, GFX_BLACK);
    gfx_fill_rect(fb, fx0, fy0, fx0, fy1, GFX_BLACK);
    gfx_fill_rect(fb, fx1, fy0, fx1, fy1, GFX_BLACK);

    int scroll = 0;
    int view_x = single_view_x;
    if (multiline) {
        int cur_row = cursor / cpl;
        if (cur_row >= max_rows) {
            scroll = cur_row - max_rows + 1;
        }
    } else {
        if (cursor - view_x >= cpl) {
            view_x = cursor - cpl + 1;
        }
        if (cursor < view_x) {
            view_x = cursor;
        }
    }

    const int tx = fx0 + DLG_FIELD_MY;
    const int ty0 = fy0 + DLG_FIELD_MY;

    if (multiline) {
        for (int r = scroll; r < scroll + max_rows; r++) {
            const int row_start = r * cpl;
            if (row_start > len) {
                break;
            }
            const int ty = ty0 + (r - scroll) * DLG_LINE_H;
            for (int c = 0; c < cpl; c++) {
                const int idx = row_start + c;
                if (idx >= len) {
                    break;
                }
                gfx_draw_char(fb, tx + c * 6, ty, (unsigned char)text[idx],
                              1, GFX_BLACK);
            }
        }
        const int cur_row = cursor / cpl;
        const int cur_col = cursor % cpl;
        if (cur_row >= scroll && cur_row < scroll + max_rows) {
            const int ty = ty0 + (cur_row - scroll) * DLG_LINE_H;
            const int tcx = tx + cur_col * 6;
            gfx_fill_rect(fb, tcx, ty, tcx + 5, ty + 7, GFX_BLACK);
            if (cursor < len) {
                gfx_draw_char(fb, tcx, ty, (unsigned char)text[cursor], 1,
                              GFX_WHITE);
            }
        }
    } else {
        for (int c = 0; c < cpl; c++) {
            const int idx = view_x + c;
            if (idx >= len) {
                break;
            }
            gfx_draw_char(fb, tx + c * 6, ty0, (unsigned char)text[idx], 1,
                          GFX_BLACK);
        }
        const int tcx = tx + (cursor - view_x) * 6;
        gfx_fill_rect(fb, tcx, ty0, tcx + 5, ty0 + 7, GFX_BLACK);
        if (cursor < len) {
            gfx_draw_char(fb, tcx, ty0, (unsigned char)text[cursor], 1,
                          GFX_WHITE);
        }
    }
}

static void dialog_draw(uint8_t *fb, const char *title, int cursor,
                        bool multiline, int view_x, int pressed_id)
{
    memset(fb, COL_WHITE, APP_FB_SIZE);
    ui_topbar(fb, title);
    draw_field(fb, s_scratch, cursor, multiline, view_x);
    kb_draw(fb, pressed_id);
}

int ui_confirm_dialog(const char *title, const char *message)
{
    static uint8_t fb[APP_FB_SIZE];
    const ui_rect_t yes = { 2, 180, 87, 202 };
    const ui_rect_t no  = { 90, 180, 175, 202 };

    for (;;) {
        if (hal_quit()) {
            return UI_CONFIRM_NO;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        memset(fb, COL_WHITE, sizeof(fb));
        ui_topbar(fb, title);

        {
            const int w = (int)strlen(message) * 6;
            int x = (HAL_W - w) / 2;
            if (x < 2) {
                x = 2;
            }
            gfx_draw_text(fb, x, 100, message, 1, GFX_BLACK);
        }

        ui_box_button(fb, yes, "Yes", false);
        ui_box_button(fb, no, "No", false);
        hal_present(fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return UI_CONFIRM_POWER;
            }
            if (ui_hit(yes, tx, ty)) {
                return UI_CONFIRM_YES;
            }
            if (ui_hit(no, tx, ty)) {
                return UI_CONFIRM_NO;
            }
        }
    }
}

int ui_input_dialog(const char *title, char *buf, int bufsize, bool multiline,
                    ui_dlg_context_t ctx)
{
    static uint8_t fb[APP_FB_SIZE];

    strncpy(s_scratch, buf, DLG_TEXT_MAX - 1);
    s_scratch[DLG_TEXT_MAX - 1] = '\0';

    int cursor = (int)strlen(s_scratch);
    const int cpl = field_chars_per_line();
    int view_x = 0;

    kb_set_context(ctx == UI_DLG_CALC ? KB_CTX_CALC : KB_CTX_GENERAL);
    kb_reset();

    for (;;) {
        if (hal_quit()) {
            return UI_DLG_CANCEL;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return UI_DLG_POWER;
            }
            int pressed = KB_ID_NONE;
            const kb_event_t ev = kb_hit_test(tx, ty, &pressed);
            if (ev.type != KB_EV_NONE) {
                const int len = (int)strlen(s_scratch);
                switch (ev.type) {
                case KB_EV_TEXT: {
                    const int tl = (int)strlen(ev.text);
                    if (len + tl < DLG_TEXT_MAX) {
                        memmove(s_scratch + cursor + tl, s_scratch + cursor,
                                (size_t)(len - cursor + 1));
                        memcpy(s_scratch + cursor, ev.text, (size_t)tl);
                        cursor += tl;
                    }
                    break;
                }
                case KB_EV_BACKSPACE:
                    if (cursor > 0) {
                        memmove(s_scratch + cursor - 1, s_scratch + cursor,
                                (size_t)(len - cursor + 1));
                        cursor--;
                    }
                    break;
                case KB_EV_LEFT:
                    if (cursor > 0) {
                        cursor--;
                    }
                    break;
                case KB_EV_RIGHT:
                    if (cursor < len) {
                        cursor++;
                    }
                    break;
                case KB_EV_UP:
                    if (multiline && cursor / cpl > 0) {
                        const int col = cursor % cpl;
                        cursor = (cursor / cpl - 1) * cpl + col;
                        if (cursor > len) {
                            cursor = len;
                        }
                    }
                    break;
                case KB_EV_DOWN:
                    if (multiline) {
                        const int col = cursor % cpl;
                        int next = (cursor / cpl + 1) * cpl + col;
                        if (next > len) {
                            next = len;
                        }
                        cursor = next;
                    }
                    break;
                case KB_EV_ENTER:
                    strncpy(buf, s_scratch, (size_t)(bufsize - 1));
                    buf[bufsize - 1] = '\0';
                    return UI_DLG_OK;
                case KB_EV_CANCEL:
                    return UI_DLG_CANCEL;
                case KB_EV_PAGE:
                    kb_set_page(ev.page);
                    break;
                default:
                    break;
                }

                /* Single present per key event (with pressed feedback);
                 * the next frame then draws the normal state. */
                dialog_draw(fb, title, cursor, multiline, view_x, pressed);
                hal_present(fb);
                continue;
            }
        }

        dialog_draw(fb, title, cursor, multiline, view_x, -1);
        hal_present(fb);
    }
}
