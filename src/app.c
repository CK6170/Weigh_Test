/**
 * @file  app.c
 * Channel selection, ADC settings and the polling step of the main loop.
 */
#include <stdio.h>
#include "app.h"

const struct filter_preset app_presets[APP_PRESETS] = {
    {3, 4}, {4, 3}, {6, 2}, {4, 4}, {8, 4}
};

void app_filter_name(int taps, int stages, char *out, size_t n)
{
    for (int i = 0; i < APP_PRESETS; i++) {
        if (app_presets[i].taps == taps && app_presets[i].stages == stages) {
            snprintf(out, n, "%d(%dx%d)", i, taps, stages);
            return;
        }
    }
    snprintf(out, n, "custom(%dx%d)", taps, stages);
}

/* Drop the filter contents and let the ADC settle. */
static void restart_filter(app_t *a);

/**
 * Select the load cell. Calibration, zero and tare are kept per channel.
 * @return false for an invalid channel or a change while locked
 */
bool app_set_channel(app_t *a, int channel)
{
    if (channel != 1 && channel != 2) return false;
    if (a->channel_locked) return a->ch == channel - 1;
    if (a->ch != channel - 1) a->raw_out = a->raw_in;   /* old channel's samples */
    a->ch = channel - 1;
    ads1232_select(a->io, a->ch);
    restart_filter(a);
    return true;
}

static void restart_filter(app_t *a)
{
    for (int i = 0; i < 2; i++) scale_flush(&a->scale[i]);
    a->discard = 4;          /* let the digital filter settle */
    a->last_ms = a->io->millis();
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
    a->initial_zero[0] = a->initial_zero[1] = INITIAL_ZERO_NONE;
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
    for (int i = 0; i < 2; i++) scale_invalidate_calibration_zero(&a->scale[i]);
    a->io->speed(sps == 80);
    a->sps = sps;
    restart_filter(a);
    return true;
}

/**
 * Initialise the scales, power up the ADC and apply the default settings.
 * An invalid channel falls back to CH1.
 */
void app_init(app_t *a, const ads1232_io_t *io, int channel)
{
    a->io = io;
    a->store = NULL;
    a->ch = 0;
    a->channel_locked = false;
    a->storage_fault = false;
    a->initial_zero[0] = a->initial_zero[1] = INITIAL_ZERO_NONE;
    a->raw_in = a->raw_out = 0;
    a->stream_mode = CLI_STREAM_OFF;
    a->stream_last_ms = 0;
    a->adc_fault = false;
    a->taps = FILTER_TAPS;
    a->stages = FILTER_STAGES;
    scale_init(&a->scale[0]);
    scale_init(&a->scale[1]);
    io->pdwn(0);
    if (!app_set_channel(a, channel)) app_set_channel(a, 1);
    app_set_rate(a, ADC_SPS);
    app_set_gain(a, ADC_GAIN);
    ads1232_power_up(io);
}

/**
 * One step of the main loop. Returns at once if no conversion is ready.
 * Call it at least once per sample period.
 */
void app_poll(app_t *a)
{
    if (!ads1232_ready(a->io)) {
        /* unsigned subtraction stays correct when the counter wraps */
        if (a->io->millis() - a->last_ms > ADC_TIMEOUT_MS) {
            a->adc_fault = true;       /* never keep showing an old weight */
            for (int i = 0; i < 2; i++) scale_invalidate_calibration_zero(&a->scale[i]);
            restart_filter(a);
            ads1232_power_up(a->io);   /* try to recover */
            a->adc_cal = true;
        }
        return;
    }
    a->last_ms = a->io->millis();
    /* Offset calibration runs on the first settled conversion. */
    if (a->discard == 0 && a->adc_cal) {
        ads1232_read_and_calibrate(a->io);
        a->adc_cal = false;
        return;
    }
    int32_t raw = ads1232_read(a->io);
    /* DOUT must be high after the 25th clock; if not, the line is stuck */
    if (ads1232_ready(a->io)) {
        a->adc_fault = true;
        for (int i = 0; i < 2; i++) scale_invalidate_calibration_zero(&a->scale[i]);
        restart_filter(a);
        return;
    }
    a->adc_fault = false;
    if (a->discard > 0) { a->discard--; return; }
    scale_t *s = &a->scale[a->ch];
    scale_push(s, raw);
    if (a->stream_mode == CLI_STREAM_RAW) {
        if (a->raw_in - a->raw_out == RAW_QUEUE) a->raw_out++;   /* drop oldest */
        a->raw_q[a->raw_in++ % RAW_QUEUE] = raw;
    }
    if (a->storage_fault || s->calibration_pending) return;
    /* Out of range is retried, so unloading the platform clears it. */
    initial_zero_state_t *iz = &a->initial_zero[a->ch];
    if (*iz == INITIAL_ZERO_PENDING || *iz == INITIAL_ZERO_OUT_OF_RANGE) {
        if (scale_stable(s) && !scale_saturated(s))
            *iz = scale_initial_zero(s) ? INITIAL_ZERO_DONE : INITIAL_ZERO_OUT_OF_RANGE;
        return;                      /* no tracking until zeroed */
    }
    scale_track_zero(s, a->last_ms);
}
