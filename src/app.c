/**
 * @file  app.c
 * Channel scheduling, ADC settings and the polling step of the main loop.
 */
#include "app.h"

/* Switch the ADC to channel ch and schedule the samples to drop. */
static void start_channel(app_t *a, int ch)
{
    a->ch = ch;
    a->discard = SETTLE_DISCARD;
    ads1232_select(a->io, ch);
}

/* @return true if channel ch (0 or 1) is read in the present mode. */
bool app_channel_enabled(const app_t *a, int ch)
{
    return a->mode == LC_BOTH || a->mode == ch + 1;
}

/**
 * Choose which load cells are read. Empties both filters; calibration and
 * tare are kept.
 * @param mode LC_CH1_ONLY, LC_CH2_ONLY or LC_BOTH
 * @return false for an unknown mode
 */
bool app_set_mode(app_t *a, int mode)
{
    if (mode < LC_CH1_ONLY || mode > LC_BOTH) return false;
    a->mode = mode;
    for (int i = 0; i < 2; i++) scale_flush(&a->scale[i]);
    start_channel(a, mode == LC_CH2_ONLY ? 1 : 0);
    return true;
}

/* Empty both filters after an ADC setting change. */
static void restart_filter(app_t *a)
{
    for (int i = 0; i < 2; i++) scale_flush(&a->scale[i]);
    a->discard = 4;          /* let the digital filter settle */
}

/**
 * Change the ADC gain. Clears calibration, zero and tare on both channels,
 * and requests a new ADC offset calibration.
 * @return false for an unsupported gain
 */
bool app_set_gain(app_t *a, int gain)
{
    /* Two-bit code on GAIN1:GAIN0. */
    int code = gain == 1 ? 0 : gain == 2 ? 1 : gain == 64 ? 2 : gain == 128 ? 3 : -1;
    if (code < 0) return false;
    a->io->gain(code >> 1, code & 1);
    a->gain = gain;
    scale_init(&a->scale[0]);    /* old calibration is wrong at a new gain */
    scale_init(&a->scale[1]);
    app_set_filter(a, a->taps, a->stages);  /* scale_init reset the shape */
    restart_filter(a);
    a->adc_cal = true;
    return true;
}

/** Set the filter shape of both channels. @return false if out of range. */
bool app_set_filter(app_t *a, int taps, int stages)
{
    if (!scale_set_filter(&a->scale[0], taps, stages)) return false;
    scale_set_filter(&a->scale[1], taps, stages);
    a->taps = taps;
    a->stages = stages;
    return true;
}

/**
 * Change the sample rate. The weight calibration is kept.
 * @param sps 10 or 80
 * @return false for an unsupported rate
 */
bool app_set_rate(app_t *a, int sps)
{
    if (sps != 10 && sps != 80) return false;
    a->io->speed(sps == 80);
    a->sps = sps;
    restart_filter(a);
    return true;
}

/**
 * Initialise the scales, power up the ADC and apply the default settings.
 * An invalid mode falls back to CH1 only.
 */
void app_init(app_t *a, const ads1232_io_t *io, int mode)
{
    a->io = io;
    a->taps = FILTER_TAPS;
    a->stages = FILTER_STAGES;
    scale_init(&a->scale[0]);
    scale_init(&a->scale[1]);
    ads1232_power_up(io);
    if (!app_set_mode(a, mode)) app_set_mode(a, LC_CH1_ONLY);
    app_set_rate(a, ADC_SPS);
    app_set_gain(a, ADC_GAIN);
}

/**
 * One step of the main loop. Returns at once if no conversion is ready.
 * Call it at least once per sample period.
 */
void app_poll(app_t *a)
{
    if (!ads1232_ready(a->io)) return;
    /* Offset calibration runs on the first settled conversion. */
    if (a->discard == 0 && a->adc_cal) {
        ads1232_read_and_calibrate(a->io);
        a->adc_cal = false;
        return;
    }
    int32_t raw = ads1232_read(a->io);
    if (a->discard > 0) { a->discard--; return; }
    /* This sample belongs to the channel selected earlier. */
    scale_push(&a->scale[a->ch], raw);
    if (a->mode == LC_BOTH)          /* alternate; single mode never switches */
        start_channel(a, !a->ch);
}
