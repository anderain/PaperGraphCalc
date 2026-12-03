/*
 * calc.c — Main screen calculator history.
 *
 * Eight-slot circular array; each slot holds the expression, its typeset
 * render tree (renderer-z, same engine as the 3D formula area) and the
 * result string (a formatted number or an error message).  Evaluation uses
 * the vendored Plotter-Z core (formula-z + evaluator-z) so the calculator
 * accepts the same language as the 3D expression editor: numbers,
 * + - * / ^, parentheses and functions such as sin/cos/tan/sqr/abs/ln/exp,
 * plus the constant pi.
 */

#include "calc.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "errfmt.h"
#include "gfx.h"
#include "hal.h"

#include "plotter/common/utils.h"
#include "plotter/formula-z/fz.h"
#include "plotter/evaluator-z/ez.h"
#include "plotter/renderer-z/rz.h"

/* ── History layout ─────────────────────────────────────────────────────── */

#define CALC_TOP        20
#define CALC_BOTTOM    274      /* exclusive; Calc button starts at 279 */
#define CALC_RESULT_H   10
#define CALC_EXPR_X      3
#define CALC_RESULT_X   (HAL_W - 3)
#define CALC_SLOT_GAP    8      /* 3px + divider + 4px between slots */
#define CALC_FALLBACK_CHARS 29  /* plain-text fallback for syntax errors */

typedef struct {
    char        expr[CALC_EXPR_MAX];
    char        result[CALC_RESULT_MAX];
    char        detail[CALC_DETAIL_MAX];   /* quoted offender (compile errors) */
    bool        ok;
    RenderNode *node;           /* typeset formula (NULL on parse error) */
} calc_slot_t;

static calc_slot_t s_slots[CALC_SLOTS];
static int         s_head;      /* next write position */
static int         s_count;

/* Displayed slot → expression row band (for tap-to-edit). */
typedef struct {
    int idx;
    int y0, y1;
} calc_hit_t;

static calc_hit_t s_hits[CALC_SLOTS];
static int        s_hit_count;

/* ── renderer-z → framebuffer callbacks ─────────────────────────────────── */

static RenderConfig s_rz;
static bool         s_rz_ready;
static uint8_t     *s_draw_fb;

static void rz_set_pixel(int x, int y)
{
    gfx_put_pixel(s_draw_fb, x, y, GFX_BLACK);
}

static void rz_plot_line(int x1, int y1, int x2, int y2)
{
    gfx_draw_line(s_draw_fb, x1, y1, x2, y2, GFX_BLACK);
}

static void rz_put_char(int x, int y, unsigned char ch)
{
    gfx_draw_char(s_draw_fb, x, y, ch, 1, GFX_BLACK);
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

/* ── Evaluation ─────────────────────────────────────────────────────────── */

/* Bounded copy: avoids -Wformat-truncation under the firmware's -Werror. */
static void copy_trunc(char *dst, int dstsz, const char *src)
{
    if (dstsz <= 0) {
        return;
    }
    size_t n = strlen(src);
    if (n > (size_t)(dstsz - 1)) {
        n = (size_t)(dstsz - 1);
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Evaluate `expr`; always tries to build the typeset render tree so the
 * expression is shown even when evaluation fails.  Fills `out` (summary)
 * and `detail` (quoted offender, may be empty).  Returns true on a finite
 * numeric result. */
static bool calc_eval(const char *expr, char *out, int outsize,
                      char *detail, int detailsize, RenderNode **out_node)
{
    char err[EZ_ERROR_CONTENT_LENGTH];

    *out_node = NULL;
    out[0] = '\0';
    detail[0] = '\0';

    FzAstNode *ast = FzParser_ParseExpression(expr);
    if (ast == NULL) {
        snprintf(out, outsize, "%s", "Syntax error");
        return false;
    }

    RenderNode *node = Render_Transform(ast, NULL, NULL);
    if (node != NULL) {
        RenderNode_CalculateSize(node, &s_rz);
        *out_node = node;
    }

    bool ok = false;
    EzMachine *vm = EzMachine_Create();
    if (vm == NULL) {
        snprintf(out, outsize, "%s", "Out of memory");
    } else {
        /* Calculator variables: pi plus the x/y/z keys from keyboard
         * page 1 (fixed at 0). */
        EzMachine_DeclareVariable(vm, "x");
        EzMachine_DeclareVariable(vm, "y");
        EzMachine_DeclareVariable(vm, "z");
        EzMachine_DeclareVariable(vm, "pi");
        EzMachine_AllocateVariables(vm);
        EzMachine_SetVariableByIndex(vm, 0, 0.0f);
        EzMachine_SetVariableByIndex(vm, 1, 0.0f);
        EzMachine_SetVariableByIndex(vm, 2, 0.0f);
        EzMachine_SetVariableByIndex(vm, 3, PZ_PI);

        const EzError code = EzMachine_Compile(vm, ast, err);
        if (code != EZERR_NONE) {
            errfmt_compile(code, err, out, outsize, detail, detailsize);
        } else {
            const PZ_FLOAT v = EzMachine_Eval(vm);
            if (vm->iLastError != EZRT_ERR_NONE) {
                errfmt_runtime(vm->iLastError, out, outsize, detail,
                               detailsize);
            } else if (isfinite((double)v)) {
                /* %.7g: single-precision honest digits, trailing zeros and
                 * the decimal point are dropped automatically. */
                snprintf(out, outsize, "%.7g", (double)v);
                ok = true;
            } else {
                snprintf(out, outsize, "%s", "Numeric overflow");
            }
        }
        EzMachine_Destroy(vm);
    }

    FzAstNode_Destroy(ast);
    return ok;
}

/* ── History access ─────────────────────────────────────────────────────── */

static int slot_newest(int back)
{
    return (s_head + CALC_SLOTS - 1 - back) % CALC_SLOTS;
}

void calc_push(const char *expr)
{
    bool blank = true;
    for (const char *p = expr; *p != '\0'; p++) {
        if (*p != ' ') {
            blank = false;
            break;
        }
    }
    if (blank) {
        return;
    }

    calc_slot_t *s = &s_slots[s_head];
    if (s->node != NULL) {
        RenderNode_Destroy(s->node);
        s->node = NULL;
    }

    /* The layout is computed in calc_eval, so the renderer config must be
     * ready even when the first push happens before the first draw. */
    rz_init();

    snprintf(s->expr, sizeof(s->expr), "%s", expr);
    s->ok = calc_eval(expr, s->result, sizeof(s->result),
                      s->detail, sizeof(s->detail), &s->node);

    s_head = (s_head + 1) % CALC_SLOTS;
    if (s_count < CALC_SLOTS) {
        s_count++;
    }
}

/* ── Persistent-history access ──────────────────────────────────────────── */

int calc_count(void)
{
    return s_count;
}

bool calc_get(int index, char *expr, int exprsz, char *result, int resultsz,
              char *detail, int detailsz, bool *ok)
{
    if (index < 0 || index >= s_count || expr == NULL || exprsz <= 0) {
        return false;
    }

    const int idx = (s_head + CALC_SLOTS - s_count + index) % CALC_SLOTS;
    const calc_slot_t *s = &s_slots[idx];

    copy_trunc(expr, exprsz, s->expr);
    if (result != NULL && resultsz > 0) {
        copy_trunc(result, resultsz, s->result);
    }
    if (detail != NULL && detailsz > 0) {
        copy_trunc(detail, detailsz, s->detail);
    }
    if (ok != NULL) {
        *ok = s->ok;
    }
    return true;
}

void calc_restore(const char *expr, const char *result, const char *detail,
                  bool ok)
{
    if (expr == NULL || expr[0] == '\0') {
        return;
    }

    calc_slot_t *s = &s_slots[s_head];
    if (s->node != NULL) {
        RenderNode_Destroy(s->node);
        s->node = NULL;
    }

    rz_init();
    copy_trunc(s->expr, sizeof(s->expr), expr);
    copy_trunc(s->result, sizeof(s->result), result != NULL ? result : "");
    copy_trunc(s->detail, sizeof(s->detail), detail != NULL ? detail : "");
    s->ok = ok;

    /* Rebuild the typeset formula, but do not evaluate: the stored result
     * is authoritative (an int/sum expression may be expensive). */
    s->node = NULL;
    FzAstNode *ast = FzParser_ParseExpression(expr);
    if (ast != NULL) {
        s->node = Render_Transform(ast, NULL, NULL);
        if (s->node != NULL) {
            RenderNode_CalculateSize(s->node, &s_rz);
        }
        FzAstNode_Destroy(ast);
    }

    s_head = (s_head + 1) % CALC_SLOTS;
    if (s_count < CALC_SLOTS) {
        s_count++;
    }
}

/* ── Drawing ────────────────────────────────────────────────────────────── */

void calc_clear(void)
{
    for (int i = 0; i < CALC_SLOTS; i++) {
        if (s_slots[i].node != NULL) {
            RenderNode_Destroy(s_slots[i].node);
            s_slots[i].node = NULL;
        }
        s_slots[i].expr[0] = '\0';
        s_slots[i].result[0] = '\0';
        s_slots[i].detail[0] = '\0';
        s_slots[i].ok = false;
    }
    s_head = 0;
    s_count = 0;
    s_hit_count = 0;
}

void calc_draw(uint8_t *fb)
{
    s_draw_fb = fb;
    s_hit_count = 0;
    rz_init();

    if (s_count == 0) {
        static const char hint[] = "Tap Calc to start";
        const int w = (int)strlen(hint) * 6;
        gfx_draw_text(fb, (HAL_W - w) / 2,
                      (CALC_TOP + CALC_BOTTOM) / 2 - 4, hint, 1,
                      GFX_GREY_LIGHT);
        return;
    }

    int y = CALC_BOTTOM;
    for (int k = 0; k < s_count; k++) {
        const int idx = slot_newest(k);
        const calc_slot_t *s = &s_slots[idx];

        int expr_h = 8;
        if (s->node != NULL) {
            expr_h = (int)(s->node->sLayout.iAscent +
                           s->node->sLayout.iDescent);
            if (expr_h < 8) {
                expr_h = 8;
            }
        }
        const int gap = 2;
        const int block_h = expr_h + gap + CALC_RESULT_H +
                            (s->detail[0] != '\0' ? CALC_RESULT_H : 0);
        const int top = y - block_h;
        if (top < CALC_TOP) {
            break;   /* no room for this (older) slot */
        }

        /* Light divider between adjacent slots, centred in the gap. */
        if (k > 0) {
            const int dy = top + block_h + CALC_SLOT_GAP / 2 - 1;
            gfx_fill_rect(fb, 6, dy, HAL_W - 7, dy, GFX_GREY_LIGHT);
        }

        if (s->node != NULL) {
            RenderNode_Draw(s->node, &s_rz, CALC_EXPR_X,
                            top + (int)s->node->sLayout.iAscent);
        } else {
            /* Unparsable input: show the raw text. */
            char buf[CALC_FALLBACK_CHARS + 1];
            copy_trunc(buf, sizeof(buf), s->expr);
            gfx_draw_text(fb, CALC_EXPR_X, top, buf, 1, GFX_BLACK);
        }

        const int color = s->ok ? GFX_BLACK : GFX_GREY_DARK;
        const int rw = (int)strlen(s->result) * 6;
        gfx_draw_text(fb, CALC_RESULT_X - rw, top + expr_h + gap,
                      s->result, 1, color);

        if (s->detail[0] != '\0') {
            const int dw = (int)strlen(s->detail) * 6;
            gfx_draw_text(fb, CALC_RESULT_X - dw,
                          top + expr_h + gap + CALC_RESULT_H, s->detail, 1,
                          color);
        }

        if (s_hit_count < CALC_SLOTS) {
            s_hits[s_hit_count].idx = idx;
            s_hits[s_hit_count].y0 = top;
            s_hits[s_hit_count].y1 = top + expr_h - 1;
            s_hit_count++;
        }

        y = top - CALC_SLOT_GAP;
    }
}

bool calc_hit(int x, int y, char *out, int outsize)
{
    if (x < 1 || x > HAL_W - 2) {
        return false;
    }
    for (int i = 0; i < s_hit_count; i++) {
        if (y >= s_hits[i].y0 && y <= s_hits[i].y1) {
            snprintf(out, outsize, "%s", s_slots[s_hits[i].idx].expr);
            return true;
        }
    }
    return false;
}
