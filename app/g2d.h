#pragma once

#include <stdint.h>
#include <stdbool.h>

/*
 * 2D function grapher: 4 slots (cartesian y=f(x) or polar r=f(t)),
 * a portal screen with per-slot editing, and a viewer with pan / zoom,
 * axes and grid.  Slot contents persist; the viewer's pan/zoom state does
 * not (it is re-derived from the Window Editor ranges on entry).
 */

#define G2D_SLOTS 4

/* Slot coordinate systems (also used by the history file). */
#define G2D_MODE_CART  0
#define G2D_MODE_POLAR 1

/* Load the default slots (sin(x), cos(x), cardioid, empty).  Idempotent. */
void g2d_init(void);

/* ── Portal ─────────────────────────────────────────────────────────────── */

/* Draw the 4 slot rows (logical y 20..245) into the framebuffer. */
void g2d_draw_portal(uint8_t *fb);

/* Hit tests.  The tag zone (left) toggles the slot's coordinate system,
 * the expression zone opens the editor. */
bool g2d_hit_tag(int x, int y, int *slot);
bool g2d_hit_expr(int x, int y, int *slot);

void g2d_toggle_mode(int slot);
int  g2d_get_mode(int slot);
bool g2d_get_expr(int slot, char *out, int outsize);
void g2d_set_expr(int slot, const char *expr);   /* empty clears the slot */
void g2d_set_slot(int slot, int mode, const char *expr);

/* True when at least one slot has a compiled curve. */
bool g2d_any_curve(void);

/* Last compile error text ("" when none). */
const char *g2d_error(void);

/* ── Viewer ─────────────────────────────────────────────────────────────── */

/* Snapshot the Window Editor X/Y ranges as the initial view. */
void g2d_view_begin(void);
void g2d_view_pan(int dx, int dy);     /* drag delta in logical pixels */
void g2d_view_zoom(int steps);         /* +1 = zoom in one step (x1.25) */
void g2d_view_reset(void);

/* Draw the graph area (logical y 16..247): grid, axes and curves. */
void g2d_draw_viewer(uint8_t *fb, bool axes, bool grid);
