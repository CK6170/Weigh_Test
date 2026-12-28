/**
 * @file  app.h
 * Application layer: owns the two scales and the ADC, and schedules channels.
 */
#ifndef APP_H
#define APP_H
#include "ads1232.h"
#include "scale.h"

/**
 * Application state.
 * io      : board access functions
 * scale   : [0] = CH1, [1] = CH2
 * discard : samples still to drop while the ADC filter settles
 * gain    : 1, 2, 64 or 128
 * sps     : 10 or 80
 */
typedef struct {
    const ads1232_io_t *io;
    scale_t scale[2];
    int mode;       /* LC_CH1_ONLY, LC_CH2_ONLY, LC_BOTH */
    int ch;         /* channel being converted */
    int discard;
    int gain, sps;
    int taps, stages;  /* filter shape, applied to both channels */
    bool adc_cal;   /* run ADC offset calibration on a settled sample */
} app_t;

void app_init(app_t *a, const ads1232_io_t *io, int mode);
bool app_set_mode(app_t *a, int mode);
bool app_channel_enabled(const app_t *a, int ch);
bool app_set_gain(app_t *a, int gain);  /* clears weight calibration */
bool app_set_filter(app_t *a, int taps, int stages);
bool app_set_rate(app_t *a, int sps);
void app_poll(app_t *a);   /* call often from the main loop */
#endif
