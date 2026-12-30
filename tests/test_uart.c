/* Exercise the real UART port with simulated STM32 registers and interrupts. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stm32f1xx_hal.h"
#include "cli.h"
#include "storage.h"

USART_TypeDef test_usart3;
GPIO_TypeDef test_gpioa, test_gpiob;
IWDG_TypeDef test_iwdg;
uint32_t SystemCoreClock = 64000000;
HAL_StatusTypeDef test_uart_status, test_iwdg_status;
static uint32_t now;
/** @return the shared fake HAL tick. */
uint32_t HAL_GetTick(void) { return now; }
/** @return the fake ADC callback tick. */
static uint32_t millis(void) { return now; }
static const ads1232_io_t io = { .millis = millis };

/** Simulate a blank flash read that takes 50 ms. */
static void slow_read(int page, void *dst, size_t n)
{
    (void)page;
    memset(dst, 0xff, n);
    now += 50;
}
/** Reject erase operations on the read-only slow test store. */
static bool unused_erase(int page) { (void)page; return false; }
/** Reject writes on the read-only slow test store. */
static bool unused_write(int page, const void *src, size_t n)
{ (void)page; (void)src; (void)n; return false; }
static const storage_io_t slow_store = { slow_read, unused_erase, unused_write };

bool board_uart_init(void);
bool board_watchdog_start(void);
void board_uart_poll(app_t *a);
void USART3_IRQHandler(void);

/** Inject each byte of a string through the simulated USART receive interrupt. */
static void receive(const char *s)
{
    while (*s) {
        USART3->SR = USART_SR_RXNE;
        USART3->DR = (uint8_t)*s++;
        USART3_IRQHandler();
    }
}

/**
 * Poll the UART and simulate TX-ready interrupts until the output is drained.
 * @param out receives the transmitted text in an n-byte buffer
 */
static void drain(app_t *a, char *out, size_t n)
{
    size_t used = 0;
    for (int i = 0; i < 20000; i++) {
        board_uart_poll(a);
        if (!(USART3->CR1 & USART_CR1_TXEIE)) {
            out[used] = 0;
            return;
        }
        USART3->SR = USART_SR_TXE;
        USART3->DR = 0x100u;
        USART3_IRQHandler();
        if (USART3->DR != 0x100u) {
            assert(used + 1 < n);
            out[used++] = (char)USART3->DR;
        }
    }
    assert(!"UART did not drain");
}

/** Test UART initialization, buffering, timeouts and damaged-input recovery. */
void test_uart(void)
{
    app_t a = {0};
    char got[4096], help[768], expected[4096];
    a.io = &io;
    scale_init(&a.scale[0]);
    scale_init(&a.scale[1]);
    test_uart_status = HAL_ERROR;
    assert(!board_uart_init() && !(USART3->CR1 & UART_IT_RXNE));
    test_uart_status = HAL_OK;
    assert(board_uart_init());
    test_iwdg_status = HAL_ERROR;
    assert(!board_watchdog_start());
    test_iwdg_status = HAL_OK;
    assert(board_watchdog_start());
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "\r\nready, type help\r\n"));

    /* A full ring retains complete replies in order and reports backpressure. */
    cli_exec(&a, "help", help, sizeof help);
    receive("help\nhelp\nhelp\n");
    drain(&a, got, sizeof got);
    snprintf(expected, sizeof expected, "%s%swarning tx buffer full, output delayed\r\n"
             "%swarning tx buffer full, output delayed\r\n", help, help, help);
    assert(!strcmp(got, expected));

    /* A combined RX/TX interrupt preserves both the input and output byte. */
    receive("help\n");
    board_uart_poll(&a);
    USART3->SR = USART_SR_RXNE | USART_SR_TXE;
    USART3->DR = 'b';
    USART3_IRQHandler();
    assert(USART3->DR == (uint8_t)help[0]);
    receive("\n");
    drain(&a, got, sizeof got);
    snprintf(expected, sizeof expected, "%sch1 no data yet\r\n", help + 1);
    assert(!strcmp(got, expected));

    /* Streaming and a stop command share the FIFO without interleaving. */
    receive("stream w\n");
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "ok stream w\r\n"));
    now += CLI_STREAM_INTERVAL_MS;
    board_uart_poll(&a);
    receive("stream off\n");
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "ch1 no data yet\r\nok stream off\r\n"));

    /* A slow command must not time out a reply that was only just queued. */
    a.store = &slow_store;
    receive("x\n");
    board_uart_poll(&a);
    board_uart_poll(&a);
    drain(&a, got, sizeof got);
    assert(strstr(got, "bad signature") && !strstr(got, "timeout"));
    a.store = NULL;

    /* A stalled transmitter stops streaming and reports when it recovers. */
    receive("stream w\n");
    board_uart_poll(&a);
    assert(a.stream_mode == CLI_STREAM_W);
    now += 100;
    board_uart_poll(&a);
    assert(a.stream_mode == CLI_STREAM_OFF);
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "ok stream w\r\nerr uart transmit timeout\r\n"));

    /* A 31-character command is accepted; a longer one is never truncated. */
    char line[160];
    line[0] = 'b';
    memset(line + 1, ' ', 30);
    line[31] = '\n'; line[32] = 0;
    receive(line);
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "ch1 no data yet\r\n"));
    line[31] = ' '; line[32] = '\b'; line[33] = '\n'; line[34] = 0;
    receive(line);
    receive("help\n");
    drain(&a, got, sizeof got);
    snprintf(expected, sizeof expected, "err, command too long\r\n%s", help);
    assert(!strcmp(got, expected));

    /* A full RX ring discards the damaged line and reports after its boundary. */
    memset(line, 'x', 129);
    line[129] = '\n'; line[130] = 0;
    receive(line);
    drain(&a, got, sizeof got);
    assert(!strcmp(got, "err, uart receive overrun\r\n"));
    receive("help\n");
    drain(&a, got, sizeof got);
    assert(!strcmp(got, help));

    /* A discarded prefix after a boundary cannot become a valid command. */
    memset(line, 'x', 129);
    memcpy(line + 129, "\nz", 3);
    receive(line);
    drain(&a, got, sizeof got);
    assert(!got[0]);                       /* still waiting for a boundary */
    receive("ero\nhelp\n");
    drain(&a, got, sizeof got);
    snprintf(expected, sizeof expected, "err, uart receive overrun\r\n%s", help);
    assert(!strcmp(got, expected));

    /* An overrun's DR byte can predate the lost byte, even if it is newline. */
    receive("ca");
    board_uart_poll(&a);
    USART3->SR = USART_SR_RXNE | USART_SR_ORE;
    USART3->DR = '\n';
    USART3_IRQHandler();
    drain(&a, got, sizeof got);
    assert(!got[0]);
    receive("l 2000\rhelp\r");
    drain(&a, got, sizeof got);
    snprintf(expected, sizeof expected, "err, uart receive overrun\r\n%s", help);
    assert(!strcmp(got, expected));

    /* RX recovery proceeds even while a long TX reply is waiting for space. */
    receive("help\nhelp\n");
    board_uart_poll(&a);
    memset(line, 'x', 129);
    line[129] = '\n'; line[130] = 0;
    receive(line);
    board_uart_poll(&a);
    receive("b\n");
    drain(&a, got, sizeof got);
    const char *overrun = strstr(got, "err, uart receive overrun\r\n");
    assert(overrun && strstr(overrun, "ch1 no data yet\r\n"));
}
