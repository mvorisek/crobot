esp_err_t dwrap_backtrace_raw_print(void);


typedef struct _dwrap_backtrace_mpeb_t {
    uintptr_t pc;
    mp_code_state_t *code_state;
    struct _dwrap_backtrace_mpeb_t *prev;
} dwrap_backtrace_mpeb_t;

dwrap_backtrace_mpeb_t *dwrap_backtrace_get_mpeb(void);

void dwrap_backtrace_set_mpeb(dwrap_backtrace_mpeb_t *ptr);
