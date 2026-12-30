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

/**
 * Board access functions. All callbacks must be provided and levels are 0 or 1.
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

/** Pulse PDWN to start or reset the ADC; timing must be verified on hardware. */
void    ads1232_power_up(const ads1232_io_t *io);
/** True when DRDY/DOUT is low and a conversion may be read. */
bool    ads1232_ready(const ads1232_io_t *io);
/** Select ADC input 0 (AIN1) or 1 (AIN2). */
void    ads1232_select(const ads1232_io_t *io, int channel);
/** Read 24 bits and send the 25th clock; call only when ready. */
int32_t ads1232_read(const ads1232_io_t *io);
/** Read a ready conversion and send the 26th clock to start offset calibration. */
int32_t ads1232_read_and_calibrate(const ads1232_io_t *io);
#endif
