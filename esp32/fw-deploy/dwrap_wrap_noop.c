#include <reent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include "py/bc.h"
#include "py/obj.h"
#include "py/runtime.h"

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


void __wrap_app_main(void) {
    __real_app_main();
}


void *__wrap_malloc(size_t size) {
    return __real_malloc(size);
}

void __wrap_free(void *ptr) {
    __real_free(ptr);
}

void *__wrap_calloc(size_t num, size_t size) {
    return __real_calloc(num, size);
}

void *__wrap_realloc(void *ptr, size_t size) {
    return __real_realloc(ptr, size);
}

void *__wrap__malloc_r(struct _reent *r, size_t size) {
    (void) r;
    return __wrap_malloc(size);
}

void __wrap__free_r(struct _reent *r, void *ptr) {
    (void) r;
    __wrap_free(ptr);
}

void *__wrap__calloc_r(struct _reent *r, size_t num, size_t size) {
    (void) r;
    return __wrap_calloc(num, size);
}

void *__wrap__realloc_r(struct _reent *r, void *ptr, size_t size) {
    (void) r;
    return __wrap_realloc(ptr, size);
}


void *__wrap_heap_caps_malloc_base(size_t size, uint32_t caps) {
    return __real_heap_caps_malloc_base(size, caps);
}

void __wrap_heap_caps_free(void *p) {
    __real_heap_caps_free(p);
}

void *__wrap_heap_caps_calloc_base(size_t num, size_t size, uint32_t caps) {
    return __real_heap_caps_calloc_base(num, size, caps);
}

void *__wrap_heap_caps_realloc_base(void *ptr, size_t size, uint32_t caps) {
    return __real_heap_caps_realloc_base(ptr, size, caps);
}

void *__wrap_heap_caps_aligned_alloc_base(size_t alignment, size_t size, uint32_t caps)  {
    return __real_heap_caps_aligned_alloc_base(alignment, size, caps);
}


void *__wrap_gc_alloc(size_t size, unsigned int flags) {
    return __real_gc_alloc(size, flags);
}

void __wrap_gc_free(void *ptr) {
    __real_gc_free(ptr);
}

void *__wrap_gc_realloc(void *ptr, size_t size, bool allow_move) {
    return __real_gc_realloc(ptr, size, allow_move);
}

void __wrap_gc_collect(void) {
    __real_gc_collect();
}


int __wrap_esp_rom_vprintf(const char *fmt, va_list args) {
    return __real_esp_rom_vprintf(fmt, args);
}

int __wrap_esp_rom_printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int res = __wrap_esp_rom_vprintf(fmt, args);
    va_end(args);
    return res;
}

int __wrap_uart_stdout_tx_strn(const char *str, size_t len) {
    return __real_uart_stdout_tx_strn(str, len);
}


mp_vm_return_kind_t __wrap_mp_execute_bytecode(mp_code_state_t *code_state, volatile mp_obj_t inject_exc) {
    return __real_mp_execute_bytecode(code_state, inject_exc);
}
