/**
 * @file  ads1232.h
 * ADS1232 24-bit ADC driver interface (bit-banged two-wire serial).
 * The driver never touches hardware directly: the caller supplies an
 * ads1232_io_t, so the same code runs on the STM32 and on a PC.
 */
#ifndef ADS1232_H
#define ADS1232_H
#include <stdbool.h>
#include <stdint.h>

/* Hardware access is injected, so the driver also runs on a PC. */
/**
 * Board access functions. Levels are 0 or 1.
 * sclk, pdwn, a0 : drive the ADC pins of the same name
 * dout           : read DRDY/DOUT
 * delay_us       : busy-wait for at least the given microseconds
 * gain           : drive GAIN1, GAIN0 (00=1, 01=2, 10=64, 11=128)
 * speed          : drive SPEED (0 = 10 SPS, 1 = 80 SPS)
 */
typedef struct {
    void (*sclk)(int level);
    void (*pdwn)(int level);
    void (*a0)(int level);
    int  (*dout)(void);
    void (*delay_us)(uint32_t us);
    void (*gain)(int g1, int g0);
    void (*speed)(int fast);
    uint32_t (*millis)(void);   /* free-running millisecond counter */
} ads1232_io_t;

void    ads1232_power_up(const ads1232_io_t *io);
bool    ads1232_ready(const ads1232_io_t *io);
void    ads1232_select(const ads1232_io_t *io, int channel);   /* 0 or 1 */
int32_t ads1232_read(const ads1232_io_t *io);                  /* call only when ready */
int32_t ads1232_read_and_calibrate(const ads1232_io_t *io);    /* 26 clocks: offset cal */
#endif
