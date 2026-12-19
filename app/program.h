/*
 * Program editor / file / runner state for the Interpreter-Z backend.
 * All I/O goes through the portable HAL storage API; drawing and touch
 * handling stay in app_main.c.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal.h"

#define PROGRAM_SRC_MAX   8192
#define PROGRAM_NAME_MAX  64
#define PROGRAM_FILE_MAX  32
#define PROGRAM_MSG_MAX   200
#define PROGRAM_ROWS      11
#define PROGRAM_COLS      26

typedef enum {
    PROGRAM_RUN_IDLE = 0,
    PROGRAM_RUN_RUNNING,
    PROGRAM_RUN_DONE,
    PROGRAM_RUN_ERROR,
    PROGRAM_RUN_STOPPED,
} program_run_state_t;

void program_init(void);

/* ── Editor ──────────────────────────────────────────────────────────── */
const char *program_source(void);
int  program_length(void);
int  program_cursor(void);
int  program_scroll_line(void);
int  program_scroll_col(void);
bool program_modified(void);
bool program_overlay_visible(void);
const char *program_file_name(void);

bool program_insert_text(const char *text);
bool program_newline(void);
void program_backspace(void);
void program_move_left(void);
void program_move_right(void);
void program_move_up(void);
void program_move_down(void);
void program_tap_editor(int row, int col);   /* visible row/col */

void        program_clear_message(void);
void        program_set_message(const char *msg, bool error);
const char *program_message(void);
bool        program_message_error(void);

/* ── Files (basenames under the storage root) ────────────────────────── */
bool program_open_file(const char *name);
bool program_save_file(const char *name);
hal_storage_result_t program_delete_file(const char *name);
bool program_file_exists(const char *name);
hal_storage_result_t program_list_files(char names[][HAL_STORAGE_NAME_MAX],
                                        int max, int *out_count);

/* ── Run / overlay ───────────────────────────────────────────────────── */
bool program_prepare_run(void);
void program_run_execute(void);
void program_overlay_close(void);
void program_run_abort(void);
program_run_state_t program_run_state(void);
