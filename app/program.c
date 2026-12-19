#include "program.h"

#include <stdio.h>
#include <string.h>

#include "iz_host.h"

static char s_src[PROGRAM_SRC_MAX];
static int  s_len;
static int  s_cursor;
static int  s_scroll_line;
static int  s_scroll_col;
static char s_file[PROGRAM_NAME_MAX];
static bool s_modified;
static bool s_overlay_visible;

static char s_msg[PROGRAM_MSG_MAX];
static bool s_msg_error;

static IzHostProgram *s_run_prog;
static program_run_state_t s_run_state;

/* ── Small text helpers ──────────────────────────────────────────────── */

static int line_end(int pos)
{
    while (pos < s_len && s_src[pos] != '\n') {
        pos++;
    }
    return pos;
}

static int line_start(int line)
{
    int pos = 0;
    while (line > 0 && pos < s_len) {
        if (s_src[pos] == '\n') {
            line--;
        }
        pos++;
    }
    return pos;
}

static int line_count(void)
{
    int n = 1;
    for (int i = 0; i < s_len; i++) {
        if (s_src[i] == '\n') {
            n++;
        }
    }
    return n;
}

static int cursor_line(void)
{
    int line = 0;
    for (int i = 0; i < s_cursor; i++) {
        if (s_src[i] == '\n') {
            line++;
        }
    }
    return line;
}

static int cursor_col(void)
{
    return s_cursor - line_start(cursor_line());
}

static void ensure_visible(void)
{
    const int line = cursor_line();
    const int col = cursor_col();

    if (line < s_scroll_line) {
        s_scroll_line = line;
    }
    if (line >= s_scroll_line + PROGRAM_ROWS) {
        s_scroll_line = line - PROGRAM_ROWS + 1;
    }
    if (col < s_scroll_col) {
        s_scroll_col = col;
    }
    if (col >= s_scroll_col + PROGRAM_COLS) {
        s_scroll_col = col - PROGRAM_COLS + 1;
    }
}

static bool has_iz_ext(const char *name)
{
    const size_t n = strlen(name);

    if (n < 3) {
        return false;
    }
    const char *p = name + n - 3;
    return p[0] == '.' &&
           (p[1] == 'i' || p[1] == 'I') &&
           (p[2] == 'z' || p[2] == 'Z');
}

static bool name_eq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}

/* Normalize in place: CRLF/CR -> LF, tab -> space, non-ASCII/control -> space. */
static void normalize_source(int n)
{
    int j = 0;
    for (int i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s_src[i];
        if (c == '\r') {
            s_src[j++] = '\n';
            if (i + 1 < n && s_src[i + 1] == '\n') {
                i++;
            }
        } else if (c == '\t') {
            s_src[j++] = ' ';
        } else if ((c < 0x20 && c != '\n') || c > 0x7E) {
            s_src[j++] = ' ';
        } else {
            s_src[j++] = (char)c;
        }
    }
    s_src[j] = '\0';
    s_len = j;
}

/* ── Init / editor state ─────────────────────────────────────────────── */

void program_init(void)
{
    static const char demo[] =
        "# PaperGraphCalc demo\n"
        "clr\n"
        "dim i = 0\n"
        "for i = 0 to 159\n"
        "  point i, 80 + 50 * sin(i / 12), 1\n"
        "next i\n";

    snprintf(s_src, sizeof(s_src), "%s", demo);
    s_len = (int)strlen(s_src);
    s_cursor = 0;
    s_scroll_line = 0;
    s_scroll_col = 0;
    s_file[0] = '\0';
    s_modified = false;
    s_overlay_visible = false;
    s_msg[0] = '\0';
    s_msg_error = false;
    s_run_prog = NULL;
    s_run_state = PROGRAM_RUN_IDLE;
    iz_host_canvas_init();
}

const char *program_source(void)      { return s_src; }
int         program_length(void)      { return s_len; }
int         program_cursor(void)      { return s_cursor; }
int         program_scroll_line(void) { return s_scroll_line; }
int         program_scroll_col(void)  { return s_scroll_col; }
bool        program_modified(void)    { return s_modified; }
bool        program_overlay_visible(void) { return s_overlay_visible; }
const char *program_file_name(void)   { return s_file; }

void program_clear_message(void)
{
    s_msg[0] = '\0';
    s_msg_error = false;
}

void program_set_message(const char *msg, bool error)
{
    snprintf(s_msg, sizeof(s_msg), "%s", (msg != NULL) ? msg : "");
    s_msg_error = error;
}

const char *program_message(void) { return s_msg; }
bool program_message_error(void)  { return s_msg_error; }

bool program_insert_text(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return true;
    }
    const size_t tl = strlen(text);
    if (s_len + (int)tl >= PROGRAM_SRC_MAX) {
        program_set_message("Buffer full", true);
        return false;
    }
    memmove(&s_src[s_cursor + (int)tl], &s_src[s_cursor],
            (size_t)(s_len - s_cursor + 1));
    memcpy(&s_src[s_cursor], text, tl);
    s_len += (int)tl;
    s_cursor += (int)tl;
    s_modified = true;
    program_clear_message();
    ensure_visible();
    return true;
}

bool program_newline(void)
{
    return program_insert_text("\n");
}

void program_backspace(void)
{
    if (s_cursor <= 0) {
        return;
    }
    memmove(&s_src[s_cursor - 1], &s_src[s_cursor],
            (size_t)(s_len - s_cursor + 1));
    s_cursor--;
    s_len--;
    s_modified = true;
    program_clear_message();
    ensure_visible();
}

void program_move_left(void)
{
    if (s_cursor > 0) {
        s_cursor--;
        ensure_visible();
    }
}

void program_move_right(void)
{
    if (s_cursor < s_len) {
        s_cursor++;
        ensure_visible();
    }
}

static void move_vertical(int dir)
{
    const int line = cursor_line();
    const int col = cursor_col();
    int target = line + dir;

    if (target < 0) {
        target = 0;
    }
    const int start = line_start(target);
    const int end = line_end(start);
    const int width = end - start;
    s_cursor = start + (col < width ? col : width);
    ensure_visible();
}

void program_move_up(void)
{
    move_vertical(-1);
}

void program_move_down(void)
{
    move_vertical(1);
}

void program_tap_editor(int row, int col)
{
    if (row < 0 || row >= PROGRAM_ROWS) {
        return;
    }
    const int line = s_scroll_line + row;
    if (line >= line_count()) {
        return;
    }
    const int start = line_start(line);
    const int end = line_end(start);
    int c = s_scroll_col + col;
    if (c < 0) {
        c = 0;
    }
    if (c > end - start) {
        c = end - start;
    }
    s_cursor = start + c;
    ensure_visible();
}

/* ── Files ───────────────────────────────────────────────────────────── */

static void set_storage_error(hal_storage_result_t res, const char *io_msg)
{
    if (res == HAL_STORAGE_NO_MEDIA) {
        program_set_message("No SD card", true);
    } else if (res == HAL_STORAGE_TOO_LARGE) {
        program_set_message("File too large", true);
    } else if (res == HAL_STORAGE_NOT_FOUND) {
        program_set_message("File not found", true);
    } else {
        program_set_message(io_msg, true);
    }
}

bool program_open_file(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    if (strlen(name) >= sizeof(s_file)) {
        program_set_message("File name too long", true);
        return false;
    }

    size_t n = 0;
    const hal_storage_result_t res =
        hal_storage_read(name, s_src, sizeof(s_src), &n);
    if (res != HAL_STORAGE_OK) {
        set_storage_error(res, "Open failed");
        return false;
    }
    if (n >= sizeof(s_src)) {
        program_set_message("File too large", true);
        return false;
    }
    normalize_source((int)n);
    s_cursor = 0;
    s_scroll_line = 0;
    s_scroll_col = 0;
    s_modified = false;
    s_overlay_visible = false;
    s_run_state = PROGRAM_RUN_IDLE;
    snprintf(s_file, sizeof(s_file), "%s", name);
    iz_host_canvas_init();

    char msg[PROGRAM_MSG_MAX];
    snprintf(msg, sizeof(msg), "Opened %s", name);
    program_set_message(msg, false);
    return true;
}

bool program_save_file(const char *name)
{
    char base[PROGRAM_NAME_MAX];
    if (name == NULL) {
        return false;
    }

    /* Keep only the basename, then enforce the .iz suffix. */
    const char *slash = strrchr(name, '/');
    const char *bslash = strrchr(name, '\\');
    if (bslash != NULL && (slash == NULL || bslash > slash)) {
        slash = bslash;
    }
    const char *leaf = (slash != NULL) ? slash + 1 : name;
    if (leaf[0] == '\0' || strcmp(leaf, ".") == 0 ||
        strcmp(leaf, "..") == 0) {
        program_set_message("Invalid file name", true);
        return false;
    }
    if (strlen(leaf) >= sizeof(base)) {
        program_set_message("File name too long", true);
        return false;
    }
    snprintf(base, sizeof(base), "%s", leaf);
    if (!has_iz_ext(base)) {
        const size_t n = strlen(base);
        if (n + 4 > sizeof(base)) {
            program_set_message("File name too long", true);
            return false;
        }
        memcpy(base + n, ".iz", 4);
    }

    const hal_storage_result_t res =
        hal_storage_write(base, s_src, (size_t)s_len);
    if (res != HAL_STORAGE_OK) {
        set_storage_error(res, "SD write failed");
        return false;
    }

    snprintf(s_file, sizeof(s_file), "%s", base);
    s_modified = false;

    char msg[PROGRAM_MSG_MAX];
    snprintf(msg, sizeof(msg), "Saved %s", base);
    program_set_message(msg, false);
    return true;
}

hal_storage_result_t program_delete_file(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return HAL_STORAGE_IO_ERROR;
    }
    const hal_storage_result_t res = hal_storage_remove(name);
    if (res == HAL_STORAGE_OK) {
        if (s_file[0] != '\0' && name_eq_ci(s_file, name)) {
            s_file[0] = '\0';
            s_modified = true;
        }
        char msg[PROGRAM_MSG_MAX];
        snprintf(msg, sizeof(msg), "Deleted %s", name);
        program_set_message(msg, false);
    } else {
        set_storage_error(res, "Delete failed");
    }
    return res;
}

bool program_file_exists(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    char c;
    const hal_storage_result_t res = hal_storage_read(name, &c, 1, NULL);
    return res == HAL_STORAGE_OK || res == HAL_STORAGE_TOO_LARGE;
}

static int name_cmp_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
    }
    if (*a != '\0') return 1;
    if (*b != '\0') return -1;
    return 0;
}

hal_storage_result_t program_list_files(char names[][HAL_STORAGE_NAME_MAX],
                                        int max, int *out_count)
{
    if (out_count != NULL) {
        *out_count = 0;
    }
    if (names == NULL || max <= 0) {
        return HAL_STORAGE_IO_ERROR;
    }
    int count = 0;
    const hal_storage_result_t res =
        hal_storage_list(".iz", names, max, &count);
    if (res != HAL_STORAGE_OK) {
        return res;
    }
    for (int i = 1; i < count; i++) {
        char tmp[HAL_STORAGE_NAME_MAX];
        snprintf(tmp, sizeof(tmp), "%s", names[i]);
        int j = i - 1;
        while (j >= 0 && name_cmp_ci(names[j], tmp) > 0) {
            char move[HAL_STORAGE_NAME_MAX];
            snprintf(move, sizeof(move), "%s", names[j]);
            snprintf(names[j + 1], sizeof(names[j + 1]), "%s", move);
            j--;
        }
        snprintf(names[j + 1], sizeof(names[j + 1]), "%s", tmp);
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    return HAL_STORAGE_OK;
}

/* ── Run / overlay ───────────────────────────────────────────────────── */

void program_run_abort(void)
{
    if (s_run_prog != NULL) {
        iz_host_program_free(s_run_prog);
        s_run_prog = NULL;
    }
    s_run_state = PROGRAM_RUN_IDLE;
    s_overlay_visible = false;
}

bool program_prepare_run(void)
{
    program_run_abort();
    if (s_len <= 0) {
        program_set_message("Empty program", true);
        return false;
    }

    IzHostProgram *prog = NULL;
    char err[256];
    if (!iz_host_compile(s_src, &prog, err, sizeof(err))) {
        program_set_message(err[0] != '\0' ? err : "Compile failed", true);
        return false;
    }

    iz_host_canvas_init();
    s_run_prog = prog;
    s_run_state = PROGRAM_RUN_RUNNING;
    s_overlay_visible = true;
    program_set_message("Running...", false);
    return true;
}

void program_run_execute(void)
{
    if (s_run_state != PROGRAM_RUN_RUNNING || s_run_prog == NULL) {
        return;
    }

    char err[256];
    const iz_run_result_t result = iz_host_run(s_run_prog, err, sizeof(err));

    iz_host_program_free(s_run_prog);
    s_run_prog = NULL;

    switch (result) {
    case IZ_RUN_OK:
        s_run_state = PROGRAM_RUN_DONE;
        program_set_message("Done. Tap the canvas to continue.", false);
        break;
    case IZ_RUN_STOPPED:
        s_run_state = PROGRAM_RUN_STOPPED;
        program_set_message("Stopped. Tap canvas to continue.", false);
        break;
    case IZ_RUN_OUT_OF_MEMORY:
        s_run_state = PROGRAM_RUN_ERROR;
        program_set_message("Out of memory", true);
        break;
    default:
        s_run_state = PROGRAM_RUN_ERROR;
        program_set_message(err[0] != '\0' ? err : "Runtime error", true);
        break;
    }
}

void program_overlay_close(void)
{
    s_overlay_visible = false;
    if (s_run_state != PROGRAM_RUN_RUNNING) {
        s_run_state = PROGRAM_RUN_IDLE;
    }
}

program_run_state_t program_run_state(void)
{
    return s_run_state;
}
