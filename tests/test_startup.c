/* Exercise startup failures without entering the firmware's infinite loops. */
#include <assert.h>
#include <setjmp.h>

#define main firmware_main
#include "../core/main.c"
#undef main

HAL_StatusTypeDef test_hal_init_status, test_osc_status, test_clock_status;
int test_osc_calls, test_clock_calls;
static bool uart_ok, watchdog_ok;
static int gpio_calls, uart_calls, storage_calls, watchdog_calls;
static int pdwn_calls, pdwn_value, kick_calls, poll_calls;
static jmp_buf exit_startup;

/** Escape the fail-stop loop when startup disables interrupts. */
void test_disable_irq(void) { longjmp(exit_startup, 1); }
/** Record ADC power-down calls during startup. */
static void pdwn(int value) { pdwn_calls++; pdwn_value = value; }
const ads1232_io_t board_io = { .pdwn = pdwn };
const storage_io_t board_flash = {0};
/** Count board GPIO initialization calls. */
void board_gpio_init(void) { gpio_calls++; }
/** Count UART initialization calls and return the injected result. */
bool board_uart_init(void) { uart_calls++; return uart_ok; }
/** Count watchdog initialization calls and return the injected result. */
bool board_watchdog_start(void) { watchdog_calls++; return watchdog_ok; }
/** Count watchdog refreshes. */
void board_watchdog_kick(void) { kick_calls++; }
/** Count application polls. */
void app_poll(app_t *a) { (void)a; poll_calls++; }
/** Escape the main loop when it reaches the console poll. */
void board_uart_poll(app_t *a) { (void)a; longjmp(exit_startup, 2); }
/** Record storage initialization without using real flash. */
bool storage_start(app_t *a, const ads1232_io_t *adc, int channel,
                   const storage_io_t *io)
{
    (void)a; (void)adc; (void)channel; (void)io;
    storage_calls++;
    return false;
}

/** Reset fake HAL results and call counters before a startup scenario. */
static void reset_test(void)
{
    test_hal_init_status = test_osc_status = test_clock_status = HAL_OK;
    test_osc_calls = test_clock_calls = 0;
    uart_ok = watchdog_ok = true;
    gpio_calls = uart_calls = storage_calls = watchdog_calls = 0;
    pdwn_calls = kick_calls = poll_calls = 0;
    pdwn_value = -1;
}

/** Exercise fail-stop paths and successful board initialization. */
int main(void)
{
    int result;
    reset_test();
    test_hal_init_status = HAL_ERROR;
    result = setjmp(exit_startup);
    if (!result) firmware_main();
    assert(result == 1 && !test_osc_calls && !gpio_calls && !pdwn_calls);

    reset_test();
    test_osc_status = HAL_ERROR;
    result = setjmp(exit_startup);
    if (!result) firmware_main();
    assert(result == 1 && test_osc_calls == 1 && !test_clock_calls && !gpio_calls);

    reset_test();
    test_clock_status = HAL_ERROR;
    result = setjmp(exit_startup);
    if (!result) firmware_main();
    assert(result == 1 && test_clock_calls == 1 && !gpio_calls && !pdwn_calls);

    reset_test();
    uart_ok = false;
    result = setjmp(exit_startup);
    if (!result) { board_start(); assert(!"startup should stop"); }
    assert(result == 1 && gpio_calls == 1 && uart_calls == 1 && !storage_calls &&
           !watchdog_calls && pdwn_calls == 1 && pdwn_value == 0 && !poll_calls);

    reset_test();
    watchdog_ok = false;
    result = setjmp(exit_startup);
    if (!result) { board_start(); assert(!"startup should stop"); }
    assert(result == 1 && storage_calls == 1 && watchdog_calls == 1 &&
           pdwn_calls == 1 && pdwn_value == 0 && !kick_calls && !poll_calls);

    reset_test();
    assert(clock_init());
    board_start();
    assert(gpio_calls == 1 && uart_calls == 1 &&
           storage_calls == 1 && watchdog_calls == 1 && !pdwn_calls &&
           !kick_calls && !poll_calls);
    return 0;
}
