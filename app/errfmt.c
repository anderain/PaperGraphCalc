#include "errfmt.h"

#include <stdio.h>
#include <string.h>

void errfmt_compile(EzError code, const char *detail,
                    char *l1, int n1, char *l2, int n2)
{
    if (l1 != NULL && n1 > 0) {
        l1[0] = '\0';
    }
    if (l2 != NULL && n2 > 0) {
        l2[0] = '\0';
    }
    if (l1 == NULL || n1 <= 0) {
        return;
    }

    const char *summary = NULL;
    switch (code) {
    case EZERR_VARIABLE_UNDEFINED:
        summary = "Undefined variable";
        break;
    case EZERR_FUNCTION_UNDEFINED:
        summary = "Undefined function";
        break;
    case EZERR_FUNCTION_PARAM_MISMATCH:
        summary = "Function parameter mismatch";
        break;
    case EZERR_NONE:
    default:
        return;
    }

    snprintf(l1, (size_t)n1, "%s", summary);
    if (l2 != NULL && n2 > 0 && detail != NULL && detail[0] != '\0') {
        snprintf(l2, (size_t)n2, "\"%s\"", detail);
    }
}

void errfmt_runtime(EzRtError code, char *l1, int n1, char *l2, int n2)
{
    if (l1 != NULL && n1 > 0) {
        l1[0] = '\0';
    }
    if (l2 != NULL && n2 > 0) {
        l2[0] = '\0';
    }
    if (l1 == NULL || n1 <= 0) {
        return;
    }

    const char *msg = NULL;
    switch (code) {
    case EZRT_ERR_DIVISION_BY_ZERO:
        msg = "Division by zero";
        break;
    case EZRT_ERR_DOMAIN_ERROR:
        msg = "Domain error";
        break;
    case EZRT_ERR_NUMERIC_OVERFLOW:
        msg = "Numeric overflow";
        break;
    case EZRT_ERR_INTEGRATION_TIMEOUT:
        msg = "Integration timeout";
        break;
    case EZRT_ERR_SERIES_TIMEOUT:
        msg = "Series timeout";
        break;
    case EZRT_ERR_NONE:
    default:
        return;
    }
    snprintf(l1, (size_t)n1, "%s", msg);
}

void errfmt_compile_line(EzError code, const char *detail,
                         char *out, int outsize)
{
    char l1[ERRFMT_LINE_MAX];
    char l2[ERRFMT_LINE_MAX];

    if (out == NULL || outsize <= 0) {
        return;
    }
    errfmt_compile(code, detail, l1, sizeof(l1), l2, sizeof(l2));
    if (l1[0] == '\0') {
        out[0] = '\0';
    } else if (l2[0] == '\0') {
        snprintf(out, (size_t)outsize, "%s", l1);
    } else {
        snprintf(out, (size_t)outsize, "%s %s", l1, l2);
    }
}
