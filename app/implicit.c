/*
 * implicit.c — implicit function plotting with interval arithmetic.
 *
 * The block-subdivision algorithm follows the Palm Plotter-Z frontend:
 * the canvas starts as 32x32 blocks; a block whose IA result cannot contain
 * zero is discarded, a 1x1 block containing zero becomes a pixel, and the
 * rest is split into four.  The upstream EzIaMachine_Eval() applies IA_Not
 * to the final interval, so "zero in the result" means the equation or
 * inequality holds.
 */

#include "implicit.h"

#include <math.h>
#include <string.h>

#include "errfmt.h"
#include "gfx.h"
#include "hal.h"

#include "plotter/common/utils.h"
#include "plotter/formula-z/fz.h"
#include "plotter/evaluator-z/ez.h"
#include "plotter/renderer-z/rz.h"

#define IMP_PITCH  (IMPLICIT_CANVAS_W / 8)          /* 20 bytes */
#define IMP_TILE   32
#define IMP_STACK  1024

typedef struct {
    int16_t x0, y0, x1, y1;
} imp_block_t;

static char         s_expr[160];
static FzAstNode   *s_ast;
static EzMachine   *s_vm;
static EzIaMachine *s_ia;
static RenderNode  *s_node;
static char         s_error[EZ_ERROR_CONTENT_LENGTH];
static bool         s_ready;
static bool         s_init_done;

static uint8_t s_bitmap[IMP_PITCH * IMPLICIT_CANVAS_H];
static bool    s_has_plot;
static float   s_plot_xmin, s_plot_xmax, s_plot_ymin, s_plot_ymax;

/* Formula area horizontal scroll; 0 = centred. */
static int s_formula_scroll;

static imp_block_t s_stack[IMP_STACK];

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

/* ── expression lifecycle ───────────────────────────────────────────────── */

static void implicit_release(void)
{
    if (s_ia != NULL) {
        EzIaMachine_Destroy(s_ia);
        s_ia = NULL;
    }
    if (s_vm != NULL) {
        EzMachine_Destroy(s_vm);
        s_vm = NULL;
    }
    if (s_ast != NULL) {
        FzAstNode_Destroy(s_ast);
        s_ast = NULL;
    }
    if (s_node != NULL) {
        RenderNode_Destroy(s_node);
        s_node = NULL;
    }
    s_ready = false;
}

static void copy_trunc(char *dst, size_t cap, const char *src)
{
    size_t n;

    if (cap == 0) {
        return;
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool implicit_set_expr(const char *expr)
{
    char err[EZ_ERROR_CONTENT_LENGTH];

    implicit_release();
    s_error[0] = '\0';
    s_formula_scroll = 0;

    if (expr == NULL || expr[0] == '\0') {
        s_expr[0] = '\0';
        copy_trunc(s_error, sizeof(s_error), "No expression");
        implicit_clear_bitmap();
        return false;
    }

    copy_trunc(s_expr, sizeof(s_expr), expr);

    s_ast = FzParser_ParseExpression(s_expr);
    if (s_ast == NULL) {
        copy_trunc(s_error, sizeof(s_error), "Syntax error");
        implicit_release();
        implicit_clear_bitmap();
        return false;
    }

    s_vm = EzMachine_Create();
    if (s_vm == NULL) {
        copy_trunc(s_error, sizeof(s_error), "Out of memory");
        implicit_release();
        implicit_clear_bitmap();
        return false;
    }

    EzMachine_DeclareVariable(s_vm, "x");
    EzMachine_DeclareVariable(s_vm, "y");
    EzMachine_DeclareVariable(s_vm, "pi");
    EzMachine_DeclareVariable(s_vm, "t");
    EzMachine_AllocateVariables(s_vm);
    EzMachine_SetVariableByIndex(s_vm, 2, PZ_PI);

    {
        const EzError code = EzMachine_Compile(s_vm, s_ast, err);
        if (code != EZERR_NONE) {
            errfmt_compile_line(code, err, s_error, sizeof(s_error));
            implicit_release();
            implicit_clear_bitmap();
            return false;
        }
    }

    s_ia = EzIaMachine_CreateFrom(s_vm);
    if (s_ia == NULL) {
        copy_trunc(s_error, sizeof(s_error), "Out of memory");
        implicit_release();
        implicit_clear_bitmap();
        return false;
    }

    rz_init();
    s_node = Render_Transform(s_ast, NULL, NULL);
    if (s_node != NULL) {
        RenderNode_CalculateSize(s_node, &s_rz);
    }

    s_ready = true;
    implicit_clear_bitmap();
    return true;
}

void implicit_init(void)
{
    if (s_init_done) {
        return;
    }
    s_init_done = true;
    (void)implicit_set_expr(IMPLICIT_DEFAULT_EXPR);
}

void implicit_clear(void)
{
    implicit_release();
    s_expr[0] = '\0';
    s_error[0] = '\0';
    s_formula_scroll = 0;
    implicit_clear_bitmap();
}

bool implicit_ready(void)
{
    return s_ready;
}

const char *implicit_error(void)
{
    return s_error;
}

void implicit_get_expr(char *out, int cap)
{
    if (out != NULL && cap > 0) {
        copy_trunc(out, (size_t)cap, s_expr);
    }
}

/* ── bitmap helpers ─────────────────────────────────────────────────────── */

void implicit_clear_bitmap(void)
{
    memset(s_bitmap, 0, sizeof(s_bitmap));
    s_has_plot = false;
}

bool implicit_bitmap_valid(void)
{
    return s_has_plot &&
           s_plot_xmin == Camera.xMin && s_plot_xmax == Camera.xMax &&
           s_plot_ymin == Camera.yMin && s_plot_ymax == Camera.yMax;
}

static void imp_set_pixel(int x, int y)
{
    if (x < 0 || x >= IMPLICIT_CANVAS_W || y < 0 || y >= IMPLICIT_CANVAS_H) {
        return;
    }
    s_bitmap[y * IMP_PITCH + (x >> 3)] |= (uint8_t)(0x80u >> (x & 7));
}

void implicit_blit(uint8_t *fb, int x0, int y0)
{
    if (!s_has_plot) {
        return;
    }

    for (int y = 0; y < IMPLICIT_CANVAS_H; y++) {
        const uint8_t *row = &s_bitmap[y * IMP_PITCH];
        for (int bx = 0; bx < IMP_PITCH; bx++) {
            uint8_t v = row[bx];
            if (v == 0) {
                continue;
            }
            for (int bit = 0; bit < 8; bit++) {
                if ((v & (0x80u >> bit)) != 0) {
                    gfx_put_pixel(fb, x0 + bx * 8 + bit, y0 + y,
                                  GFX_BLACK);
                }
            }
        }
    }
}

/* ── IA plot ────────────────────────────────────────────────────────────── */

static void imp_push(int x0, int y0, int x1, int y1, int *top)
{
    if (*top >= IMP_STACK) {
        return;
    }
    s_stack[*top].x0 = (int16_t)x0;
    s_stack[*top].y0 = (int16_t)y0;
    s_stack[*top].x1 = (int16_t)x1;
    s_stack[*top].y1 = (int16_t)y1;
    (*top)++;
}

static void imp_subdivide(int x0, int y0, int x1, int y1, int *top)
{
    int xm, ym;

    if (x1 - x0 <= 1 && y1 - y0 <= 1) {
        return;
    }
    xm = (x0 + x1) / 2;
    ym = (y0 + y1) / 2;
    imp_push(x0, y0, xm, ym, top);
    imp_push(xm, y0, x1, ym, top);
    imp_push(x0, ym, xm, y1, top);
    imp_push(xm, ym, x1, y1, top);
}

bool implicit_plot(uint8_t *fb, int x0, int y0,
                   bool (*progress)(int pct))
{
    const float xmin = Camera.xMin;
    const float xmax = Camera.xMax;
    const float ymin = Camera.yMin;
    const float ymax = Camera.yMax;
    float xscale, yscale;
    int done = 0;

    (void)fb;
    if (!s_ready || s_ia == NULL) {
        return false;
    }
    s_error[0] = '\0';
    if (!(xmax > xmin) || !(ymax > ymin)) {
        copy_trunc(s_error, sizeof(s_error), "Invalid window");
        return false;
    }

    implicit_clear_bitmap();
    s_plot_xmin = xmin;
    s_plot_xmax = xmax;
    s_plot_ymin = ymin;
    s_plot_ymax = ymax;
    s_has_plot = true;   /* partial bitmap is visible from the first tile */
    xscale = (xmax - xmin) / (float)IMPLICIT_CANVAS_W;
    yscale = (ymax - ymin) / (float)IMPLICIT_CANVAS_H;

    for (int ty = 0; ty < IMPLICIT_CANVAS_H; ty += IMP_TILE) {
        for (int tx = 0; tx < IMPLICIT_CANVAS_W; tx += IMP_TILE) {
            int top = 0;
            const int tx1 = (tx + IMP_TILE < IMPLICIT_CANVAS_W)
                                ? tx + IMP_TILE : IMPLICIT_CANVAS_W;
            const int ty1 = (ty + IMP_TILE < IMPLICIT_CANVAS_H)
                                ? ty + IMP_TILE : IMPLICIT_CANVAS_H;

            imp_push(tx, ty, tx1, ty1, &top);

            while (top > 0) {
                const imp_block_t b = s_stack[--top];
                EzInterval ivl_x, ivl_y, ivl_result;

                if (b.x1 <= b.x0 || b.y1 <= b.y0) {
                    continue;
                }

                ivl_x.fLow  = xmin + (float)b.x0 * xscale;
                ivl_x.fHigh = xmin + (float)b.x1 * xscale;
                ivl_y.fHigh = ymax - (float)b.y0 * yscale;
                ivl_y.fLow  = ymax - (float)b.y1 * yscale;

                EzIaMachine_SetVariableByIndex(s_ia, 0,
                                               ivl_x.fLow, ivl_x.fHigh);
                EzIaMachine_SetVariableByIndex(s_ia, 1,
                                               ivl_y.fLow, ivl_y.fHigh);
                EzIaMachine_Eval(s_ia, &ivl_result);

                if (ivl_result.fHigh < 0.0f || ivl_result.fLow > 0.0f) {
                    continue;
                }

                if (b.x1 - b.x0 == 1 && b.y1 - b.y0 == 1) {
                    imp_set_pixel(b.x0, b.y0);
                    continue;
                }

                imp_subdivide(b.x0, b.y0, b.x1, b.y1, &top);
            }

            done++;
            if (progress != NULL) {
                const int pct = done * 100 /
                                ((IMPLICIT_CANVAS_W / IMP_TILE) *
                                 (IMPLICIT_CANVAS_H / IMP_TILE));
                if (!progress(pct)) {
                    s_has_plot = false;
                    return false;
                }
            }
        }
    }

    s_plot_xmin = xmin;
    s_plot_xmax = xmax;
    s_plot_ymin = ymin;
    s_plot_ymax = ymax;
    s_has_plot = true;
    return true;
}

/* ── formula area ───────────────────────────────────────────────────────── */

void implicit_formula_drag(int dx, int view_w)
{
    int limit;

    if (s_node == NULL || view_w <= 0) {
        return;
    }

    const int w = (int)s_node->sLayout.iWidth;
    const int extra = w - view_w;
    if (extra <= 0) {
        s_formula_scroll = 0;
        return;
    }

    limit = extra / 2;
    s_formula_scroll += dx;
    if (s_formula_scroll > limit) {
        s_formula_scroll = limit;
    }
    if (s_formula_scroll < -limit) {
        s_formula_scroll = -limit;
    }
}

void implicit_draw_formula(uint8_t *fb, int x0, int y0, int x1, int y1)
{
    const int rw = x1 - x0 + 1;
    const int rh = y1 - y0 + 1;

    s_fb = fb;
    rz_init();
    gfx_set_clip(x0, y0, x1, y1);

    if (s_node != NULL) {
        const int w = (int)s_node->sLayout.iWidth;
        const int h = (int)(s_node->sLayout.iAscent +
                            s_node->sLayout.iDescent);
        const int x = x0 + (rw - w) / 2 + s_formula_scroll;
        const int baseline = y0 + (rh - h) / 2 +
                             (int)s_node->sLayout.iAscent;
        RenderNode_Draw(s_node, &s_rz, x, baseline);
        gfx_clear_clip();
        return;
    }

    /* Fallback: raw text, clipped to the formula area. */
    if (s_expr[0] == '\0') {
        static const char hint[] = "Enter expression";
        const int w = (int)strlen(hint) * 6;
        gfx_draw_text(fb, x0 + (rw - w) / 2, y0 + (rh - 8) / 2,
                      hint, 1, GFX_GREY_LIGHT);
    } else {
        char buf[32];
        size_t cap = (size_t)(rw / 6) + 1;
        if (cap > sizeof(buf)) {
            cap = sizeof(buf);
        }
        copy_trunc(buf, cap, s_expr);
        gfx_draw_text(fb, x0 + 2, y0 + (rh - 8) / 2, buf, 1, GFX_BLACK);
    }
    gfx_clear_clip();
}
