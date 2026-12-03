#pragma once

#include <stdint.h>
#include <stdbool.h>

/*
 * Calculator history for the Main screen: an 8-slot circular array of
 * (expression, result) pairs.  Expressions are typeset with renderer-z
 * (the same engine as the 3D formula area); results are produced with the
 * Plotter-Z formula core (same expression language, pi available).
 */

#define CALC_SLOTS      8
#define CALC_EXPR_MAX   160
#define CALC_RESULT_MAX 29   /* 28 chars visible (168 px) */
#define CALC_DETAIL_MAX 29

/* Evaluate `expr` and append it to the history (overwrites the oldest
 * slot when full).  Blank / whitespace-only input is ignored. */
void calc_push(const char *expr);

/* Drop all history entries (frees the typeset trees). */
void calc_clear(void);

/* Persistent-history access.  `index` is 0 = oldest, count-1 = newest. */
int  calc_count(void);
bool calc_get(int index, char *expr, int exprsz, char *result, int resultsz,
              char *detail, int detailsz, bool *ok);

/* Restore one entry without evaluating it (used by the history loader).
 * Appends it exactly like calc_push(), including the 8-slot wraparound. */
void calc_restore(const char *expr, const char *result, const char *detail,
                  bool ok);

/* Draw the history area (logical y 20..274).  Slots are rendered from the
 * newest one upwards; when the area is full the older slots are dropped.
 * Must be called before calc_hit() in the same frame. */
void calc_draw(uint8_t *fb);

/* Hit test against the expression rows of the drawn slots.  On a hit the
 * slot's expression is copied to `out` (NUL-terminated) and true is
 * returned. */
bool calc_hit(int x, int y, char *out, int outsize);
