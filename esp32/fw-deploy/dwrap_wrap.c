#include <assert.h>
#include <reent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "py/bc.h"
#include "py/obj.h"
#include "py/runtime.h"
#include "dwrap_raw_print.h"
#include "dwrap_backtrace.h"

extern void __real_app_main(void);

extern void *__real_malloc(size_t size);
extern void  __real_free(void *ptr);
extern void *__real_calloc(size_t num, size_t size);
extern void *__real_realloc(void *ptr, size_t size);

extern void *__real_heap_caps_malloc_base(size_t size, uint32_t caps);
extern void __real_heap_caps_free(void *p);
extern void *__real_heap_caps_calloc_base(size_t num, size_t size, uint32_t caps);
extern void *__real_heap_caps_realloc_base(void *ptr, size_t size, uint32_t caps);
extern void *__real_heap_caps_aligned_alloc_base(size_t alignment, size_t size, uint32_t caps);

extern void *__real_gc_alloc(size_t size, unsigned int flags);
extern void  __real_gc_free(void *ptr);
extern void *__real_gc_realloc(void *ptr, size_t size, bool allow_move);
extern void  __real_gc_collect(void);

extern int __real_esp_rom_printf(const char *fmt, ...);
extern int __real_esp_rom_vprintf(const char *fmt, va_list args);
extern int __real_uart_stdout_tx_strn(const char *str, size_t len);

extern mp_vm_return_kind_t __real_mp_execute_bytecode(mp_code_state_t *code_state, volatile mp_obj_t inject_exc);

// prevent accessing thread-local variables too early
static bool s_dwrap_booted = false;

typedef struct {
    // prevent in-thread reentrancy
    bool in_enter;
    // prevent almost duplicate malloc logs
    // IDF 5.x https://github.com/espressif/esp-idf/blob/v5.5.6/components/newlib/src/heap.c#L24
    // IDF 6.x https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_libc/src/heap.c#L24
    bool next_expect_heap_caps_malloc_base;
    bool next_expect_heap_caps_free;
    bool next_expect_heap_caps_realloc_base;
} dwrap_flags_t;

static __thread dwrap_flags_t stl_dwrap_flags = { 0 };

static inline uint8_t dwrap_get_core_id() {
    return (uint8_t) esp_cpu_get_core_id();
}

static inline uint64_t dwrap_get_time_us() {
    return (uint64_t) esp_timer_get_time();
}

HEAP_IRAM_ATTR NOINLINE_ATTR bool dwrap_call_enter(void *fn_ptr) {
    if (!s_dwrap_booted || xPortInIsrContext() || stl_dwrap_flags.in_enter) {
        return false;
    }

    if (stl_dwrap_flags.next_expect_heap_caps_malloc_base) {
        assert(fn_ptr == &__real_heap_caps_malloc_base);
        stl_dwrap_flags.next_expect_heap_caps_malloc_base = false;

        return false;
    } else if (stl_dwrap_flags.next_expect_heap_caps_free) {
        assert(fn_ptr == &__real_heap_caps_free);
        stl_dwrap_flags.next_expect_heap_caps_free = false;

        return false;
    } else if (stl_dwrap_flags.next_expect_heap_caps_realloc_base) {
        assert(fn_ptr == &__real_heap_caps_realloc_base);
        stl_dwrap_flags.next_expect_heap_caps_realloc_base = false;

        return false;
    }

    uint8_t cpu_id = dwrap_get_core_id();
    uint64_t time_us = dwrap_get_time_us();

    stl_dwrap_flags.in_enter = true;

    dwrap_raw_print_mutex_take();

    dwrap_raw_print("\n[dwrap_call_enter] ");

    if (fn_ptr == &__real_malloc) {
        dwrap_raw_print("malloc");
    } else if (fn_ptr == &__real_free) {
        dwrap_raw_print("free");
    } else if (fn_ptr == &__real_calloc) {
        dwrap_raw_print("calloc");
    } else if (fn_ptr == &__real_realloc) {
        dwrap_raw_print("realloc");
    } else if (fn_ptr == &__real_heap_caps_malloc_base) {
        dwrap_raw_print("heap_caps_malloc_base");
    } else if (fn_ptr == &__real_heap_caps_free) {
        dwrap_raw_print("heap_caps_free");
    } else if (fn_ptr == &__real_heap_caps_calloc_base) {
        dwrap_raw_print("heap_caps_calloc_base");
    } else if (fn_ptr == &__real_heap_caps_realloc_base) {
        dwrap_raw_print("heap_caps_realloc_base");
    } else if (fn_ptr == &__real_heap_caps_aligned_alloc_base) {
        dwrap_raw_print("heap_caps_aligned_alloc_base");
    } else if (fn_ptr == &__real_gc_alloc) {
        dwrap_raw_print("gc_alloc");
    } else if (fn_ptr == &__real_gc_free) {
        dwrap_raw_print("gc_free");
    } else if (fn_ptr == &__real_gc_realloc) {
        dwrap_raw_print("gc_realloc");
    } else if (fn_ptr == &__real_gc_collect) {
        dwrap_raw_print("gc_collect");
    } else if (fn_ptr == &__real_esp_rom_printf) {
        dwrap_raw_print("esp_rom_printf");
    } else if (fn_ptr == &__real_uart_stdout_tx_strn) {
        dwrap_raw_print("uart_stdout_tx_strn");
    } else {
        dwrap_raw_panic("Unknown %p function pointer", fn_ptr);
    }

    dwrap_raw_printf(" %u ", cpu_id);
    dwrap_raw_print_uint64(time_us);
    dwrap_raw_print_char('+');
    dwrap_raw_print_uint64(dwrap_get_time_us() - time_us);

    dwrap_raw_printf(" %s", pcTaskGetName(NULL));

    dwrap_backtrace_raw_print();

    dwrap_raw_print_mutex_give();

    stl_dwrap_flags.in_enter = false;

    return true;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void dwrap_call_exit(bool call_entered) {
    if (!call_entered) {
        return;
    }

    uint64_t time_us = dwrap_get_time_us();

    assert(!stl_dwrap_flags.in_enter);

    dwrap_raw_print_mutex_take();
    dwrap_raw_print("\n[dwrap_call_exit] ");
    dwrap_raw_printf("%u ", dwrap_get_core_id());
    dwrap_raw_print_uint64(time_us);
    dwrap_raw_print_char('+');
    dwrap_raw_print_uint64(dwrap_get_time_us() - time_us);
    dwrap_raw_print("\n\n");
    dwrap_raw_print_mutex_give();
}

void __wrap_app_main(void) {
    s_dwrap_booted = true;

    assert(dwrap_raw_print_get_thread_num() == 1);

    return __real_app_main();
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_malloc(size_t size) {
    if (!s_dwrap_booted) { // prevent LoadProhibited exception
        return __real_malloc(size);
    }

    bool call_entered = dwrap_call_enter(&__real_malloc);

    if (call_entered) {
        stl_dwrap_flags.next_expect_heap_caps_malloc_base = true;
    }

    void *ptr = __real_malloc(size);
    assert(!stl_dwrap_flags.next_expect_heap_caps_malloc_base);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_free(void *ptr) {
    if (!s_dwrap_booted) { // prevent LoadProhibited exception
        __real_free(ptr);

        return;
    }

    bool call_entered = dwrap_call_enter(&__real_free);

    if (call_entered) {
        stl_dwrap_flags.next_expect_heap_caps_free = true;
    }

    __real_free(ptr);
    assert(!stl_dwrap_flags.next_expect_heap_caps_free);

    dwrap_call_exit(call_entered);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_calloc(size_t num, size_t size) {
    if (!s_dwrap_booted) { // prevent LoadProhibited exception
        return __real_calloc(num, size);
    }

    bool call_entered = dwrap_call_enter(&__real_calloc);

    if (call_entered) {
        stl_dwrap_flags.next_expect_heap_caps_malloc_base = true;
    }

    void *ptr = __real_calloc(num, size);
    assert(!stl_dwrap_flags.next_expect_heap_caps_malloc_base);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_realloc(void *ptr, size_t size) {
    if (!s_dwrap_booted) { // prevent LoadProhibited exception
        return __real_realloc(ptr, size);
    }

    bool call_entered = dwrap_call_enter(&__real_realloc);

    if (call_entered) {
        stl_dwrap_flags.next_expect_heap_caps_realloc_base = true;
    }

    void *new_ptr = __real_realloc(ptr, size);
    assert(!stl_dwrap_flags.next_expect_heap_caps_realloc_base);

    dwrap_call_exit(call_entered);

    return new_ptr;
}

// https://github.com/espressif/esp-idf/blob/v6.0.3/components/esp_libc/src/heap.c#L55-L73
HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap__malloc_r(struct _reent *r, size_t size) {
    (void) r;
    return __wrap_malloc(size);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap__free_r(struct _reent *r, void *ptr) {
    (void) r;
    __wrap_free(ptr);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap__calloc_r(struct _reent *r, size_t num, size_t size) {
    (void) r;
    return __wrap_calloc(num, size);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap__realloc_r(struct _reent *r, void *ptr, size_t size) {
    (void) r;
    return __wrap_realloc(ptr, size);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_malloc_base(size_t size, uint32_t caps) {
    bool call_entered = dwrap_call_enter(&__real_heap_caps_malloc_base);

    void *ptr = __real_heap_caps_malloc_base(size, caps);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_heap_caps_free(void *p) {
    bool call_entered = dwrap_call_enter(&__real_heap_caps_free);

    __real_heap_caps_free(p);

    dwrap_call_exit(call_entered);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_calloc_base(size_t num, size_t size, uint32_t caps) {
    bool call_entered = dwrap_call_enter(&__real_heap_caps_calloc_base);

    void *ptr = __real_heap_caps_calloc_base(num, size, caps);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_realloc_base(void *ptr, size_t size, uint32_t caps) {
    bool call_entered = dwrap_call_enter(&__real_heap_caps_realloc_base);

    void *new_ptr = __real_heap_caps_realloc_base(ptr, size, caps);

    dwrap_call_exit(call_entered);

    return new_ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_aligned_alloc_base(size_t alignment, size_t size, uint32_t caps)  {
    bool call_entered = dwrap_call_enter(&__real_heap_caps_aligned_alloc_base);

    void *ptr = __real_heap_caps_aligned_alloc_base(alignment, size, caps);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_gc_alloc(size_t size, unsigned int flags) {
    bool call_entered = dwrap_call_enter(&__real_gc_alloc);

    void *ptr = __real_gc_alloc(size, flags);

    dwrap_call_exit(call_entered);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_gc_free(void *ptr) {
    bool call_entered = dwrap_call_enter(&__real_gc_free);

    __real_gc_free(ptr);

    dwrap_call_exit(call_entered);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_gc_realloc(void *ptr, size_t size, bool allow_move) {
    bool call_entered = dwrap_call_enter(&__real_gc_realloc);

    void *new_ptr = __real_gc_realloc(ptr, size, allow_move);

    dwrap_call_exit(call_entered);

    return new_ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_gc_collect(void) {
    bool call_entered = dwrap_call_enter(&__real_gc_collect);

    __real_gc_collect();

    dwrap_call_exit(call_entered);
}

// used by every ESP-IDF output
// https://github.com/espressif/esp-idf/blob/v6.0.3/components/esp_rom/patches/esp_rom_print.c#L293
HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_esp_rom_vprintf(const char *fmt, va_list args) {
    bool call_entered = dwrap_call_enter(&__real_esp_rom_printf);

    assert(call_entered); // DECISION: we expect no nesting, no ISR

    dwrap_raw_print_mutex_take();
    int res = dwrap_raw_vprintf(fmt, args);
    dwrap_raw_print_mutex_give();

    dwrap_call_exit(call_entered);

    return res;
}

HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_esp_rom_printf(const char *fmt, ...) {
    bool call_entered = dwrap_call_enter(&__real_esp_rom_printf);

    assert(call_entered); // DECISION: we expect no nesting, no ISR

    va_list args;
    va_start(args, fmt);
    dwrap_raw_print_mutex_take();
    int res = dwrap_raw_vprintf(fmt, args);
    dwrap_raw_print_mutex_give();
    va_end(args);

    dwrap_call_exit(call_entered);

    return res;
}

// used by every MicroPython output
// https://github.com/micropython/micropython/blob/v1.29.0/ports/esp32/mphalport.c#L151
// wrap uart_stdout_tx_strn() only to keep mp_os_dupterm_tx_strn() behaviour unchanged
HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_uart_stdout_tx_strn(const char *str, size_t len) {
    bool call_entered = dwrap_call_enter(&__real_uart_stdout_tx_strn);

    assert(call_entered); // DECISION: we expect no nesting, no ISR

    dwrap_raw_print_mutex_take();
    dwrap_raw_printn(str, len);
    dwrap_raw_print_mutex_give();

    dwrap_call_exit(call_entered);

    return len;
}

HEAP_IRAM_ATTR NOINLINE_ATTR mp_vm_return_kind_t __wrap_mp_execute_bytecode(mp_code_state_t *code_state, volatile mp_obj_t inject_exc) {
    esp_backtrace_frame_t frame = { 0 };
    esp_backtrace_get_start(&(frame.pc), &(frame.sp), &(frame.next_pc));

    dwrap_backtrace_mpeb_t mpeb = { 0 };
    mpeb.pc = esp_cpu_process_stack_pc(frame.pc);
    mpeb.code_state = code_state;
    mpeb.prev = dwrap_backtrace_get_mpeb();

    dwrap_backtrace_set_mpeb(&mpeb);

    mp_vm_return_kind_t res = __real_mp_execute_bytecode(code_state, inject_exc);

    dwrap_backtrace_set_mpeb(mpeb.prev);

    return res;
}
