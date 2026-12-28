/* STM32 HAL glue. Add to the CubeMX project.
   ALL PINS ARE PLACEHOLDERS: replace after tracing the real board. */
#include "stm32f1xx_hal.h"
#include "app.h"

#define SCLK_PORT GPIOB
#define SCLK_PIN  GPIO_PIN_0    /* TODO */
#define DOUT_PORT GPIOB
#define DOUT_PIN  GPIO_PIN_1    /* TODO */
#define PDWN_PORT GPIOB
#define PDWN_PIN  GPIO_PIN_10   /* TODO */
#define A0_PORT   GPIOB
#define A0_PIN    GPIO_PIN_11   /* TODO */

static void sclk(int v) { HAL_GPIO_WritePin(SCLK_PORT, SCLK_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static void pdwn(int v) { HAL_GPIO_WritePin(PDWN_PORT, PDWN_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static void a0(int v)   { HAL_GPIO_WritePin(A0_PORT, A0_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static int  dout(void)  { return HAL_GPIO_ReadPin(DOUT_PORT, DOUT_PIN) == GPIO_PIN_SET; }
static void delay_us(uint32_t us)
{
    for (volatile uint32_t i = us * (SystemCoreClock / 4000000u); i; i--) { }
}

const ads1232_io_t board_io = { sclk, pdwn, a0, dout, delay_us };

/* In main.c, after MX_GPIO_Init():
       static app_t app;
       app_init(&app, &board_io, LC_MODE);
       while (1) { app_poll(&app); }
   UART/RS-485: collect a frame (idle-line interrupt), pass it to
   modbus_handle(), set DE high, transmit, wait for TC, set DE low. */

void board_gpio_init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();   /* update if the pins move to another port */
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin = SCLK_PIN; HAL_GPIO_Init(SCLK_PORT, &g);
    g.Pin = PDWN_PIN; HAL_GPIO_Init(PDWN_PORT, &g);
    g.Pin = A0_PIN;   HAL_GPIO_Init(A0_PORT, &g);
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    g.Pin = DOUT_PIN; HAL_GPIO_Init(DOUT_PORT, &g);
}
