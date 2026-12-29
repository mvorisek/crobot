typedef struct {
    char data[21];
    uint8_t length;
} dwrap_strn21_t;

dwrap_strn21_t dwrap_uint64_to_strn(uint64_t v);

#define dwrap_uint64_to_str(v) (dwrap_uint64_to_strn((v)).data)


void dwrap_raw_print_char(const char ch);

void dwrap_raw_print(const char *str);

void dwrap_raw_printn(const char *str, size_t len);

void dwrap_raw_print_uint64(uint64_t v);

int dwrap_raw_vprintf(const char *fmt, va_list args);

int dwrap_raw_printf(const char *fmt, ...);


void dwrap_raw_print_mutex_take(void);

void dwrap_raw_print_mutex_give(void);

// unique since restart, never reused
uint64_t dwrap_raw_print_get_thread_num(void);

uint32_t dwrap_raw_print_get_thread_lines(void);


void dwrap_raw_panic(const char *fmt, ...);
