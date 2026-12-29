/**
 * @file  port_stm32.c
 * STM32F103 pin, delay and UART code (ST HAL).
 *
 * RS-485: the MCU UART (TTL) goes to a transceiver on the board. Half duplex,
 * so received characters are not echoed.
 *
 * WARNING: the ADS1232 pins are PLACEHOLDERS; UART and DE pins are assumed.
 * Verify them on the board before defining PINS_CONFIRMED.
 */
#include "stm32f1xx_hal.h"
#include "cli.h"
#include "storage.h"
#include <string.h>

/* ADS1232 data and control pins. */
#define SCLK_PORT GPIOB
#define SCLK_PIN  GPIO_PIN_0    /* TODO */
#define DOUT_PORT GPIOB
#define DOUT_PIN  GPIO_PIN_1    /* TODO */
#define PDWN_PORT GPIOB
#define PDWN_PIN  GPIO_PIN_10   /* TODO */
#define A0_PORT   GPIOB
#define A0_PIN    GPIO_PIN_11   /* TODO */

/* ADS1232 configuration pins. */
#define SPEED_PORT GPIOB
#define SPEED_PIN  GPIO_PIN_12  /* TODO */
#define GAIN1_PORT GPIOB
#define GAIN1_PIN  GPIO_PIN_13  /* TODO */
#define GAIN0_PORT GPIOB
#define GAIN0_PIN  GPIO_PIN_14  /* TODO */

/* Pin functions for ads1232_io_t, see ads1232.h. */
static void gain(int g1, int g0)
{
    HAL_GPIO_WritePin(GAIN1_PORT, GAIN1_PIN, g1 ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GAIN0_PORT, GAIN0_PIN, g0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
static void speed(int f) { HAL_GPIO_WritePin(SPEED_PORT, SPEED_PIN, f ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static void sclk(int v) { HAL_GPIO_WritePin(SCLK_PORT, SCLK_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static void pdwn(int v) { HAL_GPIO_WritePin(PDWN_PORT, PDWN_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static void a0(int v)   { HAL_GPIO_WritePin(A0_PORT, A0_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
static int  dout(void)  { return HAL_GPIO_ReadPin(DOUT_PORT, DOUT_PIN) == GPIO_PIN_SET; }
/* Approximate busy-wait; check the SCLK timing on an oscilloscope. */
static uint32_t millis(void) { return HAL_GetTick(); }

static void delay_us(uint32_t us)
{
    for (volatile uint32_t i = us * (SystemCoreClock / 4000000u); i; i--) { }
}

/* Order must match the members of ads1232_io_t. */
const ads1232_io_t board_io = { sclk, pdwn, a0, dout, delay_us, gain, speed, millis };

/* Configure the ADC pins. Only GPIOB is clocked here. */
void board_gpio_init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();   /* update if the pins move to another port */
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin = SCLK_PIN; HAL_GPIO_Init(SCLK_PORT, &g);
    g.Pin = PDWN_PIN; HAL_GPIO_Init(PDWN_PORT, &g);
    g.Pin = A0_PIN;   HAL_GPIO_Init(A0_PORT, &g);
    g.Pin = SPEED_PIN; HAL_GPIO_Init(SPEED_PORT, &g);
    g.Pin = GAIN1_PIN; HAL_GPIO_Init(GAIN1_PORT, &g);
    g.Pin = GAIN0_PIN; HAL_GPIO_Init(GAIN0_PORT, &g);
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    g.Pin = DOUT_PIN; HAL_GPIO_Init(DOUT_PORT, &g);
}

/* Text commands over RS-485. USART1: PA9 = TX, PA10 = RX, 115200 8N1.
   DE drives the transceiver DE and /RE pins together. Verify all three. */
#define DE_PORT GPIOA
#define DE_PIN  GPIO_PIN_8   /* TODO */
/* rx is a ring buffer: the interrupt writes at rx_head, the main loop reads at rx_tail. */
static UART_HandleTypeDef uart;
static volatile uint8_t rx[128];
static volatile uint32_t rx_head, rx_tail;
static char stream_out[256];
static size_t stream_len, stream_pos;
static uint32_t stream_started_ms;

/* Store one received byte. Bytes are dropped if the buffer is full. */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART1->DR;       /* also clears overrun */
        if (rx_head - rx_tail < sizeof rx) rx[rx_head++ % sizeof rx] = c;
    }
}

/**
 * Send a string over RS-485: drive the bus, send, release it.
 * HAL_UART_Transmit returns only after the last stop bit has left.
 */
static void uart_send(const char *s)
{
    HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_SET);
    HAL_UART_Transmit(&uart, (const uint8_t *)s, (uint16_t)strlen(s), 100);
    HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_RESET);
}

/* Send periodic reports incrementally so ADC polling continues between bytes. */
static bool uart_stream_busy(app_t *a)
{
    if (!stream_len) return false;
    if (stream_pos < stream_len && (uart.Instance->SR & USART_SR_TXE))
        uart.Instance->DR = (uint8_t)stream_out[stream_pos++];
    if (stream_pos == stream_len && (uart.Instance->SR & USART_SR_TC)) {
        HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_RESET);
        stream_len = 0;
        return false;
    }
    if (HAL_GetTick() - stream_started_ms >= 100u) {
        HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_RESET);
        stream_len = 0;
        a->stream_mode = CLI_STREAM_OFF;
        uart_send("err stream transmit timeout\r\n");
        return false;
    }
    return true;
}

/* Set up PA9/PA10, USART1 and the receive interrupt, then print a banner. */
void board_uart_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_RESET);   /* listen */
    g.Pin = DE_PIN; g.Mode = GPIO_MODE_OUTPUT_PP; g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DE_PORT, &g);
    g.Pin = GPIO_PIN_9;  g.Mode = GPIO_MODE_AF_PP; g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = GPIO_PIN_10; g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOA, &g);
    uart.Instance = USART1;
    uart.Init.BaudRate = 115200;
    uart.Init.WordLength = UART_WORDLENGTH_8B;
    uart.Init.StopBits = UART_STOPBITS_1;
    uart.Init.Parity = UART_PARITY_NONE;
    uart.Init.Mode = UART_MODE_TX_RX;
    uart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    uart.Init.OverSampling = UART_OVERSAMPLING_16;
    HAL_UART_Init(&uart);
    __HAL_UART_ENABLE_IT(&uart, UART_IT_RXNE);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST))
        uart_send("\r\nrestarted by watchdog");
    __HAL_RCC_CLEAR_RESET_FLAGS();
    uart_send("\r\nready, type help\r\n");
}

/* Collect a line and run it. CR or LF ends a command. */
void board_uart_poll(app_t *a)
{
    static char line[32];
    static unsigned len;
    static char out[768];
    if (uart_stream_busy(a)) return;
    while (rx_tail != rx_head) {
        char c = (char)rx[rx_tail++ % sizeof rx];
        if (c == '\r' || c == '\n') {
            if (!len) continue;
            line[len] = 0; len = 0;
            cli_exec(a, line, out, sizeof out);
            uart_send(out);
        } else if ((c == '\b' || c == 127) && len) {
            len--;
        } else if (c >= ' ' && c < 127 && len < sizeof line - 1) {
            line[len++] = c;
        }
    }
    if (cli_stream_poll(a, stream_out, sizeof stream_out)) {
        stream_len = strlen(stream_out);
        stream_pos = 0;
        stream_started_ms = HAL_GetTick();
        HAL_GPIO_WritePin(DE_PORT, DE_PIN, GPIO_PIN_SET);
    }
}

/* Settings pages: the last 2 KB of the 64 KB flash. The linker script keeps
   the program below this address. */
#define STORE_ADDR 0x0800F800u

static uint32_t page_addr(int page) { return STORE_ADDR + (uint32_t)page * STORAGE_PAGE_SIZE; }

static void flash_read(int page, void *dst, size_t n)
{
    memcpy(dst, (const void *)page_addr(page), n);
}

/* The CPU stalls while the flash is erased or programmed. */
static bool flash_erase(int page)
{
    FLASH_EraseInitTypeDef e = {0};
    uint32_t bad = 0;
    e.TypeErase = FLASH_TYPEERASE_PAGES;
    e.PageAddress = page_addr(page);
    e.NbPages = 1;
    HAL_FLASH_Unlock();
    HAL_StatusTypeDef st = HAL_FLASHEx_Erase(&e, &bad);
    HAL_FLASH_Lock();
    return st == HAL_OK;
}

static bool flash_write(int page, const void *src, size_t n)
{
    const uint8_t *p = src;
    HAL_StatusTypeDef st = HAL_OK;
    HAL_FLASH_Unlock();
    for (size_t i = 0; i < n && st == HAL_OK; i += 2) {   /* half-words */
        uint16_t h = (uint16_t)(p[i] | p[i + 1] << 8);
        st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, page_addr(page) + i, h);
    }
    HAL_FLASH_Lock();
    return st == HAL_OK;
}

const storage_io_t board_flash = { flash_read, flash_erase, flash_write };

/* Independent watchdog, clocked by the internal LSI (nominally 40 kHz,
   30..60 kHz). 40 kHz / 64 = 625 Hz, 1250 counts = 2 s (1.3 .. 2.7 s). */
static IWDG_HandleTypeDef iwdg;

void board_watchdog_start(void)
{
    __HAL_DBGMCU_FREEZE_IWDG();    /* do not reset while halted in the debugger */
    iwdg.Instance = IWDG;
    iwdg.Init.Prescaler = IWDG_PRESCALER_64;
    iwdg.Init.Reload = 1250 - 1;
    HAL_IWDG_Init(&iwdg);
}

void board_watchdog_kick(void) { HAL_IWDG_Refresh(&iwdg); }
