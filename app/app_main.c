/*
 * app_main — PaperGraphCalc.
 *
 * Four screens plus the modal input dialog:
 *
 *   MENU      TopBar "PaperGraphCalc", four entries (Main / Graph /
 *             3D Graph / Window).  Graph is a visual placeholder for now.
 *   MAIN      Calculator: 8-slot circular history of typeset expressions
 *             and right-aligned results; Calc button opens the editor.
 *   WINDOW    Sampling window editor (X/Y/Z/U/V min/max and grid counts),
 *             Init restores the project defaults.
 *   PORTAL    TopBar "3D Graph".  Formula area on top, two button rows below:
 *               Z= | Params      cartesian z=f(x,y) vs parametric x/y/z(u,v)
 *               Samples | Plot> samples browser / start plotting
 *             Cartesian shows one cell with the "z=" expression; parametric
 *             shows three stacked cells ("x=", "y=", "z=").  Tapping a cell
 *             opens the expression editor.
 *   SAMPLES   Sample list (Plotter-Z samples.h); a tap loads the sample and
 *             returns to the portal.
 *   GRAPH     Wireframe surface with Box / Axis / ortho-perspective options.
 *             Two button rows: gesture mode (Camera / Pan / Zoom / FOV) and
 *             toggles (Reset / Box / Axis / Ortho-Persp).  Drag performs the
 *             selected gesture.  TopMenu Back returns to the portal.
 *   OFF       BottomMenu power: brief OFF indicator, then a blank panel
 *             (power-off look).  The device must be power-cycled to recover.
 *
 * The Plotter-Z core (parse / VM / typeset / camera) is used as in the fx-9860
 * frontend; see app/plotter/.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "hal.h"
#include "gfx.h"
#include "kb.h"
#include "ui.h"
#include "calc.h"
#include "errfmt.h"
#include "g2d.h"
#include "history.h"
#include "implicit.h"
#include "iz_host.h"
#include "program.h"

#include "plotter/common/utils.h"
#include "plotter/formula-z/fz.h"
#include "plotter/evaluator-z/ez.h"
#include "plotter/renderer-z/rz.h"

/* The vendored sample table includes the implicit entries only for the
 * Palm target.  Select that table so the Implicit screen has samples. */
#define PLATFORM_PALM_OS 1
#include "plotter/samples.h"

#define DEFAULT_EXPR   "sin(x)+cos(y)"
#define DEFAULT_PARM_X "5*sin(u)*cos(v)"
#define DEFAULT_PARM_Y "5*sin(u)*sin(v)"
#define DEFAULT_PARM_Z "5*cos(u)"
#define Z_PREFIX       "z="

#define EXPR_MAX       160

/* Camera / viewport porting parameters (fx-9860 defaults, 180x320). */
#define VIEW_CX        90
#define VIEW_S         86

#define GRAPH_TOP      UI_TOPBAR_H                    /* 16 */
#define GRAPH_BOTTOM   248                            /* exclusive */
#define VIEW_CY_GRAPH  ((GRAPH_TOP + GRAPH_BOTTOM) / 2)

#define CART_GRID_DEF  24
#define PARM_GRID_DEF  20
#define SAMPLE_GRID    20
#define GRID_MAX       30
#define PARM_GRID_MAX  20

#define DRAG_DEG_PER_PX 0.5f
#define LEVEL_STEP_PX   16

/* Screens. */
enum {
    SCR_MENU = 0,
    SCR_MAIN,
    SCR_WINDOW,
    SCR_PORTAL,
    SCR_SAMPLES,
    SCR_GRAPH,
    SCR_G2D_PORTAL,
    SCR_G2D_VIEW,
    SCR_IMPLICIT,
    SCR_IMPLICIT_SAMPLES,
    SCR_INFO,
    SCR_SETTINGS,
    SCR_PROGRAM,
    SCR_PROGRAM_FILES,
    SCR_OFF,
    SCR_QUIT = 99,
};

/* Graph drag gestures. */
enum { GEST_CAMERA = 0, GEST_PAN, GEST_ZOOM, GEST_FOV, GEST_COUNT };

static uint8_t      s_fb[APP_FB_SIZE];
static RenderConfig s_rz;
static char         s_error[EZ_ERROR_CONTENT_LENGTH];

static int  s_func_type = FUNC_TYPE_CARTESIAN;
static bool s_ortho;
static bool s_draw_box;
static bool s_draw_axes;

/* Cartesian surface: z = f(x, y). */
static char         s_expr[EXPR_MAX] = DEFAULT_EXPR;
static FzAstNode   *s_ast;
static EzMachine   *s_vm;
static RenderNode  *s_rnode;

/* Parametric surface: x = fx(u,v), y = fy(u,v), z = fz(u,v). */
static char         s_parm_expr[3][EXPR_MAX] = {
    DEFAULT_PARM_X,
    DEFAULT_PARM_Y,
    DEFAULT_PARM_Z
};
static FzAstNode   *s_p_ast[3];
static EzMachine   *s_p_vm[3];
static RenderNode  *s_p_rnode[3];
static const char *const s_parm_prefix[3] = { "x=", "y=", "z=" };
static const char *const s_parm_title[3] = {
    "Edit x(u,v)=", "Edit y(u,v)=", "Edit z(u,v)="
};

/* Normalized [-1,1] vertex buffers (upstream layout, fixed stride). */
static PZ_FLOAT s_xbuf[GRID_MAX];
static PZ_FLOAT s_ybuf[GRID_MAX];
static PZ_FLOAT s_zbuf[GRID_MAX * GRID_MAX];
static PZ_FLOAT s_px[PARM_GRID_MAX * PARM_GRID_MAX];
static PZ_FLOAT s_py[PARM_GRID_MAX * PARM_GRID_MAX];
static PZ_FLOAT s_pz[PARM_GRID_MAX * PARM_GRID_MAX];

#define SAMPLE_COUNT ((int)(sizeof(PlotterZSamples) / sizeof(PlotterZSamples[0])))

/* ── renderer-z callbacks → our framebuffer ─────────────────────────────── */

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

/* ── helpers ────────────────────────────────────────────────────────────── */

static int norm_deg(int d)
{
    d %= 360;
    if (d < 0) {
        d += 360;
    }
    return d;
}

static void refresh_trig(void)
{
    Camera.uTrigBuf.sFloat.sinA = sinf(Camera.iAlphaDeg * PZ_PI / 180.0f);
    Camera.uTrigBuf.sFloat.cosA = cosf(Camera.iAlphaDeg * PZ_PI / 180.0f);
    Camera.uTrigBuf.sFloat.sinB = sinf(Camera.iBetaDeg * PZ_PI / 180.0f);
    Camera.uTrigBuf.sFloat.cosB = cosf(Camera.iBetaDeg * PZ_PI / 180.0f);
}

static void project(PZ_FLOAT x, PZ_FLOAT y, PZ_FLOAT z, int *ox, int *oy)
{
    if (s_ortho) {
        PzCamera_OrthoProjectFloat(x, y, z, ox, oy);
    } else {
        PzCamera_PerspProjectFloat(x, y, z, ox, oy);
    }
}

/* ── Cohen–Sutherland clip to the graph viewport ────────────────────────── */

#define CLIP_LEFT    0x1
#define CLIP_RIGHT   0x2
#define CLIP_BOTTOM  0x4
#define CLIP_TOP     0x8

static int clip_code(int x, int y, int xmin, int xmax, int ymin, int ymax)
{
    int c = 0;
    if (x < xmin)      c |= CLIP_LEFT;
    else if (x > xmax) c |= CLIP_RIGHT;
    if (y < ymin)      c |= CLIP_TOP;
    else if (y > ymax) c |= CLIP_BOTTOM;
    return c;
}

static bool clip_line(int *px0, int *py0, int *px1, int *py1)
{
    const int xmin = 1, xmax = HAL_W - 3;
    const int ymin = GRAPH_TOP + 1, ymax = GRAPH_BOTTOM - 1;
    int x0 = *px0, y0 = *py0, x1 = *px1, y1 = *py1;

    for (;;) {
        const int c0 = clip_code(x0, y0, xmin, xmax, ymin, ymax);
        const int c1 = clip_code(x1, y1, xmin, xmax, ymin, ymax);
        if ((c0 | c1) == 0) {
            break;
        }
        if ((c0 & c1) != 0) {
            return false;
        }
        const int c = (c0 != 0) ? c0 : c1;
        int x, y;
        if (c & CLIP_TOP) {
            x = x0 + (x1 - x0) * (ymin - y0) / (y1 - y0);
            y = ymin;
        } else if (c & CLIP_BOTTOM) {
            x = x0 + (x1 - x0) * (ymax - y0) / (y1 - y0);
            y = ymax;
        } else if (c & CLIP_RIGHT) {
            y = y0 + (y1 - y0) * (xmax - x0) / (x1 - x0);
            x = xmax;
        } else {
            y = y0 + (y1 - y0) * (xmin - x0) / (x1 - x0);
            x = xmin;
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

static void draw_line_g(int x0, int y0, int x1, int y1, int c)
{
    if (clip_line(&x0, &y0, &x1, &y1)) {
        gfx_draw_line(s_fb, x0, y0, x1, y1, c);
    }
}

/* ── Plotter-Z core: cartesian z = f(x, y) ──────────────────────────────── */

static void cart_destroy(void)
{
    if (s_rnode != NULL) {
        RenderNode_Destroy(s_rnode);
        s_rnode = NULL;
    }
    if (s_vm != NULL) {
        EzMachine_Destroy(s_vm);
        s_vm = NULL;
    }
    if (s_ast != NULL) {
        FzAstNode_Destroy(s_ast);
        s_ast = NULL;
    }
}

static bool cart_load(const char *expr)
{
    cart_destroy();
    s_error[0] = '\0';

    s_ast = FzParser_ParseExpression(expr);
    if (s_ast == NULL) {
        snprintf(s_error, sizeof(s_error), "%s", "Syntax error");
        return false;
    }

    s_vm = EzMachine_Create();
    if (s_vm == NULL) {
        snprintf(s_error, sizeof(s_error), "%s", "Out of memory");
        return false;
    }
    EzMachine_DeclareVariable(s_vm, "x");
    EzMachine_DeclareVariable(s_vm, "y");
    EzMachine_DeclareVariable(s_vm, "pi");
    EzMachine_DeclareVariable(s_vm, "t");
    EzMachine_AllocateVariables(s_vm);
    EzMachine_SetVariableByIndex(s_vm, 2, PZ_PI);

    {
        char err[EZ_ERROR_CONTENT_LENGTH];
        const EzError code = EzMachine_Compile(s_vm, s_ast, err);
        if (code != EZERR_NONE) {
            errfmt_compile_line(code, err, s_error, sizeof(s_error));
            return false;
        }
    }

    s_rnode = Render_Transform(s_ast, Z_PREFIX, NULL);
    if (s_rnode == NULL) {
        snprintf(s_error, sizeof(s_error), "%s", "Render failed");
        return false;
    }
    RenderNode_CalculateSize(s_rnode, &s_rz);
    return true;
}

/* ── Plotter-Z core: parametric x/y/z(u, v) ─────────────────────────────── */

static void parm_destroy(void)
{
    for (int i = 0; i < 3; i++) {
        if (s_p_rnode[i] != NULL) {
            RenderNode_Destroy(s_p_rnode[i]);
            s_p_rnode[i] = NULL;
        }
        if (s_p_vm[i] != NULL) {
            EzMachine_Destroy(s_p_vm[i]);
            s_p_vm[i] = NULL;
        }
        if (s_p_ast[i] != NULL) {
            FzAstNode_Destroy(s_p_ast[i]);
            s_p_ast[i] = NULL;
        }
    }
}

static bool parm_load(void)
{
    parm_destroy();
    s_error[0] = '\0';

    for (int i = 0; i < 3; i++) {
        s_p_ast[i] = FzParser_ParseExpression(s_parm_expr[i]);
        if (s_p_ast[i] == NULL) {
            snprintf(s_error, sizeof(s_error), "Syntax error (%c)", 'x' + i);
            return false;
        }
    }

    for (int i = 0; i < 3; i++) {
        s_p_vm[i] = EzMachine_Create();
        if (s_p_vm[i] == NULL) {
            snprintf(s_error, sizeof(s_error), "%s", "Out of memory");
            return false;
        }
        EzMachine_DeclareVariable(s_p_vm[i], "u");
        EzMachine_DeclareVariable(s_p_vm[i], "v");
        EzMachine_DeclareVariable(s_p_vm[i], "pi");
        EzMachine_DeclareVariable(s_p_vm[i], "t");
        EzMachine_AllocateVariables(s_p_vm[i]);
        EzMachine_SetVariableByIndex(s_p_vm[i], 2, PZ_PI);

        {
            char err[EZ_ERROR_CONTENT_LENGTH];
            const EzError code = EzMachine_Compile(s_p_vm[i], s_p_ast[i], err);
            if (code != EZERR_NONE) {
                errfmt_compile_line(code, err, s_error, sizeof(s_error));
                return false;
            }
        }

        s_p_rnode[i] = Render_Transform(s_p_ast[i], s_parm_prefix[i], NULL);
        if (s_p_rnode[i] == NULL) {
            snprintf(s_error, sizeof(s_error), "%s", "Render failed");
            return false;
        }
        RenderNode_CalculateSize(s_p_rnode[i], &s_rz);
    }
    return true;
}

static bool mode_ready(void)
{
    if (s_func_type == FUNC_TYPE_CARTESIAN) {
        return s_rnode != NULL;
    }
    return s_p_rnode[0] != NULL && s_p_rnode[1] != NULL && s_p_rnode[2] != NULL;
}

static bool reload_mode(void)
{
    if (s_func_type == FUNC_TYPE_CARTESIAN) {
        return cart_load(s_expr);
    }
    return parm_load();
}

static void set_mode(int type)
{
    if (s_func_type != type) {
        s_func_type = type;
        s_error[0] = '\0';
    }
    if (!mode_ready()) {
        reload_mode();
    }
}

/* Restore the factory 3D state after a corrupt/invalid saved expression. */
static void graph3d_defaults(void)
{
    s_func_type = FUNC_TYPE_CARTESIAN;
    snprintf(s_expr, sizeof(s_expr), "%s", DEFAULT_EXPR);
    snprintf(s_parm_expr[0], sizeof(s_parm_expr[0]), "%s", DEFAULT_PARM_X);
    snprintf(s_parm_expr[1], sizeof(s_parm_expr[1]), "%s", DEFAULT_PARM_Y);
    snprintf(s_parm_expr[2], sizeof(s_parm_expr[2]), "%s", DEFAULT_PARM_Z);
}

/* Clear all 3D expressions without installing the defaults. */
static void graph3d_clear(void)
{
    cart_destroy();
    parm_destroy();
    s_func_type = FUNC_TYPE_CARTESIAN;
    s_expr[0] = '\0';
    s_parm_expr[0][0] = '\0';
    s_parm_expr[1][0] = '\0';
    s_parm_expr[2][0] = '\0';
    s_error[0] = '\0';
}

/* ── Recalc phase (column per frame, visible progress) ──────────────────── */

static void draw_recalc_screen(int pct)
{
    static const char msg[] = "Recalc...";
    const int msg_w = (int)strlen(msg) * 6;
    const int bw = 120, bh = 10;
    const int bx = (HAL_W - bw) / 2, by = 136;
    char buf[16];

    memset(s_fb, COL_WHITE, sizeof(s_fb));

    gfx_draw_text(s_fb, (HAL_W - msg_w) / 2, 110, msg, 1, GFX_BLACK);

    gfx_fill_rect(s_fb, bx, by, bx + bw - 1, by, GFX_BLACK);
    gfx_fill_rect(s_fb, bx, by + bh - 1, bx + bw - 1, by + bh - 1, GFX_BLACK);
    gfx_fill_rect(s_fb, bx, by, bx, by + bh - 1, GFX_BLACK);
    gfx_fill_rect(s_fb, bx + bw - 1, by, bx + bw - 1, by + bh - 1, GFX_BLACK);
    int fill = bw * pct / 100;
    if (fill > 2) {
        gfx_fill_rect(s_fb, bx + 1, by + 1, bx + fill - 2, by + bh - 2,
                      GFX_BLACK);
    }

    snprintf(buf, sizeof(buf), "%3d%%", pct);
    gfx_draw_text(s_fb, (HAL_W - (int)strlen(buf) * 6) / 2, 152,
                  buf, 1, GFX_BLACK);
}

static bool recalc_cart(void)
{
    const int n = Camera.xGrid;
    PZ_FLOAT fxs[GRID_MAX];
    PZ_FLOAT fys[GRID_MAX];

    if (s_vm == NULL || n < 2 || n > GRID_MAX) {
        return true;
    }

    for (int i = 0; i < n; i++) {
        fxs[i] = Camera.xMin + (Camera.xMax - Camera.xMin) * i / (n - 1);
        fys[i] = Camera.yMin + (Camera.yMax - Camera.yMin) * i / (n - 1);
    }

    for (int ix = 0; ix < n; ix++) {
        for (int iy = 0; iy < n; iy++) {
            EzMachine_SetVariableByIndex(s_vm, 0, fxs[ix]);
            EzMachine_SetVariableByIndex(s_vm, 1, fys[iy]);
            const PZ_FLOAT z = EzMachine_Eval(s_vm);
            s_zbuf[ix + iy * GRID_MAX] =
                2.0f * (z - (Camera.zMax + Camera.zMin) / 2.0f) /
                (Camera.zMax - Camera.zMin);
        }
        draw_recalc_screen((ix + 1) * 100 / n);
        hal_present(s_fb);
        if (hal_quit()) {
            return false;
        }
    }

    for (int i = 0; i < n; i++) {
        s_xbuf[i] = 2.0f * (fxs[i] - (Camera.xMax + Camera.xMin) / 2.0f) /
                    (Camera.xMax - Camera.xMin);
        s_ybuf[i] = 2.0f * (fys[i] - (Camera.yMax + Camera.yMin) / 2.0f) /
                    (Camera.yMax - Camera.yMin);
    }
    return true;
}

static bool recalc_parm(void)
{
    const int nu = Camera.uGrid;
    const int nv = Camera.vGrid;
    PZ_FLOAT us[PARM_GRID_MAX];
    PZ_FLOAT vs[PARM_GRID_MAX];

    if (s_p_vm[0] == NULL || s_p_vm[1] == NULL || s_p_vm[2] == NULL ||
        nu < 2 || nv < 2 || nu > PARM_GRID_MAX || nv > PARM_GRID_MAX) {
        return true;
    }

    const PZ_FLOAT xc = (Camera.xMax + Camera.xMin) * 0.5f;
    const PZ_FLOAT xs = Camera.xMax - Camera.xMin;
    const PZ_FLOAT yc = (Camera.yMax + Camera.yMin) * 0.5f;
    const PZ_FLOAT ys = Camera.yMax - Camera.yMin;
    const PZ_FLOAT zc = (Camera.zMax + Camera.zMin) * 0.5f;
    const PZ_FLOAT zs = Camera.zMax - Camera.zMin;

    for (int i = 0; i < nu; i++) {
        us[i] = Camera.uMin + (Camera.uMax - Camera.uMin) * i / (nu - 1);
    }
    for (int i = 0; i < nv; i++) {
        vs[i] = Camera.vMin + (Camera.vMax - Camera.vMin) * i / (nv - 1);
    }

    for (int iv = 0; iv < nv; iv++) {
        for (int iu = 0; iu < nu; iu++) {
            const int k = iu + iv * PARM_GRID_MAX;
            for (int e = 0; e < 3; e++) {
                EzMachine_SetVariableByIndex(s_p_vm[e], 0, us[iu]);
                EzMachine_SetVariableByIndex(s_p_vm[e], 1, vs[iv]);
            }
            const PZ_FLOAT x = EzMachine_Eval(s_p_vm[0]);
            const PZ_FLOAT y = EzMachine_Eval(s_p_vm[1]);
            const PZ_FLOAT z = EzMachine_Eval(s_p_vm[2]);
            s_px[k] = (xs != 0.0f) ? 2.0f * (x - xc) / xs : 0.0f;
            s_py[k] = (ys != 0.0f) ? 2.0f * (y - yc) / ys : 0.0f;
            s_pz[k] = (zs != 0.0f) ? 2.0f * (z - zc) / zs : 0.0f;
        }
        draw_recalc_screen((iv + 1) * 100 / nv);
        hal_present(s_fb);
        if (hal_quit()) {
            return false;
        }
    }
    return true;
}

/* ── Wireframe surfaces ─────────────────────────────────────────────────── */

static void draw_cart_surface(void)
{
    const int n = Camera.xGrid;
    const bool guard = !s_ortho;   /* perspective needs |z| <= 1 */
    int x0, y0, x1, y1;
    PZ_FLOAT z0, z1;

    if (n < 2 || n > GRID_MAX) {
        return;
    }

    for (int ix = 0; ix < n; ix++) {
        z0 = s_zbuf[ix];
        project(s_xbuf[ix], s_ybuf[0], z0, &x0, &y0);
        for (int iy = 0; iy < n; iy++) {
            z1 = s_zbuf[ix + iy * GRID_MAX];
            project(s_xbuf[ix], s_ybuf[iy], z1, &x1, &y1);
            if (!guard || (z0 <= 1.0f && z0 >= -1.0f &&
                           z1 <= 1.0f && z1 >= -1.0f)) {
                draw_line_g(x0, y0, x1, y1, GFX_BLACK);
            }
            x0 = x1;
            y0 = y1;
            z0 = z1;
        }
    }

    for (int iy = 0; iy < n; iy++) {
        z0 = s_zbuf[iy * GRID_MAX];
        project(s_xbuf[0], s_ybuf[iy], z0, &x0, &y0);
        for (int ix = 0; ix < n; ix++) {
            z1 = s_zbuf[ix + iy * GRID_MAX];
            project(s_xbuf[ix], s_ybuf[iy], z1, &x1, &y1);
            if (!guard || (z0 <= 1.0f && z0 >= -1.0f &&
                           z1 <= 1.0f && z1 >= -1.0f)) {
                draw_line_g(x0, y0, x1, y1, GFX_BLACK);
            }
            x0 = x1;
            y0 = y1;
            z0 = z1;
        }
    }
}

static void draw_parm_surface(void)
{
    const int nu = Camera.uGrid;
    const int nv = Camera.vGrid;
    int x0, y0, x1, y1;

    if (nu < 2 || nv < 2 || nu > PARM_GRID_MAX || nv > PARM_GRID_MAX) {
        return;
    }

    /* u-lines */
    for (int iv = 0; iv < nv; iv++) {
        int k = iv * PARM_GRID_MAX;
        project(s_px[k], s_py[k], s_pz[k], &x0, &y0);
        for (int iu = 0; iu < nu; iu++) {
            k = iu + iv * PARM_GRID_MAX;
            project(s_px[k], s_py[k], s_pz[k], &x1, &y1);
            draw_line_g(x0, y0, x1, y1, GFX_BLACK);
            x0 = x1;
            y0 = y1;
        }
    }

    /* v-lines */
    for (int iu = 0; iu < nu; iu++) {
        int k = iu;
        project(s_px[k], s_py[k], s_pz[k], &x0, &y0);
        for (int iv = 0; iv < nv; iv++) {
            k = iu + iv * PARM_GRID_MAX;
            project(s_px[k], s_py[k], s_pz[k], &x1, &y1);
            draw_line_g(x0, y0, x1, y1, GFX_BLACK);
            x0 = x1;
            y0 = y1;
        }
    }
}

/* ── Box / axes overlays (upstream DrawBoxEdges / DrawAxes) ─────────────── */

#define AXES_ARROW_SIZE 0.05f

static void draw_box(void)
{
    static const PZ_FLOAT bx[8] = {  1, -1, -1,  1,  1, -1, -1,  1 };
    static const PZ_FLOAT by[8] = {  1,  1, -1, -1,  1,  1, -1, -1 };
    static const PZ_FLOAT bz[8] = {  1,  1,  1,  1, -1, -1, -1, -1 };
    static const unsigned char be[12][2] = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
        { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
        { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
    };

    for (int i = 0; i < 12; i++) {
        const int a = be[i][0], b = be[i][1];
        int x0, y0, x1, y1;
        project(bx[a], by[a], bz[a], &x0, &y0);
        project(bx[b], by[b], bz[b], &x1, &y1);
        draw_line_g(x0, y0, x1, y1, GFX_GREY_DARK);
    }
}

static void draw_axes(void)
{
    static const PZ_FLOAT ax[10] = {
        0, 1, 1 - AXES_ARROW_SIZE, 1 - AXES_ARROW_SIZE,
        0, AXES_ARROW_SIZE, -AXES_ARROW_SIZE, 0,
        AXES_ARROW_SIZE, -AXES_ARROW_SIZE
    };
    static const PZ_FLOAT ay[10] = {
        0, 0, AXES_ARROW_SIZE, -AXES_ARROW_SIZE,
        1, 1 - AXES_ARROW_SIZE, 1 - AXES_ARROW_SIZE, 0, 0, 0
    };
    static const PZ_FLOAT az[10] = {
        0, 0, 0, 0,
        0, 0, 0, 1, 1 - AXES_ARROW_SIZE, 1 - AXES_ARROW_SIZE
    };
    static const unsigned char ae[9][2] = {
        { 0, 1 }, { 1, 2 }, { 1, 3 },
        { 0, 4 }, { 4, 5 }, { 4, 6 },
        { 0, 7 }, { 7, 8 }, { 7, 9 }
    };

    for (int i = 0; i < 9; i++) {
        const int p = ae[i][0], q = ae[i][1];
        int x0, y0, x1, y1;
        project(ax[p], ay[p], az[p], &x0, &y0);
        project(ax[q], ay[q], az[q], &x1, &y1);
        draw_line_g(x0, y0, x1, y1, GFX_GREY_DARK);
    }
}

/* ── BottomMenu handling (shared by the content screens) ────────────────── */

static uint32_t s_batt_mv;

/* Bottom bar handling shared by the content screens.  UI_BOTTOM_BACK is
 * handled by each screen (it knows its parent); returns SCR_OFF only when
 * the dialog path asked to power off (kept for call-site symmetry). */
static int handle_bottom_tap(int x, int y)
{
    switch (ui_bottom_hit(x, y)) {
    case UI_BOTTOM_REFRESH:
        hal_full_refresh();
        break;
    case UI_BOTTOM_BATTERY:
        s_batt_mv = hal_battery_mv();
        break;
    default:
        break;
    }
    return -1;
}

/* ── Screen: Menu ───────────────────────────────────────────────────────── */

/* 2 columns x 4 rows of frameless launcher cells (icon above caption).
 * 64x48 icons need 70px tall cells; the last row ends above the bottom
 * bar. */
static const ui_rect_t s_menu_cell[8] = {
    {   0,  18,  89,  87 }, {  90,  18, 179,  87 },
    {   0,  88,  89, 157 }, {  90,  88, 179, 157 },
    {   0, 158,  89, 227 }, {  90, 158, 179, 227 },
    {   0, 228,  89, 297 }, {  90, 228, 179, 297 },
};
static const char *const s_menu_label[8] = {
    "Main", "Graph", "3D Graph", "Implicit", "Window", "Info",
    "Program", "Settings"
};
static const sprite_t *const s_menu_icon[8] = {
    &SPR_MENU_MAIN, &SPR_MENU_2D, &SPR_MENU_3D, &SPR_MENU_IMPLICIT,
    &SPR_MENU_WIN, &SPR_MENU_INFO, &SPR_MENU_PROGRAM, &SPR_MENU_SETTING
};

static int run_menu(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        memset(s_fb, COL_WHITE, sizeof(s_fb));
        ui_topbar_logo(s_fb, &SPR_PGC_LOG_SMALL);
        for (int i = 0; i < 8; i++) {
            ui_icon_cell(s_fb, s_menu_cell[i], s_menu_icon[i],
                         s_menu_label[i]);
        }
        ui_bottom_menu(s_fb, s_batt_mv, false);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else {
                for (int i = 0; i < 8; i++) {
                    if (ui_hit(s_menu_cell[i], tx, ty)) {
                        switch (i) {
                        case 0:  return SCR_MAIN;
                        case 1:  return SCR_G2D_PORTAL;
                        case 2:  return SCR_PORTAL;
                        case 3:  return SCR_IMPLICIT;
                        case 4:  return SCR_WINDOW;
                        case 5:  return SCR_INFO;
                        case 6:  return SCR_PROGRAM;
                        default: return SCR_SETTINGS;
                        }
                    }
                }
            }
        }
    }
}

/* ── Screen: Main (calculator) ──────────────────────────────────────────── */

static const ui_rect_t s_main_calc  = { 2, 279, 88, 301 };
static const ui_rect_t s_main_clear = { 91, 279, 177, 301 };

static void draw_main(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Calc");
    calc_draw(s_fb);
    ui_box_button(s_fb, s_main_calc, "Calc " "\x15", false);
    ui_box_button(s_fb, s_main_clear, "Clr History " "\x05", false);
    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int main_edit(const char *initial)
{
    char edited[EXPR_MAX];
    snprintf(edited, sizeof(edited), "%s", initial);
    const int r = ui_input_dialog("Calc", edited, sizeof(edited), true,
                                  UI_DLG_CALC);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r == UI_DLG_OK) {
        calc_push(edited);
    }
    return 0;
}

static int run_main(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_main();
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ui_hit(s_main_calc, tx, ty)) {
                if (main_edit("") == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ui_hit(s_main_clear, tx, ty)) {
                calc_clear();
            } else {
                char expr[EXPR_MAX];
                if (calc_hit(tx, ty, expr, sizeof(expr))) {
                    if (main_edit(expr) == SCR_OFF) {
                        return SCR_OFF;
                    }
                }
            }
        }
    }
}

/* ── Screen: Window (sampling ranges) ───────────────────────────────────── */

#define WIN_ROWS 14
#define WIN_ROW_H 18

static const char *const s_win_label[WIN_ROWS] = {
    "X Min", "X Max", "X Grid",
    "Y Min", "Y Max", "Y Grid",
    "Z Min", "Z Max",
    "U Min", "U Max", "U Grid",
    "V Min", "V Max", "V Grid",
};
static const bool s_win_is_int[WIN_ROWS] = {
    false, false, true,
    false, false, true,
    false, false,
    false, false, true,
    false, false, true,
};

static float win_value(int i)
{
    switch (i) {
    case 0:  return Camera.xMin;
    case 1:  return Camera.xMax;
    case 2:  return (float)Camera.xGrid;
    case 3:  return Camera.yMin;
    case 4:  return Camera.yMax;
    case 5:  return (float)Camera.yGrid;
    case 6:  return Camera.zMin;
    case 7:  return Camera.zMax;
    case 8:  return Camera.uMin;
    case 9:  return Camera.uMax;
    case 10: return (float)Camera.uGrid;
    case 11: return Camera.vMin;
    case 12: return Camera.vMax;
    case 13: return (float)Camera.vGrid;
    default: return 0.0f;
    }
}

static void win_format(int i, char *buf, int size)
{
    if (s_win_is_int[i]) {
        snprintf(buf, size, "%d", (int)win_value(i));
    } else {
        snprintf(buf, size, "%.6g", (double)win_value(i));
    }
}

/* Project defaults (Init button and boot state). */
static void win_defaults(void)
{
    Camera.xMin = -6.0f;
    Camera.xMax = 6.0f;
    Camera.xGrid = CART_GRID_DEF;
    Camera.yMin = -6.0f;
    Camera.yMax = 6.0f;
    Camera.yGrid = CART_GRID_DEF;
    Camera.zMin = -3.0f;
    Camera.zMax = 3.0f;
    Camera.uMin = 0.0f;
    Camera.uMax = 2.0f * PZ_PI;
    Camera.uGrid = PARM_GRID_DEF;
    Camera.vMin = 0.0f;
    Camera.vMax = 2.0f * PZ_PI;
    Camera.vGrid = PARM_GRID_DEF;
}

static void win_set_value(int i, float v)
{
    if (i < 0 || i >= WIN_ROWS || !isfinite((double)v)) {
        return;
    }

    if (s_win_is_int[i]) {
        const int max = (i == 10 || i == 13) ? PARM_GRID_MAX : GRID_MAX;
        int iv = (int)lroundf(v);
        if (iv < 5) {
            iv = 5;
        }
        if (iv > max) {
            iv = max;
        }
        switch (i) {
        case 2:  Camera.xGrid = iv; break;
        case 5:  Camera.yGrid = iv; break;
        case 10: Camera.uGrid = iv; break;
        case 13: Camera.vGrid = iv; break;
        default: break;
        }
        return;
    }

    /* Min/max edits are rejected when they would collapse the range
     * (recalc divides by max - min). */
    switch (i) {
    case 0:  if (v < Camera.xMax) Camera.xMin = v; break;
    case 1:  if (v > Camera.xMin) Camera.xMax = v; break;
    case 3:  if (v < Camera.yMax) Camera.yMin = v; break;
    case 4:  if (v > Camera.yMin) Camera.yMax = v; break;
    case 6:  if (v < Camera.zMax) Camera.zMin = v; break;
    case 7:  if (v > Camera.zMin) Camera.zMax = v; break;
    case 8:  if (v < Camera.uMax) Camera.uMin = v; break;
    case 9:  if (v > Camera.uMin) Camera.uMax = v; break;
    case 11: if (v < Camera.vMax) Camera.vMin = v; break;
    case 12: if (v > Camera.vMin) Camera.vMax = v; break;
    default: break;
    }
}

static void win_apply(int i, const char *text)
{
    if (i < 0 || i >= WIN_ROWS || text[0] == '\0') {
        return;
    }
    if (s_win_is_int[i]) {
        win_set_value(i, (float)atoi(text));
    } else {
        win_set_value(i, (float)atof(text));
    }
}

static const ui_rect_t s_win_init = { 2, 279, 175, 301 };

static void draw_window(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Window");

    for (int i = 0; i < WIN_ROWS; i++) {
        const int y = 20 + i * WIN_ROW_H;
        gfx_draw_text(s_fb, 3, y + 5, s_win_label[i], 1, GFX_BLACK);

        char val[20];
        win_format(i, val, sizeof(val));
        const int w = (int)strlen(val) * 6;
        gfx_draw_text(s_fb, HAL_W - 3 - w, y + 5, val, 1, GFX_BLACK);

        if (i + 1 < WIN_ROWS) {
            gfx_fill_rect(s_fb, 4, y + 16, HAL_W - 5, y + 16,
                          GFX_GREY_LIGHT);
        }
    }

    ui_box_button(s_fb, s_win_init, "Init", false);
    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int win_edit(int i)
{
    char buf[20];
    char title[24];

    win_format(i, buf, sizeof(buf));
    snprintf(title, sizeof(title), "Edit %s", s_win_label[i]);
    const int r = ui_input_dialog(title, buf, sizeof(buf), false,
                                  UI_DLG_GENERAL);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r == UI_DLG_OK) {
        win_apply(i, buf);
    }
    return 0;
}

static int run_window(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_window();
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ui_hit(s_win_init, tx, ty)) {
                win_defaults();
            } else if (ty >= 20 && ty < 20 + WIN_ROWS * WIN_ROW_H &&
                       tx >= 2 && tx <= HAL_W - 3) {
                if (win_edit((ty - 20) / WIN_ROW_H) == SCR_OFF) {
                    return SCR_OFF;
                }
            }
        }
    }
}

/* ── Persistent state (calculator / graph / window) ─────────────────────── */

/* Copy the live application state into the history file model. */
static void history_capture(history_data_t *out)
{
    memset(out, 0, sizeof(*out));

    out->has_calc = true;
    out->calc_count = calc_count();
    if (out->calc_count > HIST_CALC_SLOTS) {
        out->calc_count = HIST_CALC_SLOTS;
    }
    for (int i = 0; i < out->calc_count; i++) {
        calc_get(i, out->calc[i].expr, sizeof(out->calc[i].expr),
                 out->calc[i].result, sizeof(out->calc[i].result),
                 out->calc[i].detail, sizeof(out->calc[i].detail),
                 &out->calc[i].ok);
    }

    out->has_graph = true;
    for (int i = 0; i < HIST_GRAPH_SLOTS && i < G2D_SLOTS; i++) {
        out->graph_mode[i] = g2d_get_mode(i);
        g2d_get_expr(i, out->graph_expr[i], sizeof(out->graph_expr[i]));
    }

    out->has_graph3d = true;
    out->graph3d_mode = (s_func_type == FUNC_TYPE_PARAMETRIC) ? 1 : 0;
    if (out->graph3d_mode == 0) {
        snprintf(out->graph3d_expr[0], sizeof(out->graph3d_expr[0]), "%s",
                 s_expr);
    } else {
        for (int i = 0; i < 3; i++) {
            snprintf(out->graph3d_expr[i], sizeof(out->graph3d_expr[i]), "%s",
                     s_parm_expr[i]);
        }
    }

    out->has_implicit = true;
    implicit_get_expr(out->implicit_expr, sizeof(out->implicit_expr));

    out->has_win = true;
    for (int i = 0; i < HIST_WIN_ROWS && i < WIN_ROWS; i++) {
        out->win[i] = win_value(i);
        out->win_set[i] = true;
    }
}

static bool graph3d_saved_empty(const history_data_t *in)
{
    if (in->graph3d_mode == 1) {
        return in->graph3d_expr[0][0] == '\0' &&
               in->graph3d_expr[1][0] == '\0' &&
               in->graph3d_expr[2][0] == '\0';
    }
    return in->graph3d_expr[0][0] == '\0';
}

/* Apply a parsed history file to the live state.  Returns true when the
 * file explicitly stores an empty (cleared) 3D expression, so app_run()
 * must not fill in the factory defaults. */
static bool history_apply(const history_data_t *in)
{
    bool graph3d_cleared = false;

    if (in->has_calc) {
        calc_clear();
        for (int i = 0; i < in->calc_count && i < HIST_CALC_SLOTS; i++) {
            const hist_calc_t *c = &in->calc[i];
            calc_restore(c->expr, c->result, c->detail, c->ok);
        }
    }

    if (in->has_graph) {
        for (int i = 0; i < HIST_GRAPH_SLOTS && i < G2D_SLOTS; i++) {
            g2d_set_slot(i, in->graph_mode[i], in->graph_expr[i]);
        }
    }

    if (in->has_win) {
        /* Min/max pairs must be restored atomically: applying X Min before
         * X Max (or vice versa) can be rejected against the old range. */
        static const int axis_min[5] = { 0, 3, 6, 8, 11 };
        static const int axis_max[5] = { 1, 4, 7, 9, 12 };

        for (int k = 0; k < 5; k++) {
            const int a = axis_min[k];
            const int b = axis_max[k];

            if (in->win_set[a] && in->win_set[b]) {
                const float lo = in->win[a];
                const float hi = in->win[b];
                if (isfinite((double)lo) && isfinite((double)hi) &&
                    lo < hi) {
                    switch (k) {
                    case 0: Camera.xMin = lo; Camera.xMax = hi; break;
                    case 1: Camera.yMin = lo; Camera.yMax = hi; break;
                    case 2: Camera.zMin = lo; Camera.zMax = hi; break;
                    case 3: Camera.uMin = lo; Camera.uMax = hi; break;
                    case 4: Camera.vMin = lo; Camera.vMax = hi; break;
                    default: break;
                    }
                }
            } else {
                if (in->win_set[a]) {
                    win_set_value(a, in->win[a]);
                }
                if (in->win_set[b]) {
                    win_set_value(b, in->win[b]);
                }
            }
        }

        for (int i = 0; i < HIST_WIN_ROWS && i < WIN_ROWS; i++) {
            if (s_win_is_int[i] && in->win_set[i]) {
                win_set_value(i, in->win[i]);
            }
        }
    }

    if (in->has_graph3d) {
        if (graph3d_saved_empty(in)) {
            /* Clear All saved an intentionally empty 3D state. */
            graph3d_clear();
            graph3d_cleared = true;
        } else {
            s_func_type = (in->graph3d_mode == 1) ? FUNC_TYPE_PARAMETRIC
                                                  : FUNC_TYPE_CARTESIAN;
            if (s_func_type == FUNC_TYPE_CARTESIAN) {
                snprintf(s_expr, sizeof(s_expr), "%s", in->graph3d_expr[0]);
            } else {
                for (int i = 0; i < 3; i++) {
                    snprintf(s_parm_expr[i], sizeof(s_parm_expr[i]), "%s",
                             in->graph3d_expr[i]);
                }
            }

            /* A non-empty stored expression may no longer compile.  Never
             * block boot: fall back to the factory 3D state. */
            if (!reload_mode()) {
                graph3d_defaults();
                (void)reload_mode();
            }
        }
    }

    if (in->has_implicit) {
        if (in->implicit_expr[0] == '\0') {
            implicit_clear();
        } else if (!implicit_set_expr(in->implicit_expr)) {
            (void)implicit_set_expr(IMPLICIT_DEFAULT_EXPR);
        }
    }

    return graph3d_cleared;
}

static bool history_save_current(void)
{
    static history_data_t data;

    history_capture(&data);
    return history_save(&data);
}

/* ── Screen: 3D Portal ──────────────────────────────────────────────────── */

static const ui_rect_t s_portal_cart = { 2, 20, 177, 233 };
static const ui_rect_t s_portal_cell[3] = {
    { 2,  20, 177,  89 },
    { 2,  92, 177, 161 },
    { 2, 164, 177, 233 },
};
static const ui_rect_t s_portal_mode[2] = {
    {   2, 253,  87, 275 },   /* Z=      */
    {  90, 253, 175, 275 },   /* Params  */
};
static const ui_rect_t s_portal_act[2] = {
    {   2, 279,  87, 301 },   /* Samples */
    {  90, 279, 175, 301 },   /* Plot >  */
};

static void draw_frame(ui_rect_t r, int c)
{
    gfx_fill_rect(s_fb, r.x0, r.y0, r.x1, r.y0, c);
    gfx_fill_rect(s_fb, r.x0, r.y1, r.x1, r.y1, c);
    gfx_fill_rect(s_fb, r.x0, r.y0, r.x0, r.y1, c);
    gfx_fill_rect(s_fb, r.x1, r.y0, r.x1, r.y1, c);
}

static void draw_node_centered(RenderNode *node, ui_rect_t cell)
{
    if (node == NULL) {
        return;
    }
    const int w = (int)node->sLayout.iWidth;
    const int h = (int)(node->sLayout.iAscent + node->sLayout.iDescent);
    int x = cell.x0 + (cell.x1 - cell.x0 + 1 - w) / 2;
    if (x < cell.x0 + 2) {
        x = cell.x0 + 2;
    }
    const int baseline = cell.y0 + (cell.y1 - cell.y0 + 1 - h) / 2 +
                         (int)node->sLayout.iAscent;
    RenderNode_Draw(node, &s_rz, x, baseline);
}

static void draw_portal(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "3D Graph");

    if (s_func_type == FUNC_TYPE_CARTESIAN) {
        /* Long cartesian expressions: no frame, just the typeset formula. */
        draw_node_centered(s_rnode, s_portal_cart);
    } else {
        for (int i = 0; i < 3; i++) {
            draw_frame(s_portal_cell[i], GFX_GREY_DARK);
            draw_node_centered(s_p_rnode[i], s_portal_cell[i]);
        }
    }

    ui_box_button(s_fb, s_portal_mode[0], "Z=",
                  s_func_type == FUNC_TYPE_CARTESIAN);
    ui_box_button(s_fb, s_portal_mode[1], "Params",
                  s_func_type == FUNC_TYPE_PARAMETRIC);
    ui_box_button(s_fb, s_portal_act[0], "Samples", false);
    ui_box_button(s_fb, s_portal_act[1], "Plot " "\x18", false);

    if (s_error[0] != '\0') {
        char disp[29];
        strncpy(disp, s_error, 28);
        disp[28] = '\0';
        gfx_draw_text(s_fb, 6, 240, disp, 1, GFX_GREY_DARK);
    } else {
        static const char hint[] = "Tap the expression to edit";
        const int w = (int)strlen(hint) * 6;
        gfx_draw_text(s_fb, (HAL_W - w) / 2, 240, hint, 1, GFX_GREY_LIGHT);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int edit_cart_expr(void)
{
    char edited[EXPR_MAX];
    snprintf(edited, sizeof(edited), "%s", s_expr);
    const int r = ui_input_dialog("Edit z(x,y)=", edited, sizeof(edited), true,
                                  UI_DLG_GENERAL);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r == UI_DLG_OK) {
        snprintf(s_expr, sizeof(s_expr), "%s", edited);
        cart_load(s_expr);
    }
    return 0;
}

static int edit_parm_expr(int idx)
{
    char edited[EXPR_MAX];
    snprintf(edited, sizeof(edited), "%s", s_parm_expr[idx]);
    const int r = ui_input_dialog(s_parm_title[idx], edited, sizeof(edited),
                                  true, UI_DLG_GENERAL);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r == UI_DLG_OK) {
        snprintf(s_parm_expr[idx], sizeof(s_parm_expr[idx]), "%s", edited);
        parm_load();
    }
    return 0;
}

static int run_portal(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_portal();
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (s_func_type == FUNC_TYPE_CARTESIAN &&
                       ui_hit(s_portal_cart, tx, ty)) {
                if (edit_cart_expr() == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (s_func_type == FUNC_TYPE_PARAMETRIC &&
                       ty >= s_portal_cell[0].y0 && ty <= s_portal_cell[2].y1) {
                for (int i = 0; i < 3; i++) {
                    if (ui_hit(s_portal_cell[i], tx, ty)) {
                        if (edit_parm_expr(i) == SCR_OFF) {
                            return SCR_OFF;
                        }
                        break;
                    }
                }
            } else if (ui_hit(s_portal_mode[0], tx, ty)) {
                set_mode(FUNC_TYPE_CARTESIAN);
            } else if (ui_hit(s_portal_mode[1], tx, ty)) {
                set_mode(FUNC_TYPE_PARAMETRIC);
            } else if (ui_hit(s_portal_act[0], tx, ty)) {
                return SCR_SAMPLES;
            } else if (ui_hit(s_portal_act[1], tx, ty)) {
                if (mode_ready()) {
                    Camera.iViewportX = VIEW_CX;
                    Camera.iViewportY = VIEW_CY_GRAPH;
                    const bool ok = (s_func_type == FUNC_TYPE_CARTESIAN)
                                        ? recalc_cart() : recalc_parm();
                    if (!ok) {
                        return SCR_QUIT;
                    }
                    return SCR_GRAPH;
                }
            }
        }
    }
}

/* ── Screen: Samples ────────────────────────────────────────────────────── */

#define SAMPLE_ROW_H 16
#define SAMPLE_TOP   20

/* Visible rows map to sample indices; 3D and implicit screens use
 * different filters. */
static int s_sample_map[SAMPLE_COUNT];
static int s_sample_map_count;

static void sample_filter(bool implicit)
{
    s_sample_map_count = 0;
    for (int i = 0; i < SAMPLE_COUNT; i++) {
        const bool is_implicit =
            PlotterZSamples[i].iFuncType == FUNC_TYPE_IMPLICIT;
        if (is_implicit == implicit) {
            s_sample_map[s_sample_map_count++] = i;
        }
    }
}

static int samples_hit(int x, int y)
{
    if (y < SAMPLE_TOP || x < 2 || x > HAL_W - 3) {
        return -1;
    }
    const int row = (y - SAMPLE_TOP) / SAMPLE_ROW_H;
    if (row < 0 || row >= s_sample_map_count) {
        return -1;
    }
    return s_sample_map[row];
}

static void draw_samples(bool implicit)
{
    sample_filter(implicit);
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Samples");

    for (int row = 0; row < s_sample_map_count; row++) {
        const int y = SAMPLE_TOP + row * SAMPLE_ROW_H;
        if (y + SAMPLE_ROW_H > UI_BOTTOM_Y) {
            break;
        }
        const PzSample *p = &PlotterZSamples[s_sample_map[row]];

        /* Type tag: z= cartesian, xyz parametric, f= implicit. */
        gfx_fill_rect(s_fb, 2, y + 3, 21, y + 12, GFX_BLACK);
        if (p->iFuncType == FUNC_TYPE_CARTESIAN) {
            gfx_draw_text(s_fb, 6, y + 4, "z=", 1, GFX_WHITE);
        } else if (p->iFuncType == FUNC_TYPE_IMPLICIT) {
            gfx_draw_text(s_fb, 6, y + 4, "f=", 1, GFX_WHITE);
        } else {
            gfx_draw_text(s_fb, 3, y + 4, "xyz", 1, GFX_WHITE);
        }

        char name[26];
        snprintf(name, sizeof(name), "%s", p->szName);
        gfx_draw_text(s_fb, 26, y + 4, name, 1, GFX_BLACK);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static void apply_sample(const PzSample *p)
{
    if (p->iFuncType == FUNC_TYPE_IMPLICIT) {
        return;
    }

    Camera.xMin = p->xMin;
    Camera.xMax = p->xMax;
    Camera.yMin = p->yMin;
    Camera.yMax = p->yMax;
    Camera.zMin = p->zMin;
    Camera.zMax = p->zMax;
    Camera.uMin = p->uMin;
    Camera.uMax = p->uMax;
    Camera.vMin = p->vMin;
    Camera.vMax = p->vMax;
    Camera.xGrid = SAMPLE_GRID;
    Camera.yGrid = SAMPLE_GRID;
    Camera.uGrid = SAMPLE_GRID;
    Camera.vGrid = SAMPLE_GRID;

    if (p->iFuncType == FUNC_TYPE_CARTESIAN) {
        snprintf(s_expr, sizeof(s_expr), "%s", p->szExpr[0]);
        s_func_type = FUNC_TYPE_CARTESIAN;
        cart_load(s_expr);
    } else {
        for (int i = 0; i < 3; i++) {
            snprintf(s_parm_expr[i], sizeof(s_parm_expr[i]), "%s",
                     p->szExpr[i]);
        }
        s_func_type = FUNC_TYPE_PARAMETRIC;
        parm_load();
    }
}

static int run_samples(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_samples(false);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_PORTAL;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else {
                const int i = samples_hit(tx, ty);
                if (i >= 0) {
                    apply_sample(&PlotterZSamples[i]);
                    return SCR_PORTAL;
                }
            }
        }
    }
}

static int run_implicit_samples(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_samples(true);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_IMPLICIT;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else {
                const int i = samples_hit(tx, ty);
                if (i >= 0) {
                    const PzSample *p = &PlotterZSamples[i];
                    Camera.xMin = p->xMin;
                    Camera.xMax = p->xMax;
                    Camera.yMin = p->yMin;
                    Camera.yMax = p->yMax;
                    (void)implicit_set_expr(p->szExpr[0]);
                    implicit_clear_bitmap();
                    return SCR_IMPLICIT;
                }
            }
        }
    }
}

/* ── Screen: 3D Graph ───────────────────────────────────────────────────── */

static const ui_rect_t s_graph_gest[GEST_COUNT] = {
    {   2, 253,  43, 275 },
    {  46, 253,  87, 275 },
    {  90, 253, 131, 275 },
    { 134, 253, 175, 275 },
};
static const char *const s_graph_gest_label[GEST_COUNT] = {
    "Camera", "Pan", "Zoom", "FOV"
};
static const ui_rect_t s_graph_tog[4] = {
    {   2, 279,  43, 301 },
    {  46, 279,  87, 301 },
    {  90, 279, 131, 301 },
    { 134, 279, 175, 301 },
};

static int s_gest = GEST_CAMERA;

static void draw_graph_buttons(void)
{
    for (int i = 0; i < GEST_COUNT; i++) {
        ui_box_button(s_fb, s_graph_gest[i], s_graph_gest_label[i],
                      s_gest == i);
    }
    ui_box_button(s_fb, s_graph_tog[0], "Reset", false);
    ui_box_button(s_fb, s_graph_tog[1], "Box", s_draw_box);
    ui_box_button(s_fb, s_graph_tog[2], "Axis", s_draw_axes);
    ui_box_button(s_fb, s_graph_tog[3], s_ortho ? "Ortho" : "Persp", false);
}

static int run_graph(void)
{
    bool drag = false;
    int last_x = 0, last_y = 0;
    int level_acc = 0;
    float alpha_deg = (float)Camera.iAlphaDeg;
    float beta_deg  = (float)Camera.iBetaDeg;

    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        const bool touched = ui_touch_poll(&tx, &ty, &rising);

        memset(s_fb, COL_WHITE, sizeof(s_fb));
        refresh_trig();
        if (s_draw_box) {
            draw_box();
        }
        if (s_draw_axes) {
            draw_axes();
        }
        if (s_func_type == FUNC_TYPE_CARTESIAN) {
            draw_cart_surface();
        } else {
            draw_parm_surface();
        }
        ui_topbar(s_fb, "3D Graph");
        draw_graph_buttons();
        ui_bottom_menu(s_fb, s_batt_mv, true);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                drag = false;
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_PORTAL;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ty >= 253) {
                drag = false;
                int i;
                for (i = 0; i < GEST_COUNT; i++) {
                    if (ui_hit(s_graph_gest[i], tx, ty)) {
                        s_gest = i;
                        break;
                    }
                }
                if (i == GEST_COUNT) {
                    for (i = 0; i < 4; i++) {
                        if (ui_hit(s_graph_tog[i], tx, ty)) {
                            break;
                        }
                    }
                    switch (i) {
                    case 0:
                        PzCamera_Reset(VIEW_CX, VIEW_CY_GRAPH);
                        alpha_deg = (float)Camera.iAlphaDeg;
                        beta_deg  = (float)Camera.iBetaDeg;
                        break;
                    case 1:
                        s_draw_box = !s_draw_box;
                        break;
                    case 2:
                        s_draw_axes = !s_draw_axes;
                        break;
                    case 3:
                        s_ortho = !s_ortho;
                        break;
                    default:
                        break;
                    }
                }
            } else if (ty >= GRAPH_TOP && ty < GRAPH_BOTTOM) {
                drag = true;
                last_x = tx;
                last_y = ty;
                level_acc = 0;
            }
        } else if (touched && drag) {
            const int dx = tx - last_x;
            const int dy = ty - last_y;

            switch (s_gest) {
            case GEST_CAMERA:
                beta_deg  += (float)dx * DRAG_DEG_PER_PX;
                alpha_deg += (float)dy * DRAG_DEG_PER_PX;
                Camera.iBetaDeg  = norm_deg((int)beta_deg);
                Camera.iAlphaDeg = norm_deg((int)alpha_deg);
                break;
            case GEST_PAN:
                Camera.iViewportX += dx;
                Camera.iViewportY += dy;
                break;
            case GEST_ZOOM:
                level_acc -= dy;
                while (level_acc >= LEVEL_STEP_PX) {
                    level_acc -= LEVEL_STEP_PX;
                    if (Camera.iZoomLevel < iNumZoomLevel - 1) {
                        Camera.iZoomLevel++;
                    }
                }
                while (level_acc <= -LEVEL_STEP_PX) {
                    level_acc += LEVEL_STEP_PX;
                    if (Camera.iZoomLevel > 0) {
                        Camera.iZoomLevel--;
                    }
                }
                break;
            case GEST_FOV:
                level_acc -= dy;
                while (level_acc >= LEVEL_STEP_PX) {
                    level_acc -= LEVEL_STEP_PX;
                    if (Camera.iFovLevel > FOV_LEVEL_MIN) {
                        Camera.iFovLevel--;
                    }
                }
                while (level_acc <= -LEVEL_STEP_PX) {
                    level_acc += LEVEL_STEP_PX;
                    if (Camera.iFovLevel < FOV_LEVEL_MAX) {
                        Camera.iFovLevel++;
                    }
                }
                break;
            default:
                break;
            }
            last_x = tx;
            last_y = ty;
        }
    }
}

/* ── Screen: 2D Graph Portal ────────────────────────────────────────────── */

static const ui_rect_t s_g2d_plot = { 2, 279, 175, 301 };

static void draw_g2d_portal(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Graph");
    g2d_draw_portal(s_fb);
    ui_box_button(s_fb, s_g2d_plot, "Plot " "\x18", false);

    const char *err = g2d_error();
    if (err != NULL && err[0] != '\0') {
        char disp[29];
        strncpy(disp, err, 28);
        disp[28] = '\0';
        gfx_draw_text(s_fb, 6, 250, disp, 1, GFX_GREY_DARK);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int g2d_edit_slot(int slot)
{
    char buf[EXPR_MAX];
    if (!g2d_get_expr(slot, buf, sizeof(buf))) {
        return 0;
    }
    const int r = ui_input_dialog("Expression", buf, sizeof(buf), true,
                                  UI_DLG_GENERAL);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r == UI_DLG_OK) {
        g2d_set_expr(slot, buf);
    }
    return 0;
}

static int run_g2d_portal(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_g2d_portal();
        hal_present(s_fb);

        if (rising) {
            int slot = 0;
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ui_hit(s_g2d_plot, tx, ty)) {
                if (g2d_any_curve()) {
                    g2d_view_begin();
                    return SCR_G2D_VIEW;
                }
            } else if (g2d_hit_tag(tx, ty, &slot)) {
                g2d_toggle_mode(slot);
            } else if (g2d_hit_expr(tx, ty, &slot)) {
                if (g2d_edit_slot(slot) == SCR_OFF) {
                    return SCR_OFF;
                }
            }
        }
    }
}

/* ── Screen: 2D Graph Viewer ────────────────────────────────────────────── */

static const ui_rect_t s_g2d_gest[2] = {
    {   2, 253,  87, 275 },
    {  90, 253, 175, 275 },
};
static const ui_rect_t s_g2d_tog[3] = {
    {   2, 279,  58, 301 },
    {  60, 279, 116, 301 },
    { 118, 279, 174, 301 },
};

static int  s_g2d_gesture;
static bool s_g2d_axes = true;
static bool s_g2d_grid = true;

static void draw_g2d_viewer(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    g2d_draw_viewer(s_fb, s_g2d_axes, s_g2d_grid);
    ui_topbar(s_fb, "Graph");
    ui_box_button(s_fb, s_g2d_gest[0], "Pan", s_g2d_gesture == 0);
    ui_box_button(s_fb, s_g2d_gest[1], "Zoom", s_g2d_gesture == 1);
    ui_box_button(s_fb, s_g2d_tog[0], "Reset", false);
    ui_box_button(s_fb, s_g2d_tog[1], "Axis", s_g2d_axes);
    ui_box_button(s_fb, s_g2d_tog[2], "Grid", s_g2d_grid);
    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int run_g2d_viewer(void)
{
    bool drag = false;
    int last_x = 0, last_y = 0, acc = 0;

    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        const bool touched = ui_touch_poll(&tx, &ty, &rising);

        draw_g2d_viewer();
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                drag = false;
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_G2D_PORTAL;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ty >= 253) {
                drag = false;
                int i;
                for (i = 0; i < 2; i++) {
                    if (ui_hit(s_g2d_gest[i], tx, ty)) {
                        s_g2d_gesture = i;
                        break;
                    }
                }
                if (i == 2) {
                    for (i = 0; i < 3; i++) {
                        if (ui_hit(s_g2d_tog[i], tx, ty)) {
                            break;
                        }
                    }
                    switch (i) {
                    case 0:
                        g2d_view_reset();
                        break;
                    case 1:
                        s_g2d_axes = !s_g2d_axes;
                        break;
                    case 2:
                        s_g2d_grid = !s_g2d_grid;
                        break;
                    default:
                        break;
                    }
                }
            } else if (ty >= GRAPH_TOP && ty < GRAPH_BOTTOM) {
                drag = true;
                last_x = tx;
                last_y = ty;
                acc = 0;
            }
        } else if (touched && drag) {
            const int dx = tx - last_x;
            const int dy = ty - last_y;

            if (s_g2d_gesture == 0) {
                g2d_view_pan(dx, dy);
            } else {
                acc -= dy;
                while (acc >= LEVEL_STEP_PX) {
                    g2d_view_zoom(1);
                    acc -= LEVEL_STEP_PX;
                }
                while (acc <= -LEVEL_STEP_PX) {
                    g2d_view_zoom(-1);
                    acc += LEVEL_STEP_PX;
                }
            }
            last_x = tx;
            last_y = ty;
        }
    }
}

/* ── Screen: Implicit ───────────────────────────────────────────────────── */

#define IMP_X       10
#define IMP_Y       72

static const ui_rect_t s_imp_formula = { 2, 20, 177, 67 };
static const ui_rect_t s_imp_canvas  = { 9, 71, 170, 232 };
static const ui_rect_t s_imp_btn[3] = {
    {   2, 279,  59, 301 },
    {  61, 279, 118, 301 },
    { 120, 279, 177, 301 },
};

static void draw_implicit_progress(int pct)
{
    static const char label[] = "Plotting";
    const int bw = 120;
    const int bx = (HAL_W - bw) / 2;
    const int by = 264;
    char buf[24];

    snprintf(buf, sizeof(buf), "%s %d%%", label, pct);
    gfx_draw_text(s_fb, (HAL_W - (int)strlen(buf) * 6) / 2, 254,
                  buf, 1, GFX_BLACK);

    gfx_fill_rect(s_fb, bx, by, bx + bw - 1, by, GFX_BLACK);
    gfx_fill_rect(s_fb, bx, by + 7, bx + bw - 1, by + 7, GFX_BLACK);
    gfx_fill_rect(s_fb, bx, by, bx, by + 7, GFX_BLACK);
    gfx_fill_rect(s_fb, bx + bw - 1, by, bx + bw - 1, by + 7, GFX_BLACK);

    const int fill = (bw - 2) * pct / 100;
    if (fill > 0) {
        gfx_fill_rect(s_fb, bx + 1, by + 1, bx + fill, by + 6, GFX_BLACK);
    }
}

static void draw_implicit(int pct)
{
    const char *err = implicit_error();

    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Implicit");

    implicit_draw_formula(s_fb, s_imp_formula.x0, s_imp_formula.y0,
                          s_imp_formula.x1, s_imp_formula.y1);
    draw_frame(s_imp_canvas, GFX_GREY_DARK);

    if (implicit_bitmap_valid()) {
        implicit_blit(s_fb, IMP_X, IMP_Y);
    }

    if (pct >= 0) {
        draw_implicit_progress(pct);
    } else if (err != NULL && err[0] != '\0') {
        char disp[29];
        strncpy(disp, err, 28);
        disp[28] = '\0';
        gfx_draw_text(s_fb, 4, 260, disp, 1, GFX_GREY_DARK);
    } else if (implicit_ready() && !implicit_bitmap_valid()) {
        static const char hint[] = "Press Plot";
        const int w = (int)strlen(hint) * 6;
        gfx_draw_text(s_fb, (HAL_W - w) / 2, 260, hint, 1, GFX_GREY_LIGHT);
    }

    ui_box_button(s_fb, s_imp_btn[0], "Enter", false);
    ui_box_button(s_fb, s_imp_btn[1], "Samples", false);
    ui_box_button(s_fb, s_imp_btn[2], "Plot " "\x1E", false);

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static bool implicit_progress(int pct)
{
    draw_implicit(pct);
    hal_present(s_fb);
    return !hal_quit();
}

static bool s_imp_drag;
static int  s_imp_drag_x;

static int run_implicit(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        const bool touched = ui_touch_poll(&tx, &ty, &rising);

        draw_implicit(-1);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                s_imp_drag = false;
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                if (handle_bottom_tap(tx, ty) == SCR_OFF) {
                    return SCR_OFF;
                }
            } else if (ui_hit(s_imp_formula, tx, ty)) {
                s_imp_drag = true;
                s_imp_drag_x = tx;
            } else if (ui_hit(s_imp_btn[0], tx, ty)) {
                char edited[EXPR_MAX];
                s_imp_drag = false;
                implicit_get_expr(edited, sizeof(edited));
                const int r = ui_input_dialog("Implicit", edited,
                                              sizeof(edited), true,
                                              UI_DLG_GENERAL);
                if (r == UI_DLG_POWER) {
                    return SCR_OFF;
                }
                if (r == UI_DLG_OK) {
                    (void)implicit_set_expr(edited);
                    implicit_clear_bitmap();
                }
            } else if (ui_hit(s_imp_btn[1], tx, ty)) {
                s_imp_drag = false;
                return SCR_IMPLICIT_SAMPLES;
            } else if (ui_hit(s_imp_btn[2], tx, ty)) {
                s_imp_drag = false;
                if (implicit_ready()) {
                    (void)implicit_plot(s_fb, IMP_X, IMP_Y,
                                        implicit_progress);
                }
            }
        } else if (touched && s_imp_drag) {
            const int dx = tx - s_imp_drag_x;
            if (dx != 0) {
                implicit_formula_drag(dx, s_imp_formula.x1 -
                                          s_imp_formula.x0 + 1);
                s_imp_drag_x = tx;
            }
        }

        if (!touched) {
            s_imp_drag = false;
        }
    }
}

/* ── Screen: Program (Interpreter-Z editor / runner / files) ──────────── */

#define PGM_EDIT_Y      36
#define PGM_EDIT_ROW_H  8
#define PGM_MSG_Y1      125
#define PGM_MSG_Y2      131
#define PGM_OVERLAY_Y   137
#define PGM_CANVAS_X    10
#define PGM_CANVAS_Y    141
#define PGM_CANVAS_W    160
#define PGM_CANVAS_H    160

/* Visual buttons are 14 px high with 3 px gaps above/below; touch targets
 * keep a little padding for easier taps. */
static const ui_rect_t s_pgm_open = {   2, 19,  59, 32 };
static const ui_rect_t s_pgm_save = {  61, 19, 118, 32 };
static const ui_rect_t s_pgm_run  = { 120, 19, 177, 32 };
static const ui_rect_t s_pgm_open_hit = {   2, 17,  59, 34 };
static const ui_rect_t s_pgm_save_hit = {  61, 17, 118, 34 };
static const ui_rect_t s_pgm_run_hit  = { 120, 17, 177, 34 };

static const ui_rect_t s_pf_row_del  = { 152, 0, 177, 20 };
static const ui_rect_t s_pf_up        = { 132, 287, 153, 299 };
static const ui_rect_t s_pf_down      = { 156, 287, 177, 299 };
#define PF_TOP          20
#define PF_ROW_H        22
#define PF_VISIBLE      12

static bool s_pf_save_mode;
static char s_pf_names[PROGRAM_FILE_MAX][HAL_STORAGE_NAME_MAX];
static int  s_pf_count;
static int  s_pf_top;
static hal_storage_result_t s_pf_list_res = HAL_STORAGE_OK;

static bool s_pgm_stop_armed;

static int pgm_line_count(void)
{
    const char *src = program_source();
    const int len = program_length();
    int n = 1;
    for (int i = 0; i < len; i++) {
        if (src[i] == '\n') {
            n++;
        }
    }
    return n;
}

static int pgm_line_start(int line)
{
    const char *src = program_source();
    const int len = program_length();
    int pos = 0;
    while (line > 0 && pos < len) {
        if (src[pos] == '\n') {
            line--;
        }
        pos++;
    }
    return pos;
}

static int pgm_cursor_line(void)
{
    const char *src = program_source();
    int line = 0;
    for (int i = 0; i < program_cursor(); i++) {
        if (src[i] == '\n') {
            line++;
        }
    }
    return line;
}

static int pgm_cursor_col(void)
{
    return program_cursor() - pgm_line_start(pgm_cursor_line());
}

static void pgm_mini_trunc(int x, int y, const char *text, int color,
                           int maxchars)
{
    char buf[40];
    int n = (int)strlen(text);
    if (n > maxchars) {
        n = maxchars;
    }
    if (n > (int)sizeof(buf) - 1) {
        n = (int)sizeof(buf) - 1;
    }
    memcpy(buf, text, (size_t)n);
    buf[n] = '\0';
    gfx_draw_mini_text(s_fb, x, y, buf, color);
}

static void pgm_draw_message(void)
{
    const char *msg = program_message();

    if (msg[0] == '\0') {
        char line[64];
        const char *name = program_file_name();
        snprintf(line, sizeof(line), "File: %s%s",
                 (name[0] != '\0') ? name : "untitled.iz",
                 program_modified() ? " *" : "");
        pgm_mini_trunc(3, PGM_MSG_Y1, line, GFX_GREY_DARK, 35);
        snprintf(line, sizeof(line), "Ln %d Col %d",
                 pgm_cursor_line() + 1, pgm_cursor_col() + 1);
        pgm_mini_trunc(3, PGM_MSG_Y2, line, GFX_GREY_DARK, 35);
        return;
    }

    const int color = program_message_error() ? GFX_BLACK : GFX_GREY_DARK;
    char line[40];
    const int n = (int)strlen(msg);
    const int n1 = (n > 35) ? 35 : n;
    memcpy(line, msg, (size_t)n1);
    line[n1] = '\0';
    pgm_mini_trunc(3, PGM_MSG_Y1, line, color, 35);

    if (n > 35) {
        int n2 = n - 35;
        if (n2 > 35) {
            n2 = 35;
        }
        memcpy(line, msg + 35, (size_t)n2);
        line[n2] = '\0';
        if (n > 70 && n2 >= 3) {
            memcpy(line + n2 - 3, "...", 3);
        }
        pgm_mini_trunc(3, PGM_MSG_Y2, line, color, 35);
    }
}

static void pgm_draw_editor(void)
{
    const char *src = program_source();
    const int len = program_length();
    const int scroll_line = program_scroll_line();
    const int scroll_col = program_scroll_col();
    const int cur_line = pgm_cursor_line();
    const int cur_col = pgm_cursor_col();
    const int count = pgm_line_count();

    for (int row = 0; row < PROGRAM_ROWS; row++) {
        const int line = scroll_line + row;
        const int y = PGM_EDIT_Y + row * PGM_EDIT_ROW_H;
        if (line >= count) {
            break;
        }
        int number = line + 1;
        if (number > 999) {
            number = 999;
        }
        char num[4];
        num[0] = (number >= 100) ? (char)('0' + (number / 100) % 10) : ' ';
        num[1] = (number >= 10) ? (char)('0' + (number / 10) % 10) : ' ';
        num[2] = (char)('0' + number % 10);
        num[3] = '\0';
        gfx_draw_text(s_fb, 1, y, num, 1, GFX_GREY_DARK);

        const int start = pgm_line_start(line);
        int pos = start;
        int col = 0;
        while (pos < len && src[pos] != '\n') {
            if (col >= scroll_col && col < scroll_col + PROGRAM_COLS) {
                const int x = 22 + (col - scroll_col) * 6;
                gfx_draw_char(s_fb, x, y, (unsigned char)src[pos], 1,
                              GFX_BLACK);
            }
            pos++;
            col++;
        }

        if (line == cur_line && cur_col >= scroll_col &&
            cur_col < scroll_col + PROGRAM_COLS) {
            const int x = 22 + (cur_col - scroll_col) * 6;
            const int at = start + cur_col;
            gfx_fill_rect(s_fb, x, y, x + 5, y + 7, GFX_BLACK);
            if (at < len && src[at] != '\n') {
                gfx_draw_char(s_fb, x, y, (unsigned char)src[at], 1,
                              GFX_WHITE);
            }
        }
    }
}

static void pgm_draw_overlay(void)
{
    gfx_fill_rect(s_fb, 0, PGM_OVERLAY_Y, HAL_W - 1, UI_BOTTOM_Y - 1,
                  GFX_WHITE);

    gfx_fill_rect(s_fb, PGM_CANVAS_X - 1, PGM_CANVAS_Y - 1,
                  PGM_CANVAS_X + PGM_CANVAS_W, PGM_CANVAS_Y - 1,
                  GFX_GREY_DARK);
    gfx_fill_rect(s_fb, PGM_CANVAS_X - 1, PGM_CANVAS_Y + PGM_CANVAS_H,
                  PGM_CANVAS_X + PGM_CANVAS_W, PGM_CANVAS_Y + PGM_CANVAS_H,
                  GFX_GREY_DARK);
    gfx_fill_rect(s_fb, PGM_CANVAS_X - 1, PGM_CANVAS_Y,
                  PGM_CANVAS_X - 1, PGM_CANVAS_Y + PGM_CANVAS_H - 1,
                  GFX_GREY_DARK);
    gfx_fill_rect(s_fb, PGM_CANVAS_X + PGM_CANVAS_W, PGM_CANVAS_Y,
                  PGM_CANVAS_X + PGM_CANVAS_W,
                  PGM_CANVAS_Y + PGM_CANVAS_H - 1, GFX_GREY_DARK);

    const unsigned char *bits = iz_host_canvas_bits();
    const int pitch = iz_host_canvas_pitch();
    const int w = iz_host_canvas_width();
    const int h = iz_host_canvas_height();
    for (int y = 0; y < h && y < PGM_CANVAS_H; y++) {
        const unsigned char *row = bits + (size_t)y * (size_t)pitch;
        for (int bx = 0; bx < pitch; bx++) {
            const unsigned char byte = row[bx];
            if (byte == 0) {
                continue;
            }
            for (int bit = 0; bit < 8; bit++) {
                const int x = bx * 8 + bit;
                if (x >= w || x >= PGM_CANVAS_W) {
                    break;
                }
                if ((byte & (0x80u >> bit)) != 0) {
                    gfx_put_pixel(s_fb, PGM_CANVAS_X + x,
                                  PGM_CANVAS_Y + y, GFX_BLACK);
                }
            }
        }
    }
}

static void draw_program(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Program");

    const bool running = (program_run_state() == PROGRAM_RUN_RUNNING);
    ui_box_button(s_fb, s_pgm_open, "Open", false);
    ui_box_button(s_fb, s_pgm_save, "Save", false);
    ui_box_button(s_fb, s_pgm_run, running ? "Stop" : "Run", running);

    pgm_draw_editor();
    gfx_fill_rect(s_fb, 20, PGM_EDIT_Y, 20,
                  PGM_EDIT_Y + PROGRAM_ROWS * PGM_EDIT_ROW_H - 1,
                  GFX_GREY_LIGHT);
    pgm_draw_message();

    if (program_overlay_visible()) {
        pgm_draw_overlay();
    } else {
        kb_set_context(KB_CTX_PROGRAM);
        kb_draw(s_fb, -1);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static bool program_host_stop(void *user)
{
    (void)user;
    int x = 0, y = 0;
    if (hal_quit()) {
        return true;
    }
    const bool touched = hal_touch_read(&x, &y);
    if (!touched) {
        s_pgm_stop_armed = true;
        return false;
    }
    if (!s_pgm_stop_armed) {
        return false;
    }
    if (ui_hit(s_pgm_run_hit, x, y)) {
        s_pgm_stop_armed = false;
        return true;
    }
    return false;
}

static void program_host_present(void *user)
{
    (void)user;
    draw_program();
    hal_present(s_fb);
}

static bool pgm_power_allowed(void)
{
    if (!program_modified()) {
        return true;
    }
    const int r = ui_confirm_dialog("Power Off", "Discard unsaved program?");
    return r == UI_CONFIRM_YES || r == UI_CONFIRM_POWER;
}

static int pgm_leave_editor(void)
{
    if (program_overlay_visible()) {
        if (program_run_state() != PROGRAM_RUN_RUNNING) {
            program_overlay_close();
        }
        return -1;
    }
    if (program_modified()) {
        const int r = ui_confirm_dialog("Unsaved", "Discard changes?");
        if (r == UI_CONFIRM_POWER) {
            return SCR_OFF;
        }
        if (r != UI_CONFIRM_YES) {
            return -1;
        }
    }
    return SCR_MENU;
}

static void pgm_handle_kb(const kb_event_t *ev)
{
    switch (ev->type) {
    case KB_EV_TEXT:
        (void)program_insert_text(ev->text);
        break;
    case KB_EV_ENTER:
        (void)program_newline();
        break;
    case KB_EV_BACKSPACE:
        program_backspace();
        break;
    case KB_EV_UP:
        program_move_up();
        break;
    case KB_EV_DOWN:
        program_move_down();
        break;
    case KB_EV_LEFT:
        program_move_left();
        break;
    case KB_EV_RIGHT:
        program_move_right();
        break;
    case KB_EV_PAGE:
        kb_set_page(ev->page);
        break;
    default:
        break;
    }
}

static void pgm_start_run(void)
{
    if (!program_prepare_run()) {
        return;
    }
    s_pgm_stop_armed = false;
    draw_program();
    hal_present(s_fb);
    program_run_execute();
}

static int run_program(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }
        int tx = 0, ty = 0;
        bool rising = false;
        const bool touched = ui_touch_poll(&tx, &ty, &rising);
        (void)touched;

        draw_program();
        hal_present(s_fb);

        if (!rising) {
            continue;
        }
        if (ui_topbar_power_hit(tx, ty)) {
            if (pgm_power_allowed()) {
                return SCR_OFF;
            }
            continue;
        }
        if (ty >= UI_BOTTOM_Y) {
            if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                const int r = pgm_leave_editor();
                if (r >= 0) {
                    return r;
                }
            } else {
                (void)handle_bottom_tap(tx, ty);
            }
            continue;
        }

        if (program_overlay_visible()) {
            if (ty >= PGM_OVERLAY_Y &&
                program_run_state() != PROGRAM_RUN_RUNNING) {
                program_overlay_close();
                continue;
            }
            if (ui_hit(s_pgm_run_hit, tx, ty)) {
                if (program_run_state() != PROGRAM_RUN_RUNNING) {
                    pgm_start_run();
                }
            }
            continue;
        }

        if (ui_hit(s_pgm_open_hit, tx, ty)) {
            s_pf_save_mode = false;
            return SCR_PROGRAM_FILES;
        }
        if (ui_hit(s_pgm_save_hit, tx, ty)) {
            s_pf_save_mode = true;
            return SCR_PROGRAM_FILES;
        }
        if (ui_hit(s_pgm_run_hit, tx, ty)) {
            pgm_start_run();
            continue;
        }
        if (ty >= PGM_EDIT_Y &&
            ty < PGM_EDIT_Y + PROGRAM_ROWS * PGM_EDIT_ROW_H &&
            tx >= 22 && tx <= 177) {
            const int row = (ty - PGM_EDIT_Y) / PGM_EDIT_ROW_H;
            int col = (tx - 22) / 6;
            if (col < 0) col = 0;
            if (col >= PROGRAM_COLS) col = PROGRAM_COLS - 1;
            program_tap_editor(row, col);
            continue;
        }
        if (ty >= 137) {
            int pressed = KB_ID_NONE;
            kb_set_context(KB_CTX_PROGRAM);
            const kb_event_t ev = kb_hit_test(tx, ty, &pressed);
            if (ev.type != KB_EV_NONE) {
                if (ev.type == KB_EV_CANCEL) {
                    const int r = pgm_leave_editor();
                    if (r >= 0) {
                        return r;
                    }
                } else {
                    pgm_handle_kb(&ev);
                }
            }
        }
    }
}

/* ── Program file explorer ───────────────────────────────────────────── */

static bool pf_has_iz_ext(const char *name)
{
    const size_t n = strlen(name);
    if (n < 3) {
        return false;
    }
    const char *p = name + n - 3;
    return p[0] == '.' &&
           (p[1] == 'i' || p[1] == 'I') &&
           (p[2] == 'z' || p[2] == 'Z');
}

static bool pf_normalize_name(const char *in, char *out, size_t cap)
{
    if (in == NULL || out == NULL || cap == 0) {
        return false;
    }
    const char *slash = strrchr(in, '/');
    const char *bslash = strrchr(in, '\\');
    if (bslash != NULL && (slash == NULL || bslash > slash)) {
        slash = bslash;
    }
    const char *leaf = (slash != NULL) ? slash + 1 : in;
    if (leaf[0] == '\0' || strcmp(leaf, ".") == 0 ||
        strcmp(leaf, "..") == 0) {
        return false;
    }
    size_t n = strlen(leaf);
    if (n >= cap) {
        return false;
    }
    memcpy(out, leaf, n + 1);
    if (!pf_has_iz_ext(out)) {
        if (n + 4 > cap) {
            return false;
        }
        memcpy(out + n, ".iz", 4);
    }
    return true;
}

static void pf_refresh(void)
{
    int count = 0;
    s_pf_list_res = program_list_files(s_pf_names, PROGRAM_FILE_MAX, &count);
    s_pf_count = (s_pf_list_res == HAL_STORAGE_OK) ? count : 0;
    if (s_pf_list_res == HAL_STORAGE_NO_MEDIA) {
        program_set_message("No SD card", true);
    } else if (s_pf_list_res != HAL_STORAGE_OK) {
        program_set_message("SD read error", true);
    }
    const int total = s_pf_count + ((s_pf_save_mode &&
                                     s_pf_list_res == HAL_STORAGE_OK) ? 1 : 0);
    if (s_pf_top >= total && total > 0) {
        s_pf_top = total - 1;
    }
    if (s_pf_top < 0) {
        s_pf_top = 0;
    }
}

static int pf_item_count(void)
{
    return s_pf_count + ((s_pf_save_mode &&
                          s_pf_list_res == HAL_STORAGE_OK) ? 1 : 0);
}

static void pf_draw_name(int x, int y, const char *name)
{
    char buf[32];
    size_t n = strlen(name);
    if (n > 22) {
        memcpy(buf, name, 20);
        buf[20] = '.';
        buf[21] = '.';
        buf[22] = '\0';
    } else {
        if (n > sizeof(buf) - 1) {
            n = sizeof(buf) - 1;
        }
        memcpy(buf, name, n);
        buf[n] = '\0';
    }
    gfx_draw_text(s_fb, x, y, buf, 1, GFX_BLACK);
}

static void draw_program_files(void)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, s_pf_save_mode ? "Save Program" : "Open Program");

    const int total = pf_item_count();
    const bool has_scroll = (total > PF_VISIBLE);

    for (int r = 0; r < PF_VISIBLE; r++) {
        const int idx = s_pf_top + r;
        if (idx >= total) {
            break;
        }
        const int y = PF_TOP + r * PF_ROW_H;
        if (s_pf_save_mode && idx == 0) {
            gfx_draw_text(s_fb, 4, y + 6, "+ New file...", 1, GFX_BLACK);
        } else {
            const int fi = idx - ((s_pf_save_mode &&
                                   s_pf_list_res == HAL_STORAGE_OK) ? 1 : 0);
            if (fi >= 0 && fi < s_pf_count) {
                pf_draw_name(4, y + 6, s_pf_names[fi]);
                gfx_draw_mini_text(s_fb, 158, y + 7, "Del", GFX_GREY_DARK);
            }
        }
        gfx_fill_rect(s_fb, 2, y + 21, 177, y + 21, GFX_GREY_LIGHT);
    }

    if (total == 0) {
        if (s_pf_list_res == HAL_STORAGE_OK) {
            const char *empty = s_pf_save_mode
                ? "No .iz files - edit, then Save"
                : "No .iz files on SD card";
            pgm_mini_trunc(4, 60, empty, GFX_GREY_DARK, 35);
        }
    }

    const char *msg = program_message();
    if (msg[0] != '\0') {
        const int maxc = has_scroll ? 25 : 35;
        pgm_mini_trunc(3, 288, msg, program_message_error() ? GFX_BLACK
                                                             : GFX_GREY_DARK,
                       maxc);
    } else {
        const char *hint = s_pf_save_mode
            ? "Tap a file to overwrite it"
            : "Tap a file to open it";
        pgm_mini_trunc(3, 288, hint, GFX_GREY_DARK,
                       has_scroll ? 25 : 35);
    }

    if (has_scroll) {
        ui_box_button(s_fb, s_pf_up, "^", false);
        ui_box_button(s_fb, s_pf_down, "v", false);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int pf_do_delete(int fi)
{
    if (fi < 0 || fi >= s_pf_count) {
        return 0;
    }
    const int r = ui_confirm_dialog("Delete File", "Delete this file?");
    if (r == UI_CONFIRM_POWER) {
        return SCR_OFF;
    }
    if (r == UI_CONFIRM_YES) {
        (void)program_delete_file(s_pf_names[fi]);
        pf_refresh();
    }
    return 0;
}

static int pf_do_new_file(void)
{
    char name[PROGRAM_NAME_MAX] = "program.iz";
    const int r = ui_input_dialog("Save As", name, sizeof(name), false,
                                  UI_DLG_GENERAL);
    if (r == UI_DLG_POWER) {
        return SCR_OFF;
    }
    if (r != UI_DLG_OK) {
        return 0;
    }

    char norm[PROGRAM_NAME_MAX];
    if (!pf_normalize_name(name, norm, sizeof(norm))) {
        program_set_message("Invalid file name", true);
        return 0;
    }
    if (program_file_exists(norm)) {
        const int ov = ui_confirm_dialog("Overwrite", "Replace existing file?");
        if (ov == UI_CONFIRM_POWER) {
            return SCR_OFF;
        }
        if (ov != UI_CONFIRM_YES) {
            return 0;
        }
    }
    if (program_save_file(norm)) {
        return SCR_PROGRAM;
    }
    return 0;
}

static int pf_do_row(int idx)
{
    const int total = pf_item_count();
    if (idx < 0 || idx >= total) {
        return 0;
    }
    if (s_pf_save_mode && s_pf_list_res == HAL_STORAGE_OK && idx == 0) {
        return pf_do_new_file();
    }
    const int fi = idx - ((s_pf_save_mode &&
                           s_pf_list_res == HAL_STORAGE_OK) ? 1 : 0);
    if (fi < 0 || fi >= s_pf_count) {
        return 0;
    }

    if (!s_pf_save_mode) {
        if (program_modified()) {
            const int r = ui_confirm_dialog("Unsaved", "Discard changes?");
            if (r == UI_CONFIRM_POWER) {
                return SCR_OFF;
            }
            if (r != UI_CONFIRM_YES) {
                return 0;
            }
        }
        if (program_open_file(s_pf_names[fi])) {
            return SCR_PROGRAM;
        }
        return 0;
    }

    const int ov = ui_confirm_dialog("Overwrite", "Replace existing file?");
    if (ov == UI_CONFIRM_POWER) {
        return SCR_OFF;
    }
    if (ov != UI_CONFIRM_YES) {
        return 0;
    }
    if (program_save_file(s_pf_names[fi])) {
        return SCR_PROGRAM;
    }
    return 0;
}

static int run_program_files(void)
{
    s_pf_top = 0;
    program_clear_message();
    pf_refresh();

    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }
        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_program_files();
        hal_present(s_fb);

        if (!rising) {
            continue;
        }
        if (ui_topbar_power_hit(tx, ty)) {
            if (pgm_power_allowed()) {
                return SCR_OFF;
            }
            continue;
        }
        if (ty >= UI_BOTTOM_Y) {
            if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                return SCR_PROGRAM;
            }
            (void)handle_bottom_tap(tx, ty);
            continue;
        }

        const int total = pf_item_count();
        const bool has_scroll = (total > PF_VISIBLE);
        if (has_scroll && ui_hit(s_pf_up, tx, ty)) {
            if (s_pf_top > 0) s_pf_top--;
            continue;
        }
        if (has_scroll && ui_hit(s_pf_down, tx, ty)) {
            if (s_pf_top + PF_VISIBLE < total) s_pf_top++;
            continue;
        }

        if (ty >= PF_TOP && ty < PF_TOP + PF_VISIBLE * PF_ROW_H) {
            const int r = (ty - PF_TOP) / PF_ROW_H;
            const int idx = s_pf_top + r;
            if (idx >= total) {
                continue;
            }
            const bool is_new = (s_pf_save_mode &&
                                 s_pf_list_res == HAL_STORAGE_OK && idx == 0);
            if (!is_new && tx >= s_pf_row_del.x0) {
                const int fi = idx - ((s_pf_save_mode &&
                                       s_pf_list_res == HAL_STORAGE_OK) ? 1 : 0);
                const int rr = pf_do_delete(fi);
                if (rr == SCR_OFF) return SCR_OFF;
            } else {
                const int rr = pf_do_row(idx);
                if (rr != 0) return rr;
            }
        }
    }
}

/* ── Screen: Settings ───────────────────────────────────────────────────── */

static const ui_rect_t s_set_btn[3] = {
    {   2,  28, 177,  69 },   /* Clear Contents     */
    {   2,  88, 177, 129 },   /* Delete Saved       */
    {   2, 156, 177, 197 },   /* Power Off          */
};

/* Mini-font captions under each button (see gfx_draw_mini_text). */
static const struct {
    int y;
    const char *text;
} s_set_desc[] = {
    {  73, "Clear all data; reset Window" },   /* Clear Contents  */
    { 133, "Remove SD history file" },         /* Delete Saved    */
    { 141, "No save on next shutdown" },       /*   (2nd line)    */
    { 201, "Save and power off" },             /* Power Off       */
};

static bool s_skip_next_save;

/* Clear every screen's content.  Window goes back to its Init state. */
static void app_clear_all(void)
{
    calc_clear();

    for (int i = 0; i < G2D_SLOTS; i++) {
        g2d_set_slot(i, G2D_MODE_CART, "");
    }

    graph3d_clear();
    implicit_clear();
    win_defaults();
    s_imp_drag = false;
}

static void draw_settings(const char *msg, bool err)
{
    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Settings");

    ui_button_icon_left(s_fb, s_set_btn[0], &SPR_SET_CLEAR,
                        "Clear Contents");
    ui_button_icon_left(s_fb, s_set_btn[1], &SPR_SET_DELETE,
                        "Delete Saved");
    ui_button_icon_left(s_fb, s_set_btn[2], &SPR_SET_POWER,
                        "Power Off");

    const int ndesc = (int)(sizeof(s_set_desc) / sizeof(s_set_desc[0]));
    for (int i = 0; i < ndesc; i++) {
        gfx_draw_mini_text(s_fb, 8, s_set_desc[i].y, s_set_desc[i].text,
                           GFX_GREY_DARK);
    }

    if (msg != NULL && msg[0] != '\0') {
        int x = (HAL_W - (int)strlen(msg) * 6) / 2;
        if (x < 2) {
            x = 2;
        }
        gfx_draw_text(s_fb, x, 218, msg, 1,
                      err ? GFX_GREY_DARK : GFX_BLACK);
    }

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int run_settings(void)
{
    char msg[40] = "";
    bool err = false;

    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_settings(msg, err);
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                (void)handle_bottom_tap(tx, ty);
            } else if (ui_hit(s_set_btn[0], tx, ty)) {
                const int r = ui_confirm_dialog("Clear All",
                                                "Clear all content?");
                if (r == UI_CONFIRM_POWER) {
                    return SCR_OFF;
                }
                if (r == UI_CONFIRM_YES) {
                    app_clear_all();
                    snprintf(msg, sizeof(msg), "%s", "All content cleared");
                    err = false;
                }
            } else if (ui_hit(s_set_btn[1], tx, ty)) {
                const int r = ui_confirm_dialog("Delete History",
                                                "Delete saved history?");
                if (r == UI_CONFIRM_POWER) {
                    return SCR_OFF;
                }
                if (r == UI_CONFIRM_YES) {
                    switch (history_delete()) {
                    case HAL_STORAGE_OK:
                        snprintf(msg, sizeof(msg), "%s",
                                 "Saved history deleted");
                        err = false;
                        s_skip_next_save = true;
                        break;
                    case HAL_STORAGE_NOT_FOUND:
                        snprintf(msg, sizeof(msg), "%s", "No saved history");
                        err = false;
                        s_skip_next_save = true;
                        break;
                    case HAL_STORAGE_NO_MEDIA:
                        snprintf(msg, sizeof(msg), "%s", "No SD card");
                        err = true;
                        break;
                    default:
                        snprintf(msg, sizeof(msg), "%s", "Delete failed");
                        err = true;
                        break;
                    }
                }
            } else if (ui_hit(s_set_btn[2], tx, ty)) {
                return SCR_OFF;
            }
        }
    }
}

/* ── Screen: Info ───────────────────────────────────────────────────────── */

static void info_row(int *y, const char *label, const char *value)
{
    const int lw = (int)strlen(label) * 6;
    const int maxc = (HAL_W - 8 - lw - 6) / 6;
    int len = (int)strlen(value);
    char buf[48];

    if (len > maxc) {
        len = maxc;
    }
    if (len < 0) {
        len = 0;
    }
    if (len > (int)sizeof(buf) - 1) {
        len = (int)sizeof(buf) - 1;
    }

    gfx_draw_text(s_fb, 4, *y, label, 1, GFX_GREY_DARK);

    memcpy(buf, value, (size_t)len);
    buf[len] = '\0';
    gfx_draw_text(s_fb, HAL_W - 4 - len * 6, *y, buf, 1, GFX_BLACK);

    *y += 18;
}

static void draw_info(void)
{
    hal_sysinfo_t si;
    char buf[48];
    int y = 20;

    hal_sysinfo(&si);

    memset(s_fb, COL_WHITE, sizeof(s_fb));
    ui_topbar(s_fb, "Info");

    info_row(&y, "Device", (si.platform != NULL) ? si.platform : "-");

    if (si.cores > 0 && si.cpu_mhz > 0) {
        snprintf(buf, sizeof(buf), "%u x %u MHz",
                 (unsigned)si.cores, (unsigned)si.cpu_mhz);
    } else {
        snprintf(buf, sizeof(buf), "%s", "-");
    }
    info_row(&y, "CPU", buf);

    if (si.flash_mb > 0) {
        snprintf(buf, sizeof(buf), "%u MB", (unsigned)si.flash_mb);
    } else {
        snprintf(buf, sizeof(buf), "%s", "-");
    }
    info_row(&y, "Flash", buf);

    if (si.heap_free > 0) {
        snprintf(buf, sizeof(buf), "%u KB", (unsigned)(si.heap_free / 1024u));
    } else {
        snprintf(buf, sizeof(buf), "%s", "-");
    }
    info_row(&y, "Heap", buf);

    info_row(&y, "App", (si.version != NULL) ? si.version : "-");
    info_row(&y, "IDF", (si.idf != NULL) ? si.idf : "-");
    info_row(&y, "Built", (si.build != NULL) ? si.build : "-");

    if (s_batt_mv > 0) {
        snprintf(buf, sizeof(buf), "%u.%02u V %d%%",
                 (unsigned)(s_batt_mv / 1000),
                 (unsigned)((s_batt_mv % 1000) / 10),
                 ui_battery_pct(s_batt_mv));
    } else {
        snprintf(buf, sizeof(buf), "%s", "-");
    }
    info_row(&y, "Battery", buf);

    {
        const uint32_t ms = hal_ticks_ms();
        snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
                 (unsigned)(ms / 3600000u),
                 (unsigned)((ms / 60000u) % 60u),
                 (unsigned)((ms / 1000u) % 60u));
    }
    info_row(&y, "Uptime", buf);

    if (si.has_mac) {
        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                 si.mac[0], si.mac[1], si.mac[2], si.mac[3], si.mac[4],
                 si.mac[5]);
    } else {
        snprintf(buf, sizeof(buf), "%s", "-");
    }
    info_row(&y, "MAC", buf);

    info_row(&y, "Reset", (si.reset != NULL) ? si.reset : "-");

    ui_bottom_menu(s_fb, s_batt_mv, true);
}

static int run_info(void)
{
    for (;;) {
        if (hal_quit()) {
            return SCR_QUIT;
        }

        int tx = 0, ty = 0;
        bool rising = false;
        (void)ui_touch_poll(&tx, &ty, &rising);

        draw_info();
        hal_present(s_fb);

        if (rising) {
            if (ui_topbar_power_hit(tx, ty)) {
                return SCR_OFF;
            }
            if (ty >= UI_BOTTOM_Y) {
                if (ui_bottom_hit(tx, ty) == UI_BOTTOM_BACK) {
                    return SCR_MENU;
                }
                (void)handle_bottom_tap(tx, ty);
            }
        }
    }
}

/* ── Screen: Off ────────────────────────────────────────────────────────── */

static void run_off(void)
{
    /* Persist the calculator / graph / window state before the panel
     * flash.  After Delete Saved History the next shutdown skips saving
     * entirely and does not show a history status line. */
    const bool skip = s_skip_next_save;
    bool saved = false;
    s_skip_next_save = false;

    if (!skip) {
        saved = history_save_current();
    }

    /* Clear ghosting first (black/white panel flash), then show the
     * powered-off placard.  The image is held until the user cuts
     * physical power. */
    hal_full_refresh();

    memset(s_fb, COL_WHITE, sizeof(s_fb));

    /* Inset 2px frame, 10px from the screen edges. */
    const int fx0 = 10, fy0 = 10;
    const int fx1 = HAL_W - 11, fy1 = HAL_H - 11;

    gfx_fill_rect(s_fb, fx0, fy0, fx1, fy0 + 1, GFX_BLACK);
    gfx_fill_rect(s_fb, fx0, fy1 - 1, fx1, fy1, GFX_BLACK);
    gfx_fill_rect(s_fb, fx0, fy0, fx0 + 1, fy1, GFX_BLACK);
    gfx_fill_rect(s_fb, fx1 - 1, fy0, fx1, fy1, GFX_BLACK);

    {
        static const char sub[] = "Powered Off";

        gfx_draw_sprite(s_fb, (HAL_W - SPR_PGC_LOG_LARGE.w) / 2, 142,
                        &SPR_PGC_LOG_LARGE, GFX_BLACK);
        gfx_draw_text(s_fb, (HAL_W - (int)strlen(sub) * 6) / 2, 170,
                      sub, 1, GFX_BLACK);

        if (!skip) {
            const char *status = saved ? "History saved"
                                       : "Failed to save history";
            const int status_w = (int)strlen(status) * 6;
            gfx_draw_text(s_fb, (HAL_W - status_w) / 2, 286, status, 1,
                          GFX_BLACK);
        }
    }

    /* Keep the placard visible while the panel settles (~3 s at 57 fps),
     * then power the device down; the e-ink image stays on screen. */
    for (int i = 0; i < 170 && !hal_quit(); i++) {
        hal_present(s_fb);
    }
    hal_power_off();
}

/* ── Application entry ──────────────────────────────────────────────────── */

void app_run(void)
{
    /* Renderer config + camera (onboard bring-up). */
    RenderConfig_GetDefaultStyle(&s_rz);
    RenderConfig_CalculateBigSymbolPoints(&s_rz);
    s_rz.sInterfaces.setPixel = rz_set_pixel;
    s_rz.sInterfaces.plotLine = rz_plot_line;
    s_rz.sInterfaces.putChar  = rz_put_char;

    PzCamera_Initialize();
    Camera.iViewportS = VIEW_S;
    Camera.iViewportX = VIEW_CX;
    Camera.iViewportY = VIEW_CY_GRAPH;
    win_defaults();   /* ranges + sampling grids */

    s_batt_mv = hal_battery_mv();
    g2d_init();
    implicit_init();
    program_init();

    /* Restore the saved calculator / graph / window state.  A missing or
     * corrupt file simply leaves the defaults in place. */
    static history_data_t s_hist;
    const bool history_loaded = history_load(&s_hist);
    bool graph3d_cleared = false;
    if (history_loaded) {
        graph3d_cleared = history_apply(&s_hist);
    }

    if (!mode_ready() && !graph3d_cleared) {
        graph3d_defaults();
        if (!reload_mode()) {
            memset(s_fb, COL_WHITE, sizeof(s_fb));
            gfx_draw_text(s_fb, 8, 148, "load error:", 1, GFX_BLACK);
            gfx_draw_text(s_fb, 8, 164, s_error, 1, GFX_GREY_DARK);
            while (!hal_quit()) {
                hal_present(s_fb);
            }
            return;
        }
    }

    int screen = SCR_MENU;
    const char *boot = hal_boot_screen();
    if (boot != NULL) {
        if (strcmp(boot, "main") == 0) {
            /* Headless-test hook: seed a few history entries (values plus
             * one runtime and one compile error).  Skip the seed when a
             * real history file was loaded, so fixture tests see exactly
             * the stored entries. */
            if (!history_loaded) {
                calc_push("1+2*3");
                calc_push("sin(pi/2)");
                calc_push("1/3");
                calc_push("1/0");
                calc_push("sin(x)+foo(x)");
            }
            screen = SCR_MAIN;
        } else if (strcmp(boot, "window") == 0) {
            screen = SCR_WINDOW;
        } else if (strcmp(boot, "info") == 0) {
            screen = SCR_INFO;
        } else if (strcmp(boot, "settings") == 0) {
            screen = SCR_SETTINGS;
        } else if (strcmp(boot, "off") == 0) {
            screen = SCR_OFF;
        } else if (strcmp(boot, "g2d") == 0) {
            screen = SCR_G2D_PORTAL;
        } else if (strcmp(boot, "g2dview") == 0) {
            g2d_view_begin();
            screen = SCR_G2D_VIEW;
        } else if (strcmp(boot, "implicit") == 0) {
            screen = SCR_IMPLICIT;
        } else if (strcmp(boot, "implicitplot") == 0) {
            (void)implicit_plot(s_fb, IMP_X, IMP_Y, NULL);
            screen = SCR_IMPLICIT;
        } else if (strcmp(boot, "impsamples") == 0) {
            screen = SCR_IMPLICIT_SAMPLES;
        } else if (strcmp(boot, "portal") == 0) {
            screen = SCR_PORTAL;
        } else if (strcmp(boot, "param") == 0) {
            set_mode(FUNC_TYPE_PARAMETRIC);
            screen = SCR_PORTAL;
        } else if (strcmp(boot, "samples") == 0) {
            screen = SCR_SAMPLES;
        } else if (strcmp(boot, "graph3d") == 0) {
            set_mode(FUNC_TYPE_CARTESIAN);
            Camera.iViewportX = VIEW_CX;
            Camera.iViewportY = VIEW_CY_GRAPH;
            screen = recalc_cart() ? SCR_GRAPH : SCR_QUIT;
        } else if (strcmp(boot, "graphparm") == 0) {
            set_mode(FUNC_TYPE_PARAMETRIC);
            Camera.iViewportX = VIEW_CX;
            Camera.iViewportY = VIEW_CY_GRAPH;
            screen = recalc_parm() ? SCR_GRAPH : SCR_QUIT;
        } else if (strcmp(boot, "dialog") == 0) {
            /* Headless-test hook: open the input dialog straight away. */
            char edited[EXPR_MAX];
            snprintf(edited, sizeof(edited), "%s", s_expr);
            (void)ui_input_dialog("Edit z(x,y)=", edited, sizeof(edited), true,
                                  UI_DLG_GENERAL);
            screen = SCR_QUIT;
        } else if (strcmp(boot, "program") == 0) {
            screen = SCR_PROGRAM;
        } else if (strcmp(boot, "programfiles") == 0) {
            s_pf_save_mode = false;
            screen = SCR_PROGRAM_FILES;
        } else if (strcmp(boot, "programsave") == 0) {
            s_pf_save_mode = true;
            screen = SCR_PROGRAM_FILES;
        } else if (strcmp(boot, "programrun") == 0) {
            if (program_prepare_run()) {
                program_run_execute();
            }
            screen = SCR_PROGRAM;
        }
    }

    iz_host_set_ui(program_host_stop, program_host_present, NULL);

    while (screen != SCR_QUIT) {
        switch (screen) {
        case SCR_MENU:    screen = run_menu();    break;
        case SCR_MAIN:    screen = run_main();    break;
        case SCR_WINDOW:  screen = run_window();  break;
        case SCR_PORTAL:  screen = run_portal();  break;
        case SCR_SAMPLES: screen = run_samples(); break;
        case SCR_GRAPH:   screen = run_graph();   break;
        case SCR_G2D_PORTAL: screen = run_g2d_portal(); break;
        case SCR_G2D_VIEW:   screen = run_g2d_viewer(); break;
        case SCR_IMPLICIT:   screen = run_implicit(); break;
        case SCR_IMPLICIT_SAMPLES: screen = run_implicit_samples(); break;
        case SCR_INFO:       screen = run_info(); break;
        case SCR_SETTINGS:   screen = run_settings(); break;
        case SCR_PROGRAM:    screen = run_program(); break;
        case SCR_PROGRAM_FILES: screen = run_program_files(); break;
        case SCR_OFF:     run_off();              return;
        default:          screen = SCR_QUIT;      break;
        }
    }
}
