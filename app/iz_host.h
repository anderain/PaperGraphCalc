/*
 * Interpreter-Z (iz) host bridge for PaperGraphCalc.
 *
 * Wraps compile / VM execution and mirrors the 160x160 VM canvas into a
 * packed 1bpp snapshot for the Program Runner overlay.  The VM host hook
 * (local extension in app/plotter/interpreter-z) is used to poll the Stop
 * button and to refresh the overlay while a program is running.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IZ_RUN_OK = 0,
    IZ_RUN_STOPPED,       /* host abort while running (Stop / quit) */
    IZ_RUN_ERROR,         /* runtime error; see err buffer */
    IZ_RUN_OUT_OF_MEMORY,
} iz_run_result_t;

typedef struct IzHostProgram IzHostProgram;

/* UI hooks for a running VM.  Return true from stop to abort the run; the
 * present hook is called (throttled, only after the canvas changes) while
 * the VM is executing. */
typedef bool (*iz_host_stop_proc)(void *user);
typedef void (*iz_host_present_proc)(void *user);
void iz_host_set_ui(iz_host_stop_proc stop, iz_host_present_proc present,
                    void *user);

/* Compile iz source.  On success *prog is owned by the caller and must be
 * released with iz_host_program_free(). */
bool iz_host_compile(const char *source, IzHostProgram **prog,
                     char *err, size_t err_cap);
void iz_host_program_free(IzHostProgram *prog);

/* Execute a compiled program.  The VM canvas is mirrored into the snapshot;
 * the Stop hook aborts with IZ_RUN_STOPPED. */
iz_run_result_t iz_host_run(const IzHostProgram *prog, char *err, size_t err_cap);

/* 160x160 1bpp canvas snapshot: MSB-first, bit set = ink, pitch 20. */
void           iz_host_canvas_init(void);
const uint8_t *iz_host_canvas_bits(void);
int            iz_host_canvas_width(void);
int            iz_host_canvas_height(void);
int            iz_host_canvas_pitch(void);
