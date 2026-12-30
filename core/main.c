/**
 * @file  main.c
 * Firmware entry point and main loop.
 * Without PINS_CONFIRMED the firmware configures the clock and drives no pins.
 */
#include "stm32f1xx_hal.h"
#include "app.h"
#include "cli.h"
#include "storage.h"

extern const ads1232_io_t board_io;
extern const storage_io_t board_flash;
void board_gpio_init(void);
bool board_watchdog_start(void);
void board_watchdog_kick(void);
bool board_uart_init(void);
void board_uart_poll(app_t *a);

static app_t app;

/** Configure a 64 MHz clock from HSI. @return false if HAL clock setup fails. */
static bool clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSI_DIV2;
    osc.PLL.PLLMUL = RCC_PLL_MUL16;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) return false;
    clk.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) == HAL_OK;
}

/** Disable interrupts and stop after initialization failure; the watchdog may reset. */
static _Noreturn void stop(void)
{
    /* No command processing or watchdog refresh after an initialization error.
       An already-running watchdog may still reset the MCU. */
    __disable_irq();
    for (;;) { }
}

/** Initialize board I/O, storage and watchdog; power down the ADC on failure. */
static inline void board_start(void)
{
    board_gpio_init();
    if (!board_uart_init()) {
        board_io.pdwn(0);
        stop();
    }
    /* A storage fault is handled by the console; it is not an init failure. */
    storage_start(&app, &board_io, LC_CHANNEL, &board_flash);
    if (!board_watchdog_start()) {
        board_io.pdwn(0);
        stop();
    }
}

/** Advance the 1 ms HAL tick from the SysTick interrupt. */
void SysTick_Handler(void) { HAL_IncTick(); }

/** Initialize and poll forever, or leave pins undriven if not confirmed. */
int main(void)
{
    if (HAL_Init() != HAL_OK || !clock_init()) stop();
#ifdef PINS_CONFIRMED
    board_start();
    /* Main loop. */
    for (;;) {
        board_watchdog_kick();         /* only here: a hung loop resets */
        app_poll(&app);
        board_uart_poll(&app);
    }
#else
    for (;;) { }   /* drives no pins until the pin map is verified */
#endif
}
