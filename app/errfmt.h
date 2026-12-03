#pragma once

/*
 * Expression error formatting, following the upstream Plotter-Z
 * frontends (fx-9860: two lines with a quoted offender; pz-sdl: one line).
 *
 *   compile errors  -> summary + quoted identifier
 *                      ("Undefined variable" / "\"x\"")
 *   runtime errors  -> single summary line
 *                      ("Division by zero", "Domain error", ...)
 */

#include "plotter/evaluator-z/ez.h"

#define ERRFMT_LINE_MAX 32

/* Two-line form: l1 is always set (empty when code == EZERR_NONE);
 * l2 carries the quoted detail or is empty. */
void errfmt_compile(EzError code, const char *detail,
                    char *l1, int n1, char *l2, int n2);

/* Runtime error summary; l1 empty when code == EZRT_ERR_NONE. */
void errfmt_runtime(EzRtError code, char *l1, int n1, char *l2, int n2);

/* One-line convenience for single-line UIs:
 * "Undefined variable \"x\""  /  "" when no error. */
void errfmt_compile_line(EzError code, const char *detail,
                         char *out, int outsize);
