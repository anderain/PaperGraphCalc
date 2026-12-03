/*
 * history.c — persistent state file (pgc_history.cfg).
 *
 * Format (v1, line based, '#' + space starts a section):
 *
 *   # pgc 1
 *   # calc
 *   expr:result:1                 success
 *   expr:result:0                 runtime error
 *   expr:summary "detail":0       compile error (two-line display)
 *   # graph
 *   y:sin(x)                      cartesian
 *   r:3*(1+cos(t))                polar
 *   y:                            empty slot
 *   # graph3d
 *   cart | param
 *   expr [expr [expr]]            '~' = empty expression
 *   # win
 *   xmin:xmax:xgrid:ymin:...      14 values
 *
 * Unknown sections and malformed lines are ignored.  The parser never
 * allocates memory; history_load()/history_save() use static buffers.
 */

#include "history.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hal.h"

#define HIST_FILE_MAX 4096
#define HIST_LINE_MAX 255

static char s_load_buf[HIST_FILE_MAX];
static char s_save_buf[HIST_FILE_MAX];

/* ── small helpers ──────────────────────────────────────────────────────── */

static void copy_trunc(char *dst, size_t cap, const char *src)
{
    size_t n;

    if (cap == 0) {
        return;
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void trim_trailing(char *s)
{
    size_t n = strlen(s);

    while (n > 0) {
        const char c = s[n - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            break;
        }
        s[--n] = '\0';
    }
}

/* Make a value safe inside one line of the file: no CR/LF, no field
 * separator, and no section marker at the start of a line. */
static void sanitize_field(char *dst, size_t cap, const char *src)
{
    size_t j = 0;

    if (cap == 0) {
        return;
    }
    for (size_t i = 0; src[i] != '\0' && j + 1 < cap; i++) {
        char c = src[i];
        if (c == '\r' || c == '\n' || c == ':') {
            c = ' ';
        }
        if (j == 0 && c == '#') {
            c = ' ';
        }
        dst[j++] = c;
    }
    dst[j] = '\0';
}

/* ── parser ─────────────────────────────────────────────────────────────── */

typedef enum {
    SEC_NONE = 0,
    SEC_CALC,
    SEC_GRAPH,
    SEC_GRAPH3D,
    SEC_IMPLICIT,
    SEC_WIN,
    SEC_IGNORE
} hist_section_t;

/* Split "summary \"detail\"" into a two-line compile error.  The detail
 * is the trailing quoted token produced by errfmt_compile(). */
static void split_calc_detail(char *result, char *detail, size_t detail_cap)
{
    size_t n = strlen(result);
    char *endq;
    char *startq;
    char *sep;

    detail[0] = '\0';
    if (n < 2 || result[n - 1] != '"') {
        return;
    }

    endq = result + n - 1;
    startq = endq;
    while (startq > result && startq[-1] != '"') {
        startq--;
    }
    if (startq == result || startq[-1] != '"') {
        return;
    }

    /* Skip the space(s) between summary and opening quote. */
    sep = startq - 1;
    while (sep > result && sep[-1] == ' ') {
        sep--;
    }
    if (sep == result) {
        return;
    }

    *sep = '\0';
    copy_trunc(detail, detail_cap, startq - 1);
}

static void parse_calc_line(char *line, history_data_t *out)
{
    char *first = strchr(line, ':');
    char *last;
    char *expr;
    char *result;
    char *flag;
    bool ok;
    char detail[HIST_DETAIL_MAX];
    hist_calc_t *slot;

    if (first == NULL) {
        return;
    }
    last = strrchr(line, ':');
    if (last == NULL || last == first) {
        return;
    }

    *first = '\0';
    *last = '\0';
    expr = line;
    result = first + 1;
    flag = last + 1;

    trim_trailing(flag);
    if ((flag[0] != '0' && flag[0] != '1') || flag[1] != '\0') {
        return;
    }
    if (expr[0] == '\0') {
        return;
    }
    ok = (flag[0] == '1');

    trim_trailing(result);
    detail[0] = '\0';
    if (!ok) {
        split_calc_detail(result, detail, sizeof(detail));
    }

    /* Keep only the newest HIST_CALC_SLOTS entries. */
    if (out->calc_count < HIST_CALC_SLOTS) {
        slot = &out->calc[out->calc_count++];
    } else {
        memmove(&out->calc[0], &out->calc[1],
                sizeof(out->calc[0]) * (HIST_CALC_SLOTS - 1));
        slot = &out->calc[HIST_CALC_SLOTS - 1];
    }

    copy_trunc(slot->expr, sizeof(slot->expr), expr);
    copy_trunc(slot->result, sizeof(slot->result), result);
    copy_trunc(slot->detail, sizeof(slot->detail), detail);
    slot->ok = ok;
}

static void parse_graph_line(char *line, history_data_t *out, int *fill)
{
    int mode = 0;
    char *expr = line;

    if (*fill >= HIST_GRAPH_SLOTS) {
        return;
    }
    if (line[0] == 'y' && line[1] == ':') {
        expr = line + 2;
    } else if (line[0] == 'r' && line[1] == ':') {
        mode = 1;
        expr = line + 2;
    }

    out->graph_mode[*fill] = mode;
    copy_trunc(out->graph_expr[*fill], sizeof(out->graph_expr[0]), expr);
    (*fill)++;
}

static void parse_graph3d_line(char *line, history_data_t *out, int *mode,
                               int *fill)
{
    int limit;

    if (*mode == -2) {
        return;   /* invalid section: ignore the rest */
    }
    if (*mode < 0) {
        if (strcmp(line, "cart") == 0) {
            *mode = 0;
            out->graph3d_mode = 0;
            out->has_graph3d = true;
        } else if (strcmp(line, "param") == 0) {
            *mode = 1;
            out->graph3d_mode = 1;
            out->has_graph3d = true;
        } else {
            /* Invalid mode: ignore the rest of this section. */
            out->has_graph3d = false;
            *mode = -2;
        }
        return;
    }

    limit = (*mode == 0) ? 1 : 3;
    if (*fill >= limit) {
        return;
    }

    if (strcmp(line, "~") == 0) {
        line[0] = '\0';
    }
    copy_trunc(out->graph3d_expr[*fill], sizeof(out->graph3d_expr[0]), line);
    (*fill)++;
}

static void parse_win_line(char *line, history_data_t *out)
{
    char *p = line;
    int i = 0;

    while (i < HIST_WIN_ROWS) {
        char *e = strchr(p, ':');
        if (e != NULL) {
            *e = '\0';
        }
        trim_trailing(p);

        if (p[0] != '\0') {
            char *end = NULL;
            const float v = strtof(p, &end);
            if (end != p && end != NULL && *end == '\0' &&
                isfinite((double)v)) {
                out->win[i] = v;
                out->win_set[i] = true;
            }
        }

        i++;
        if (e == NULL) {
            break;
        }
        p = e + 1;
    }
}

bool history_parse(const char *text, size_t len, history_data_t *out)
{
    hist_section_t sec = SEC_NONE;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (text == NULL || len == 0) {
        return false;
    }

    /* Tolerate a UTF-8 BOM from desktop editors. */
    if (len >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
        len -= 3;
    }

    int graph_fill = 0;
    int g3_mode = -1;
    int g3_fill = 0;
    size_t pos = 0;

    while (pos < len) {
        size_t start = pos;
        size_t n;
        char line[HIST_LINE_MAX + 1];
        char *p;

        while (pos < len && text[pos] != '\n') {
            pos++;
        }
        n = pos - start;
        if (n > 0 && text[start + n - 1] == '\r') {
            n--;
        }
        if (pos < len) {
            pos++;   /* skip '\n' */
        }

        if (n > HIST_LINE_MAX) {
            continue;   /* overlong line: ignore */
        }
        memcpy(line, text + start, n);
        line[n] = '\0';

        /* Section header? */
        if (n >= 2 && line[0] == '#' && line[1] == ' ') {
            char *name = line + 2;
            trim_trailing(name);

            if (strncmp(name, "pgc", 3) == 0 &&
                (name[3] == '\0' || name[3] == ' ')) {
                const int ver = atoi(name + 3);
                if (ver != HIST_VER) {
                    return false;
                }
                sec = SEC_IGNORE;
                continue;
            }

            if (strcmp(name, "calc") == 0) {
                sec = SEC_CALC;
                out->has_calc = true;
                out->calc_count = 0;
            } else if (strcmp(name, "graph") == 0) {
                sec = SEC_GRAPH;
                graph_fill = 0;
                out->has_graph = true;
                for (int i = 0; i < HIST_GRAPH_SLOTS; i++) {
                    out->graph_mode[i] = 0;
                    out->graph_expr[i][0] = '\0';
                }
            } else if (strcmp(name, "graph3d") == 0) {
                sec = SEC_GRAPH3D;
                g3_mode = -1;
                g3_fill = 0;
                out->has_graph3d = false;
                out->graph3d_mode = 0;
                for (int i = 0; i < 3; i++) {
                    out->graph3d_expr[i][0] = '\0';
                }
            } else if (strcmp(name, "implicit") == 0) {
                sec = SEC_IMPLICIT;
                out->has_implicit = true;
                out->implicit_expr[0] = '\0';
            } else if (strcmp(name, "win") == 0) {
                sec = SEC_WIN;
                out->has_win = true;
                for (int i = 0; i < HIST_WIN_ROWS; i++) {
                    out->win[i] = 0.0f;
                    out->win_set[i] = false;
                }
            } else {
                sec = SEC_IGNORE;
            }
            continue;
        }

        /* Data line.  Blank lines are ignored everywhere; graph slots use
         * "y:"/"r:" and graph3d uses "~" for an empty expression. */
        p = line;
        trim_trailing(p);
        if (p[0] == '\0') {
            continue;
        }
        if (p[0] == '#') {
            continue;   /* comment-like line */
        }

        switch (sec) {
        case SEC_CALC:
            parse_calc_line(p, out);
            break;
        case SEC_GRAPH:
            parse_graph_line(p, out, &graph_fill);
            break;
        case SEC_GRAPH3D:
            parse_graph3d_line(p, out, &g3_mode, &g3_fill);
            break;
        case SEC_IMPLICIT:
            if (strcmp(p, "~") == 0) {
                out->implicit_expr[0] = '\0';
            } else {
                copy_trunc(out->implicit_expr, sizeof(out->implicit_expr), p);
            }
            break;
        case SEC_WIN:
            parse_win_line(p, out);
            break;
        case SEC_IGNORE:
        case SEC_NONE:
        default:
            break;
        }
    }

    return out->has_calc || out->has_graph || out->has_graph3d ||
           out->has_implicit || out->has_win;
}

/* ── serializer ─────────────────────────────────────────────────────────── */

typedef struct {
    char  *buf;
    size_t cap;
    size_t pos;
    bool   overflow;
} hist_writer_t;

static void wr(hist_writer_t *w, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (w->overflow || w->pos >= w->cap) {
        w->overflow = true;
        return;
    }

    va_start(ap, fmt);
    n = vsnprintf(w->buf + w->pos, w->cap - w->pos, fmt, ap);
    va_end(ap);

    if (n < 0 || (size_t)n >= w->cap - w->pos) {
        w->overflow = true;
        return;
    }
    w->pos += (size_t)n;
}

static void wr_expr(hist_writer_t *w, const char *expr)
{
    char clean[HIST_EXPR_MAX];

    sanitize_field(clean, sizeof(clean), expr);
    wr(w, "%s\n", clean);
}

static bool win_is_int(int i)
{
    return i == 2 || i == 5 || i == 10 || i == 13;
}

size_t history_serialize(const history_data_t *in, char *buf, size_t cap)
{
    hist_writer_t w;

    if (in == NULL || buf == NULL || cap == 0) {
        return 0;
    }
    w = (hist_writer_t){ buf, cap, 0, false };

    wr(&w, "# pgc %d\n", HIST_VER);

    wr(&w, "# calc\n");
    for (int i = 0; i < in->calc_count && i < HIST_CALC_SLOTS; i++) {
        const hist_calc_t *c = &in->calc[i];
        char expr[HIST_EXPR_MAX];
        char result[HIST_RESULT_MAX];
        char detail[HIST_DETAIL_MAX];

        sanitize_field(expr, sizeof(expr), c->expr);
        sanitize_field(result, sizeof(result), c->result);
        if (c->ok) {
            wr(&w, "%s:%s:1\n", expr, result);
        } else {
            sanitize_field(detail, sizeof(detail), c->detail);
            if (detail[0] != '\0') {
                wr(&w, "%s:%s %s:0\n", expr, result, detail);
            } else {
                wr(&w, "%s:%s:0\n", expr, result);
            }
        }
    }

    wr(&w, "# graph\n");
    for (int i = 0; i < HIST_GRAPH_SLOTS; i++) {
        char expr[HIST_EXPR_MAX];
        sanitize_field(expr, sizeof(expr), in->graph_expr[i]);
        wr(&w, "%s:%s\n", in->graph_mode[i] == 1 ? "r" : "y", expr);
    }

    wr(&w, "# graph3d\n");
    wr(&w, "%s\n", in->graph3d_mode == 1 ? "param" : "cart");
    {
        const int count = (in->graph3d_mode == 1) ? 3 : 1;
        for (int i = 0; i < count; i++) {
            if (in->graph3d_expr[i][0] == '\0') {
                wr(&w, "~\n");
            } else {
                wr_expr(&w, in->graph3d_expr[i]);
            }
        }
    }

    wr(&w, "# implicit\n");
    if (in->implicit_expr[0] == '\0') {
        wr(&w, "~\n");
    } else {
        wr_expr(&w, in->implicit_expr);
    }

    wr(&w, "# win\n");
    for (int i = 0; i < HIST_WIN_ROWS; i++) {
        float v = in->win[i];
        if (!isfinite((double)v)) {
            v = 0.0f;
        }
        if (win_is_int(i)) {
            wr(&w, "%d", (int)lroundf(v));
        } else {
            wr(&w, "%.7g", (double)v);
        }
        wr(&w, "%s", (i + 1 < HIST_WIN_ROWS) ? ":" : "\n");
    }

    if (w.overflow) {
        return 0;
    }
    buf[w.pos] = '\0';
    return w.pos;
}

/* ── HAL-backed load / save ─────────────────────────────────────────────── */

bool history_load(history_data_t *out)
{
    size_t len = 0;

    if (hal_storage_read(HIST_FILE_NAME, s_load_buf, sizeof(s_load_buf),
                         &len) != HAL_STORAGE_OK ||
        len >= sizeof(s_load_buf)) {
        return false;
    }
    s_load_buf[len] = '\0';
    return history_parse(s_load_buf, len, out);
}

bool history_save(const history_data_t *in)
{
    const size_t len = history_serialize(in, s_save_buf, sizeof(s_save_buf));

    if (len == 0) {
        return false;
    }
    return hal_storage_write(HIST_FILE_NAME, s_save_buf, len) ==
           HAL_STORAGE_OK;
}

hal_storage_result_t history_delete(void)
{
    return hal_storage_remove(HIST_FILE_NAME);
}
