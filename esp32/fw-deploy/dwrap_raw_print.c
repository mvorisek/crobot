#include <assert.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "dwrap_raw_print.h"

dwrap_strn21_t dwrap_uint64_to_strn(uint64_t v) {
    const uint32_t m = 1000000000;

    dwrap_strn21_t res;
    if (v < m) {
        res.length = snprintf(res.data, sizeof(res.data), "%" PRIu32, (uint32_t) v);
    } else {
        uint64_t a = v / m;
        uint32_t b = (uint32_t) (v - a * m);
        if (a < m) {
            res.length = snprintf(res.data, sizeof(res.data), "%" PRIu32 "%09" PRIu32, (uint32_t) a, b);
        } else {
            uint32_t c = (uint32_t) (a / m);
            res.length = snprintf(res.data, sizeof(res.data), "%" PRIu32 "%09" PRIu32 "%09" PRIu32, c, (uint32_t) (a - (uint64_t) c * m), b);
        }
    }
    assert(res.length > 0 && res.length < sizeof(res.data));

    return res;
}

static uint32_t s_dwrap_raw_print_last_line_crc = 0;
static __thread int16_t stl_dwrap_raw_print_line_num = 0;

void dwrap_raw_print_char(const char ch) {
    if (stl_dwrap_raw_print_line_num <= 0) {
        stl_dwrap_raw_print_line_num = -stl_dwrap_raw_print_line_num + 1;

        uint32_t last_line_crc = s_dwrap_raw_print_last_line_crc;
        s_dwrap_raw_print_last_line_crc = 0;

        dwrap_raw_printf("%04" PRIx16 "%04" PRIx16 " %" PRIu32 " ", stl_dwrap_raw_print_line_num, (uint16_t) (last_line_crc & 0xffff), dwrap_raw_print_get_thread_num());
    }

    esp_rom_output_to_channels(ch);

    if (ch == '\n') {
        if (stl_dwrap_raw_print_line_num >= INT16_MAX) {
            stl_dwrap_raw_print_line_num = 0;
        }

        stl_dwrap_raw_print_line_num = -stl_dwrap_raw_print_line_num;
    } else if (ch != '\r') {
        s_dwrap_raw_print_last_line_crc = esp_rom_crc32_le(s_dwrap_raw_print_last_line_crc, (const uint8_t *) &ch, 1);
    }
}

void dwrap_raw_print(const char *str) {
    for (; *str != '\0'; str++) {
        dwrap_raw_print_char(*str);
    }
}

void dwrap_raw_printn(const char *str, size_t len) {
    for (size_t i = 0; i < len; i++) {
        dwrap_raw_print_char(str[i]);
    }
}

void dwrap_raw_print_uint64(uint64_t v) {
    dwrap_strn21_t strn = dwrap_uint64_to_strn(v);

    for (size_t i = 0; i < strn.length; i++) {
        dwrap_raw_print_char(strn.data[i]);
    }
}

int dwrap_raw_vprintf(const char *fmt, va_list args) {
    char buf[256 + 1];
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    if (len < 0) {
        return -1;
    }

    if (len < sizeof(buf)) {
        dwrap_raw_printn(buf, len);
    } else {
        char *buf2 = malloc(len + 1);
        if (buf2 == NULL) {
            return -1;
        }
        len = vsnprintf(buf2, len + 1, fmt, args);
        if (len < 0) {
            return -1;
        }

        dwrap_raw_printn(buf2, len);

        free(buf2);
    }

    return len;
}

int dwrap_raw_printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int res = dwrap_raw_vprintf(fmt, args);
    va_end(args);

    return res;
}

extern volatile UBaseType_t port_uxCriticalNesting[];

static bool dwrap_raw_print_in_critical_section() {
    return port_uxCriticalNesting[xPortGetCoreID()] != 0;
}

static portMUX_TYPE s_dwrap_raw_print_mutex_spinlock = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_dwrap_raw_print_mutex = NULL;

void dwrap_raw_print_mutex_take(void) {
    assert(!xPortInIsrContext());

    if (s_dwrap_raw_print_mutex == NULL) {
        taskENTER_CRITICAL(&s_dwrap_raw_print_mutex_spinlock);
        if (*(const volatile SemaphoreHandle_t *) &s_dwrap_raw_print_mutex == NULL) {
            s_dwrap_raw_print_mutex = xSemaphoreCreateMutex();
            xSemaphoreGive(s_dwrap_raw_print_mutex);
        }
        taskEXIT_CRITICAL(&s_dwrap_raw_print_mutex_spinlock);
    }

    if (dwrap_raw_print_in_critical_section()) {
        // https://github.com/FreeRTOS/FreeRTOS-Kernel/issues/1606
        bool obtained = xSemaphoreTake(s_dwrap_raw_print_mutex, 0) == pdTRUE;
        assert(obtained);
    } else {
        if (xTaskGetCurrentTaskHandle() == xTaskGetIdleTaskHandleForCore(xPortGetCoreID())) {
            // https://github.com/espressif/esp-idf/issues/19720
            while (xSemaphoreTake(s_dwrap_raw_print_mutex, 0) != pdTRUE) {
                taskYIELD();
            }
        } else {
            bool obtained = xSemaphoreTake(s_dwrap_raw_print_mutex, portMAX_DELAY) == pdTRUE;
            assert(obtained);
        }
    }
}

void dwrap_raw_print_mutex_give(void) {
    xSemaphoreGive(s_dwrap_raw_print_mutex);
}

static uint32_t s_dwrap_raw_print_last_thread_num = 0;
static __thread uint32_t stl_dwrap_raw_print_thread_num = 0;

uint32_t dwrap_raw_print_get_thread_num(void) {
    if (stl_dwrap_raw_print_thread_num == 0) {
        assert(s_dwrap_raw_print_last_thread_num != UINT32_MAX);
        stl_dwrap_raw_print_thread_num = ++s_dwrap_raw_print_last_thread_num;
    }

    return stl_dwrap_raw_print_thread_num;
}

void dwrap_raw_panic(const char *fmt, ...) {
    dwrap_raw_print("\n\n###### DWRAP PANIC ######\n");

    va_list args;
    va_start(args, fmt);
    dwrap_raw_vprintf(fmt, args);
    va_end(args);

    dwrap_raw_print("\n\n");

    esp_restart();
}
