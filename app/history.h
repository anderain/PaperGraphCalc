#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal.h"

/*
 * Persistent application state (calculator history, 2D/3D expressions,
 * window ranges) stored as a small line-based text file on the SD card.
 *
 * The parser and serializer are platform independent; only history_load()
 * and history_save() touch the HAL storage layer.
 */

#define HIST_FILE_NAME   "pgc_history.cfg"
#define HIST_VER         1

#define HIST_CALC_SLOTS  8
#define HIST_EXPR_MAX    160
#define HIST_RESULT_MAX  29
#define HIST_DETAIL_MAX  29

#define HIST_GRAPH_SLOTS 4

#define HIST_WIN_ROWS    14

typedef struct {
    char expr[HIST_EXPR_MAX];
    char result[HIST_RESULT_MAX];
    char detail[HIST_DETAIL_MAX];   /* quoted compile-error offender */
    bool ok;
} hist_calc_t;

typedef struct {
    /* Calculator: oldest -> newest, at most HIST_CALC_SLOTS entries. */
    bool        has_calc;
    int         calc_count;
    hist_calc_t calc[HIST_CALC_SLOTS];

    /* 2D graph slots: mode 0 = cartesian (y=), 1 = polar (r=). */
    bool has_graph;
    int  graph_mode[HIST_GRAPH_SLOTS];
    char graph_expr[HIST_GRAPH_SLOTS][HIST_EXPR_MAX];

    /* 3D graph: mode 0 = cartesian, 1 = parametric (x/y/z). */
    bool has_graph3d;
    int  graph3d_mode;
    char graph3d_expr[3][HIST_EXPR_MAX];

    /* Implicit equation/inequality. */
    bool has_implicit;
    char implicit_expr[HIST_EXPR_MAX];

    /* Window editor: 14 values in the on-screen row order. */
    bool  has_win;
    float win[HIST_WIN_ROWS];
    bool  win_set[HIST_WIN_ROWS];
} history_data_t;

/* Parse a file image.  Returns true when at least one known section was
 * found; `out` is cleared first. */
bool history_parse(const char *text, size_t len, history_data_t *out);

/* Serialize the complete state into `buf` (NUL terminated).  Returns the
 * byte length, or 0 when the buffer is too small. */
size_t history_serialize(const history_data_t *in, char *buf, size_t cap);

/* Read/write HIST_FILE_NAME through the HAL.  Returns false when the
 * storage is missing, the file is absent/corrupt, or the write fails. */
bool history_load(history_data_t *out);
bool history_save(const history_data_t *in);

/* Remove the persisted history file from the storage medium. */
hal_storage_result_t history_delete(void);
