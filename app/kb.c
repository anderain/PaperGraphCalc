#include "kb.h"
#include "gfx.h"

#include <string.h>

/* ── Layout constants ───────────────────────────────────────────────────── */

#define KB_AREA_Y      137
#define KB_KEY_H        20                           /* key height */
#define KB_ROW_GAP       2                           /* gap between rows */
#define KB_ROW0_Y      (KB_AREA_Y)                   /* 137..156 */
#define KB_ROW1_Y      (KB_AREA_Y + KB_KEY_H + KB_ROW_GAP)   /* 159..178 */
#define KB_TAB_Y       (KB_AREA_Y + 2 * KB_KEY_H + 2 * KB_ROW_GAP) /* 181..200 */
#define KB_PAGE_Y      (KB_TAB_Y + KB_KEY_H + 2)     /* 203: 2px gap to keys */
#define KB_PAGE_H      (HAL_H - KB_PAGE_Y)           /* 117 */

/* Fixed-key boxes (x0..x1 inclusive). */
#define KB_SPC_X0       2
#define KB_SPC_X1      58
#define KB_ENT_X0     121
#define KB_ENT_X1     177
#define KB_ARROW_X0    61
#define KB_ARROW_X1   118

/* Arrow sub-zones inside the cross key (12px pads, 2px insets). */
#define KB_UP_X0       78
#define KB_UP_X1      101
#define KB_UP_Y0       (KB_AREA_Y + 2)
#define KB_UP_Y1       (KB_AREA_Y + 13)
#define KB_DN_X0       78
#define KB_DN_X1      101
#define KB_DN_Y0       (KB_AREA_Y + 28)
#define KB_DN_Y1       (KB_AREA_Y + 39)
#define KB_LF_X0       63
#define KB_LF_X1       74
#define KB_LF_Y0       (KB_AREA_Y + 15)
#define KB_LF_Y1       (KB_AREA_Y + 26)
#define KB_RT_X0      105
#define KB_RT_X1      116
#define KB_RT_Y0       (KB_AREA_Y + 15)
#define KB_RT_Y1       (KB_AREA_Y + 26)

/* TAB row: four page selectors (42/42/43/43 px, 2 px gaps) spanning
 * 2..177 so both edges line up with SPC/BS and ESC/ENT. */
#define KB_TAB_COUNT    4
static const int s_tab_x0[KB_TAB_COUNT] = {   2,  46,  90, 135 };
static const int s_tab_x1[KB_TAB_COUNT] = {  43,  87, 132, 177 };
static const char *const s_tab_label[KB_TAB_COUNT] = {
    "NUM", "FN1", "FN2", "ALPHA"
};

/* Key ids for pressed feedback. */
#define KB_ID_SPC       101
#define KB_ID_UP        102
#define KB_ID_DOWN      103
#define KB_ID_LEFT      104
#define KB_ID_RIGHT     105
#define KB_ID_ENT       106
#define KB_ID_BS        107
#define KB_ID_ESC       108
#define KB_ID_TAB_BASE  110
#define KB_ID_PAGE_BASE 1000

/* Glyph indices in the hybird font. */
#define KB_GLYPH_UP      21
#define KB_GLYPH_DOWN    22
#define KB_GLYPH_LEFT    23
#define KB_GLYPH_RIGHT   24

/* ── Page definitions ───────────────────────────────────────────────────── */

typedef struct {
    const char *label;
    int         type;
    const char *text;
} kb_key_def_t;

typedef struct {
    int cols;
    int rows;
    const kb_key_def_t *keys;   /* row-major, one entry per cell */
} kb_page_def_t;

#define K(lbl, ev, txt) { lbl, ev, txt }
#define KTXT(txt)       K(txt, KB_EV_TEXT, txt)

/* Page 0: math / digits / constant. */
static const kb_key_def_t s_num_keys[] = {
    KTXT("="), KTXT("x"), KTXT("y"), KTXT("z"), KTXT("/"),
    KTXT("^"), KTXT("7"), KTXT("8"), KTXT("9"), KTXT("*"),
    KTXT("("), KTXT("4"), KTXT("5"), KTXT("6"), KTXT("-"),
    KTXT(")"), KTXT("1"), KTXT("2"), KTXT("3"), KTXT("+"),
    KTXT(","), KTXT("0"), KTXT("."), K("\xA7", KB_EV_TEXT, "pi"),
    K("\x08", KB_EV_ENTER, NULL),   /* CR glyph, same as ENT */
};

/* Page 1: common functions (4x3). */
static const kb_key_def_t s_fn1_keys[] = {
    K("sin",  KB_EV_TEXT, "sin("), K("cos",  KB_EV_TEXT, "cos("),
    K("tan",  KB_EV_TEXT, "tan("), K("asin", KB_EV_TEXT, "asin("),
    K("acos", KB_EV_TEXT, "acos("), K("atan", KB_EV_TEXT, "atan("),
    K("\xEB", KB_EV_TEXT, "sqr("),   /* radical glyph; inserts "sqr(" */
    K("exp",  KB_EV_TEXT, "exp("),
    K("abs",  KB_EV_TEXT, "abs("), K("log",  KB_EV_TEXT, "log("),
    K("ln",   KB_EV_TEXT, "ln("),  K("",     KB_EV_NONE, NULL),
};

/* Page 2: hyperbolic, calculus and series (4x3, last cells empty).
 * The calculus keys show math glyphs but insert the function prefix like
 * every other function key. */
static const kb_key_def_t s_fn2_keys[] = {
    K("sinh",  KB_EV_TEXT, "sinh("), K("cosh",  KB_EV_TEXT, "cosh("),
    K("tanh",  KB_EV_TEXT, "tanh("), K("asinh", KB_EV_TEXT, "asinh("),
    K("acosh", KB_EV_TEXT, "acosh("), K("atanh", KB_EV_TEXT, "atanh("),
    K("\xEC",  KB_EV_TEXT, "int("),  K("d/dx",  KB_EV_TEXT, "dif("),
    K("\x91",  KB_EV_TEXT, "sum("),  K("\x8F",  KB_EV_TEXT, "prd("),
    K("", KB_EV_NONE, NULL), K("", KB_EV_NONE, NULL),
};

/* Page 3: letters insert lowercase (the expression language's variables are
 * lowercase; fx-9860 keys behave the same way). */
static const kb_key_def_t s_alpha_keys[] = {
    K("A", KB_EV_TEXT, "a"), K("B", KB_EV_TEXT, "b"),
    K("C", KB_EV_TEXT, "c"), K("D", KB_EV_TEXT, "d"),
    K("E", KB_EV_TEXT, "e"), K("F", KB_EV_TEXT, "f"),
    K("G", KB_EV_TEXT, "g"), K("H", KB_EV_TEXT, "h"),
    K("I", KB_EV_TEXT, "i"), K("J", KB_EV_TEXT, "j"),
    K("K", KB_EV_TEXT, "k"), K("L", KB_EV_TEXT, "l"),
    K("M", KB_EV_TEXT, "m"), K("N", KB_EV_TEXT, "n"),
    K("O", KB_EV_TEXT, "o"), K("P", KB_EV_TEXT, "p"),
    K("Q", KB_EV_TEXT, "q"), K("R", KB_EV_TEXT, "r"),
    K("S", KB_EV_TEXT, "s"), K("T", KB_EV_TEXT, "t"),
    K("U", KB_EV_TEXT, "u"), K("V", KB_EV_TEXT, "v"),
    K("W", KB_EV_TEXT, "w"), K("X", KB_EV_TEXT, "x"),
    K("Y", KB_EV_TEXT, "y"), K("Z", KB_EV_TEXT, "z"),
    K(">", KB_EV_TEXT, ">"), K("<", KB_EV_TEXT, "<"),
    K("=", KB_EV_TEXT, "="), K("%", KB_EV_TEXT, "%"),
};

static const kb_page_def_t s_pages[] = {
    { 5, 5, s_num_keys },
    { 4, 3, s_fn1_keys },
    { 4, 3, s_fn2_keys },
    { 6, 5, s_alpha_keys },
};

static int s_page = 0;
static kb_context_t s_context = KB_CTX_GENERAL;

static const kb_key_def_t s_empty_key = { "", KB_EV_NONE, NULL };

/* int/dif/sum/prd are FN2 indices 6..9; hide them outside the calculator. */
static const kb_key_def_t *key_at(int idx)
{
    const kb_page_def_t *pg = &s_pages[s_page];

    if (s_page == 2 && s_context != KB_CTX_CALC &&
        idx >= 6 && idx <= 9) {
        return &s_empty_key;
    }
    return &pg->keys[idx];
}

/* ── Rendering helpers ──────────────────────────────────────────────────── */

static void draw_key_box(uint8_t *fb, int x0, int y0, int x1, int y1,
                         const char *label, bool pressed)
{
    if (pressed) {
        gfx_fill_rect(fb, x0, y0, x1, y1, GFX_BLACK);
    } else {
        gfx_fill_rect(fb, x0, y0, x1, y0, GFX_BLACK);
        gfx_fill_rect(fb, x0, y1, x1, y1, GFX_BLACK);
        gfx_fill_rect(fb, x0, y0, x0, y1, GFX_BLACK);
        gfx_fill_rect(fb, x1, y0, x1, y1, GFX_BLACK);
    }

    if (label != NULL && label[0] != '\0') {
        const int w = (int)strlen(label) * 6;
        const int tx = x0 + (x1 - x0 + 1 - w) / 2;
        const int ty = y0 + (y1 - y0 + 1 - 8) / 2;
        gfx_draw_text(fb, tx, ty, label, 1,
                      pressed ? GFX_WHITE : GFX_BLACK);
    }
}

/* Draw a single arrow glyph inside a sub-zone (inverted when pressed). */
static void draw_arrow(uint8_t *fb, int zx0, int zy0, int zx1, int zy1,
                       unsigned char glyph, bool pressed)
{
    if (pressed) {
        gfx_fill_rect(fb, zx0, zy0, zx1, zy1, GFX_BLACK);
    }
    const int tx = zx0 + (zx1 - zx0 + 1 - 6) / 2;
    const int ty = zy0 + (zy1 - zy0 + 1 - 8) / 2;
    gfx_draw_char(fb, tx, ty, glyph, 1, pressed ? GFX_WHITE : GFX_BLACK);
}

static void draw_tabs(uint8_t *fb, int pressed_id)
{
    const int y0 = KB_TAB_Y;
    const int y1 = KB_TAB_Y + KB_KEY_H - 1;

    for (int i = 0; i < KB_TAB_COUNT; i++) {
        draw_key_box(fb, s_tab_x0[i], y0, s_tab_x1[i], y1, s_tab_label[i],
                     pressed_id == KB_ID_TAB_BASE + i);

        if (i == s_page) {
            /* Selected: inner light-grey frame (3px inset). */
            const int ix0 = s_tab_x0[i] + 3;
            const int ix1 = s_tab_x1[i] - 3;
            const int iy0 = y0 + 3;
            const int iy1 = y1 - 3;
            gfx_fill_rect(fb, ix0, iy0, ix1, iy0, GFX_GREY_LIGHT);
            gfx_fill_rect(fb, ix0, iy1, ix1, iy1, GFX_GREY_LIGHT);
            gfx_fill_rect(fb, ix0, iy0, ix0, iy1, GFX_GREY_LIGHT);
            gfx_fill_rect(fb, ix1, iy0, ix1, iy1, GFX_GREY_LIGHT);
        }
    }
}

static void draw_fixed(uint8_t *fb, int pressed_id)
{
    const int r0y0 = KB_ROW0_Y;
    const int r0y1 = KB_ROW0_Y + KB_KEY_H - 1;
    const int r1y0 = KB_ROW1_Y;
    const int r1y1 = KB_ROW1_Y + KB_KEY_H - 1;

    draw_key_box(fb, KB_SPC_X0, r0y0, KB_SPC_X1, r0y1, "\x07",
                 pressed_id == KB_ID_SPC);
    draw_key_box(fb, KB_SPC_X0, r1y0, KB_SPC_X1, r1y1, "\x17",
                 pressed_id == KB_ID_BS);
    draw_key_box(fb, KB_ENT_X0, r0y0, KB_ENT_X1, r0y1, "\x05",
                 pressed_id == KB_ID_ESC);
    draw_key_box(fb, KB_ENT_X0, r1y0, KB_ENT_X1, r1y1, "\x08",
                 pressed_id == KB_ID_ENT);

    /* Arrow cross: a frame box carrying four direction glyphs. */
    draw_key_box(fb, KB_ARROW_X0, r0y0, KB_ARROW_X1, r1y1, NULL, false);
    draw_arrow(fb, KB_UP_X0, KB_UP_Y0, KB_UP_X1, KB_UP_Y1, KB_GLYPH_UP,
               pressed_id == KB_ID_UP);
    draw_arrow(fb, KB_DN_X0, KB_DN_Y0, KB_DN_X1, KB_DN_Y1, KB_GLYPH_DOWN,
               pressed_id == KB_ID_DOWN);
    draw_arrow(fb, KB_LF_X0, KB_LF_Y0, KB_LF_X1, KB_LF_Y1, KB_GLYPH_LEFT,
               pressed_id == KB_ID_LEFT);
    draw_arrow(fb, KB_RT_X0, KB_RT_Y0, KB_RT_X1, KB_RT_Y1, KB_GLYPH_RIGHT,
               pressed_id == KB_ID_RIGHT);
}

static void draw_page(uint8_t *fb, int pressed_id)
{
    const kb_page_def_t *pg = &s_pages[s_page];
    const int cw = HAL_W / pg->cols;
    const int ch = KB_PAGE_H / pg->rows;

    for (int r = 0; r < pg->rows; r++) {
        for (int c = 0; c < pg->cols; c++) {
            const int idx = r * pg->cols + c;
            const kb_key_def_t *k = key_at(idx);
            if (k->type == KB_EV_CONT) {
                continue;   /* drawn as part of the wide key before it */
            }

            int span = 1;
            if (c + 1 < pg->cols && key_at(idx + 1)->type == KB_EV_CONT) {
                span = 2;
            }

            const int x0 = c * cw + 1;
            const int y0 = KB_PAGE_Y + r * ch + 1;
            const int x1 = (c + span) * cw - 2;
            const int y1 = KB_PAGE_Y + (r + 1) * ch - 2;

            draw_key_box(fb, x0, y0, x1, y1, k->label,
                         pressed_id == KB_ID_PAGE_BASE + idx);
        }
    }
}

/* ── Public API ─────────────────────────────────────────────────────────── */

void kb_reset(void)
{
    s_page = 0;
}

void kb_set_context(kb_context_t ctx)
{
    s_context = ctx;
}

void kb_set_page(int page)
{
    if (page < 0) {
        page = 0;
    }
    if (page >= KB_PAGES) {
        page = KB_PAGES - 1;
    }
    s_page = page;
}

void kb_draw(uint8_t *fb, int pressed_id)
{
    draw_fixed(fb, pressed_id);
    draw_tabs(fb, pressed_id);
    draw_page(fb, pressed_id);
}

static bool in_rect(int x, int y, int x0, int y0, int x1, int y1)
{
    return x >= x0 && x <= x1 && y >= y0 && y <= y1;
}

kb_event_t kb_hit_test(int x, int y, int *pressed_id)
{
    kb_event_t ev = { KB_EV_NONE, NULL, 0 };
    if (pressed_id != NULL) {
        *pressed_id = KB_ID_NONE;
    }

    const int r0y0 = KB_ROW0_Y;
    const int r0y1 = KB_ROW0_Y + KB_KEY_H - 1;
    const int r1y0 = KB_ROW1_Y;
    const int r1y1 = KB_ROW1_Y + KB_KEY_H - 1;

    /* Fixed keys (the arrow cross spans both rows including the gap). */
    if (in_rect(x, y, KB_ARROW_X0, KB_AREA_Y, KB_ARROW_X1,
                KB_ROW1_Y + KB_KEY_H - 1)) {
        if (in_rect(x, y, KB_UP_X0, KB_UP_Y0, KB_UP_X1, KB_UP_Y1)) {
            ev.type = KB_EV_UP;
            if (pressed_id) *pressed_id = KB_ID_UP;
        } else if (in_rect(x, y, KB_DN_X0, KB_DN_Y0, KB_DN_X1, KB_DN_Y1)) {
            ev.type = KB_EV_DOWN;
            if (pressed_id) *pressed_id = KB_ID_DOWN;
        } else if (in_rect(x, y, KB_LF_X0, KB_LF_Y0, KB_LF_X1, KB_LF_Y1)) {
            ev.type = KB_EV_LEFT;
            if (pressed_id) *pressed_id = KB_ID_LEFT;
        } else if (in_rect(x, y, KB_RT_X0, KB_RT_Y0, KB_RT_X1, KB_RT_Y1)) {
            ev.type = KB_EV_RIGHT;
            if (pressed_id) *pressed_id = KB_ID_RIGHT;
        }
        return ev;
    }

    if (in_rect(x, y, KB_SPC_X0, r0y0, KB_SPC_X1, r0y1)) {
        ev.type = KB_EV_TEXT;
        ev.text = " ";
        if (pressed_id) *pressed_id = KB_ID_SPC;
        return ev;
    }
    if (in_rect(x, y, KB_SPC_X0, r1y0, KB_SPC_X1, r1y1)) {
        ev.type = KB_EV_BACKSPACE;
        if (pressed_id) *pressed_id = KB_ID_BS;
        return ev;
    }
    if (in_rect(x, y, KB_ENT_X0, r0y0, KB_ENT_X1, r0y1)) {
        ev.type = KB_EV_CANCEL;
        if (pressed_id) *pressed_id = KB_ID_ESC;
        return ev;
    }
    if (in_rect(x, y, KB_ENT_X0, r1y0, KB_ENT_X1, r1y1)) {
        ev.type = KB_EV_ENTER;
        if (pressed_id) *pressed_id = KB_ID_ENT;
        return ev;
    }

    /* TAB row: direct page selection. */
    if (y >= KB_TAB_Y && y < KB_TAB_Y + KB_KEY_H) {
        for (int i = 0; i < KB_TAB_COUNT; i++) {
            if (x >= s_tab_x0[i] && x <= s_tab_x1[i]) {
                ev.type = KB_EV_PAGE;
                ev.page = i;
                if (pressed_id) *pressed_id = KB_ID_TAB_BASE + i;
                return ev;
            }
        }
        return ev;
    }

    /* Page keys. */
    if (y >= KB_PAGE_Y) {
        const kb_page_def_t *pg = &s_pages[s_page];
        int c = x * pg->cols / HAL_W;
        int r = (y - KB_PAGE_Y) * pg->rows / KB_PAGE_H;
        if (c < 0) c = 0;
        if (c >= pg->cols) c = pg->cols - 1;
        if (r < 0) r = 0;
        if (r >= pg->rows) r = pg->rows - 1;

        int idx = r * pg->cols + c;
        while (idx > r * pg->cols && key_at(idx)->type == KB_EV_CONT) {
            idx--;
        }
        const kb_key_def_t *k = key_at(idx);
        ev.type = k->type;
        ev.text = k->text;
        if (pressed_id && k->type != KB_EV_NONE) {
            *pressed_id = KB_ID_PAGE_BASE + idx;
        }
        return ev;
    }

    return ev;
}
