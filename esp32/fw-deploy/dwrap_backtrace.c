#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_memory_utils.h"
#include "py/bc.h" // for mp_code_state_t
#include "dwrap_raw_print.h"
#include "dwrap_backtrace.h"

static void dwrap_raw_print_backtrace_frame(esp_backtrace_frame_t frame) {
    dwrap_raw_printf(" %08" PRIx32, esp_cpu_process_stack_pc(frame.pc));
}

// based on https://github.com/espressif/esp-idf/blob/v6.0.3/components/esp_system/port/arch/xtensa/debug_helpers.c#L60
NOINLINE_ATTR esp_err_t dwrap_backtrace_raw_print(void) {
    esp_backtrace_frame_t frame = { 0 };
    esp_backtrace_get_start(&(frame.pc), &(frame.sp), &(frame.next_pc));

    dwrap_raw_print("\nBacktrace:");

    dwrap_raw_print_backtrace_frame(frame);

    bool corrupted = !esp_stack_ptr_is_sane(frame.sp) || (
        !esp_ptr_executable((void *) esp_cpu_process_stack_pc(frame.pc))
        && (frame.exc_frame == NULL || ((XtExcFrame *) frame.exc_frame)->exccause != EXCCAUSE_INSTR_PROHIBITED)
    );

    while (frame.next_pc != 0 && !corrupted) {
        if (!esp_backtrace_get_next_frame(&frame)) {
            corrupted = true;
        }

        dwrap_raw_print_backtrace_frame(frame);
    }

    esp_err_t res = ESP_OK;
    if (corrupted) {
        dwrap_raw_print(" CORRUPTED");
        res = ESP_FAIL;
    }

    dwrap_raw_print("\n");

    return res;
}

static __thread dwrap_backtrace_mpeb_t *stl_dwrap_backtrace_last_mpeb = NULL;

dwrap_backtrace_mpeb_t *dwrap_backtrace_get_mpeb(void) {
    return stl_dwrap_backtrace_last_mpeb;
}

void dwrap_backtrace_set_mpeb(dwrap_backtrace_mpeb_t *ptr) {
    stl_dwrap_backtrace_last_mpeb = ptr;
}
