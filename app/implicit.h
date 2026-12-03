#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Implicit function plotting with interval arithmetic.
 *
 * The expression is parsed by formula-z, compiled by evaluator-z and then
 * evaluated over pixel blocks with EzIaMachine.  The 160x160 result is kept
 * in a packed 1bpp bitmap so the screen can redraw without recomputing.
 */

#define IMPLICIT_CANVAS_W 160
#define IMPLICIT_CANVAS_H 160

#define IMPLICIT_DEFAULT_EXPR "sin(x^2+y^2)=0.5"

void implicit_init(void);

/* Parse/compile a new expression.  Empty expressions are rejected. */
bool implicit_set_expr(const char *expr);

bool        implicit_ready(void);
const char *implicit_error(void);
void        implicit_get_expr(char *out, int cap);

/* Clear the expression and cached plot without installing the default. */
void implicit_clear(void);

void implicit_clear_bitmap(void);
bool implicit_bitmap_valid(void);

/* Render the 160x160 IA plot into the module bitmap.  `progress` is called
 * after each 32x32 tile with 4,8,...,100; returning false aborts. */
bool implicit_plot(uint8_t *fb, int x0, int y0,
                   bool (*progress)(int pct));

/* Copy the cached bitmap / draw the typeset formula into the framebuffer. */
void implicit_blit(uint8_t *fb, int x0, int y0);
void implicit_draw_formula(uint8_t *fb, int x0, int y0, int x1, int y1);

/* Horizontal formula scrolling.  `dx` is the drag delta in logical pixels;
 * `view_w` is the formula area width.  New expressions reset to centre. */
void implicit_formula_drag(int dx, int view_w);
