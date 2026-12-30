#ifndef TEST_STM32F1XX_HAL_H
#define TEST_STM32F1XX_HAL_H

#include <stdint.h>

typedef struct { volatile uint32_t SR, DR, CR1; } USART_TypeDef;
typedef struct { int unused; } GPIO_TypeDef;
typedef struct { int unused; } IWDG_TypeDef;
extern USART_TypeDef test_usart3;
extern GPIO_TypeDef test_gpioa, test_gpiob;
extern IWDG_TypeDef test_iwdg;
extern uint32_t SystemCoreClock;
uint32_t HAL_GetTick(void);

#define USART3 (&test_usart3)
#define GPIOA (&test_gpioa)
#define GPIOB (&test_gpiob)
#define IWDG (&test_iwdg)
#define USART_SR_RXNE (1u << 5)
#define USART_SR_ORE (1u << 3)
#define USART_SR_TXE (1u << 7)
#define USART_CR1_TXEIE (1u << 7)
#define UART_IT_TXE USART_CR1_TXEIE
#define UART_IT_RXNE (1u << 5)
#define __HAL_UART_ENABLE_IT(u, it) ((u)->Instance->CR1 |= (it))
#define __HAL_UART_DISABLE_IT(u, it) ((u)->Instance->CR1 &= ~(it))

typedef struct {
    uint32_t BaudRate, WordLength, StopBits, Parity, Mode, HwFlowCtl, OverSampling;
} UART_InitTypeDef;
typedef struct { USART_TypeDef *Instance; UART_InitTypeDef Init; } UART_HandleTypeDef;
typedef struct { uint32_t Pin, Mode, Speed, Pull; } GPIO_InitTypeDef;
typedef struct { uint32_t TypeErase, PageAddress, NbPages; } FLASH_EraseInitTypeDef;
typedef struct { uint32_t Prescaler, Reload; } IWDG_InitTypeDef;
typedef struct { IWDG_TypeDef *Instance; IWDG_InitTypeDef Init; } IWDG_HandleTypeDef;
typedef int HAL_StatusTypeDef;
typedef struct { uint32_t PLLState, PLLSource, PLLMUL; } RCC_PLLInitTypeDef;
typedef struct {
    uint32_t OscillatorType, HSIState, HSICalibrationValue;
    RCC_PLLInitTypeDef PLL;
} RCC_OscInitTypeDef;
typedef struct {
    uint32_t ClockType, SYSCLKSource, AHBCLKDivider, APB1CLKDivider, APB2CLKDivider;
} RCC_ClkInitTypeDef;
extern HAL_StatusTypeDef test_hal_init_status, test_osc_status, test_clock_status;
extern HAL_StatusTypeDef test_uart_status, test_iwdg_status;
extern int test_osc_calls, test_clock_calls;
void test_disable_irq(void);

#define __disable_irq() test_disable_irq()
#define RCC_OSCILLATORTYPE_HSI 1
#define RCC_HSI_ON 1
#define RCC_HSICALIBRATION_DEFAULT 0
#define RCC_PLL_ON 1
#define RCC_PLLSOURCE_HSI_DIV2 0
#define RCC_PLL_MUL16 16
#define RCC_CLOCKTYPE_SYSCLK 1
#define RCC_CLOCKTYPE_HCLK 2
#define RCC_CLOCKTYPE_PCLK1 4
#define RCC_CLOCKTYPE_PCLK2 8
#define RCC_SYSCLKSOURCE_PLLCLK 1
#define RCC_SYSCLK_DIV1 1
#define RCC_HCLK_DIV2 2
#define RCC_HCLK_DIV1 1
#define FLASH_LATENCY_2 2

#define GPIO_PIN_0  (1u << 0)
#define GPIO_PIN_1  (1u << 1)
#define GPIO_PIN_2  (1u << 2)
#define GPIO_PIN_4  (1u << 4)
#define GPIO_PIN_5  (1u << 5)
#define GPIO_PIN_6  (1u << 6)
#define GPIO_PIN_7  (1u << 7)
#define GPIO_PIN_10 (1u << 10)
#define GPIO_PIN_11 (1u << 11)
#define GPIO_PIN_SET 1
#define GPIO_PIN_RESET 0
#define GPIO_MODE_OUTPUT_PP 0
#define GPIO_MODE_INPUT 1
#define GPIO_MODE_AF_PP 2
#define GPIO_SPEED_FREQ_LOW 0
#define GPIO_SPEED_FREQ_HIGH 1
#define GPIO_PULLUP 1
#define UART_WORDLENGTH_8B 0
#define UART_STOPBITS_1 0
#define UART_PARITY_NONE 0
#define UART_MODE_TX_RX 0
#define UART_HWCONTROL_NONE 0
#define UART_OVERSAMPLING_16 0
#define USART3_IRQn 0
#define RCC_FLAG_IWDGRST 0
#define FLASH_TYPEERASE_PAGES 0
#define FLASH_TYPEPROGRAM_HALFWORD 0
#define IWDG_PRESCALER_64 0
#define HAL_OK 0
#define HAL_ERROR 1

#define __HAL_RCC_GPIOA_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOB_CLK_ENABLE() ((void)0)
#define __HAL_RCC_USART3_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GET_FLAG(flag) (0)
#define __HAL_RCC_CLEAR_RESET_FLAGS() ((void)0)
#define __HAL_DBGMCU_FREEZE_IWDG() ((void)0)

/** Return the injected HAL initialization result. */
static inline HAL_StatusTypeDef HAL_Init(void) { return test_hal_init_status; }
/** Count oscillator configuration calls and return the injected result. */
static inline HAL_StatusTypeDef HAL_RCC_OscConfig(RCC_OscInitTypeDef *osc)
{ (void)osc; test_osc_calls++; return test_osc_status; }
/** Count clock configuration calls and return the injected result. */
static inline HAL_StatusTypeDef HAL_RCC_ClockConfig(RCC_ClkInitTypeDef *clk, uint32_t latency)
{ (void)clk; (void)latency; test_clock_calls++; return test_clock_status; }
/** Ignore tick increments in this fake HAL. */
static inline void HAL_IncTick(void) { }
/** Ignore writes to simulated GPIO pins. */
static inline void HAL_GPIO_WritePin(GPIO_TypeDef *p, uint32_t n, int v)
{ (void)p; (void)n; (void)v; }
/** Return a low level for simulated GPIO reads. */
static inline int HAL_GPIO_ReadPin(GPIO_TypeDef *p, uint32_t n)
{ (void)p; (void)n; return 0; }
/** Ignore simulated GPIO configuration. */
static inline void HAL_GPIO_Init(GPIO_TypeDef *p, GPIO_InitTypeDef *g)
{ (void)p; (void)g; }
/** Return the injected UART initialization result. */
static inline HAL_StatusTypeDef HAL_UART_Init(UART_HandleTypeDef *u)
{ (void)u; return test_uart_status; }
/** Ignore enabling an interrupt in the fake HAL. */
static inline void HAL_NVIC_EnableIRQ(int irq) { (void)irq; }
/** Ignore disabling an interrupt in the fake HAL. */
static inline void HAL_NVIC_DisableIRQ(int irq) { (void)irq; }
/** Ignore flash unlocking in the fake HAL. */
static inline void HAL_FLASH_Unlock(void) { }
/** Ignore flash locking in the fake HAL. */
static inline void HAL_FLASH_Lock(void) { }
/** Report a successful flash erase without accessing hardware. */
static inline HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *e, uint32_t *bad)
{ (void)e; (void)bad; return HAL_OK; }
/** Report successful flash programming without accessing hardware. */
static inline HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t addr, uint16_t data)
{ (void)type; (void)addr; (void)data; return HAL_OK; }
/** Return the injected watchdog initialization result. */
static inline HAL_StatusTypeDef HAL_IWDG_Init(IWDG_HandleTypeDef *w)
{ (void)w; return test_iwdg_status; }
/** Report a successful watchdog refresh without accessing hardware. */
static inline HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *w)
{ (void)w; return HAL_OK; }

#endif
