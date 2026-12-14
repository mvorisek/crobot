/*
 * Linker wrap implementation for C dynamic memory allocation functions on ESP32/ESP-IDF.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <reent.h>
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_debug_helpers.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

// Original libc / ESP-IDF heap functions
extern void *__real_malloc(size_t size);
extern void  __real_free(void *ptr);
extern void *__real_calloc(size_t nmemb, size_t size);
extern void *__real_realloc(void *ptr, size_t size);

extern void *__real__malloc_r(struct _reent *r, size_t size);
extern void  __real__free_r(struct _reent *r, void *ptr);
extern void *__real__calloc_r(struct _reent *r, size_t nmemb, size_t size);
extern void *__real__realloc_r(struct _reent *r, void *ptr, size_t size);

// Memory tracking statistics
typedef struct {
    size_t current_allocated_bytes;
    size_t peak_allocated_bytes;
    size_t total_alloc_count;
    size_t total_free_count;
} c_mem_stats_t;

static c_mem_stats_t s_mem_stats = {0};
static portMUX_TYPE s_mem_spinlock = portMUX_INITIALIZER_UNLOCKED;
static bool s_in_wrap = false;

#define BACKTRACE_DEPTH 1024

void mem_wrap_get_stats(size_t *current, size_t *peak, size_t *allocs, size_t *frees) {
    portENTER_CRITICAL(&s_mem_spinlock);
    if (current) *current = s_mem_stats.current_allocated_bytes;
    if (peak)    *peak    = s_mem_stats.peak_allocated_bytes;
    if (allocs)  *allocs  = s_mem_stats.total_alloc_count;
    if (frees)   *frees   = s_mem_stats.total_free_count;
    portEXIT_CRITICAL(&s_mem_spinlock);
}

void *__wrap_malloc(size_t size) {
    if (s_in_wrap) {
        return __real_malloc(size);
    }

    void *ptr = __real_malloc(size);
    if (ptr) {
        size_t actual_size = heap_caps_get_allocated_size(ptr);

        s_in_wrap = true;
        esp_rom_printf("[malloc] alloc: %u bytes (ptr %p)\n", (unsigned int)actual_size, ptr);
        esp_backtrace_print(BACKTRACE_DEPTH);
        s_in_wrap = false;

        portENTER_CRITICAL(&s_mem_spinlock);
        s_mem_stats.current_allocated_bytes += actual_size;
        if (s_mem_stats.current_allocated_bytes > s_mem_stats.peak_allocated_bytes) {
            s_mem_stats.peak_allocated_bytes = s_mem_stats.current_allocated_bytes;
        }
        s_mem_stats.total_alloc_count++;
        portEXIT_CRITICAL(&s_mem_spinlock);
    }
    return ptr;
}

void __wrap_free(void *ptr) {
    if (!ptr) {
        return;
    }
    if (s_in_wrap) {
        __real_free(ptr);
        return;
    }

    size_t actual_size = heap_caps_get_allocated_size(ptr);

    s_in_wrap = true;
    esp_rom_printf("[free] free: %u bytes (ptr %p)\n", (unsigned int)actual_size, ptr);
    esp_backtrace_print(BACKTRACE_DEPTH);
    s_in_wrap = false;

    portENTER_CRITICAL(&s_mem_spinlock);
    if (s_mem_stats.current_allocated_bytes >= actual_size) {
        s_mem_stats.current_allocated_bytes -= actual_size;
    } else {
        s_mem_stats.current_allocated_bytes = 0;
    }
    s_mem_stats.total_free_count++;
    portEXIT_CRITICAL(&s_mem_spinlock);

    __real_free(ptr);
}

void *__wrap_calloc(size_t nmemb, size_t size) {
    if (s_in_wrap) {
        return __real_calloc(nmemb, size);
    }

    void *ptr = __real_calloc(nmemb, size);
    if (ptr) {
        size_t actual_size = heap_caps_get_allocated_size(ptr);

        s_in_wrap = true;
        esp_rom_printf("[calloc] alloc: %u bytes (ptr %p)\n", (unsigned int)actual_size, ptr);
        esp_backtrace_print(BACKTRACE_DEPTH);
        s_in_wrap = false;

        portENTER_CRITICAL(&s_mem_spinlock);
        s_mem_stats.current_allocated_bytes += actual_size;
        if (s_mem_stats.current_allocated_bytes > s_mem_stats.peak_allocated_bytes) {
            s_mem_stats.peak_allocated_bytes = s_mem_stats.current_allocated_bytes;
        }
        s_mem_stats.total_alloc_count++;
        portEXIT_CRITICAL(&s_mem_spinlock);
    }
    return ptr;
}

void *__wrap_realloc(void *ptr, size_t size) {
    if (s_in_wrap) {
        return __real_realloc(ptr, size);
    }

    size_t old_size = ptr ? heap_caps_get_allocated_size(ptr) : 0;
    void *new_ptr = __real_realloc(ptr, size);

    s_in_wrap = true;
    if (new_ptr) {
        size_t new_size = heap_caps_get_allocated_size(new_ptr);
        esp_rom_printf("[realloc] realloc: %u -> %u bytes (ptr %p -> %p)\n",
                       (unsigned int)old_size, (unsigned int)new_size, ptr, new_ptr);
        esp_backtrace_print(BACKTRACE_DEPTH);
    } else if (ptr && size == 0) {
        esp_rom_printf("[realloc] free: %u bytes (ptr %p)\n", (unsigned int)old_size, ptr);
        esp_backtrace_print(BACKTRACE_DEPTH);
    }
    s_in_wrap = false;

    portENTER_CRITICAL(&s_mem_spinlock);
    if (ptr && new_ptr) {
        size_t new_size = heap_caps_get_allocated_size(new_ptr);
        s_mem_stats.current_allocated_bytes = s_mem_stats.current_allocated_bytes - old_size + new_size;
        if (s_mem_stats.current_allocated_bytes > s_mem_stats.peak_allocated_bytes) {
            s_mem_stats.peak_allocated_bytes = s_mem_stats.current_allocated_bytes;
        }
    } else if (!ptr && new_ptr) {
        size_t new_size = heap_caps_get_allocated_size(new_ptr);
        s_mem_stats.current_allocated_bytes += new_size;
        if (s_mem_stats.current_allocated_bytes > s_mem_stats.peak_allocated_bytes) {
            s_mem_stats.peak_allocated_bytes = s_mem_stats.current_allocated_bytes;
        }
        s_mem_stats.total_alloc_count++;
    } else if (ptr && size == 0) {
        if (s_mem_stats.current_allocated_bytes >= old_size) {
            s_mem_stats.current_allocated_bytes -= old_size;
        }
        s_mem_stats.total_free_count++;
    }
    portEXIT_CRITICAL(&s_mem_spinlock);

    return new_ptr;
}

void *__wrap__malloc_r(struct _reent *r, size_t size) {
    (void)r;
    return __wrap_malloc(size);
}

void __wrap__free_r(struct _reent *r, void *ptr) {
    (void)r;
    __wrap_free(ptr);
}

void *__wrap__calloc_r(struct _reent *r, size_t nmemb, size_t size) {
    (void)r;
    return __wrap_calloc(nmemb, size);
}

void *__wrap__realloc_r(struct _reent *r, void *ptr, size_t size) {
    (void)r;
    return __wrap_realloc(ptr, size);
}
