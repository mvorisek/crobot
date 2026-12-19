#include <assert.h>
#include <reent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_debug_helpers.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"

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

#define MALLOC_BACKTRACE_MAX_DEPTH 100

#define MALLOC_MAX_CONCURRENT_TASKS 40 // HTTPS download test: 35 is too low, 40 seems enough
#define MALLOC_MAX_TASK_DATA_LEN 1792 // HTTPS download test: 1.4 kB is too low, 1.6 kB seems enough

typedef struct {
    TaskHandle_t task;
    uint64_t start_num;
    bool created_from_malloc;
    bool finished;
    size_t len;
    char data[MALLOC_MAX_TASK_DATA_LEN];
} malloc_slot_t;

static malloc_slot_t s_malloc_slots[MALLOC_MAX_CONCURRENT_TASKS] = {0};
static uint64_t s_malloc_last_slot_num = 0;
static uint64_t s_malloc_last_malloc_num = 0;
static portMUX_TYPE s_malloc_slots_spinlock = portMUX_INITIALIZER_UNLOCKED;

static SemaphoreHandle_t s_malloc_print_mutex = NULL;

static void malloc_raw_print(const char *str, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        esp_rom_output_to_channels(str[i]);
    }
}

static void malloc_print_finished_slots(void) {
    if (s_malloc_print_mutex == NULL) {
        portENTER_CRITICAL(&s_malloc_slots_spinlock);
        if (*(const volatile SemaphoreHandle_t *) &s_malloc_print_mutex == NULL) {
            s_malloc_print_mutex = xSemaphoreCreateMutex();
            xSemaphoreGive(s_malloc_print_mutex);
        }
        portEXIT_CRITICAL(&s_malloc_slots_spinlock);
    }

    bool obtained = xSemaphoreTake(s_malloc_print_mutex, portMAX_DELAY) == pdTRUE;
    assert(obtained);

    while (true) {
        malloc_slot_t *oldestSlot = NULL;

        portENTER_CRITICAL(&s_malloc_slots_spinlock);

        for (int i = 0; i < MALLOC_MAX_CONCURRENT_TASKS; i++) {
            if (s_malloc_slots[i].task != NULL && s_malloc_slots[i].start_num != 0) {
                if (oldestSlot == NULL || oldestSlot->start_num > s_malloc_slots[i].start_num) {
                    oldestSlot = &s_malloc_slots[i];
                }
            }
        }

        if (oldestSlot != NULL) {
            if (oldestSlot->finished) {
                oldestSlot->start_num = 0;
            } else {
                oldestSlot = NULL;
            }
        }

        portEXIT_CRITICAL(&s_malloc_slots_spinlock);

        if (oldestSlot == NULL) {
            break;
        }

        if (oldestSlot->len > 0) {
            malloc_raw_print(oldestSlot->data, oldestSlot->len);
            oldestSlot->len = 0;
        }

        portENTER_CRITICAL(&s_malloc_slots_spinlock);
        oldestSlot->task = NULL;
        oldestSlot->finished = false;
        portEXIT_CRITICAL(&s_malloc_slots_spinlock);
    }

    xSemaphoreGive(s_malloc_print_mutex);
}

static malloc_slot_t *malloc_nonrecursive_enter(uint64_t *malloc_num) {
    if (xPortInIsrContext() || xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) {
        return NULL;
    }

    malloc_print_finished_slots();

    bool from_malloc = *malloc_num != 0;

    TaskHandle_t current_task = xTaskGetCurrentTaskHandle();

    malloc_slot_t *slot;

    portENTER_CRITICAL(&s_malloc_slots_spinlock);

    // prevent reentrancy for the current FreeRTOS task (but allow print functions from malloc functions)
    for (int i = 0; i < MALLOC_MAX_CONCURRENT_TASKS; i++) {
        slot = &s_malloc_slots[i];
        if (slot->task == current_task && !slot->finished) {
            if (!from_malloc && slot->created_from_malloc) {
                portEXIT_CRITICAL(&s_malloc_slots_spinlock);

                return slot;
            }

            portEXIT_CRITICAL(&s_malloc_slots_spinlock);

            return NULL;
        }
    }

    if (from_malloc) {
        *malloc_num = ++s_malloc_last_malloc_num;
    }

    for (int i = 0; i < MALLOC_MAX_CONCURRENT_TASKS; i++) {
        slot = &s_malloc_slots[i];
        if (slot->task == NULL) {
            slot->task = current_task;
            slot->start_num = ++s_malloc_last_slot_num;
            slot->created_from_malloc = from_malloc;
            slot->finished = false;
            slot->len = 0;

            portEXIT_CRITICAL(&s_malloc_slots_spinlock);

            return slot;
        }
    }

    portEXIT_CRITICAL(&s_malloc_slots_spinlock);

    return NULL; // no free slot
}

static void malloc_nonrecursive_exit(malloc_slot_t *slot) {
    assert(!xPortInIsrContext() && xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED);

    portENTER_CRITICAL(&s_malloc_slots_spinlock);
    slot->finished = true;
    portEXIT_CRITICAL(&s_malloc_slots_spinlock);

    malloc_print_finished_slots();
}

NOINLINE_ATTR static void malloc_print_backtrace(void) {
    esp_backtrace_print(MALLOC_BACKTRACE_MAX_DEPTH);
}

typedef struct {
    char data[21];
} char21_t;

static char21_t _uint64_to_char(uint64_t v) {
    const unsigned int m = 1000000000;

    char21_t res;
    int l;
    if (v < m) {
        l = snprintf(res.data, sizeof(res.data), "%u", (unsigned int) v);
    } else {
        uint64_t a = v / m;
        unsigned int b = (unsigned int) (v - a * m);
        if (a < m) {
            l = snprintf(res.data, sizeof(res.data), "%u%09u", (unsigned int) a, b);
        } else {
            unsigned int c = (unsigned int) (a / m);
            l = snprintf(res.data, sizeof(res.data), "%u%09u%09u", c, (unsigned int) (a - (uint64_t) c * m), b);
        }
    }
    assert(l > 0 && l < sizeof(res.data));

    return res;
}

#define uint64_to_char(v) (_uint64_to_char(v).data)

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_malloc(size_t size) {
    uint64_t malloc_num = 1;
    malloc_slot_t *slot = malloc_nonrecursive_enter(&malloc_num);
    if (slot == NULL) {
        return __real_malloc(size);
    }

    void *ptr = __real_malloc(size);
    if (ptr) {
        size_t actual_size = heap_caps_get_allocated_size(ptr);

        esp_rom_printf("\n[malloc] alloc: %u bytes (ptr %p, #%s)\n", actual_size, ptr, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    } else {
        esp_rom_printf("\n[malloc] error: %u bytes requested (#%s)\n", size, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    }

    malloc_nonrecursive_exit(slot);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_free(void *ptr) {
    if (!ptr) {
        return;
    }

    uint64_t malloc_num = 1;
    malloc_slot_t *slot = malloc_nonrecursive_enter(&malloc_num);
    if (slot == NULL) {
        __real_free(ptr);

        return;
    }

    size_t actual_size = heap_caps_get_allocated_size(ptr);

    esp_rom_printf("\n[free] free: %u bytes (ptr %p, #%s)\n", actual_size, ptr, uint64_to_char(malloc_num));
    malloc_print_backtrace();

    __real_free(ptr);

    malloc_nonrecursive_exit(slot);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_calloc(size_t num, size_t size) {
    uint64_t malloc_num = 1;
    malloc_slot_t *slot = malloc_nonrecursive_enter(&malloc_num);
    if (slot == NULL) {
        return __real_calloc(num, size);
    }

    void *ptr = __real_calloc(num, size);
    if (ptr) {
        size_t actual_size = heap_caps_get_allocated_size(ptr);

        esp_rom_printf("\n[calloc] alloc: %u bytes (ptr %p, #%s)\n", actual_size, ptr, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    } else {
        esp_rom_printf("\n[calloc] error: %u bytes requested (#%s)\n", size, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    }

    malloc_nonrecursive_exit(slot);

    return ptr;
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_realloc(void *ptr, size_t size) {
    uint64_t malloc_num = 1;
    malloc_slot_t *slot = malloc_nonrecursive_enter(&malloc_num);
    if (slot == NULL) {
        return __real_realloc(ptr, size);
    }

    size_t old_size = ptr
        ? heap_caps_get_allocated_size(ptr)
        : 0;
    void *new_ptr = __real_realloc(ptr, size);

    if (new_ptr) {
        size_t actual_size = heap_caps_get_allocated_size(new_ptr);

        esp_rom_printf("\n[realloc] realloc: %u -> %u bytes (ptr %p -> %p, #%s)\n", old_size, actual_size, ptr, new_ptr, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    } else if (ptr && size == 0) {
        esp_rom_printf("\n[realloc] free: %u bytes (ptr %p, #%s)\n", old_size, ptr, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    } else {
        esp_rom_printf("\n[realloc] error: %u -> %u bytes requested (ptr %p, #%s)\n", old_size, size, ptr, uint64_to_char(malloc_num));
        malloc_print_backtrace();
    }

    malloc_nonrecursive_exit(slot);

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
    return __real_heap_caps_malloc_base(size, caps);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_heap_caps_free(void *p) {
    __real_heap_caps_free(p);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_calloc_base(size_t num, size_t size, uint32_t caps) {
    return __real_heap_caps_calloc_base(num, size, caps);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_realloc_base(void *ptr, size_t size, uint32_t caps) {
    return __real_heap_caps_realloc_base(ptr, size, caps);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_heap_caps_aligned_alloc_base(size_t alignment, size_t size, uint32_t caps)  {
    return __real_heap_caps_aligned_alloc_base(alignment, size, caps);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_gc_alloc(size_t size, unsigned int flags) {
    return __real_gc_alloc(size, flags);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_gc_free(void *ptr) {
    __real_gc_free(ptr);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void *__wrap_gc_realloc(void *ptr, size_t size, bool allow_move) {
    return __real_gc_realloc(ptr, size, allow_move);
}

HEAP_IRAM_ATTR NOINLINE_ATTR void __wrap_gc_collect(void) {
    __real_gc_collect();
}

int malloc_wrap_print(const char *fmt, va_list *args, size_t len) {
    assert((len == 0) == (args != NULL));

    uint64_t malloc_num = 0;
    malloc_slot_t *slot = malloc_nonrecursive_enter(&malloc_num);
    if (slot == NULL) {
        __real_esp_rom_printf("\n[malloc_wrap_print]!! output slot not available !!\n");

        return len == 0
            ? __real_esp_rom_vprintf(fmt, *args)
            : __real_uart_stdout_tx_strn(fmt, len);
    }

    int written;

    if (len == 0) {
        written = vsnprintf(slot->data + slot->len, MALLOC_MAX_TASK_DATA_LEN - slot->len, fmt, *args);
        if (written > 0) {
            slot->len += written;
            if (slot->len >= MALLOC_MAX_TASK_DATA_LEN) {
                slot->len = MALLOC_MAX_TASK_DATA_LEN - 1;
            }
        }
    } else {
        written = len;
        if (written > MALLOC_MAX_TASK_DATA_LEN - slot->len) {
            written = MALLOC_MAX_TASK_DATA_LEN - slot->len;
        }
        memcpy(slot->data + slot->len, fmt, written);
        slot->len += written;
    }

    if (!slot->created_from_malloc) {
        malloc_nonrecursive_exit(slot);
    }

    return written;
}

// used by every ESP-IDF output
// https://github.com/espressif/esp-idf/blob/v6.0.3/components/esp_rom/patches/esp_rom_print.c#L293
HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_esp_rom_vprintf(const char *fmt, va_list args) {
    return malloc_wrap_print(fmt, &args, 0);
}

HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_esp_rom_printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int written = malloc_wrap_print(fmt, &args, 0);
    va_end(args);

    return written;
}

// used by every MicroPython output
// https://github.com/micropython/micropython/blob/v1.29.0/ports/esp32/mphalport.c#L151
// wrap uart_stdout_tx_strn() only to keep mp_os_dupterm_tx_strn() behaviour unchanged
HEAP_IRAM_ATTR NOINLINE_ATTR int __wrap_uart_stdout_tx_strn(const char *str, size_t len) {
    return len == 0
        ? 0
        : malloc_wrap_print(str, NULL, len);
}
