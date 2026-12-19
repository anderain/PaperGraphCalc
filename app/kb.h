#pragma once

#include <stdint.h>
#include <stdbool.h>

/*
 * On-screen keyboard (bottom half of the 180x320 screen).
 *
 * Layout: two fixed key rows, a TAB row (direct page selection), then
 * the switchable key page (page 0: math/numeric, page 1: functions,
 * page 2: letters).
 *
 *   y 137  [SPC] [ARROW ] [ESC]
 *   y 159  [BS ] [  cross] [ENT]
 *   y 181  [NUM] [FN1] [FN2] [ALPHA]
 *   y 204  page rows (5x5 / 4x3 / 4x3 / 6x5 depending on page)
 *
 * FN2 shows int/dif/sum/prd only in the KB_CTX_CALC context.
 */

/* Event types returned by kb_hit_test(). */
#define KB_EV_NONE       0
#define KB_EV_TEXT       1   /* insert ev.text at the cursor            */
#define KB_EV_BACKSPACE  2
#define KB_EV_ENTER      3   /* confirm                                 */
#define KB_EV_CANCEL     4   /* cancel / back                           */
#define KB_EV_PAGE       5   /* select keyboard page ev.page            */
#define KB_EV_CONT       6   /* internal: continuation cell of a wide key */
#define KB_EV_UP         7
#define KB_EV_DOWN       8
#define KB_EV_LEFT       9
#define KB_EV_RIGHT     10

typedef struct {
    int         type;      /* KB_EV_* */
    const char *text;      /* KB_EV_TEXT payload (static string) */
    int         page;      /* KB_EV_PAGE payload (0-based) */
} kb_event_t;

/* Key identity, for pressed-state feedback rendering. */
#define KB_ID_NONE       (-1)

#define KB_PAGES         5

/* Keyboard context: the calculus shortcuts (int/dif/sum/prd) are only
 * exposed in the Main calculator dialog; PROGRAM provides the Interpreter-Z
 * editing pages (ABC / 123 / KW / FN / SYM). */
typedef enum {
    KB_CTX_GENERAL = 0,
    KB_CTX_CALC,
    KB_CTX_PROGRAM
} kb_context_t;

void kb_set_context(kb_context_t ctx);

/* Reset to page 0. */
void kb_reset(void);

/* Select a keyboard page directly (0-based, clamped). */
void kb_set_page(int page);

/* Draw the whole keyboard area.  pressed_id inverts that key (or -1). */
void kb_draw(uint8_t *fb, int pressed_id);

/* Hit-test a logical touch point.  Returns the event and (optionally)
 * the pressed key id. */
kb_event_t kb_hit_test(int x, int y, int *pressed_id);
