/**
 * @file  port_stm32.c
 * STM32F103 pin, delay and UART code (ST HAL).
 *
 * Console: 3.3 V TTL on header H5, USART3 (PB10 = TX, PB11 = RX).
 * The on-board RS-485 transceiver (USART1, PA9/PA10) is not used.
 *
 * Pins are from the schematic "two_weight_sch_V2" (title block V1.0). They are
 * not yet measured on a board: check them before defining PINS_CONFIRMED.
 */
#include "stm32f1xx_hal.h"
#include "cli.h"
#include "storage.h"
#include <string.h>

/* ADS1232 data and control pins. */
#define SCLK_PORT GPIOA
#define SCLK_PIN  GPIO_PIN_5
#define DOUT_PORT GPIOA
#define DOUT_PIN  GPIO_PIN_4
#define PDWN_PORT GPIOA
#define PDWN_PIN  GPIO_PIN_6
#define A0_PORT   GPIOB
#define A0_PIN    GPIO_PIN_2    /* low = CH1 */

/* ADS1232 configuration pins. */
#define SPEED_PORT GPIOA
#define SPEED_PIN  GPIO_PIN_7
#define GAIN1_PORT GPIOB
#define GAIN1_PIN  GPIO_PIN_0
#define GAIN0_PORT GPIOB
#define GAIN0_PIN  GPIO_PIN_1

/** Drive the ADS1232 gain-select pins from two logical levels. */
static void gain(int g1, int g0)
{
    HAL_GPIO_WritePin(GAIN1_PORT, GAIN1_PIN, g1 ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GAIN0_PORT, GAIN0_PIN, g0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
/** Select the ADS1232 speed pin: 0 for 10 SPS, nonzero for 80 SPS. */
static void speed(int f) { HAL_GPIO_WritePin(SPEED_PORT, SPEED_PIN, f ? GPIO_PIN_SET : GPIO_PIN_RESET); }
/** Drive the ADS1232 serial clock. */
static void sclk(int v) { HAL_GPIO_WritePin(SCLK_PORT, SCLK_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
/** Drive the ADS1232 power-down pin. */
static void pdwn(int v) { HAL_GPIO_WritePin(PDWN_PORT, PDWN_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
/** Drive the ADS1232 channel-select pin. */
static void a0(int v)   { HAL_GPIO_WritePin(A0_PORT, A0_PIN, v ? GPIO_PIN_SET : GPIO_PIN_RESET); }
/** @return the logic level on ADS1232 DRDY/DOUT. */
static int  dout(void)  { return HAL_GPIO_ReadPin(DOUT_PORT, DOUT_PIN) == GPIO_PIN_SET; }
/** @return the HAL millisecond tick, which wraps as an unsigned counter. */
static uint32_t millis(void) { return HAL_GetTick(); }

/** Approximate microsecond busy-wait; verify SCLK timing on real hardware. */
static void delay_us(uint32_t us)
{
    for (volatile uint32_t i = us * (SystemCoreClock / 4000000u); i; i--) { }
}

/* Order must match the members of ads1232_io_t. */
const ads1232_io_t board_io = { sclk, pdwn, a0, dout, delay_us, gain, speed, millis };

/** Configure the ADC control outputs and pulled-up DOUT input on ports A and B. */
void board_gpio_init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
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

/* Text commands on USART3: PB10 = TX, PB11 = RX, 115200 8N1. */
/* rx is a ring buffer: the interrupt writes at rx_head, the main loop reads at rx_tail. */
static UART_HandleTypeDef uart;
static volatile uint8_t rx[128];
static volatile uint32_t rx_head, rx_tail;
/* After loss, DISCARD drops bytes until a terminator. BOUNDARY is safe only
   while no later partial line has arrived; WAIT_BOUNDARY requires a new one. */
typedef enum {
    RX_NORMAL, RX_DISCARD, RX_BOUNDARY, RX_WAIT_BOUNDARY
} rx_state_t;
static volatile rx_state_t rx_state;
static volatile bool rx_boundary_notice;
static bool rx_error_notice;
static volatile uint8_t tx[512];
static volatile uint32_t tx_head, tx_tail;
/* Pending points to a reply or notice until it has been copied into tx. The
   main loop must not overwrite the reply buffer while bytes remain pending. */
static const char *tx_pending;
static size_t tx_pos;
static bool tx_full_notice, tx_timeout_notice, tx_notice_active, tx_timed_out;
static uint32_t tx_last_tail, tx_last_progress_ms;

/**
 * Service USART3 receive, overrun and transmit-ready interrupts. RX bytes go
 * into the receive ring; TX bytes leave the transmit ring.
 */
void USART3_IRQHandler(void)
{
    uint32_t sr = USART3->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t c = (uint8_t)USART3->DR;       /* also clears overrun */
        bool end = c == '\r' || c == '\n';
        if (sr & USART_SR_ORE) rx_state = RX_DISCARD; /* DR may predate the lost byte */
        else if (rx_state == RX_NORMAL) {
            if (rx_head - rx_tail < sizeof rx) {
                uint32_t head = rx_head;
                rx[head % sizeof rx] = c;
                rx_head = head + 1;
            } else rx_state = end ? RX_BOUNDARY : RX_DISCARD;
        } else if (rx_state == RX_WAIT_BOUNDARY) {
            if (end) {
                rx_state = RX_NORMAL;
                rx_boundary_notice = true;
            }
        } else rx_state = end ? RX_BOUNDARY : RX_DISCARD;
    }
    if ((sr & USART_SR_TXE) && (USART3->CR1 & USART_CR1_TXEIE)) {
        if (tx_tail != tx_head) USART3->DR = tx[tx_tail++ % sizeof tx];
        else __HAL_UART_DISABLE_IT(&uart, UART_IT_TXE);
    }
}

/**
 * Copy pending reply bytes into the TX ring and enable its interrupt.
 * @return true when the entire reply is queued, false if it must wait for space
 */
static bool uart_queue_pending(void)
{
    bool was_idle = tx_head == tx_tail;
    while (tx_pending[tx_pos] && tx_head - tx_tail < sizeof tx) {
        uint32_t head = tx_head;
        tx[head % sizeof tx] = (uint8_t)tx_pending[tx_pos++];
        tx_head = head + 1;
    }
    if (was_idle && tx_head != tx_tail) {
        tx_last_tail = tx_tail;
        tx_last_progress_ms = HAL_GetTick();
        tx_timed_out = false;
    }
    if (tx_head != tx_tail) __HAL_UART_ENABLE_IT(&uart, UART_IT_TXE);
    if (tx_pending[tx_pos]) {
        if (!tx_notice_active) tx_full_notice = true;
        return false;
    }
    tx_pending = NULL;
    tx_pos = 0;
    tx_notice_active = false;
    return true;
}

/**
 * Queue the pending reply and UART notices as TX space becomes available.
 * @return false if output remains pending because the TX ring is full
 */
static bool uart_pump(void)
{
    for (;;) {
        if (!tx_pending) {
            if (rx_error_notice) {
                rx_error_notice = false;
                tx_pending = "err, uart receive overrun\r\n";
            } else if (tx_timeout_notice) {
                tx_timeout_notice = false;
                tx_pending = "err uart transmit timeout\r\n";
            } else if (tx_full_notice) {
                tx_full_notice = false;
                tx_pending = "warning tx buffer full, output delayed\r\n";
            } else return true;
            tx_notice_active = true;
        }
        if (!uart_queue_pending()) return false;
    }
}

/**
 * Discard damaged input and resume only at a safe line boundary.
 * @param len current partially collected command length
 * @param line_overflow current command's overflow flag
 */
static void uart_rx_recover(unsigned *len, bool *line_overflow)
{
    if (rx_state != RX_DISCARD && rx_state != RX_BOUNDARY && !rx_boundary_notice)
        return;
    /* Protect the ISR-owned state while discarding the partial line and ring. */
    HAL_NVIC_DisableIRQ(USART3_IRQn);
    if (rx_state == RX_DISCARD || rx_state == RX_BOUNDARY) {
        rx_tail = rx_head;
        *len = 0;
        *line_overflow = false;
        rx_boundary_notice = false;
        if (rx_state == RX_BOUNDARY) {
            rx_state = RX_NORMAL;
            rx_error_notice = true;
        } else {
            rx_state = RX_WAIT_BOUNDARY;
            rx_error_notice = false;
        }
    } else if (rx_boundary_notice) {
        rx_boundary_notice = false;
        rx_error_notice = true;
    }
    HAL_NVIC_EnableIRQ(USART3_IRQn);
}

/**
 * Detect a TX ring stalled for 100 ms, stop streaming and queue a timeout notice.
 * @param a application whose stream is stopped on timeout
 */
static void uart_check_progress(app_t *a)
{
    uint32_t now = HAL_GetTick();
    uint32_t tail = tx_tail;
    if (tail != tx_last_tail || tail == tx_head) {
        tx_last_tail = tail;
        tx_last_progress_ms = now;
        tx_timed_out = false;
    } else if (!tx_timed_out && now - tx_last_progress_ms >= 100u) {
        tx_timed_out = true;
        tx_timeout_notice = true;
        a->stream_mode = CLI_STREAM_OFF;
    }
}

/**
 * Configure PB10/PB11, USART3 and its receive interrupt, then queue a banner.
 * @return false if HAL UART initialization fails
 */
bool board_uart_init(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_USART3_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin = GPIO_PIN_10; g.Mode = GPIO_MODE_AF_PP; g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &g);
    g.Pin = GPIO_PIN_11; g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &g);
    uart.Instance = USART3;
    uart.Init.BaudRate = 115200;
    uart.Init.WordLength = UART_WORDLENGTH_8B;
    uart.Init.StopBits = UART_STOPBITS_1;
    uart.Init.Parity = UART_PARITY_NONE;
    uart.Init.Mode = UART_MODE_TX_RX;
    uart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    uart.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&uart) != HAL_OK) return false;
    __HAL_UART_ENABLE_IT(&uart, UART_IT_RXNE);
    HAL_NVIC_EnableIRQ(USART3_IRQn);
    tx_pending = __HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) ?
        "\r\nrestarted by watchdog\r\nready, type help\r\n" :
        "\r\nready, type help\r\n";
    __HAL_RCC_CLEAR_RESET_FLAGS();
    tx_last_progress_ms = HAL_GetTick();
    return true;
}

/**
 * Process UART errors, pending replies, complete CR/LF-terminated commands
 * and due stream reports without blocking for TX space.
 */
void board_uart_poll(app_t *a)
{
    static char line[32];
    static unsigned len;
    static bool line_overflow;
    static char out[768];
    uart_check_progress(a);
    uart_rx_recover(&len, &line_overflow);
    if (!uart_pump()) return;
    while (rx_tail != rx_head && rx_state == RX_NORMAL && !rx_boundary_notice) {
        uint32_t tail = rx_tail;
        char c = (char)rx[tail % sizeof rx];
        rx_tail = tail + 1;
        if (c == '\r' || c == '\n') {
            if (line_overflow) {
                len = 0;
                line_overflow = false;
                tx_pending = "err, command too long\r\n";
                if (!uart_pump()) return;
                continue;
            }
            if (!len) continue;
            line[len] = 0; len = 0;
            cli_exec(a, line, out, sizeof out);
            tx_pending = out;
            if (!uart_pump()) return;
        } else if (line_overflow) {
            continue;
        } else if ((c == '\b' || c == 127) && len) {
            len--;
        } else if (c >= ' ' && c < 127) {
            if (len < sizeof line - 1) line[len++] = c;
            else line_overflow = true;
        }
    }
    if (rx_state != RX_NORMAL || rx_boundary_notice) return;
    if (cli_stream_poll(a, out, sizeof out)) {
        tx_pending = out;
        uart_pump();
    }
}

/* Settings pages: the last 2 KB of the 64 KB flash. The linker script keeps
   the program below this address. */
#define STORE_ADDR 0x0800F800u

/** @return flash address for storage page 0 or 1. */
static uint32_t page_addr(int page) { return STORE_ADDR + (uint32_t)page * STORAGE_PAGE_SIZE; }

/** Copy n bytes from a storage page to the caller's buffer. */
static void flash_read(int page, void *dst, size_t n)
{
    memcpy(dst, (const void *)(uintptr_t)page_addr(page), n);
}

/**
 * Erase one storage page. The CPU stalls while flash is erased.
 * @return true if the HAL erase succeeds
 */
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

/**
 * Program n bytes as halfwords into a storage page; n must be even.
 * The CPU stalls during flash programming.
 * @return true if every halfword is programmed successfully
 */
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

/**
 * Start the independent watchdog with an approximately two-second timeout.
 * @return false if the HAL cannot initialize the watchdog
 */
bool board_watchdog_start(void)
{
    __HAL_DBGMCU_FREEZE_IWDG();    /* do not reset while halted in the debugger */
    iwdg.Instance = IWDG;
    iwdg.Init.Prescaler = IWDG_PRESCALER_64;
    iwdg.Init.Reload = 1250 - 1;
    return HAL_IWDG_Init(&iwdg) == HAL_OK;
}

/** Refresh the independent watchdog from the main loop. */
void board_watchdog_kick(void) { HAL_IWDG_Refresh(&iwdg); }
