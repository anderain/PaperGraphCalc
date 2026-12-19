#include "iz_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hal.h"
#include "plotter/interpreter-z/iz.h"

#define IZ_HOST_CANVAS_W       160
#define IZ_HOST_CANVAS_H       160
#define IZ_HOST_CANVAS_PITCH   20      /* (160 + 7) / 8 */
#define IZ_HOST_PRESENT_MS     100     /* e-ink-friendly slice refresh */
#define IZ_HOST_MAX_CALL_DEPTH 64

struct IzHostProgram {
    IzProgram *prog;
};

/* MSB-first 1bpp snapshot of the VM canvas. */
static uint8_t s_bits[IZ_HOST_CANVAS_H * IZ_HOST_CANVAS_PITCH];
static uint32_t s_last_present;
static iz_host_stop_proc s_stop_proc;
static iz_host_present_proc s_present_proc;
static void *s_ui_user;

typedef struct {
    const IzCanvas *canvas;
} iz_hook_ctx_t;

static void set_err(char *err, size_t err_cap, const char *msg)
{
    if (err != NULL && err_cap > 0) {
        snprintf(err, err_cap, "%s", (msg != NULL) ? msg : "");
    }
}

/* Update the snapshot in place; returns true when any bit changed. */
static bool mirror_canvas(const IzCanvas *canvas)
{
    bool changed = false;
    const int w = (canvas != NULL) ? IzCanvas_GetWidth(canvas) : 0;
    const int h = (canvas != NULL) ? IzCanvas_GetHeight(canvas) : 0;

    for (int y = 0; y < IZ_HOST_CANVAS_H; y++) {
        for (int bx = 0; bx < IZ_HOST_CANVAS_PITCH; bx++) {
            uint8_t bits = 0;
            for (int bit = 0; bit < 8; bit++) {
                const int x = bx * 8 + bit;
                const int on = (canvas != NULL && x < w && y < h &&
                                IzCanvas_GetPixel(canvas, x, y) != 0);
                if (on) {
                    bits |= (uint8_t)(0x80u >> bit);
                }
            }
            const int idx = y * IZ_HOST_CANVAS_PITCH + bx;
            if (s_bits[idx] != bits) {
                s_bits[idx] = bits;
                changed = true;
            }
        }
    }
    return changed;
}

static int host_slice_hook(void *user)
{
    const iz_hook_ctx_t *ctx = (const iz_hook_ctx_t *)user;

    if (s_stop_proc != NULL && s_stop_proc(s_ui_user)) {
        return 1;
    }

    const uint32_t now = hal_ticks_ms();
    if ((uint32_t)(now - s_last_present) >= IZ_HOST_PRESENT_MS) {
        s_last_present = now;
        if (mirror_canvas(ctx->canvas) && s_present_proc != NULL) {
            s_present_proc(s_ui_user);
        }
    }
    return 0;
}

void iz_host_set_ui(iz_host_stop_proc stop, iz_host_present_proc present,
                    void *user)
{
    s_stop_proc = stop;
    s_present_proc = present;
    s_ui_user = user;
}

bool iz_host_compile(const char *source, IzHostProgram **prog,
                     char *err, size_t err_cap)
{
    if (prog == NULL) {
        return false;
    }
    *prog = NULL;
    if (err != NULL && err_cap > 0) {
        err[0] = '\0';
    }
    if (source == NULL) {
        set_err(err, err_cap, "empty source");
        return false;
    }

    const int cap = (err_cap > (size_t)0x7FFFFFFF) ? 0x7FFFFFFF : (int)err_cap;
    IzProgram *parsed = Iz_CompileSource(source, err, cap);
    if (parsed == NULL) {
        return false;
    }

    IzHostProgram *host = (IzHostProgram *)malloc(sizeof(*host));
    if (host == NULL) {
        IzProgram_Destroy(parsed);
        set_err(err, err_cap, "out of memory");
        return false;
    }
    host->prog = parsed;
    *prog = host;
    return true;
}

void iz_host_program_free(IzHostProgram *prog)
{
    if (prog == NULL) {
        return;
    }
    IzProgram_Destroy(prog->prog);
    free(prog);
}

iz_run_result_t iz_host_run(const IzHostProgram *prog, char *err,
                            size_t err_cap)
{
    if (err != NULL && err_cap > 0) {
        err[0] = '\0';
    }
    if (prog == NULL || prog->prog == NULL) {
        set_err(err, err_cap, "invalid program");
        return IZ_RUN_ERROR;
    }

    char vm_err[256];
    vm_err[0] = '\0';
    IzVm *vm = IzVm_Create(prog->prog, IZ_HOST_CANVAS_W, IZ_HOST_CANVAS_H,
                           IZ_HOST_MAX_CALL_DEPTH, 0,
                           vm_err, (int)sizeof(vm_err));
    if (vm == NULL) {
        const bool oom = (strstr(vm_err, "memory") != NULL);
        set_err(err, err_cap, vm_err[0] != '\0' ? vm_err : "VM create failed");
        return oom ? IZ_RUN_OUT_OF_MEMORY : IZ_RUN_ERROR;
    }

    iz_hook_ctx_t ctx;
    ctx.canvas = IzVm_GetCanvas(vm);
    IzVm_SetHostHook(vm, host_slice_hook, &ctx);
    s_last_present = hal_ticks_ms();

    const int rc = IzVm_Run(vm);
    const int halt = IzVm_GetHaltReason(vm);
    (void)mirror_canvas(ctx.canvas);

    iz_run_result_t result;
    if (rc == 0) {
        result = (halt == IZ_HALT_HOST_ABORT) ? IZ_RUN_STOPPED : IZ_RUN_OK;
    } else {
        set_err(err, err_cap, IzVm_GetError(vm));
        result = IZ_RUN_ERROR;
    }

    IzVm_Destroy(vm);
    return result;
}

void iz_host_canvas_init(void)
{
    memset(s_bits, 0, sizeof(s_bits));
    s_last_present = 0;
}

const uint8_t *iz_host_canvas_bits(void)
{
    return s_bits;
}

int iz_host_canvas_width(void)
{
    return IZ_HOST_CANVAS_W;
}

int iz_host_canvas_height(void)
{
    return IZ_HOST_CANVAS_H;
}

int iz_host_canvas_pitch(void)
{
    return IZ_HOST_CANVAS_PITCH;
}
