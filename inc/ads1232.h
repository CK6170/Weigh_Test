#ifndef ADS1232_H
#define ADS1232_H
#include <stdbool.h>
#include <stdint.h>

/* Hardware access is injected, so the driver also runs on a PC. */
typedef struct {
    void (*sclk)(int level);
    void (*pdwn)(int level);
    void (*a0)(int level);
    int  (*dout)(void);
    void (*delay_us)(uint32_t us);
    void (*gain)(int g1, int g0);
    void (*speed)(int fast);
} ads1232_io_t;

void    ads1232_power_up(const ads1232_io_t *io);
bool    ads1232_ready(const ads1232_io_t *io);
void    ads1232_select(const ads1232_io_t *io, int channel);   /* 0 or 1 */
int32_t ads1232_read(const ads1232_io_t *io);                  /* call only when ready */
int32_t ads1232_read_and_calibrate(const ads1232_io_t *io);    /* 26 clocks: offset cal */
#endif
