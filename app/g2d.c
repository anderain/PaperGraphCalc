/*
 * g2d.c — 2D function grapher (Graph portal + Graph viewer).
 *
 * Slots hold either a cartesian function y = f(x) (variable x) or a polar
 * function r = f(t) (variable t, angle in radians); pi is available in
 * both.  Parsing / evaluation / typesetting reuse the vendored Plotter-Z
 * core.  Curves are sampled into screen-space polylines and cached; they
 * are rebuilt only when the view or a slot changes.
 */

#include "g2d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "errfmt.h"
#include "gfx.h"
#include "hal.h"

#include "plotter/common/utils.h"
#include "plotter/formula-z/fz.h"
#include "plotter/evaluator-z/ez.h"
#include "plotter/renderer-z/rz.h"

#define G2D_EXPR_MAX 160

#define G2D_CART  G2D_MODE_CART
#define G2D_POLAR G2D_MODE_POLAR

/* Portal rows (logical). */
#define G2D_ROW_TOP  20
#define G2D_ROW_H    55
#define G2D_ROW_GAP   2
#define G2D_ROW_X0    2
#define G2D_ROW_X1   (HAL_W - 3)     /* 177 */
#define G2D_TAG_X0    4
#define G2D_TAG_X1   25
#define G2D_EXPR_X   30

/* Viewer graph area (same band as the 3D viewer). */
#define G2D_X0   2
#define G2D_X1  176
#define G2D_Y0   18
#define G2D_Y1  246
#define G2D_W   (G2D_X1 - G2D_X0 + 1)
#define G2D_H   (G2D_Y1 - G2D_Y0 + 1)

#define G2D_MAX_PTS   512
#define G2D_POLAR_N   360
#define G2D_GRID_DIV  6.0f

typedef struct {
    char        expr[G2D_EXPR_MAX];
    int         mode;
    bool        valid;
    FzAstNode  *ast;
    EzMachine  *vm;
    RenderNode *node;
} g2d_slot_t;

static g2d_slot_t s_slots[G2D_SLOTS];
static char       s_error[EZ_ERROR_CONTENT_LENGTH];
static bool       s_init_done;

/* Viewer state (re-derived from the Window Editor ranges on entry). */
static float s_vx0 = -6.0f, s_vx1 = 6.0f;
static float s_vy0 = -6.0f, s_vy1 = 6.0f;
static bool  s_dirty = true;

typedef struct {
    int     n;
    int16_t xs[G2D_MAX_PTS];
    int16_t ys[G2D_MAX_PTS];
    uint8_t brk[G2D_MAX_PTS];   /* 1 = do not connect to previous point */
} g2d_curve_t;

static g2d_curve_t s_curves[G2D_SLOTS];

/* ── renderer-z → framebuffer ───────────────────────────────────────────── */

static RenderConfig s_rz;
static bool         s_rz_ready;
static uint8_t     *s_fb;

static void rz_set_pixel(int x, int y)
{
    gfx_put_pixel(s_fb, x, y, GFX_BLACK);
}

static void rz_plot_line(int x1, int y1, int x2, int y2)
{
    gfx_draw_line(s_fb, x1, y1, x2, y2, GFX_BLACK);
}

static void rz_put_char(int x, int y, unsigned char ch)
{
    gfx_draw_char(s_fb, x, y, ch, 1, GFX_BLACK);
}

static void rz_init(void)
{
    if (s_rz_ready) {
        return;
    }
    RenderConfig_GetDefaultStyle(&s_rz);
    RenderConfig_CalculateBigSymbolPoints(&s_rz);
    s_rz.sInterfaces.setPixel = rz_set_pixel;
    s_rz.sInterfaces.plotLine = rz_plot_line;
    s_rz.sInterfaces.putChar  = rz_put_char;
    s_rz_ready = true;
}

/* ── Slot compile / release ─────────────────────────────────────────────── */

static void slot_release(g2d_slot_t *s)
{
    if (s->node != NULL) {
        RenderNode_Destroy(s->node);
        s->node = NULL;
    }
    if (s->vm != NULL) {
        EzMachine_Destroy(s->vm);
        s->vm = NULL;
    }
    if (s->ast != NULL) {
        FzAstNode_Destroy(s->ast);
        s->ast = NULL;
    }
    s->valid = false;
}

static bool slot_load(g2d_slot_t *s)
{
    slot_release(s);

    if (s->expr[0] == '\0') {
        return true;   /* empty slot: nothing to compile */
    }

    s_error[0] = '\0';

    s->ast = FzParser_ParseExpression(s->expr);
    if (s->ast == NULL) {
        snprintf(s_error, sizeof(s_error), "%s", "Syntax error");
        return false;
    }

    s->node = Render_Transform(s->ast, NULL, NULL);
    if (s->node != NULL) {
        RenderNode_CalculateSize(s->node, &s_rz);
    }

    s->vm = EzMachine_Create();
    if (s->vm == NULL) {
        snprintf(s_error, sizeof(s_error), "%s", "Out of memory");
        return false;
    }
    EzMachine_DeclareVariable(s->vm, s->mode == G2D_POLAR ? "t" : "x");
    EzMachine_DeclareVariable(s->vm, "pi");
    EzMachine_AllocateVariables(s->vm);
    EzMachine_SetVariableByIndex(s->vm, 1, PZ_PI);

    {
        char err[EZ_ERROR_CONTENT_LENGTH];
        const EzError code = EzMachine_Compile(s->vm, s->ast, err);
        if (code != EZERR_NONE) {
            errfmt_compile_line(code, err, s_error, sizeof(s_error));
            return false;
        }
    }

    s->valid = true;
    return true;
}

/* ── Init / slot API ────────────────────────────────────────────────────── */

void g2d_init(void)
{
    if (s_init_done) {
        return;
    }
    s_init_done = true;
    rz_init();

    snprintf(s_slots[0].expr, sizeof(s_slots[0].expr), "%s", "sin(x)");
    s_slots[0].mode = G2D_CART;

    snprintf(s_slots[1].expr, sizeof(s_slots[1].expr), "%s", "cos(x)");
    s_slots[1].mode = G2D_CART;

    snprintf(s_slots[2].expr, sizeof(s_slots[2].expr), "%s", "3*(1+cos(t))");
    s_slots[2].mode = G2D_POLAR;

    s_slots[3].expr[0] = '\0';
    s_slots[3].mode = G2D_CART;

    for (int i = 0; i < G2D_SLOTS; i++) {
        slot_load(&s_slots[i]);
    }
    s_dirty = true;
}

void g2d_toggle_mode(int slot)
{
    if (slot < 0 || slot >= G2D_SLOTS) {
        return;
    }
    s_slots[slot].mode = (s_slots[slot].mode == G2D_CART) ? G2D_POLAR
                                                          : G2D_CART;
    slot_load(&s_slots[slot]);
    s_dirty = true;
}

bool g2d_get_expr(int slot, char *out, int outsize)
{
    if (slot < 0 || slot >= G2D_SLOTS || outsize <= 0) {
        return false;
    }
    snprintf(out, outsize, "%s", s_slots[slot].expr);
    return true;
}

void g2d_set_expr(int slot, const char *expr)
{
    if (slot < 0 || slot >= G2D_SLOTS) {
        return;
    }
    snprintf(s_slots[slot].expr, sizeof(s_slots[slot].expr), "%s", expr);
    slot_load(&s_slots[slot]);
    s_dirty = true;
}

int g2d_get_mode(int slot)
{
    if (slot < 0 || slot >= G2D_SLOTS) {
        return G2D_CART;
    }
    return s_slots[slot].mode;
}

void g2d_set_slot(int slot, int mode, const char *expr)
{
    if (slot < 0 || slot >= G2D_SLOTS) {
        return;
    }
    s_slots[slot].mode = (mode == G2D_POLAR) ? G2D_POLAR : G2D_CART;
    snprintf(s_slots[slot].expr, sizeof(s_slots[slot].expr), "%s",
             expr != NULL ? expr : "");
    slot_load(&s_slots[slot]);
    s_dirty = true;
}

bool g2d_any_curve(void)
{
    for (int i = 0; i < G2D_SLOTS; i++) {
        if (s_slots[i].valid) {
            return true;
        }
    }
    return false;
}

const char *g2d_error(void)
{
    return s_error;
}

/* ── Portal drawing ─────────────────────────────────────────────────────── */

static void draw_frame(int x0, int y0, int x1, int y1, int c)
{
    gfx_fill_rect(s_fb, x0, y0, x1, y0, c);
    gfx_fill_rect(s_fb, x0, y1, x1, y1, c);
    gfx_fill_rect(s_fb, x0, y0, x0, y1, c);
    gfx_fill_rect(s_fb, x1, y0, x1, y1, c);
}

static void draw_node_centered(RenderNode *node, int x0, int x1,
                               int y0, int y1)
{
    if (node == NULL) {
        return;
    }
    const int w = (int)node->sLayout.iWidth;
    const int h = (int)(node->sLayout.iAscent + node->sLayout.iDescent);
    int x = x0 + (x1 - x0 + 1 - w) / 2;
    if (x < x0) {
        x = x0;
    }
    const int baseline = y0 + (y1 - y0 + 1 - h) / 2 +
                         (int)node->sLayout.iAscent;
    RenderNode_Draw(node, &s_rz, x, baseline);
}

static int row_top(int i)
{
    return G2D_ROW_TOP + i * (G2D_ROW_H + G2D_ROW_GAP);
}

void g2d_draw_portal(uint8_t *fb)
{
    s_fb = fb;
    rz_init();

    for (int i = 0; i < G2D_SLOTS; i++) {
        const g2d_slot_t *s = &s_slots[i];
        const int y0 = row_top(i);
        const int y1 = y0 + G2D_ROW_H - 1;
        const int cy = (y0 + y1) / 2;

        draw_frame(G2D_ROW_X0, y0, G2D_ROW_X1, y1, GFX_GREY_DARK);

        /* Mode tag: tap to switch cartesian <-> polar. */
        gfx_fill_rect(fb, G2D_TAG_X0, cy - 6, G2D_TAG_X1, cy + 5, GFX_BLACK);
        gfx_draw_text(fb, G2D_TAG_X0 + 5, cy - 4,
                      s->mode == G2D_POLAR ? "r=" : "y=", 1, GFX_WHITE);

        if (s->node != NULL) {
            draw_node_centered(s->node, G2D_EXPR_X, G2D_ROW_X1 - 3, y0, y1);
        } else if (s->expr[0] == '\0') {
            gfx_draw_text(fb, G2D_EXPR_X, cy - 4, "empty", 1, GFX_GREY_LIGHT);
        } else {
            /* Parse error: show the raw text. */
            char buf[24];
            size_t n = strlen(s->expr);
            if (n > sizeof(buf) - 1) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, s->expr, n);
            buf[n] = '\0';
            gfx_draw_text(fb, G2D_EXPR_X, cy - 4, buf, 1, GFX_GREY_DARK);
        }
    }
}

/* ── Portal hit tests ───────────────────────────────────────────────────── */

static int row_at(int x, int y)
{
    if (x < G2D_ROW_X0 || x > G2D_ROW_X1) {
        return -1;
    }
    for (int i = 0; i < G2D_SLOTS; i++) {
        const int y0 = row_top(i);
        if (y >= y0 && y < y0 + G2D_ROW_H) {
            return i;
        }
    }
    return -1;
}

bool g2d_hit_tag(int x, int y, int *slot)
{
    const int i = row_at(x, y);
    if (i < 0 || x < G2D_TAG_X0 || x > G2D_TAG_X1) {
        return false;
    }
    *slot = i;
    return true;
}

bool g2d_hit_expr(int x, int y, int *slot)
{
    const int i = row_at(x, y);
    if (i < 0 || x <= G2D_TAG_X1) {
        return false;
    }
    *slot = i;
    return true;
}

/* ── View state ─────────────────────────────────────────────────────────── */

void g2d_view_begin(void)
{
    s_vx0 = Camera.xMin;
    s_vx1 = Camera.xMax;
    s_vy0 = Camera.yMin;
    s_vy1 = Camera.yMax;
    if (!(s_vx1 > s_vx0)) {
        s_vx0 = -6.0f;
        s_vx1 = 6.0f;
    }
    if (!(s_vy1 > s_vy0)) {
        s_vy0 = -6.0f;
        s_vy1 = 6.0f;
    }
    s_dirty = true;
}

void g2d_view_reset(void)
{
    g2d_view_begin();
}

void g2d_view_pan(int dx, int dy)
{
    const float wx = (s_vx1 - s_vx0) * dx / (float)(G2D_W - 1);
    const float wy = (s_vy1 - s_vy0) * dy / (float)(G2D_H - 1);
    s_vx0 -= wx;
    s_vx1 -= wx;
    s_vy0 += wy;
    s_vy1 += wy;
    s_dirty = true;
}

void g2d_view_zoom(int steps)
{
    if (steps == 0) {
        return;
    }
    float f = 1.0f;
    for (int i = 0; i < abs(steps); i++) {
        f *= 1.25f;
    }
    if (steps < 0) {
        f = 1.0f / f;
    }
    const float cx = (s_vx0 + s_vx1) * 0.5f;
    const float cy = (s_vy0 + s_vy1) * 0.5f;
    const float hx = (s_vx1 - s_vx0) * 0.5f / f;
    const float hy = (s_vy1 - s_vy0) * 0.5f / f;
    s_vx0 = cx - hx;
    s_vx1 = cx + hx;
    s_vy0 = cy - hy;
    s_vy1 = cy + hy;
    s_dirty = true;
}

/* ── Coordinate mapping ─────────────────────────────────────────────────── */

static int map_x(float x)
{
    float t = (x - s_vx0) / (s_vx1 - s_vx0);
    float px = (float)G2D_X0 + t * (G2D_W - 1);
    if (px < -2000.0f) px = -2000.0f;
    if (px > 2000.0f)  px = 2000.0f;
    return (int)px;
}

static int map_y(float y)
{
    float t = (y - s_vy0) / (s_vy1 - s_vy0);
    float py = (float)G2D_Y1 - t * (G2D_H - 1);
    if (py < -2000.0f) py = -2000.0f;
    if (py > 2000.0f)  py = 2000.0f;
    return (int)py;
}

/* ── Curve sampling ─────────────────────────────────────────────────────── */

static void curve_push(g2d_curve_t *c, int x, int y, bool brk)
{
    if (c->n >= G2D_MAX_PTS) {
        return;
    }
    c->xs[c->n] = (int16_t)x;
    c->ys[c->n] = (int16_t)y;
    c->brk[c->n] = brk ? 1 : 0;
    c->n++;
}

static void build_cart(const g2d_slot_t *s, g2d_curve_t *c)
{
    c->n = 0;
    if (!s->valid) {
        return;
    }

    bool prev = false;
    int prev_y = 0;

    for (int px = 0; px < G2D_W; px++) {
        const float x = s_vx0 + (s_vx1 - s_vx0) * px / (float)(G2D_W - 1);
        EzMachine_SetVariableByIndex(s->vm, 0, x);
        const PZ_FLOAT y = EzMachine_Eval(s->vm);
        if (!isfinite((double)y)) {
            prev = false;
            continue;
        }
        const int sy = map_y(y);
        bool brk = !prev;
        if (prev && abs(sy - prev_y) > 2 * G2D_H) {
            brk = true;   /* discontinuity / asymptote */
        }
        curve_push(c, G2D_X0 + px, sy, brk);
        prev = true;
        prev_y = sy;
    }
}

static void build_polar(const g2d_slot_t *s, g2d_curve_t *c)
{
    c->n = 0;
    if (!s->valid) {
        return;
    }

    bool need_brk = true;

    for (int i = 0; i <= G2D_POLAR_N; i++) {
        const float th = 2.0f * PZ_PI * (float)i / (float)G2D_POLAR_N;
        EzMachine_SetVariableByIndex(s->vm, 0, th);
        const PZ_FLOAT r = EzMachine_Eval(s->vm);
        if (!isfinite((double)r)) {
            need_brk = true;
            continue;
        }
        const float x = (float)r * cosf(th);
        const float y = (float)r * sinf(th);
        curve_push(c, map_x(x), map_y(y), need_brk);
        need_brk = false;
    }
}

static void rebuild_curves(void)
{
    for (int i = 0; i < G2D_SLOTS; i++) {
        if (s_slots[i].mode == G2D_POLAR) {
            build_polar(&s_slots[i], &s_curves[i]);
        } else {
            build_cart(&s_slots[i], &s_curves[i]);
        }
    }
    s_dirty = false;
}

/* ── Line clipping (Cohen–Sutherland, graph area) ───────────────────────── */

#define CLIP_LEFT    0x1
#define CLIP_RIGHT   0x2
#define CLIP_BOTTOM  0x4
#define CLIP_TOP     0x8

static int clip_code(int x, int y)
{
    int c = 0;
    if (x < G2D_X0)      c |= CLIP_LEFT;
    else if (x > G2D_X1) c |= CLIP_RIGHT;
    if (y < G2D_Y0)      c |= CLIP_TOP;
    else if (y > G2D_Y1) c |= CLIP_BOTTOM;
    return c;
}

static bool clip_line(int *px0, int *py0, int *px1, int *py1)
{
    int x0 = *px0, y0 = *py0, x1 = *px1, y1 = *py1;

    for (;;) {
        const int c0 = clip_code(x0, y0);
        const int c1 = clip_code(x1, y1);
        if ((c0 | c1) == 0) {
            break;
        }
        if ((c0 & c1) != 0) {
            return false;
        }
        const int c = (c0 != 0) ? c0 : c1;
        int x, y;
        if (c & CLIP_TOP) {
            x = x0 + (x1 - x0) * (G2D_Y0 - y0) / (y1 - y0);
            y = G2D_Y0;
        } else if (c & CLIP_BOTTOM) {
            x = x0 + (x1 - x0) * (G2D_Y1 - y0) / (y1 - y0);
            y = G2D_Y1;
        } else if (c & CLIP_RIGHT) {
            y = y0 + (y1 - y0) * (G2D_X1 - x0) / (x1 - x0);
            x = G2D_X1;
        } else {
            y = y0 + (y1 - y0) * (G2D_X0 - x0) / (x1 - x0);
            x = G2D_X0;
        }
        if (c == c0) {
            x0 = x; y0 = y;
        } else {
            x1 = x; y1 = y;
        }
    }

    *px0 = x0; *py0 = y0;
    *px1 = x1; *py1 = y1;
    return true;
}

static void draw_line_clipped(int x0, int y0, int x1, int y1, int c)
{
    if (clip_line(&x0, &y0, &x1, &y1)) {
        gfx_draw_line(s_fb, x0, y0, x1, y1, c);
    }
}

/* ── Grid / axes / curves ───────────────────────────────────────────────── */

static float nice_step(float range)
{
    if (!(range > 0.0f)) {
        return 1.0f;
    }
    const float raw = range / G2D_GRID_DIV;
    const float p = powf(10.0f, floorf(log10f(raw)));
    const float m = raw / p;
    const float nice = (m < 1.5f) ? 1.0f
                     : (m < 3.5f) ? 2.0f
                     : (m < 7.5f) ? 5.0f
                                  : 10.0f;
    return nice * p;
}

static void draw_grid(void)
{
    const float sx = nice_step(s_vx1 - s_vx0);
    const float sy = nice_step(s_vy1 - s_vy0);

    for (float x = ceilf(s_vx0 / sx) * sx; x <= s_vx1; x += sx) {
        const int px = map_x(x);
        gfx_draw_line(s_fb, px, G2D_Y0, px, G2D_Y1, GFX_GREY_LIGHT);
    }
    for (float y = ceilf(s_vy0 / sy) * sy; y <= s_vy1; y += sy) {
        const int py = map_y(y);
        gfx_draw_line(s_fb, G2D_X0, py, G2D_X1, py, GFX_GREY_LIGHT);
    }
}

static void draw_axes(void)
{
    if (s_vy0 < 0.0f && s_vy1 > 0.0f) {
        const int py = map_y(0.0f);
        gfx_draw_line(s_fb, G2D_X0, py, G2D_X1, py, GFX_BLACK);
    }
    if (s_vx0 < 0.0f && s_vx1 > 0.0f) {
        const int px = map_x(0.0f);
        gfx_draw_line(s_fb, px, G2D_Y0, px, G2D_Y1, GFX_BLACK);
    }
}

static void draw_curves(void)
{
    for (int i = 0; i < G2D_SLOTS; i++) {
        const g2d_curve_t *c = &s_curves[i];
        for (int k = 1; k < c->n; k++) {
            if (c->brk[k]) {
                continue;
            }
            draw_line_clipped(c->xs[k - 1], c->ys[k - 1],
                              c->xs[k], c->ys[k], GFX_BLACK);
        }
    }
}

void g2d_draw_viewer(uint8_t *fb, bool axes, bool grid)
{
    s_fb = fb;
    rz_init();

    if (s_dirty) {
        rebuild_curves();
    }

    if (grid) {
        draw_grid();
    }
    if (axes) {
        draw_axes();
    }
    draw_curves();
}
